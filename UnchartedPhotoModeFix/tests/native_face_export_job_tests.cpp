#include "../src/native_face_export_job.hpp"
#include <shellapi.h>
#include <fstream>
#include <cstdio>
#include <cstdlib>

namespace native_face
{
struct ExportJobTestAccess
{
    static HANDLE duplicate_process(const ExportJob &job)
    {
        HANDLE copy=nullptr;
        if(!DuplicateHandle(GetCurrentProcess(),job.process_,GetCurrentProcess(),&copy,
                            0,FALSE,DUPLICATE_SAME_ACCESS))return nullptr;
        return copy;
    }
};
}

static unsigned checks=0;
static void require(bool okay,const char *what)
{++checks;if(!okay){std::fprintf(stderr,"FAIL: %s\n",what);std::exit(1);}}
static void write(const std::filesystem::path &path,const char *text)
{std::ofstream output(path,std::ios::binary);output<<text;require(output.good(),"write fixture");}
static std::string read(const std::filesystem::path &path)
{std::ifstream input(path,std::ios::binary);return {std::istreambuf_iterator<char>(input),{}};}
static void settle(native_face::ExportJob &job)
{
    const auto start=GetTickCount64();
    while(job.busy() && GetTickCount64()-start<15000){Sleep(10);job.poll();}
    require(!job.busy(),"worker finishes without a game-thread blocking wait");
}
int main()
{
    using namespace native_face;
    const std::vector<std::wstring> original={L"worker.exe",L"",L"C:\\some folder\\",L"quotes\"back\\\"",
        L"$value `tick & (literal)",L"Chlo\u00e9",L"ordinary"};
    const auto command=export_detail::command(original);
    int count=0;auto parsed=CommandLineToArgvW(command.c_str(),&count);
    require(parsed && count==static_cast<int>(original.size()),"quoted argument count");
    for(int i=0;i<count;++i)require(parsed[i]==original[i],"literal Windows argument round trip");
    LocalFree(parsed);

    // Keep DAZ-compatible short paths even when the checkout/user profile is long.
    wchar_t temporary[32768]{};
    require(GetTempPathW(std::size(temporary),temporary)>0,"temporary directory");
    const auto root=std::filesystem::path(temporary)/(L"NFE"+std::to_wstring(GetCurrentProcessId()));
    require(!std::filesystem::exists(root),"new exclusively named test directory");
    std::filesystem::create_directory(root);
    wchar_t short_root[32768]{};
    require(GetShortPathNameW(root.c_str(),short_root,std::size(short_root))>0,"short test directory");
    const auto short_path=std::filesystem::path(short_root);
    require(short_path.native().size()<=53,"test root fits DAZ path limit");
    const auto config=root/L"export.ini",script=root/L"worker $literal `tick.ps1",store=root/L"store $literal `tick.txt";
    write(store,"native fixture");
    write(script,R"PS(param([string]$Store,[UInt64]$Id,[string]$Output,[string]$StatusFile,[string]$Python,[string]$DazExecutable,[string]$ExpectedRecordSha256)
$ErrorActionPreference='Stop'
Start-Sleep -Milliseconds 250
[IO.File]::WriteAllText($StatusFile,'{"schema":1}',[Text.UTF8Encoding]::new($false))
if($Id -eq 2){exit 1}
[IO.Directory]::CreateDirectory($Output) | Out-Null
[IO.File]::WriteAllText((Join-Path $Output 'arguments.txt'),$Store,[Text.UTF8Encoding]::new($false))
[IO.File]::WriteAllText((Join-Path $Output 'identity.txt'),$ExpectedRecordSha256)
if($Id -eq 3){exit 0}
[IO.File]::WriteAllText((Join-Path $Output 'manifest.json'),'{}')
exit 0
)PS");
    wchar_t own_path[32768]{};require(GetModuleFileNameW(nullptr,own_path,std::size(own_path))>0,"fixture executable path");
    require(WritePrivateProfileStringW(L"DazExport",L"WorkerScript",script.c_str(),config.c_str()),"worker configuration");
    require(WritePrivateProfileStringW(L"DazExport",L"PythonExecutable",own_path,config.c_str()),"Python fixture configuration");
    require(WritePrivateProfileStringW(L"DazExport",L"DazExecutable",own_path,config.c_str()),"DAZ fixture configuration");
    require(WritePrivateProfileStringW(L"DazExport",L"OutputRoot",short_path.c_str(),config.c_str()),"output configuration");
    ExportJob job;
    require(!job.start(root/L"missing.ini",store,1),"missing configuration fails closed");
    require(!job.busy() && job.state()==ExportJob::State::failed,"failed start leaves no active child");
    require(!job.start(config,store,0),"zero saved id rejected");
    require(!job.start(config,root/L"missing.txt",1),"missing saved expression rejected");
    require(!job.start(config,store,1,"wrong"),"invalid selected-record fingerprint rejects before launch");
    const std::string expected_identity(64,'a');
    std::vector<std::filesystem::path> outputs,details;
    for(std::uint64_t id:{1,2,3})
    {
        const auto before=GetTickCount64();
        require(job.start(config,store,id,expected_identity),"explicit worker starts");
        require(GetTickCount64()-before<2000 && job.busy(),"starting does not wait for conversion");
        const auto output=job.output();outputs.push_back(output);details.push_back(job.details());
        require(!job.start(config,store,99) && job.output()==output,"duplicate export preserves original job");
        settle(job);
        require(job.has_details(),"completed worker details retained");
        require(job.state()==(id==1 ? ExportJob::State::complete : ExportJob::State::failed),"exit and publication both required");
        if(id!=2)require(read(output/L"arguments.txt")==store.string(),"PowerShell -File receives metacharacters literally");
        if(id!=2)require(read(output/L"identity.txt")==expected_identity,"selected record digest reaches the worker literally");
    }
    std::filesystem::path detached_output;
    HANDLE detached_process=nullptr;
    {
        ExportJob detached;
        require(detached.start(config,store,1,expected_identity)&&detached.busy(),"owned controller starts independent export");
        detached_output=detached.output();outputs.push_back(detached_output);details.push_back(detached.details());
        detached_process=ExportJobTestAccess::duplicate_process(detached);
        require(detached_process!=nullptr,"retain test-only child identity before controller destruction");
        require(!std::filesystem::exists(detached_output/L"manifest.json"),"controller closes before worker publication");
    }
    const auto detached_start=GetTickCount64();
    while(!std::filesystem::exists(detached_output/L"manifest.json")&&GetTickCount64()-detached_start<15000)Sleep(10);
    require(std::filesystem::is_regular_file(detached_output/L"manifest.json")&&
        read(detached_output/L"arguments.txt")==store.string(),"closing controller handle does not terminate its export worker");
    // Publication precedes process exit. The child still owns its working
    // directory during shutdown, so cleanup must wait on this exact process.
    require(WaitForSingleObject(detached_process,15000)==WAIT_OBJECT_0,"detached worker exits before fixture cleanup");
    DWORD detached_code=1;
    require(GetExitCodeProcess(detached_process,&detached_code)&&detached_code==0,"detached worker completes normally");
    CloseHandle(detached_process);
    for(const auto &output:outputs)
    {
        std::filesystem::remove(output/L"manifest.json");std::filesystem::remove(output/L"arguments.txt");
        std::filesystem::remove(output/L"identity.txt");
        std::filesystem::remove(output);
    }
    for(const auto &path:details)std::filesystem::remove(path);
    std::filesystem::remove(short_path/L"Jobs");
    std::filesystem::remove(config);std::filesystem::remove(script);std::filesystem::remove(store);std::filesystem::remove(root);
    std::printf("Native face export job: %u checks passed (literal arguments, asynchronous lifecycle, failure and publication).\n",checks);
}
