#include "../src/diagnostic_history.hpp"
#include <fstream>
#include <iostream>
#include <thread>
#include <vector>
#include <algorithm>

static void require(bool okay,const char *message)
{if(!okay){std::cerr<<message<<'\n';std::exit(1);}}
static std::string read(const std::filesystem::path &path)
{std::ifstream input(path);return {std::istreambuf_iterator<char>(input),{}};}
int main(int argc,char **argv)
{
    require(argc==2,"Supply an isolated test output directory");
    const auto root=std::filesystem::path(argv[1]);
    require(!std::filesystem::exists(root),"Test output must be new");
    diagnostic_history::Recorder history;
    history.enqueue("disabled",{});
    require(!std::filesystem::exists(root),"Disabled history creates nothing");
    history.configure(root,nullptr);history.drain();
    const auto path=history.path();
    std::vector<std::thread> producers;
    for(unsigned worker=0;worker<4;++worker)producers.emplace_back([&,worker]
    {for(unsigned i=0;i<100;++i)history.enqueue("test", "\"name\":"+diagnostic_history::quote("Chloe \"test\"\n\\"+
        std::to_string(worker))+",\"value\":"+std::to_string(i));});
    for(auto &worker:producers)worker.join();
    history.drain();
    auto contents=read(path);
    require(std::count(contents.begin(),contents.end(),'\n')==401,"Every concurrent event persisted");
    require(contents.find("\\\"test\\\"\\u000a\\\\")!=std::string::npos,"JSON escapes preserved");
    // Drain concurrently with producers. The idle notification must not lose
    // an event published during a queue swap or a final empty check.
    std::atomic<unsigned> complete{0};producers.clear();
    for(unsigned worker=0;worker<4;++worker)producers.emplace_back([&]
    {
        for(unsigned i=0;i<100;++i){history.enqueue("during_drain",{});std::this_thread::yield();}
        complete.fetch_add(1);
    });
    while(complete.load()!=4){history.drain();std::this_thread::yield();}
    for(auto &worker:producers)worker.join();
    history.drain();contents=read(path);
    require(std::count(contents.begin(),contents.end(),'\n')==801,"Concurrent drains retain every published event");
    history.failure();history.drain();history.drain();contents=read(path);
    require(contents.find("\"lost_events\":1")!=std::string::npos,"Failures wake an otherwise idle writer");
    for(unsigned i=0;i<diagnostic_history::Recorder::queue_limit+7;++i)history.enqueue("overflow",{});
    history.drain();history.drain();
    contents=read(path);
    require(contents.find("history_gap")!=std::string::npos,"Overflow is explicitly recorded");
    require(contents.find("\"lost_events\":7")!=std::string::npos,"Lost count is accurate");
    // Same process and timestamp must never truncate an existing session.
    diagnostic_history::Recorder another;another.configure(root,nullptr);another.drain();
    require(another.path()!=path&&read(path)==contents,"Session files are append-only and unique");
    std::cout<<"Diagnostic history: concurrent events, JSON, overflow and restart checks passed\n";
}
