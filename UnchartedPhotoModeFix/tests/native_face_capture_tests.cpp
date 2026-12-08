#include "../src/native_face_store.hpp"
#include "../src/native_face_diagnostics.hpp"
#include "../src/native_face_export_identity.hpp"
#include <bit>
#include <cstdio>
#include <fstream>
#include <stdexcept>

namespace fs=std::filesystem;
using namespace native_face;
static unsigned checks=0;
static void require(bool value,const char *message){++checks;if(!value)throw std::runtime_error(message);}
static void okay(const StoreResult &result,const char *message)
{require(bool(result),(std::string(message)+": "+result.message).c_str());}
static Observation observation(std::uint16_t segment,float marker=1)
{
    Observation value;value.segment=segment;value.frame_key=0x12340000;value.fingerprint.bind_sha256[0]=123;
    for(const auto &slot:slots())if(slot.segment==segment)
    {
        auto &joint=value.native[value.count];
        joint.values[0]=joint.values[1]=joint.values[2]=joint.values[7]=1;
        joint.values[8]=marker+slot.input*0.001f;
        value.expression[value.count]=joint;value.expression[value.count].values[8]+=0.5f;
        value.solved[value.count].values[0]=marker+slot.named;++value.count;
    }
    value.controls.fill(marker*0.01f);value.head.values[0]=marker;return value;
}
static Snapshot complete_capture()
{
    Capture capture;capture.update(true,1,-1);require(capture.request(1),"fixture request");capture.update(true,1,-1);
    for(std::uint16_t segment:{0,3,4,5,6})capture.observe(observation(segment),1);
    capture.update(true,1,-1);auto result=capture.snapshot();require(result&&result->status.can_save(),"fixture complete");return *result;
}
static void policy()
{
    require(slots().size()==296&&slots()[0].input==45&&slots()[1].input==46,"capture owns exact native eyeballs before face groups");
    for(const auto &slot:slots())require(slot.input==45||slot.input==46||slot.input>=128,"no body or neck recipe input");
    for(auto input:control_inputs)require(input!=0&&input!=17&&input!=18,"no pupil or neck material owner");
    Capture capture;require(!capture.active()&&!capture.request(1),"capture idle has no work and rejects unavailable UI");
    capture.update(true,7,2);require(!capture.request(6),"old epoch rejected");require(capture.request(7),"current request queued");
    capture.update(true,7,2);require(capture.active(),"explicit request starts one capture interval");
    capture.observe(observation(3),7);require(capture.status().segments==0,"child before base not accepted");
    capture.observe(observation(0),7);capture.observe(observation(3),7);capture.update(true,7,2);
    require(capture.active()&&!capture.snapshot(),"Photo boundary does not truncate deferred face workers");
    capture.update(true,7,2,0,std::chrono::steady_clock::now()+std::chrono::seconds(4));
    auto result=capture.snapshot();require(result&&result->status.state==State::partial&&result->status.segments==9,"missing details reported as partial");
    require(!result->status.can_save()&&!capture.active(),"partial cannot save and does not keep sampling forever");
    require(capture.request(7),"new request");capture.update(true,7,3);
    for(std::uint16_t segment:{0,3,4,5,6})capture.observe(observation(segment,2),7);
    capture.observe(observation(0,9),7);capture.observe(observation(3,9),7);capture.update(true,7,3);
    result=capture.snapshot();require(result&&result->status.can_save(),"a complete face survives the next base before Photo synchronization");
    require(result->native.joints[0].values[8]==observation(0,2).native[0].values[8],"first complete native face is immutable");
    require(capture.request(7),"deferred frame identity fixture");capture.update(true,7,-1);
    capture.observe(observation(0),7);capture.observe(observation(3),7);
    for(std::uint16_t segment:{4,5,6})
    {auto late=observation(segment);late.frame_key+=0x10000;capture.observe(late,7);}
    require(capture.status().segments==9,"late jobs from another native frame cannot complete a current face");
    capture.update(true,7,-1);
    require(capture.active(),"matching deferred jobs may finish after Photo synchronization");
    for(std::uint16_t segment:{4,5,6})capture.observe(observation(segment),7);
    capture.update(true,7,-1);result=capture.snapshot();
    require(result&&result->status.can_save()&&result->status.frame_key==0x12340000,"matching immediate and deferred frame cache completes full face");
    require(capture.request(7),"new native frame during pending capture");capture.update(true,7,-1);
    capture.observe(observation(0,1),7);capture.observe(observation(3,1),7);
    auto newer=observation(0,3);newer.frame_key+=0x10000;capture.observe(newer,7);
    for(std::uint16_t segment:{4,5,6})capture.observe(observation(segment),7);
    require(capture.status().segments==1,"new base clears previous frame and excludes old deferred workers");
    capture.update(true,7,0);
    require(!capture.active()&&!capture.snapshot(),"changing expression cancels pending collection");
    require(capture.request(7),"duplicate fixture request");capture.update(true,7,-1);
    capture.observe(observation(0),7);capture.observe(observation(3),7);capture.observe(observation(3),7);
    require(capture.status().state==State::invalid_data&&!capture.snapshot(),"duplicate child fails closed rather than mixed frame");
    require(capture.request(7),"invalid numeric fixture request");capture.update(true,7,-1);
    auto bad=observation(0);bad.solved[0].values[0]=NAN;capture.observe(bad,7);
    require(capture.status().state==State::invalid_data&&!capture.active(),"nonfinite final output cancels capture");
    require(capture.request(7),"thaw fixture request");capture.update(true,7,-1);capture.observe(observation(0),7);capture.update(false,7,-1);
    require(capture.status().state==State::invalidated&&!capture.snapshot()&&!capture.request(7),"thaw invalidates all native capture ownership");
    capture.update(true,8,-1);require(capture.request(8),"new actor request");capture.update(true,9,-1);
    require(!capture.active()&&!capture.snapshot()&&!capture.request(8),"actor epoch cannot reuse old request");
    require(capture.request(9),"replacement request first");auto first=capture.status().request_id;
    require(capture.request(9),"replacement request second");require(capture.status().request_id>first,"explicit requests have unique IDs");
    capture.update(true,9,-1);for(std::uint16_t segment:{0,3,4,5,6})capture.observe(observation(segment),9);capture.update(true,9,-1);
    result=capture.snapshot();require(result&&result->status.can_save()&&valid_recipe(result->native),"complete native recipe published");
    const auto retained=*result;capture.invalidate();require(!capture.snapshot(),"live result invalidated");
    require(valid_recipe(retained.native),"UI copy retains independent owned values");

    // Distinguish a frame-output mismatch from bad joint data. Neither is
    // evidence that the camera is too far away, and neither may save a recipe.
    Capture failure;failure.update(true,10,-1);require(failure.request(10),"failure fixture request");
    failure.update(true,10,-1);auto missing_frame=observation(0);missing_frame.frame_key=0;
    failure.observe(missing_frame,10);
    require(failure.status().failure==CaptureFailure::frame_identity&&failure.status().failure_segment==0&&
            !failure.snapshot()&&!failure.active(),"missing output identity is retained without publishing a face");
    require(failure.request(10),"retry invalid eye input");failure.update(true,10,-1);
    auto bad_eye=observation(0);bad_eye.native[1].values[0]=0;failure.observe(bad_eye,10);
    require(failure.status().failure==CaptureFailure::native_joint&&failure.status().failure_input==46&&
            !failure.snapshot(),"invalid native right eye is identified by its authoritative input index");
    require(failure.request(10),"successful retry clears previous failure");failure.update(true,10,-1);
    for(std::uint16_t segment:{0,3,4,5,6})failure.observe(observation(segment),10);
    failure.update(true,10,-1);
    require(failure.status().failure==CaptureFailure::none&&failure.status().can_save(),"fresh complete capture clears earlier diagnostics");
}
struct TemporaryDirectory
{
    fs::path parent,path;
    TemporaryDirectory()
    {
        wchar_t buffer[32768];const auto count=GetTempPathW(static_cast<DWORD>(std::size(buffer)),buffer);
        require(count&&count<std::size(buffer),"temporary root");parent=fs::canonical(buffer);
        path=parent/(L"native-face-test-"+std::to_wstring(GetCurrentProcessId())+L"-"+std::to_wstring(GetTickCount64()));
        require(fs::create_directory(path),"unique test directory");
    }
    ~TemporaryDirectory()
    {
        std::error_code error;const auto resolved=fs::weakly_canonical(path,error);
        if(!error&&resolved.parent_path()==parent&&resolved.filename().wstring().starts_with(L"native-face-test-"))fs::remove_all(resolved,error);
    }
};
static void write(const fs::path &path,const std::string &text)
{std::ofstream stream(path,std::ios::binary|std::ios::trunc);stream.write(text.data(),static_cast<std::streamsize>(text.size()));stream.close();require(bool(stream),"write isolated fixture");}
static std::string read(const fs::path &path)
{std::ifstream stream(path,std::ios::binary);require(bool(stream),"read isolated fixture");return {std::istreambuf_iterator<char>(stream),{}};}
static fs::path suffix(fs::path path,const wchar_t *text){path+=text;return path;}
static void storage(const fs::path &root)
{
    const auto path=root/L"Chlo\u00e9.native-faces";
    auto snapshot=complete_capture();snapshot.native.joints[0].values[4]=-0.0f;
    snapshot.native.joints[1].values[8]=std::numeric_limits<float>::denorm_min();
    snapshot.native.material_controls[0]=std::nextafter(0.1f,1.0f);
    Store store;require(store.save_native("Unloaded",snapshot).code==StoreError::not_loaded,"load before save");
    okay(store.load(path),"missing store load");require(store.can_save()&&!fs::exists(path),"load is read only");
    auto saved=store.save_native("Chlo\xc3\xa9 \"native\"",snapshot,"face-1.png");okay(saved,"native save");require(saved.id==1,"stable first ID");
    const auto original=read(path);Store loaded;okay(loaded.load(path),"reload native data");
    auto found=loaded.find(1);require(found&&found->name=="Chlo\xc3\xa9 \"native\""&&found->thumbnail=="face-1.png","UTF8 and thumbnail round trip");
    require(found->recipe.fingerprint==snapshot.native.fingerprint,"native bind fingerprint round trip");
    for(std::size_t i=0;i<slots().size();++i)for(std::size_t component=0;component<12;++component)
        require(std::bit_cast<std::uint32_t>(found->recipe.joints[i].values[component])==std::bit_cast<std::uint32_t>(snapshot.native.joints[i].values[component]),"native float32 bits round trip");
    require(!std::memcmp(found->recipe.material_controls.data(),snapshot.native.material_controls.data(),sizeof(snapshot.native.material_controls)),"all material controls round trip");
    require(found->recipe.joints[0].values[8]!=snapshot.expression.joints[0].values[8],"native save cannot substitute selected custom expression");
    auto copies=loaded.list();copies[0].name="mutated";require(loaded.find(1)->name==found->name,"UI gets copies");
    const auto label=loaded.display_name(1);
    require(label&&*label==found->name&&!loaded.display_name(999),"menu label lookup copies only the requested name");
    require(loaded.entries().data()==loaded.entries().data()&&loaded.entries().size()==loaded.size(),
        "menu iteration borrows the one authoritative store without copying recipes");
    require(loaded.entries()[0].id==found->id&&loaded.entries()[0].thumbnail==found->thumbnail&&
        std::memcmp(&loaded.entries()[0].recipe,&found->recipe,sizeof(found->recipe))==0,
        "borrowed menu entry retains exact recipe and thumbnail association");
    okay(loaded.rename(1,"Native smile"),"rename");require(read(suffix(path,L".bak"))==original,"exact prior valid backup");
    const auto stable=read(path);
    require(loaded.save_native("nAtIvE sMiLe",snapshot).code==StoreError::name_exists,"human names unique case-insensitive");
    for(const auto *name:{"../escape.png","C:outside.png","folder/image.png","CON.png","COM1.png","space .png"})
        require(loaded.set_thumbnail(1,name).code==StoreError::invalid_data,"thumbnail path/device rejected");
    auto partial=snapshot;partial.status.state=State::partial;partial.status.segments=9;
    require(loaded.save_native("Partial",partial).code==StoreError::invalid_data,"partial diagnostic never stored as full native face");
    auto corrupt=snapshot;corrupt.native.joints[0].values[0]=-1;
    require(loaded.save_native("Corrupt",corrupt).code==StoreError::invalid_data,"bad native data rejected");
    require(read(path)==stable&&loaded.size()==1,"validation failure changes neither disk nor memory");
    require(store.rename(1,"Stale writer").code==StoreError::external_change&&!store.can_save(),"external update disables stale writer");
    require(store.find(1)->name==found->name&&read(path)==stable,"external failure retains last in-memory data and newer disk");
    auto malformed=stable;const auto joint=malformed.find("JOINT 45 ");require(joint!=std::string::npos,"fixture first eyeball");
    malformed.replace(joint,8,"JOINT 44");write(path,malformed);
    require(!loaded.load(path)&&!loaded.can_save()&&loaded.size()==1,"malformed transaction preserves prior memory readonly");
    require(loaded.rename(1,"Must not overwrite").code==StoreError::read_only&&read(path)==malformed,"no automatic malformed overwrite");
    write(path,stable);okay(loaded.load(path),"explicit valid reload");
    okay(loaded.set_thumbnail(1,"face-new.png"),"thumbnail later commit");
    okay(loaded.remove(1),"remove native expression");require(loaded.size()==0,"removed native expression absent");
    const auto second=loaded.save_native("Next",snapshot);okay(second,"save after remove");require(second.id==2,"removed IDs never reused");
    for(unsigned i=2;i<saved_face_limit;++i)okay(loaded.save_native("Face "+std::to_string(i),snapshot),"fill bounded native store");
    okay(loaded.save_native("Last",snapshot),"32nd face");
    const auto before_limit=read(path);require(loaded.save_native("Overflow",snapshot).code==StoreError::limit_reached,"bounded face count");
    require(read(path)==before_limit&&loaded.size()==saved_face_limit,"limit failure has no partial commit");
    auto wrong_source=before_limit;wrong_source.replace(wrong_source.find(game_sha256),64,64,'0');write(path,wrong_source);
    require(!loaded.load(path)&&!loaded.can_save()&&loaded.size()==saved_face_limit,"other game source rejected transactionally");
    const auto diagnostic=root/L"native-face-diagnostic.json";
    okay(write_diagnostic(diagnostic,snapshot),"explicit complete diagnostic export");
    const auto diagnostic_bytes=read(diagnostic);
    require(diagnostic_bytes.find("\"complete\": true")!=std::string::npos&&diagnostic_bytes.find("\"input\": 45")!=std::string::npos,"diagnostic completeness and exact native IDs");
    require(!write_diagnostic(diagnostic,snapshot)&&read(diagnostic)==diagnostic_bytes,"diagnostic never overwrites prior evidence");
    const auto partial_path=root/L"partial.json";okay(write_diagnostic(partial_path,partial),"explicit partial diagnostic export");
    const auto partial_bytes=read(partial_path);
    require(partial_bytes.find("\"complete\": false")!=std::string::npos&&partial_bytes.find("\"native\": null")!=std::string::npos,"missing groups serialized null instead of fake zero joints");
}
static void export_selection_identity()
{
    StoredFace face;face.id=42;face.name="Chlo\xC3\xA9 \"Smile\" \\ test";face.thumbnail="chloe-face-42.png";
    for(std::size_t i=0;i<32;++i)face.recipe.fingerprint.bind_sha256[i]=static_cast<std::uint8_t>(i+1);
    for(std::size_t i=0;i<owned_count;++i)
    {
        auto &v=face.recipe.joints[i].values;v[0]=v[1]=v[2]=v[7]=1;
        v[8]=static_cast<float>(i)/1024;v[9]=-0.0f;
    }
    for(std::size_t i=0;i<control_inputs.size();++i)face.recipe.material_controls[i]=(static_cast<float>(i)-12)/16;
    std::string digest;
    require(export_identity(face,digest)&&digest=="8000449104483b4799ff8e0be926a92be0b4e549ff9fa40f74b1a3d000dffd9b",
        "canonical export selection matches independent Python known-answer fixture");
    const auto expected=digest;
    for(unsigned change=0;change<5;++change)
    {
        auto altered=face;
        if(change==0)++altered.id;
        if(change==1)altered.name+=" edited";
        if(change==2)altered.thumbnail="different.png";
        if(change==3)altered.recipe.joints[0].values[9]=0.0f;
        if(change==4)altered.recipe.material_controls[0]+=0.125f;
        require(export_identity(altered,digest)&&digest!=expected,"ID/name/thumbnail/exact float bits/material changes alter selection");
    }
    face.id=0;require(!export_identity(face,digest)&&digest.empty(),"invalid record cannot retain an old export identity");
}
int main()
{
    try{policy();export_selection_identity();TemporaryDirectory temporary;storage(temporary.path);std::printf("Native face capture/storage: %u checks passed.\n",checks);return 0;}
    catch(const std::exception &error){std::fprintf(stderr,"FAIL: %s\n",error.what());return 1;}
}
