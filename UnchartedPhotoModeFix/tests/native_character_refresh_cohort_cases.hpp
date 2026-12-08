// Included after the executable native-prefix fixture and Fixture definition.
// No native game process is opened. Publication and scheduler calls execute
// real guarded prefixes, then synchronous fixture jobs on a separate thread.
enum class CohortCase {normal,missing,duplicate,no_publication,wrong_call,nested_member,
    recycled,nonzero,commit_reject,commit_cancel,commit_recycles,cancel_before_jobs,
    cancel_after_first,thaw_after_first,empty,commit_reentry,phase_reentry,skip_third,wrong_order,
    inline_second,inline_chain,foreign_bridge,recursive_first};
static CohortCase cohort_case=CohortCase::normal;
static std::vector<Fixture *> cohort_schedule;
static native_character_refresh::Runtime *cohort_runtime=nullptr;
static int cohort_token=0,cohort_commits=0,cohort_acks=0,cohort_publishes=0;
static bool cohort_validate_accept=true;
static native_character_refresh::CohortCompletion cohort_completion{};
static int scheduler_depth=0;
static Fixture *foreign_fixture=nullptr;
static void foreign_first(){reinterpret_cast<void (*)(void *)>(image+0x1A911A0)(foreign_fixture->jobs.data());}
static void foreign_bridge_tail(void *job)
{
    static void *selected=nullptr;
    if(job==foreign_fixture->jobs.data())
    {
        require(!native_character_refresh::Runtime::current_cohort(),"foreign bridge has no borrowed owner tag");
        reinterpret_cast<void (*)(void *)>(image+0x1A928F0)(selected);
        require(!native_character_refresh::Runtime::current_cohort(),"nested selected phase restores empty foreign tag");
    }
    else
    {
        selected=job;const auto before=native_character_refresh::Runtime::current_cohort();
        foreign_first();
        require(native_character_refresh::Runtime::current_cohort()==before,"foreign bridge restores original selected phase");
        selected=nullptr;
    }
}
static void *const cohort_batch=reinterpret_cast<void *>(std::uintptr_t{0x12345678});
static bool publisher_body(void *batch,bool front)
{
    require(batch==cohort_batch,"publisher batch pointer preserved");
    ++cohort_publishes;order.push_back(front?200:201);return front;
}
static bool cohort_validate(void *,const native_character_refresh::CohortTicket &)
{return cohort_validate_accept;}
static bool cohort_commit(void *,const native_character_refresh::CohortTicket &ticket)
{
    ++cohort_commits;order.push_back(100);
    require(ticket.count==2,"whole copied cohort reaches commit");
    for(auto *f:cohort_schedule)require(get<std::uint8_t>(f->job+0x14)==1,"all native entries still paused inside commit");
    if(cohort_case==CohortCase::commit_cancel)require(cohort_runtime->cancel(&cohort_token),"commit cancellation drains outer pass");
    if(cohort_case==CohortCase::commit_recycles)put(ticket.owners[1].actor+0xBC,std::uint32_t{50});
    if(cohort_case==CohortCase::commit_reentry)foreign_first();
    return cohort_case!=CohortCase::commit_reject;
}
static void cohort_after(void *,const native_character_refresh::CohortTicket &,native_character_refresh::CohortCompletion value)
{++cohort_acks;cohort_completion=value;order.push_back(300);}
static void scheduler_body(void *unused,std::uint32_t category,bool paused,void *context)
{
    require(unused==cohort_batch&&category==4&&paused&&context==&cohort_token,"all four scheduler ABI arguments preserved");
    const auto create=reinterpret_cast<void (*)(void *,void *)>(image+0x1781390);
    const auto publish=reinterpret_cast<bool (*)(void *)>(image+0x17822C0);
    const auto scheduler=reinterpret_cast<void (*)(void *,std::uint32_t,bool,void *)>(image+0x17816B0);
    if(scheduler_depth)
    {create(cohort_schedule[1]->data.data(),cohort_schedule[1]->context.data());return;}
    ++scheduler_depth;
    for(std::size_t i=0;i<cohort_schedule.size();++i)
    {
        if(cohort_case==CohortCase::empty)continue;
        if(i==1&&(cohort_case==CohortCase::missing||cohort_case==CohortCase::nested_member))continue;
        create(cohort_schedule[i]->data.data(),cohort_schedule[i]->context.data());
    }
    if(cohort_case==CohortCase::duplicate)create(cohort_schedule[0]->data.data(),cohort_schedule[0]->context.data());
    if(cohort_case==CohortCase::nested_member)scheduler(unused,category,paused,context);
    if(cohort_case==CohortCase::recycled)put(cohort_schedule[1]->identity.actor+0xBC,std::uint32_t{50});
    if(cohort_case==CohortCase::nonzero)put(cohort_schedule[1]->job+0x10,0.01f);
    if(cohort_case==CohortCase::wrong_call)
        require(!reinterpret_cast<bool (*)(void *,bool)>(image+0x15B4560)(cohort_batch,false),"unscoped publisher preserves false result");
    else if(cohort_case!=CohortCase::no_publication)require(publish(cohort_batch),"native publisher AL result preserved");
    if(cohort_case==CohortCase::cancel_before_jobs)require(cohort_runtime->cancel(&cohort_token),"cancel after commit before jobs drains");
    // The outer detour must not hold the service gate across these native
    // submission/wait semantics, otherwise this worker/join deadlocks.
    if(cohort_case==CohortCase::phase_reentry)nested_first_call=&foreign_first;
    inline_second=cohort_case==CohortCase::inline_second||cohort_case==CohortCase::inline_chain;
    inline_third=cohort_case==CohortCase::inline_chain;
    recursive_first=cohort_case==CohortCase::recursive_first;
    first_tail_call=cohort_case==CohortCase::foreign_bridge?&foreign_bridge_tail:nullptr;
    std::thread jobs([]{
        const auto first=reinterpret_cast<void (*)(void *)>(image+0x1A911A0);
        const auto second=reinterpret_cast<void (*)(void *)>(image+0x1A928F0);
        const auto third=reinterpret_cast<void (*)(void *)>(image+0x1A92A00);
        if(cohort_case==CohortCase::wrong_order)second(cohort_schedule[0]->jobs.data());
        for(std::size_t i=0;i<cohort_schedule.size();++i)
        {
            first(cohort_schedule[i]->jobs.data());
            if(i==0&&(cohort_case==CohortCase::cancel_after_first||cohort_case==CohortCase::thaw_after_first))cohort_runtime->cancel(&cohort_token);
            if(i==0&&cohort_case==CohortCase::thaw_after_first)put(image+0x3EC258C,std::uint8_t{0});
        }
        if(!inline_second&&cohort_case!=CohortCase::foreign_bridge)for(auto *f:cohort_schedule)second(f->jobs.data());
        if(!inline_third&&cohort_case!=CohortCase::skip_third)for(auto *f:cohort_schedule)third(f->jobs.data());
    });jobs.join();inline_second=inline_third=recursive_first=false;first_tail_call=nullptr;--scheduler_depth;
}
static void run_cohort(native_character_refresh::Runtime &runtime)
{
    using namespace native_character_refresh;
    Fixture a,b,foreign;cohort_schedule={&a,&b};cohort_runtime=&runtime;foreign_fixture=&foreign;
    CohortTicket ticket{};ticket.owners[0]=a.identity;ticket.owners[1]=b.identity;
    ticket.count=2;ticket.epoch=2;ticket.serial=1;ticket.client=&cohort_token;
    ticket.validate=&cohort_validate;ticket.commit=&cohort_commit;ticket.after=&cohort_after;
    const auto scheduler=reinterpret_cast<void (*)(void *,std::uint32_t,bool,void *)>(image+0x17816B0);
    const auto reset=[&](CohortCase mode){
        observations.clear();
        a.reset_job();b.reset_job();foreign.reset_job();put(image+0x3EC258C,std::uint8_t{1});cohort_case=mode;cohort_commits=cohort_acks=cohort_publishes=0;
        cohort_completion={};cohort_validate_accept=true;
        put(a.identity.actor+0xBC,std::uint32_t{49});put(b.identity.actor+0xBC,std::uint32_t{49});++ticket.serial;
    };
    const auto run=[&]{
        require(runtime.queue_cohort(ticket),"queue copied two-actor cohort");
        scheduler(cohort_batch,4,true,&cohort_token);
        require(cohort_acks==1&&!runtime.pending(&cohort_token),"one terminal acknowledgment after all native waits");
        require(order.back()==300,"acknowledgment follows every native job");
    };
    reset(CohortCase::normal);run();
    require(observations.size()==6 && !Runtime::current_cohort(),"three selected phases per member; provenance disappears outside callback");
    for(const auto &o:observations)
        require(o.client==ticket.client && o.epoch==ticket.epoch && o.serial==ticket.serial &&
            (o.owner==a.identity || o.owner==b.identity),"copied provenance retains exact client and request identity");
    require(cohort_commits==1&&cohort_publishes==1&&cohort_completion.commit_started&&cohort_completion.committed&&
        cohort_completion.failure==CohortFailure::none&&cohort_completion.began==2&&
        cohort_completion.completed==std::array<std::uint32_t,3>{2,2,2},"complete cohort begins and drains all three phases");
    require(cohort_completion.category==4&&cohort_completion.collected==2&&cohort_completion.members==2,"aggregate identity/category accounting");
    require(std::find(order.begin(),order.end(),10)==order.end(),"cohort cannot call old single-ticket begin callback");
    for(auto mode:{CohortCase::inline_second,CohortCase::inline_chain,CohortCase::foreign_bridge})
    {
        reset(mode);run();
        require(cohort_completion.failure==CohortFailure::none&&cohort_completion.began==2&&
            cohort_completion.completed==std::array<std::uint32_t,3>{2,2,2},"synchronous next-phase continuation counts real returns without recursive gate");
        require(observations.size()==6&&!Runtime::current_cohort(),"inline stages preserve exact phase provenance and clear it afterward");
    }
    reset(CohortCase::recursive_first);run();
    require(cohort_completion.failure==CohortFailure::reentrant_job,"same-phase recursion still fails safely");
    require(cohort_completion.rejected_phase==1&&cohort_completion.outer_phase==1&&
        cohort_completion.entered_phases==2&&cohort_completion.returned_phases==0,"rejected recursion retains bounded phase evidence");
    for(auto mode:{CohortCase::missing,CohortCase::nested_member,CohortCase::duplicate,CohortCase::recycled,
        CohortCase::nonzero,CohortCase::no_publication,CohortCase::wrong_call})
    {
        reset(mode);run();require(cohort_commits==0&&!cohort_completion.commit_started&&!cohort_completion.committed,
            "incomplete, nested, duplicate, recycled, nonzero or foreign-publication cohort never commits");
        require(get<std::uint8_t>(a.job+0x14)==1&&get<std::uint8_t>(b.job+0x14)==1,"failure never releases any cohort pause byte");
    }
    for(auto mode:{CohortCase::commit_reject,CohortCase::commit_recycles})
    {
        reset(mode);run();require(cohort_commits==1&&cohort_completion.commit_started&&!cohort_completion.committed,
            "post-commit guard records irreversible attempt separately from released jobs");
        require(get<std::uint8_t>(a.job+0x14)==1&&get<std::uint8_t>(b.job+0x14)==1,"post-commit failure preserves all pause bytes");
    }
    reset(CohortCase::commit_cancel);run();
    require(cohort_completion.commit_started&&cohort_completion.committed&&cohort_completion.cancelled&&cohort_completion.began==2,
        "synchronous cancellation cannot strand a successful safe scene commit before decode");
    reset(CohortCase::cancel_before_jobs);run();
    require(cohort_completion.committed&&cohort_completion.cancelled&&cohort_completion.began==2,
        "cancellation after commit drains all still-frozen member decodes");
    reset(CohortCase::cancel_after_first);run();
    require(cohort_completion.committed&&cohort_completion.cancelled&&cohort_completion.began==2,
        "cancellation between members does not leave valid frozen actors stale");
    reset(CohortCase::thaw_after_first);run();
    require(cohort_completion.cancelled&&cohort_completion.began==1&&get<std::uint8_t>(b.job+0x14)==1,
        "actual thaw suppresses remaining unsafe member rather than advancing it");
    for(auto mode:{CohortCase::commit_reentry,CohortCase::phase_reentry})
    {reset(mode);run();require(cohort_completion.failure==CohortFailure::none&&cohort_completion.began==2,
        "synchronous foreign native job reentry passes through without recursive service lock");
        require(observations.size()==6,"foreign recursive work cannot inherit the outer cohort provenance");}
    reset(CohortCase::empty);require(runtime.queue_cohort(ticket),"queue later-category cohort");
    scheduler(cohort_batch,4,true,&cohort_token);
    require(runtime.pending(&cohort_token)&&!cohort_acks&&!cohort_commits,"unrelated empty category preserves queued request");
    a.reset_job();b.reset_job();cohort_case=CohortCase::normal;
    scheduler(cohort_batch,4,true,&cohort_token);
    require(cohort_completion.examined_passes==2&&cohort_completion.failure==CohortFailure::none,
        "fresh later pass can contain the complete cohort");
    reset(CohortCase::empty);require(runtime.queue_cohort(ticket),"queue bounded absent cohort");
    for(int pass=0;pass<9;++pass){a.reset_job();b.reset_job();scheduler(cohort_batch,4,true,&cohort_token);}
    require(cohort_acks==1&&cohort_completion.examined_passes==9&&!runtime.pending(&cohort_token)&&
        cohort_completion.failure==CohortFailure::incomplete_membership,"nine empty native passes expire without mutation");
    reset(CohortCase::skip_third);run();require(cohort_completion.failure==CohortFailure::incomplete_phases,
        "missing native phase fails at scheduler return without retaining pointers");
    reset(CohortCase::wrong_order);run();require(cohort_completion.failure==CohortFailure::phase_order,
        "wrong native phase order rejects refresh");
    reset(CohortCase::normal);cohort_validate_accept=false;run();require(cohort_commits==0,
        "client validation can reject before scene work");
    reset(CohortCase::normal);auto invalid=ticket;invalid.count=65;
    require(!runtime.queue_cohort(invalid),"cohort size bound");invalid=ticket;invalid.owners[1]=invalid.owners[0];
    require(!runtime.queue_cohort(invalid),"duplicate owner rejected before scheduling");
    require(runtime.queue_cohort(ticket),"queue cancellation before pass");
    Ticket single{a.identity,7,999,&a,&validate,&prepare,&begin,&after};
    require(!runtime.queue(single),"single and cohort requests cannot overlap");
    require(!runtime.cancel(&cohort_token)&&!runtime.pending(&cohort_token),"queued cohort cancellation has no borrowed jobs");
    require(runtime.queue(single),"single placement API remains available after cohort");
    require(!runtime.queue_cohort(ticket),"cohort cannot replace a single request");runtime.cancel(&a);
    reset(CohortCase::normal);require(runtime.queue_cohort(ticket),"queue immutable copied identity fixture");
    ticket.owners[0].generation=999;ticket.count=1;
    scheduler(cohort_batch,4,true,&cohort_token);
    require(cohort_completion.members==2&&cohort_completion.failure==CohortFailure::none,
        "caller changes after queue cannot alter the owned cohort");
    ticket.owners[0]=a.identity;ticket.count=2;
    reset(CohortCase::normal);require(runtime.queue_cohort(ticket),"queue cohort release barrier");
    block_first=true;
    auto scheduling=std::async(std::launch::async,[&]{scheduler(cohort_batch,4,true,&cohort_token);});
    while(!entered_first)std::this_thread::yield();
    auto cancelling=std::async(std::launch::async,[&]{return runtime.cancel(&cohort_token);});
    require(cancelling.wait_for(std::chrono::milliseconds(40))==std::future_status::timeout,
        "cohort cancellation waits for currently executing native phase");
    allow_first=true;scheduling.get();(void)cancelling.get();
    require(cohort_acks==1&&!runtime.pending(&cohort_token),"release and native waits finish without gate deadlock");
    std::puts("PASS: complete same-pass cohort, native ABI, worker waits, rejection, cancellation and single-client isolation.");
}
