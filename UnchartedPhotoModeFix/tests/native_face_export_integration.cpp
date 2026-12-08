#include "../src/native_face_export_job.hpp"
#include "../src/native_face_export_identity.hpp"
#include <cstdio>
#include <cerrno>

// Explicit integration runner for the same controller used by the ReShade UI.
// Unlike the ordinary inert-worker tests, this starts the configured exporter
// and its independent DAZ instances. It never opens or controls the game.
int wmain(int count,wchar_t **arguments)
{
    if(count!=4){std::fprintf(stderr,"Usage: native_face_export_integration CONFIG STORE ID\n");return 2;}
    wchar_t *end=nullptr;errno=0;
    const auto id=std::wcstoull(arguments[3],&end,10);
    if(errno || !id || !end || *end){std::fprintf(stderr,"Invalid expression ID\n");return 2;}
    native_face::ExportJob job;
    native_face::Store store;
    const auto loaded=store.load(arguments[2]);
    if(!loaded){std::fprintf(stderr,"%s\n",loaded.message.c_str());return 1;}
    const auto selected=store.find(id);std::string expected;
    if(!selected||!native_face::export_identity(*selected,expected)){std::fprintf(stderr,"Selected record cannot be fingerprinted\n");return 1;}
    if(!job.start(arguments[1],arguments[2],id,expected)){std::fprintf(stderr,"%s\n",job.message().c_str());return 1;}
    std::printf("Export started through the native UI controller.\n");std::fflush(stdout);
    // This standalone diagnostic is not a game/render thread. The controller
    // itself always polls with a zero-timeout wait.
    while(job.busy()){Sleep(100);job.poll();}
    std::printf("%s\n",job.message().c_str());
    const auto output=job.output().u8string(),details=job.details().u8string();
    std::printf("Output: %s\nDetails: %s\n",reinterpret_cast<const char *>(output.c_str()),reinterpret_cast<const char *>(details.c_str()));
    return job.state()==native_face::ExportJob::State::complete ? 0 : 1;
}
