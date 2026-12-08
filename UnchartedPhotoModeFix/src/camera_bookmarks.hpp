#pragma once

/* Named camera views: storage contract and maintenance guide

   Store is NOT internally thread-safe. The caller must synchronize load, CRUD,
   find and list together (or confine Store to one thread). Returned views
   are copies; no UI pointer borrows mutable storage. There are no game calls.

   UTF-8 format, version 1 (LF or CRLF; writer emits LF):
       UNCHARTED_CAMERA_BOOKMARKS 1
       NEXT_ID 3
       VIEW 1 "level-key" "Window portrait" 1 2 3 0 0 0 1 60 0
       VIEW 2 "level-key" "A \"quoted\" view" 4 5 6 0 0 0 1 45 -10
   VIEW fields: ID, quoted level key, quoted name, position XYZ, quaternion
   XYZW, FOV degrees, roll degrees. Inside quoted fields only backslash and
   double quote are escaped (\\ and \"). UTF-8 stays readable. No control
   characters, leading/trailing ASCII spaces or empty names/keys are allowed.
   Blank lines and whole-line # comments after NEXT_ID are accepted. Unknown
   versions/records/extra tokens fail. Floats use locale-independent decimal
   max_digits10 precision, preserving every finite float bit including -0.

   Level keys are exact and case-sensitive: supply the stable native level
   identity, not a localized label or process pointer. Names are unique within
   a level using Windows ordinal, case-insensitive Unicode comparison; Unicode
   normalization is not performed. IDs are monotonic and never recycled.
   Limits: 64 views per level, 1024 total, 256 UTF-8 bytes per level key and
   160 per name. The whole file is bounded to 2 MiB. Quaternion squared length
   must be within 0.001 of 1; values are validated, never silently normalized.

   load never creates a file/directory. A missing file in an existing directory
   is a valid empty store. Failed loads retain the previous views and disable
   saving until a successful load. Malformed files are never auto-replaced or
   auto-recovered from backup. For recovery, close the mod, inspect both files,
   preserve the damaged file, and explicitly restore the desired .bak file.

   Every successful CRUD call also persists. Memory changes only after the
   final MoveFileExW replacement succeeds. Before writing, the complete loaded
   bytes and file identity/time must still match. External changes disable
   saving until reload. A sibling .lock opened CREATE_NEW/DELETE_ON_CLOSE
   serializes cooperating Store instances/processes. The current file is held
   without write/delete sharing while temporary files are prepared. An editor
   with an existing incompatible handle makes the transaction fail safely.
   All writers should honor .lock: Windows pathname replacement offers no
   compare-and-swap against a noncooperating rename in the final close/rename
   interval. Such out-of-band replacement cannot be made race-free by this API.

   Temporary files are CREATE_NEW, flushed, closed, and renamed in the same
   directory using MOVEFILE_WRITE_THROUGH. The prior valid primary is first
   preserved as <path>.bak (also staged/flushed/atomically replaced). If the main
   replacement fails, main/memory remain unchanged; .bak may already contain
   that same prior valid primary. Initial creation leaves an existing backup
   alone. Transient I/O/busy failures can be retried. No recovery file is silently
   deleted; a leftover .lock after abnormal storage failure requires inspection.
*/

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace camera_bookmarks
{
inline constexpr std::size_t per_level_limit = 64, total_limit = 1024;
inline constexpr std::size_t name_limit = 160, level_key_limit = 256;
inline constexpr std::size_t file_byte_limit = 2 * 1024 * 1024;

struct Transform
{
    std::array<float, 3> position{};
    std::array<float, 4> quaternion{0, 0, 0, 1};
    float fov_degrees = 60;
    float roll_degrees = 0;
};
struct View
{
    std::uint64_t id = 0;
    std::string level_key, name;
    Transform transform;
};
enum class Error
{
    none, not_loaded, read_only, invalid_data, name_exists, not_found,
    limit_reached, id_exhausted, external_change, busy, io_error
};
struct Result
{
    Error code = Error::none;
    std::string message;
    std::uint64_t id = 0;
    explicit operator bool() const { return code == Error::none; }
};

namespace detail
{
inline Result fail(Error code, std::string message) { return {code, std::move(message), 0}; }
inline Result io(const char *operation, DWORD error = GetLastError())
{ return fail(Error::io_error, std::string(operation) + " (Windows error " + std::to_string(error) + ")"); }
struct File
{
    HANDLE handle = INVALID_HANDLE_VALUE;
    File() = default;
    File(const File &) = delete;
    File &operator=(const File &) = delete;
    ~File() { close(); }
    void close() { if (handle != INVALID_HANDLE_VALUE) { CloseHandle(handle); handle = INVALID_HANDLE_VALUE; } }
};
struct Snapshot
{
    bool exists = false;
    BY_HANDLE_FILE_INFORMATION info{};
    std::string bytes;
};
inline bool same(const Snapshot &a, const Snapshot &b)
{
    return a.exists == b.exists && (!a.exists ||
        (a.info.dwVolumeSerialNumber == b.info.dwVolumeSerialNumber &&
         a.info.nFileIndexHigh == b.info.nFileIndexHigh && a.info.nFileIndexLow == b.info.nFileIndexLow &&
         a.info.ftLastWriteTime.dwHighDateTime == b.info.ftLastWriteTime.dwHighDateTime &&
         a.info.ftLastWriteTime.dwLowDateTime == b.info.ftLastWriteTime.dwLowDateTime && a.bytes == b.bytes));
}
inline Result read(const std::filesystem::path &path, Snapshot &result, File *held = nullptr)
{
    File file;
    file.handle = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                            FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
    if (file.handle == INVALID_HANDLE_VALUE)
    {
        const DWORD error = GetLastError();
        if (error == ERROR_FILE_NOT_FOUND) { result = {}; return {}; }
        return io("Cannot read saved views", error);
    }
    Snapshot candidate;
    candidate.exists = true;
    if (!GetFileInformationByHandle(file.handle, &candidate.info)) return io("Cannot inspect saved views");
    if ((candidate.info.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) ||
        candidate.info.nFileSizeHigh || candidate.info.nFileSizeLow > file_byte_limit)
        return fail(Error::invalid_data, "Saved views must be a regular file of at most 2 MiB");
    candidate.bytes.resize(candidate.info.nFileSizeLow);
    std::size_t offset = 0;
    while (offset < candidate.bytes.size())
    {
        DWORD read_count = 0;
        const DWORD wanted = static_cast<DWORD>(std::min<std::size_t>(65536, candidate.bytes.size() - offset));
        if (!ReadFile(file.handle, candidate.bytes.data() + offset, wanted, &read_count, nullptr))
            return io("Cannot read saved views");
        if (!read_count) return fail(Error::io_error, "Saved views changed during reading");
        offset += read_count;
    }
    result = std::move(candidate);
    if (held) held->handle = std::exchange(file.handle, INVALID_HANDLE_VALUE);
    return {};
}
inline bool valid_text(std::string_view value, std::size_t limit)
{
    if (value.empty() || value.size() > limit || value.front() == ' ' || value.back() == ' ') return false;
    for (unsigned char c : value) if (c < 32 || c == 127) return false;
    return MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, value.data(), static_cast<int>(value.size()), nullptr, 0) > 0;
}
inline bool same_name(const std::string &a, const std::string &b)
{
    wchar_t first[name_limit], second[name_limit];
    const int na = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, a.data(), static_cast<int>(a.size()), first, static_cast<int>(name_limit));
    const int nb = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, b.data(), static_cast<int>(b.size()), second, static_cast<int>(name_limit));
    return na > 0 && nb > 0 && CompareStringOrdinal(first, na, second, nb, TRUE) == CSTR_EQUAL;
}
inline bool valid_transform(const Transform &value)
{
    for (float x : value.position) if (!std::isfinite(x)) return false;
    double length = 0;
    for (float x : value.quaternion) { if (!std::isfinite(x)) return false; length += double(x) * x; }
    return std::abs(length - 1) <= .001 && std::isfinite(value.fov_degrees) &&
           value.fov_degrees >= 1 && value.fov_degrees <= 170 && std::isfinite(value.roll_degrees) &&
           value.roll_degrees >= -180 && value.roll_degrees <= 180;
}
inline Result validate(const std::vector<View> &views, std::uint64_t next_id)
{
    if (!next_id) return fail(Error::invalid_data, "Invalid next view ID");
    if (views.size() > total_limit) return fail(Error::limit_reached, "At most 1024 saved views are supported");
    for (std::size_t i = 0; i < views.size(); ++i)
    {
        const auto &view = views[i];
        if (!view.id || view.id >= next_id || !valid_text(view.level_key, level_key_limit) ||
            !valid_text(view.name, name_limit) || !valid_transform(view.transform))
            return fail(Error::invalid_data, "Invalid view ID, UTF-8 name, level key or camera transform");
        std::size_t count = 1;
        for (std::size_t j = 0; j < i; ++j)
        {
            if (views[j].id == view.id) return fail(Error::invalid_data, "Duplicate view ID");
            if (views[j].level_key != view.level_key) continue;
            ++count;
            if (same_name(views[j].name, view.name)) return fail(Error::name_exists, "That level already has a view with this name");
        }
        if (count > per_level_limit) return fail(Error::limit_reached, "At most 64 views per level are supported");
    }
    return {};
}
struct Line
{
    std::string_view remaining;
    void space() { while (!remaining.empty() && (remaining.front() == ' ' || remaining.front() == '\t')) remaining.remove_prefix(1); }
    std::string_view token()
    {
        space(); const auto count = remaining.find_first_of(" \t");
        auto value = remaining.substr(0, count);
        remaining.remove_prefix(value.size()); return value;
    }
    bool quoted(std::string &value)
    {
        space(); value.clear();
        if (remaining.empty() || remaining.front() != '"') return false;
        remaining.remove_prefix(1);
        while (!remaining.empty())
        {
            char c = remaining.front(); remaining.remove_prefix(1);
            if (c == '"') return remaining.empty() || remaining.front() == ' ' || remaining.front() == '\t';
            if (c == '\\')
            {
                if (remaining.empty() || (remaining.front() != '\\' && remaining.front() != '"')) return false;
                c = remaining.front(); remaining.remove_prefix(1);
            }
            value.push_back(c);
        }
        return false;
    }
    bool end() { space(); return remaining.empty(); }
};
template<class T> inline bool number(Line &line, T &value)
{
    const auto token = line.token();
    if (token.empty()) return false;
    const auto result = std::from_chars(token.data(), token.data() + token.size(), value);
    return result.ec == std::errc{} && result.ptr == token.data() + token.size();
}
inline bool next_line(std::string_view &text, std::string_view &line)
{
    if (text.empty()) return false;
    const auto end = text.find('\n');
    line = text.substr(0, end);
    text.remove_prefix(end == std::string_view::npos ? text.size() : end + 1);
    if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
    return true;
}
inline Result decode(std::string_view text, std::vector<View> &views, std::uint64_t &next_id)
{
    if (text.size() >= 3 && text.substr(0, 3) == "\xEF\xBB\xBF") text.remove_prefix(3);
    std::string_view row;
    if (!next_line(text, row) || row != "UNCHARTED_CAMERA_BOOKMARKS 1")
        return fail(Error::invalid_data, "Unsupported or malformed saved-view file header");
    if (!next_line(text, row)) return fail(Error::invalid_data, "Missing next view ID");
    Line header{row};
    if (header.token() != "NEXT_ID" || !number(header, next_id) || !header.end())
        return fail(Error::invalid_data, "Malformed next view ID");
    std::vector<View> parsed;
    while (next_line(text, row))
    {
        Line line{row}; line.space();
        if (line.remaining.empty() || line.remaining.front() == '#') continue;
        View view;
        bool okay = line.token() == "VIEW" && number(line, view.id) && line.quoted(view.level_key) && line.quoted(view.name);
        for (float &x : view.transform.position) okay = okay && number(line, x);
        for (float &x : view.transform.quaternion) okay = okay && number(line, x);
        okay = okay && number(line, view.transform.fov_degrees) && number(line, view.transform.roll_degrees) && line.end();
        if (!okay) return fail(Error::invalid_data, "Malformed saved-view record");
        parsed.push_back(std::move(view));
        if (parsed.size() > total_limit) return fail(Error::limit_reached, "Too many saved views");
    }
    if (auto result = validate(parsed, next_id); !result) return result;
    views.swap(parsed); return {};
}
inline void quoted(std::string &text, std::string_view value)
{
    text.push_back('"');
    for (char c : value) { if (c == '"' || c == '\\') text.push_back('\\'); text.push_back(c); }
    text.push_back('"');
}
inline void append_float(std::string &text, float value)
{
    char buffer[64];
    const auto result = std::to_chars(buffer, buffer + sizeof(buffer), value, std::chars_format::general,
                                    std::numeric_limits<float>::max_digits10);
    text.push_back(' '); text.append(buffer, result.ptr);
}
inline std::string encode(const std::vector<View> &views, std::uint64_t next_id)
{
    std::string text = "UNCHARTED_CAMERA_BOOKMARKS 1\nNEXT_ID " + std::to_string(next_id) + "\n";
    for (const auto &view : views)
    {
        text += "VIEW " + std::to_string(view.id) + " "; quoted(text, view.level_key);
        text.push_back(' '); quoted(text, view.name);
        for (float x : view.transform.position) append_float(text, x);
        for (float x : view.transform.quaternion) append_float(text, x);
        append_float(text, view.transform.fov_degrees); append_float(text, view.transform.roll_degrees);
        text.push_back('\n');
    }
    return text;
}
struct Temporary
{
    std::filesystem::path path;
    bool owned = false;
    ~Temporary() { if (owned) DeleteFileW(path.c_str()); }
};
inline Result stage(const std::filesystem::path &destination, const std::string &bytes, Temporary &temporary)
{
    static std::atomic<std::uint64_t> sequence{0};
    File file;
    for (unsigned attempt = 0; attempt < 16; ++attempt)
    {
        temporary.path = destination;
        temporary.path += L".tmp." + std::to_wstring(GetCurrentProcessId()) + L"." +
                          std::to_wstring(GetTickCount64()) + L"." + std::to_wstring(++sequence);
        file.handle = CreateFileW(temporary.path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file.handle != INVALID_HANDLE_VALUE) { temporary.owned = true; break; }
        if (GetLastError() != ERROR_FILE_EXISTS && GetLastError() != ERROR_ALREADY_EXISTS) return io("Cannot stage saved views");
    }
    if (!temporary.owned) return fail(Error::io_error, "Cannot allocate a unique saved-view temporary file");
    std::size_t offset = 0;
    while (offset < bytes.size())
    {
        DWORD written = 0;
        const DWORD count = static_cast<DWORD>(std::min<std::size_t>(65536, bytes.size() - offset));
        if (!WriteFile(file.handle, bytes.data() + offset, count, &written, nullptr)) return io("Cannot write saved views");
        if (!written) return fail(Error::io_error, "Saved-view write made no progress");
        offset += written;
    }
    if (!FlushFileBuffers(file.handle)) return io("Cannot flush saved views");
    return {};
}
inline Result replace(Temporary &temporary, const std::filesystem::path &destination, bool existing)
{
    if (!MoveFileExW(temporary.path.c_str(), destination.c_str(), MOVEFILE_WRITE_THROUGH | (existing ? MOVEFILE_REPLACE_EXISTING : 0)))
        return io("Cannot replace saved views");
    temporary.owned = false; return {};
}
// Shared file transaction for camera views and user poses. The feature stores
// own format validation/CRUD; this is the one authoritative lock, evidence,
// backup and replacement sequence. No feature memory changes on failure.
inline Result commit_bytes(const std::filesystem::path &path, const Snapshot &expected,
                           const std::string &encoded, Snapshot &committed)
{
    if (encoded.size() > file_byte_limit) return fail(Error::limit_reached, "Saved-data file is too large");
    File lock;
    auto lock_path = path; lock_path += L".lock";
    lock.handle = CreateFileW(lock_path.c_str(), GENERIC_READ | GENERIC_WRITE | DELETE, 0, nullptr,
                              CREATE_NEW, FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_DELETE_ON_CLOSE, nullptr);
    if (lock.handle == INVALID_HANDLE_VALUE)
    {
        const DWORD error = GetLastError();
        if (error == ERROR_FILE_EXISTS || error == ERROR_ALREADY_EXISTS || error == ERROR_SHARING_VIOLATION)
            return fail(Error::busy, "Another saved-view operation holds the storage lock");
        return io("Cannot lock saved views", error);
    }
    Snapshot current;
    File held;
    if (auto result = read(path, current, &held); !result) return result;
    if (!same(expected, current))
        return fail(Error::external_change, "Saved views changed outside this store; reload before saving");
    Temporary temporary;
    if (auto result = stage(path, encoded, temporary); !result) return result;
    Snapshot staged;
    if (auto result = read(temporary.path, staged); !result) return result;
    if (current.exists)
    {
        auto backup_path = path; backup_path += L".bak";
        Temporary backup;
        if (auto result = stage(backup_path, current.bytes, backup); !result) return result;
        if (auto result = replace(backup, backup_path, true); !result) return result;
    }
    held.close();
    if (auto result = replace(temporary, path, current.exists); !result) return result;
    committed.bytes.swap(staged.bytes); committed.exists = staged.exists; committed.info = staged.info;
    return {};
}
} // namespace detail

inline bool valid_transform(const Transform &value) { return detail::valid_transform(value); }
// Public UI helper: use the same validated Unicode comparison as Store when
// choosing an unused default name. Invalid names are never considered equal.
inline bool same_name(const std::string &a, const std::string &b)
{
    return detail::valid_text(a, name_limit) && detail::valid_text(b, name_limit) &&
        detail::same_name(a, b);
}

class Store
{
    template<class V> static auto locate(V &views, std::uint64_t id)
    { return std::find_if(views.begin(), views.end(), [id](const View &view) { return view.id == id; }); }
public:
    Result load(const std::filesystem::path &path)
    {
        if (path.empty()) { writable_ = false; return detail::fail(Error::invalid_data, "Saved-view path is empty"); }
        std::error_code error;
        const auto absolute = std::filesystem::absolute(path, error).lexically_normal();
        if (error) { writable_ = false; return detail::fail(Error::io_error, "Cannot resolve saved-view path"); }
        detail::Snapshot snapshot;
        auto result = detail::read(absolute, snapshot);
        std::vector<View> views;
        std::uint64_t next_id = 1;
        if (result && snapshot.exists) result = detail::decode(snapshot.bytes, views, next_id);
        if (!result) { writable_ = false; return result; }
        path_ = absolute; snapshot_ = std::move(snapshot); views_.swap(views);
        next_id_ = next_id; loaded_ = writable_ = true; return {};
    }
    bool can_save() const { return loaded_ && writable_; }
    std::size_t size() const { return views_.size(); }
    std::filesystem::path path() const { return path_; }
    std::optional<View> find(std::uint64_t id) const
    {
        const auto found = locate(views_, id);
        return found == views_.end() ? std::nullopt : std::optional<View>(*found);
    }
    std::vector<View> list(std::string_view level_key) const
    {
        std::vector<View> result;
        for (const auto &view : views_) if (view.level_key == level_key) result.push_back(view);
        return result;
    }
    Result save_new(std::string level_key, std::string name, const Transform &transform)
    {
        if (next_id_ == std::numeric_limits<std::uint64_t>::max()) return detail::fail(Error::id_exhausted, "Saved-view ID range exhausted");
        auto views = views_;
        views.push_back({next_id_, std::move(level_key), std::move(name), transform});
        return commit(std::move(views), next_id_ + 1, next_id_);
    }
    Result rename(std::uint64_t id, std::string name)
    {
        auto views = views_; const auto found = locate(views, id);
        if (found == views.end()) return detail::fail(Error::not_found, "Saved view no longer exists");
        found->name = std::move(name); return commit(std::move(views), next_id_, id);
    }
    Result update(std::uint64_t id, const Transform &transform)
    {
        auto views = views_; const auto found = locate(views, id);
        if (found == views.end()) return detail::fail(Error::not_found, "Saved view no longer exists");
        found->transform = transform; return commit(std::move(views), next_id_, id);
    }
    Result remove(std::uint64_t id)
    {
        auto views = views_; const auto found = locate(views, id);
        if (found == views.end()) return detail::fail(Error::not_found, "Saved view no longer exists");
        views.erase(found); return commit(std::move(views), next_id_, id);
    }

private:
    Result commit(std::vector<View> views, std::uint64_t next_id, std::uint64_t result_id)
    {
        if (!loaded_) return detail::fail(Error::not_loaded, "Load the saved-view store first");
        if (!writable_) return detail::fail(Error::read_only, "Reload a valid saved-view file before saving");
        if (auto result = detail::validate(views, next_id); !result) return result;
        const std::string encoded = detail::encode(views, next_id);
        if (encoded.size() > file_byte_limit) return detail::fail(Error::limit_reached, "Saved-view file is too large");
        detail::Snapshot staged;
        if (auto result = detail::commit_bytes(path_, snapshot_, encoded, staged); !result)
        {
            if (result.code == Error::external_change) writable_ = false;
            return result;
        }
        // Everything after the disk commit is a nonallocating swap/assignment.
        views_.swap(views); snapshot_.bytes.swap(staged.bytes); snapshot_.exists = staged.exists;
        snapshot_.info = staged.info; next_id_ = next_id;
        return {Error::none, {}, result_id};
    }
    std::filesystem::path path_;
    detail::Snapshot snapshot_;
    std::vector<View> views_;
    std::uint64_t next_id_ = 1;
    bool loaded_ = false, writable_ = false;
};
} // namespace camera_bookmarks
