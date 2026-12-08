#include "../src/camera_bookmarks.hpp"
#include <barrier>
#include <bit>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <thread>

namespace fs = std::filesystem;
using namespace camera_bookmarks;
static unsigned checks = 0;
static void require(bool value, const char *message)
{ ++checks; if (!value) throw std::runtime_error(message); }
static void okay(const Result &result, const char *message)
{ require(bool(result), (std::string(message) + ": " + result.message).c_str()); }

struct TemporaryDirectory
{
    fs::path parent, path;
    TemporaryDirectory()
    {
        wchar_t buffer[32768];
        const DWORD count = GetTempPathW(static_cast<DWORD>(std::size(buffer)), buffer);
        require(count > 0 && count < std::size(buffer), "GetTempPathW");
        parent = fs::canonical(buffer);
        path = parent / (L"camera-bookmarks-test-" + std::to_wstring(GetCurrentProcessId()) + L"-" + std::to_wstring(GetTickCount64()));
        require(fs::create_directory(path), "create isolated test directory");
    }
    ~TemporaryDirectory()
    {
        // Recursive cleanup is restricted to this independently created temp
        // directory after resolving its absolute parent and expected basename.
        std::error_code error;
        const auto resolved = fs::weakly_canonical(path, error);
        if (!error && resolved.parent_path() == parent && resolved.filename().wstring().starts_with(L"camera-bookmarks-test-"))
            fs::remove_all(resolved, error);
    }
};
static void write(const fs::path &path, const std::string &bytes)
{
    std::ofstream stream(path, std::ios::binary | std::ios::trunc);
    stream.write(bytes.data(), static_cast<std::streamsize>(bytes.size())); stream.close();
    require(bool(stream), "fixture write");
}
static std::string read(const fs::path &path)
{
    std::ifstream stream(path, std::ios::binary);
    require(bool(stream), "fixture read");
    return {std::istreambuf_iterator<char>(stream), std::istreambuf_iterator<char>()};
}
static bool same_float(float a, float b) { return std::bit_cast<std::uint32_t>(a) == std::bit_cast<std::uint32_t>(b); }
static void same_transform(const Transform &a, const Transform &b)
{
    for (std::size_t i = 0; i < 3; ++i) require(same_float(a.position[i], b.position[i]), "exact position float bits");
    for (std::size_t i = 0; i < 4; ++i) require(same_float(a.quaternion[i], b.quaternion[i]), "exact quaternion float bits");
    require(same_float(a.fov_degrees, b.fov_degrees), "exact FOV float bits");
    require(same_float(a.roll_degrees, b.roll_degrees), "exact roll float bits");
}
static fs::path suffix(fs::path path, const wchar_t *value) { path += value; return path; }

static void round_trip_and_crud(const fs::path &root)
{
    const auto directory = root / L"Unicode-\u03bb";
    require(fs::create_directory(directory), "Unicode directory");
    const auto path = directory / L"camera-\u00e9.views";
    Store store;
    require(store.save_new("chapter-3", "Unloaded", {}).code == Error::not_loaded, "must load first");
    okay(store.load(path), "load missing store");
    require(store.can_save() && store.size() == 0 && !fs::exists(path), "missing store stays absent until save");
    require(store.path() == fs::absolute(path), "Unicode absolute storage path");
    Transform camera;
    camera.position = {std::numeric_limits<float>::max(), std::numeric_limits<float>::denorm_min(), -0.0f};
    camera.quaternion = {0.70710677f, -0.0f, 0, -0.70710677f};
    camera.fov_degrees = 62.1234567f; camera.roll_degrees = -179.99998f;
    const std::string name = "Chlo\xc3\xa9 \"portrait\" \\ window";
    const auto first = store.save_new("chapter-3/native-level", name, camera);
    okay(first, "first save"); require(first.id == 1, "first stable ID");
    const std::string initial = read(path);
    require(initial.find("Chlo\xc3\xa9") != std::string::npos, "human-readable UTF-8 remains literal");
    require(!fs::exists(suffix(path, L".bak")), "no fabricated prior backup on first creation");
    Store reloaded; okay(reloaded.load(path), "reload floats");
    const auto found = reloaded.find(first.id); require(found.has_value() && found->name == name, "copied find and name");
    same_transform(camera, found->transform);
    auto copy = reloaded.list("chapter-3/native-level"); copy[0].name = "Local UI edit";
    require(reloaded.find(first.id)->name == name, "returned list has no mutable aliases");
    require(reloaded.list("chapter-4/native-level").empty(), "level filter");
    okay(reloaded.rename(first.id, "Portrait"), "rename persists");
    require(read(suffix(path, L".bak")) == initial, "backup is exact prior valid primary");
    const auto before_duplicate = read(path);
    require(reloaded.save_new("chapter-3/native-level", "pOrTrAiT", {}).code == Error::name_exists, "case-insensitive level names");
    require(read(path) == before_duplicate && reloaded.size() == 1, "duplicate rejection has no disk/memory side effects");
    const auto other_level = reloaded.save_new("chapter-4/native-level", "Portrait", {});
    okay(other_level, "same name is permitted in another level"); require(other_level.id == 2, "failed saves consume no ID");
    Transform changed; changed.position = {1.25f, 2.5f, 3.75f}; changed.fov_degrees = 170; changed.roll_degrees = 180;
    okay(reloaded.update(first.id, changed), "update persists");
    Store third; okay(third.load(path), "load updated store"); same_transform(third.find(first.id)->transform, changed);
    okay(third.remove(other_level.id), "remove persists"); require(!third.find(other_level.id), "removed view absent");
    const auto third_id = third.save_new("chapter-4/native-level", "New", {});
    okay(third_id, "save after remove"); require(third_id.id == 3, "deleted IDs never reused");
    require(third.rename(999, "Absent").code == Error::not_found, "rename absent ID");
    require(third.update(999, {}).code == Error::not_found, "update absent ID");
    require(third.remove(999).code == Error::not_found, "remove absent ID");
}

static void validation_and_malformed(const fs::path &root)
{
    const auto path = root / "validation.views";
    Store store; okay(store.load(path), "load validation file");
    const auto initial = store.save_new("level", "Kept", {}); okay(initial, "seed validation file");
    const auto valid = read(path);
    for (const std::string &name : {std::string(), std::string(" trailing "), std::string("bad\nname"),
                                  std::string("bad\xc0\xaf"), std::string(161, 'x')})
        require(store.save_new("level", name, {}).code == Error::invalid_data, "invalid text rejected");
    okay(store.save_new("level", "\xc3\x89" "clair", {}), "UTF-8 name");
    require(store.save_new("level", "\xc3\xa9" "CLAIR", {}).code == Error::name_exists, "Unicode ordinal casing");
    for (float value : {NAN, INFINITY, -INFINITY})
    {
        Transform bad; bad.position[1] = value;
        require(!valid_transform(bad), "nonfinite position rejected");
        require(store.update(initial.id, bad).code == Error::invalid_data, "invalid transform not persisted");
    }
    for (Transform bad : {Transform{{}, {0,0,0,0}, 60,0}, Transform{{}, {0,0,0,2}, 60,0},
                          Transform{{}, {0,0,0,1}, 0.99f,0}, Transform{{}, {0,0,0,1}, 170.01f,0},
                          Transform{{}, {0,0,0,1}, 60,180.01f}, Transform{{}, {0,0,0,1}, 60,-180.01f}})
        require(!valid_transform(bad), "quaternion/FOV/roll boundary validation");
    for (const std::string &malformed : {
        std::string(""), std::string("UNCHARTED_CAMERA_BOOKMARKS 2\nNEXT_ID 1\n"),
        std::string("UNCHARTED_CAMERA_BOOKMARKS 1\nNEXT_ID 1\nVIEW 1 \"level\" \"bad id\" 0 0 0 0 0 0 1 60 0\n"),
        std::string("UNCHARTED_CAMERA_BOOKMARKS 1\nNEXT_ID 2\nVIEW 1 unquoted \"name\" 0 0 0 0 0 0 1 60 0\n"),
        std::string("UNCHARTED_CAMERA_BOOKMARKS 1\nNEXT_ID 2\nVIEW 1 \"level\" \"bad\\nname\" 0 0 0 0 0 0 1 60 0\n"),
        std::string("UNCHARTED_CAMERA_BOOKMARKS 1\nNEXT_ID 2\nVIEW 1 \"level\" \"name\" 0 0 0 0 0 0 1 nan 0\n"),
        std::string("UNCHARTED_CAMERA_BOOKMARKS 1\nNEXT_ID 2\nVIEW 1 \"level\" \"name\" 0 0 0 0 0 0 1 60 0 EXTRA\n")})
    {
        const auto retained = store.size(); write(path, malformed);
        require(!store.load(path) && !store.can_save(), "malformed load makes store read-only");
        require(store.size() == retained && store.find(initial.id)->name == "Kept", "failed load retains previous complete views");
        require(store.save_new("level", "Must not overwrite", {}).code == Error::read_only, "malformed file cannot be overwritten automatically");
        require(read(path) == malformed, "malformed bytes preserved");
        write(path, valid); okay(store.load(path), "explicit recovery reload");
    }
    write(path, "\xEF\xBB\xBFUNCHARTED_CAMERA_BOOKMARKS 1\r\nNEXT_ID 1\r\n# readable comment\r\n\r\n");
    okay(store.load(path), "UTF-8 BOM, CRLF and whole-line comments"); require(store.size() == 0, "whole load replaces views");
    write(path, std::string(file_byte_limit + 1, 'x'));
    require(!store.load(path) && !store.can_save(), "oversized file rejected before parsing");
}

static void storage_failures_and_conflicts(const fs::path &root)
{
    const auto path = root / "transactions.views";
    Store first; okay(first.load(path), "transaction load"); okay(first.save_new("level", "Initial", {}), "transaction seed");
    Store second; okay(second.load(path), "second store same snapshot");
    okay(second.save_new("level", "External", {}), "other store writes");
    const auto external = read(path);
    require(first.save_new("level", "Stale", {}).code == Error::external_change, "stale snapshot detected");
    require(!first.can_save() && first.size() == 1 && read(path) == external, "external change preserves disk and previous memory");
    okay(first.load(path), "reload external change");
    detail::File lock;
    lock.handle = CreateFileW(suffix(path,L".lock").c_str(),GENERIC_WRITE | DELETE,0,nullptr,CREATE_NEW,FILE_FLAG_DELETE_ON_CLOSE,nullptr);
    require(lock.handle != INVALID_HANDLE_VALUE, "fixture storage lock");
    require(first.save_new("level", "Busy", {}).code == Error::busy, "cooperative lock prevents competing save");
    require(first.size() == 2 && read(path) == external, "busy save changes nothing"); lock.close();
    const auto backup_path = suffix(path,L".bak");
    const auto backup_contents = read(backup_path); require(fs::remove(backup_path), "remove isolated backup fixture");
    require(fs::create_directory(backup_path), "directory blocks backup replacement");
    require(first.save_new("level", "Blocked backup", {}).code == Error::io_error, "backup failure is reported");
    require(first.size() == 2 && read(path) == external, "backup failure preserves primary and memory");
    require(fs::remove(backup_path), "remove isolated blocking directory"); write(backup_path,backup_contents);
    const auto third = first.save_new("level", "Retry", {}); okay(third, "retry after I/O failure"); require(third.id == 3, "failed disk writes consume no ID");
    require(read(backup_path) == external, "retry preserves exact last-good primary");
    detail::File editor;
    editor.handle = CreateFileW(path.c_str(),GENERIC_READ | GENERIC_WRITE,FILE_SHARE_READ,nullptr,OPEN_EXISTING,0,nullptr);
    require(editor.handle != INVALID_HANDLE_VALUE, "fixture editor handle");
    require(first.rename(third.id,"Editor conflict").code == Error::io_error, "incompatible writer handle prevents transaction");
    require(first.find(third.id)->name == "Retry", "editor conflict leaves memory unchanged"); editor.close();
    for (const auto &entry : fs::directory_iterator(root))
        require(entry.path().filename().wstring().find(L".tmp.") == std::wstring::npos, "failed transactions clean owned temporary files");
    require(!fs::exists(suffix(path,L".lock")), "lock is released after each transaction");
}

static void limits_and_concurrency(const fs::path &root)
{
    const auto configured=root/L"initially-corrupt.views";write(configured,"damaged at startup\n");
    Store initially_corrupt;
    require(!initially_corrupt.load(configured)&&initially_corrupt.path().empty(),"initial corruption leaves committed store path empty");
    write(configured,detail::encode({{1,"level","Repaired",{}}},2));
    okay(initially_corrupt.load(configured),"reload repaired file using retained UI destination");
    require(initially_corrupt.can_save()&&initially_corrupt.size()==1&&initially_corrupt.path()==configured,
        "camera recovery does not require a prior successful load");
    const auto path = root / "limits.views";
    std::vector<View> views;
    for (std::uint64_t i = 1; i <= total_limit; ++i)
        views.push_back({i, "level-" + std::to_string((i-1)/per_level_limit), "View " + std::to_string(i), {}});
    write(path, detail::encode(views,total_limit+1));
    Store store; okay(store.load(path), "load maximum collection");
    require(store.save_new("new level", "Over total limit", {}).code == Error::limit_reached, "total limit enforced");
    views.resize(per_level_limit); write(path,detail::encode(views,per_level_limit+1)); okay(store.load(path), "load per-level limit");
    require(store.save_new("level-0", "Over level limit", {}).code == Error::limit_reached, "level limit enforced");
    okay(store.save_new("different level", "Allowed", {}), "limit belongs to one level");
    write(path,"UNCHARTED_CAMERA_BOOKMARKS 1\nNEXT_ID 18446744073709551615\n"); okay(store.load(path), "load exhausted ID state");
    require(store.save_new("level","No wrap",{}).code == Error::id_exhausted, "ID overflow fails closed");
    const auto race_path = root / "concurrent.views";
    Store a,b; okay(a.load(race_path), "concurrent initial A"); okay(b.load(race_path), "concurrent initial B");
    std::barrier ready(2); Result ar,br;
    std::thread left([&] { ready.arrive_and_wait(); ar = a.save_new("level","A",{}); });
    std::thread right([&] { ready.arrive_and_wait(); br = b.save_new("level","B",{}); });
    left.join(); right.join();
    require(bool(ar) != bool(br), "exactly one concurrent stale-snapshot writer commits");
    const auto error = ar ? br.code : ar.code;
    require(error == Error::busy || error == Error::external_change, "loser reports busy/stale conflict");
    Store loaded; okay(loaded.load(race_path), "concurrent result parses completely"); require(loaded.size() == 1, "no partial/merged concurrent save");
}

int main()
{
    try
    {
        TemporaryDirectory temporary;
        round_trip_and_crud(temporary.path); validation_and_malformed(temporary.path);
        storage_failures_and_conflicts(temporary.path); limits_and_concurrency(temporary.path);
        std::printf("PASS: %u camera bookmark checks (isolated temporary files; no game access)\n",checks);
        return 0;
    }
    catch (const std::exception &error)
    { std::fprintf(stderr,"FAIL after %u checks: %s\n",checks,error.what()); return 1; }
}
