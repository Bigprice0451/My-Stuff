#include "../src/pose_editor_store.hpp"
#include "../../PoseLibrary/Converted/ZBoudoirBendingG9-v2-flat-feet/body_pose_library.generated.hpp"
#include <cstdio>
#include <fstream>
#include <iterator>
#include <stdexcept>

namespace pe=pose_editor;
namespace fs=std::filesystem;
static unsigned checks=0;
static void require(bool value,const char *text){++checks;if(!value)throw std::runtime_error(text);}
static void okay(const pe::StoreResult &result){require(bool(result),result.message.c_str());}
static std::string read(const fs::path &path)
{std::ifstream input(path,std::ios::binary);require(bool(input),"read fixture");return {std::istreambuf_iterator<char>(input),{}};}
static void write(const fs::path &path,const std::string &text)
{std::ofstream output(path,std::ios::binary|std::ios::trunc);output.write(text.data(),static_cast<std::streamsize>(text.size()));output.close();require(bool(output),"write fixture");}
static fs::path suffix(fs::path path,const wchar_t *text){path+=text;return path;}
struct Temp
{
    fs::path path,parent;
    Temp()
    {
        wchar_t buffer[32768];const auto n=GetTempPathW(static_cast<DWORD>(std::size(buffer)),buffer);
        require(n&&n<std::size(buffer),"temporary path");parent=fs::canonical(buffer);
        path=parent/(L"pose-store-tests-"+std::to_wstring(GetCurrentProcessId())+L"-"+std::to_wstring(GetTickCount64()));
        require(fs::create_directory(path),"create isolated test directory");
    }
    ~Temp()
    {
        std::error_code error;const auto resolved=fs::weakly_canonical(path,error);
        if(!error&&resolved.parent_path()==parent&&resolved.filename().wstring().starts_with(L"pose-store-tests-"))fs::remove_all(resolved,error);
    }
};
static pe::Record record()
{
    pe::Workspace w;
    require(w.synchronize({1,34},body_pose::library::entries[34].descriptor,eye_gaze::identity(),pe::rig::source_ids[34]),"workspace source");
    auto snapshot=w.snapshot();auto drag=w.begin_drag(pe::Handle::left_hand,snapshot.token());require(bool(drag),"begin edit");
    require(w.update_drag(drag,snapshot.handles[0].world+pe::Vec3{.01f,.015f,0}).accepted,"move hand");
    require(w.commit_drag(drag),"commit edit");pe::Record value;
    require(w.export_record(w.snapshot().token(),"Chlo\xc3\xa9 \"pose\" \\ wrist",false,value),"export record");return value;
}
static void same(const pe::Record &a,const pe::Record &b)
{
    require(a.source==b.source&&a.name==b.name&&a.custom==b.custom,"record identity roundtrip");
    require(std::memcmp(a.owned.data(),b.owned.data(),sizeof(a.owned))==0,"all70 native records bit exact");
}

static void persistent_crud(const fs::path &directory,const pe::Record &value)
{
    const auto path=directory/L"User-poses-\u03bb.txt";pe::Store store;
    require(store.save_override(value).code==pe::StoreError::not_loaded,"must load before save");okay(store.load(path));
    require(store.can_save()&&!fs::exists(path),"missing store not created by load");
    const auto first=store.save_override(value);okay(first);require(first.id==1&&store.size()==1,"first stable override");
    const auto original=read(path);require(!fs::exists(suffix(path,L".bak")),"first creation no fabricated backup");
    pe::Store reloaded;okay(reloaded.load(path));require(reloaded.override_for(value.source).has_value(),"find source override");same(reloaded.find(first.id)->record,value);
    auto changed=value;changed.name="Original pose18";okay(store.save_override(changed));
    require(store.size()==1&&store.override_for(value.source)->id==first.id,"save to existing source updates same ID");
    require(read(suffix(path,L".bak"))==original,"previous exact file backed up");
    auto custom=value;custom.name="New wrist pose";custom.custom=true;
    const auto second=store.save_custom(custom);okay(second);require(second.id==2&&store.size()==2,"new named pose separate");
    const auto before=read(path);auto duplicate=custom;duplicate.name="NEW WRIST POSE";
    require(store.save_custom(duplicate).code==pe::StoreError::name_exists,"case insensitive duplicate rejected");
    require(read(path)==before&&store.size()==2,"failed create retains primary and memory");
    require(store.rename(first.id,"Renamed original").code==pe::StoreError::invalid_data,"original catalog label not renamed");
    okay(store.rename(second.id,"My hand fix"));
    require(store.find(second.id)->record.name=="My hand fix","custom renamed");
    auto copied=store.list();copied[0].record.name="UI-only copy";require(store.find(first.id)->record.name=="Original pose18","list returns copies");
    okay(store.remove(second.id));auto newer=store.save_custom(custom);okay(newer);require(newer.id==3,"removed IDs not recycled");
    okay(reloaded.load(path));require(reloaded.size()==2,"saved originals and customs survive fresh load");
    same(reloaded.find(newer.id)->record,custom);
    auto incompatible=value;incompatible.source.joint_sha256[0]^=1;okay(store.save_override(incompatible));
    require(store.size()==3&&store.override_for(value.source)->id==first.id,"changed-library original retained separately");
    require(store.override_for(incompatible.source).has_value(),"incompatible override not silently remapped");
    auto malformed=value;malformed.name="bad\nname";require(store.save_custom(malformed).code==pe::StoreError::invalid_data,"control character rejected");
    malformed=value;malformed.owned[0].values[5]=NAN;require(store.save_override(malformed).code==pe::StoreError::invalid_data,"nonfinite record rejected");
    malformed=value;malformed.source.id="\xc3\x28";require(store.save_override(malformed).code==pe::StoreError::invalid_data,"invalid UTF8 rejected");
}

static void corruption_and_concurrency(const fs::path &directory,const pe::Record &value)
{
    const auto configured=directory/L"initially-corrupt.txt";write(configured,"damaged at startup\n");
    pe::Store initially_corrupt;
    require(!initially_corrupt.load(configured)&&initially_corrupt.path().empty(),"initial failed load does not commit a store destination");
    write(configured,pe::storage_detail::encode({{1,value}},2));okay(initially_corrupt.load(configured));
    require(initially_corrupt.can_save()&&initially_corrupt.size()==1&&initially_corrupt.path()==configured,
        "retained UI configuration reloads the repaired initial file");
    const auto path=directory/L"transaction.txt";pe::Store one,two;okay(one.load(path));okay(one.save_override(value));okay(two.load(path));
    auto custom=value;custom.name="Another pose";okay(one.save_custom(custom));const auto latest=read(path);
    require(two.save_override(value).code==pe::StoreError::external_change,"stale store detects external writer");
    require(!two.can_save()&&two.size()==1&&read(path)==latest,"external change retains old in-memory records and current disk");
    require(two.save_override(value).code==pe::StoreError::read_only,"explicit reload required");okay(two.load(path));
    const auto backup=read(suffix(path,L".bak"));write(path,"damaged user file\n");
    require(two.load(path).code==pe::StoreError::invalid_data,"malformed header rejected");
    require(!two.can_save()&&two.size()==2&&read(path)=="damaged user file\n","bad load never auto-overwrites user's file");
    require(read(suffix(path,L".bak"))==backup,"bad load does not replace backup");
    write(path,latest);okay(two.load(path));
    auto lock_path=suffix(path,L".lock");write(lock_path,"owned fixture lock");
    require(two.save_override(value).code==pe::StoreError::busy,"cooperating lock prevents competing save");
    require(two.can_save()&&read(path)==latest,"busy can retry without losing data");require(DeleteFileW(lock_path.c_str()),"remove our fixture lock");
    HANDLE held=CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,0,nullptr);
    require(held!=INVALID_HANDLE_VALUE,"hold primary against replacement");const auto failed=two.save_override(value);CloseHandle(held);
    require(failed.code==pe::StoreError::io_error&&read(path)==latest,"failed final replace retains primary");
    require(two.size()==2,"failed final replace retains memory");okay(two.save_override(value));
    for(const auto &entry:fs::directory_iterator(directory))
        require(entry.path().wstring().find(L".tmp.")==std::wstring::npos&&entry.path().extension()!=L".lock","temporary files cleaned");
}

static void parser_guards(const pe::Record &value)
{
    std::vector<pe::StoredPose> source{{1,value}},out;std::uint64_t next=0;
    const auto valid=pe::storage_detail::encode(source,2);okay(pe::storage_detail::decode(valid,out,next));require(next==2,"next ID parsed");same(out[0].record,value);
    auto malformed=valid;malformed.replace(malformed.find("POSES 1"),7,"POSES 4");require(!pe::storage_detail::decode(malformed,out,next),"unknown version rejected");
    malformed=valid;const auto joint=malformed.find("JOINT ");const auto end=malformed.find('\n',joint);malformed.erase(joint,end-joint+1);
    require(!pe::storage_detail::decode(malformed,out,next),"missing input row rejected");
    malformed=valid;malformed.replace(malformed.find("JOINT "),7,"JOINT 0");require(!pe::storage_detail::decode(malformed,out,next),"wrong native input index rejected");
    require(!pe::storage_detail::decode(valid+"UNKNOWN\n",out,next),"unknown appended record rejected");
    malformed=valid;malformed.erase(malformed.rfind("END_POSE"));require(!pe::storage_detail::decode(malformed,out,next),"truncated record rejected");
    source.push_back(source[0]);require(pe::storage_detail::validate(source,2).code==pe::StoreError::invalid_data,"duplicate ID rejected");
    source[1].id=2;require(pe::storage_detail::validate(source,3).code==pe::StoreError::invalid_data,"duplicate original override rejected");
    source.assign(129,{1,value});require(pe::storage_detail::validate(source,130).code==pe::StoreError::limit_reached,"bounded pose count");
    require(out.size()==1&&out[0].id==1,"failed parser retains prior decoded data");
}

static void supplemental_roundtrip(pe::Record value)
{
    value.supplemental[0]=pe::joint_rotation::to_native(*pe::joint_rotation::control(49),{2,-1,3});
    value.supplemental[1]=pe::joint_rotation::to_native(*pe::joint_rotation::control(50),{-2,1,-3});
    std::vector<pe::StoredPose> source{{1,value}},decoded;std::uint64_t next=0;
    const auto text=pe::storage_detail::encode(source,2);
    require(text.starts_with("UNCHARTED_USER_POSES 2\n"),"supplemental edits use version two");
    okay(pe::storage_detail::decode(text,decoded,next));
    for(unsigned side=0;side<2;++side)require(decoded[0].record.supplemental[side]&&
        std::memcmp(&*decoded[0].record.supplemental[side],&*value.supplemental[side],sizeof(pe::Quat))==0,"exact supplemental quaternion roundtrip");
    auto malformed=text;malformed.replace(malformed.find("ROTATION 49"),11,"ROTATION 48");
    require(!pe::storage_detail::decode(malformed,decoded,next),"foreign supplemental input rejected");
    malformed=text;malformed.replace(malformed.find("ROTATION 50"),11,"ROTATION 49");
    require(!pe::storage_detail::decode(malformed,decoded,next),"duplicate supplemental input rejected");
    malformed=text;malformed.replace(malformed.find("POSES 2"),7,"POSES 1");
    require(!pe::storage_detail::decode(malformed,decoded,next),"extensions cannot masquerade as legacy records");
    source[0].record.supplemental={};
    require(pe::storage_detail::encode(source,2).starts_with("UNCHARTED_USER_POSES 1\n"),"unchanged poses retain legacy encoding");
    source[0].record=value;
    source[0].record.supplemental_scale={1.234567f,.876543f};
    const auto scaled=pe::storage_detail::encode(source,2);
    require(scaled.starts_with("UNCHARTED_USER_POSES 3\n"),"scale extension uses V3");
    okay(pe::storage_detail::decode(scaled,decoded,next));
    for(unsigned side=0;side<2;++side)require(decoded[0].record.supplemental_scale[side]&&
        !std::memcmp(&*decoded[0].record.supplemental_scale[side],&*source[0].record.supplemental_scale[side],sizeof(float)),"scale bits roundtrip");
    const auto scale_at=scaled.find("SCALE 49");
    for(const auto row:{"SCALE 49 0","SCALE 49 -1","SCALE 49 nan","SCALE 49 1e20","SCALE 49 1 2","SCALE 48 1","SCALE 49 1\nSCALE 49 1"})
    {
        malformed=scaled;malformed.replace(scale_at,malformed.find('\n',scale_at)-scale_at,row);
        require(!pe::storage_detail::decode(malformed,decoded,next),"malformed, duplicate or foreign scale rejected");
    }
    malformed=scaled;malformed.replace(malformed.find("POSES 3"),7,"POSES 2");
    require(!pe::storage_detail::decode(malformed,decoded,next),"scale rows cannot masquerade as V2");
    source[0].record.supplemental={};
    okay(pe::storage_detail::decode(pe::storage_detail::encode(source,2),decoded,next));
    require(!decoded[0].record.supplemental[0]&&decoded[0].record.supplemental_scale[0].has_value(),"scale-only saved pose remains independent");
}

int main()
{
    try{Temp temp;const auto value=record();persistent_crud(temp.path,value);corruption_and_concurrency(temp.path,value);parser_guards(value);supplemental_roundtrip(value);
        std::printf("PASS: %u user pose storage checks (isolated temporary files, no game access)\n",checks);}
    catch(const std::exception &error){std::fprintf(stderr,"FAIL: %s\n",error.what());return 1;}
}
