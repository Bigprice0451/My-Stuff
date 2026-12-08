#include "../src/native_photo_callback.hpp"
#include <cstdio>
#include <cstdlib>
#include <thread>
#include <future>

static unsigned checks=0;
static void require(bool value,const char *message)
{++checks;if(!value){std::fprintf(stderr,"FAIL: %s\n",message);std::exit(1);}}
int main()
{
    using native_photo_callback::Scope;
    using native_photo_callback::Kind;
    using native_photo_callback::authorized;
    require(!authorized(),"ordinary caller has no native authorization");
    {
        Scope invalid(static_cast<Kind>(99));
        require(!invalid&&!authorized(),"invalid callback kind cannot authorize");
    }
    {
        Scope update(Kind::update);
        require(bool(update)&&authorized(),"native update obtains exclusive callback authorization");
        {
            Scope exit(Kind::exit);
            require(bool(exit)&&authorized(),"same-thread nested cleanup can share the callback gate");
        }
        require(authorized(),"nested cleanup restores enclosing authorization");
        bool seen=true,acquired=true;
        std::thread other([&]
        {
            seen=authorized();Scope contended(Kind::exit);acquired=bool(contended);
        });other.join();
        require(!seen&&!acquired,"concurrent foreign callback neither borrows TLS nor waits for the owner");
        require(authorized(),"failed foreign scope leaves owner authorization intact");
    }
    require(!authorized(),"scope destruction revokes native authorization");
    bool acquired=false,revoked=false;
    std::thread later([&]
    {
        {Scope update(Kind::update);acquired=bool(update)&&authorized();}
        revoked=!authorized();
    });later.join();
    require(acquired&&revoked,"sequential callback can migrate to another worker without leaking authorization");
    {Scope update(Kind::update);require(bool(update)&&authorized(),"former worker can receive a later callback again");}
    require(!authorized(),"all native scopes drained");
    {
        Scope update(Kind::update);
        {native_photo_callback::Action action;require(bool(action),"authorized native action can enter");}
        native_photo_callback::ExitFence exit_fence;
        require(!authorized(),"exit invalidates an earlier callback even on the same worker");
        {native_photo_callback::Action action;require(!action,"revoked callback cannot begin native work");}
        {Scope exit(Kind::exit);native_photo_callback::Action cleanup;
            require(bool(exit)&&bool(cleanup),"explicit exit context may perform its pre-teardown cleanup");}
        {Scope update_during_exit(Kind::update);require(!update_during_exit,"new update cannot enter during original teardown");}
    }
    require(!authorized(),"fenced scope retirement does not revive revoked authorization");
    {
        std::promise<void> action_entered,allow_action_end,exit_entered,allow_exit_end;
        auto release_action=allow_action_end.get_future();auto release_exit=allow_exit_end.get_future();
        auto exited=exit_entered.get_future();
        std::thread worker([&]
        {
            Scope update(Kind::update);
            {native_photo_callback::Action action;require(bool(action),"in-flight native action entered");
                action_entered.set_value();release_action.wait();}
            native_photo_callback::Action stale;
            require(!stale,"in-flight owner cannot start a later action after exit revocation");
        });
        action_entered.get_future().wait();
        std::thread teardown([&]
        {native_photo_callback::ExitFence fence;exit_entered.set_value();release_exit.wait();});
        while(!native_photo_callback::detail::exits.load())std::this_thread::yield();
        require(exited.wait_for(std::chrono::milliseconds(30))==std::future_status::timeout,
            "forced exit waits for already-entered synchronous native action");
        allow_action_end.set_value();worker.join();
        require(exited.wait_for(std::chrono::seconds(2))==std::future_status::ready,
            "action completion permits teardown without waiting for a callback gate");
        {Scope update(Kind::update);native_photo_callback::Action action;
            require(!update&&!action,"no new action starts while original native exit is in progress");}
        allow_exit_end.set_value();teardown.join();
        {Scope update(Kind::update);native_photo_callback::Action action;
            require(bool(update)&&bool(action),"future native callback works after teardown completes");}
    }
    std::printf("Native Photo callback scope: %u checks PASS\n",checks);
}
