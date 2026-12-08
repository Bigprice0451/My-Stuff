#include "../src/photo_playback_state.hpp"

#include <cassert>
#include <iostream>

int main()
{
    using namespace photo_playback;
    ClockSnapshot before{0x100000, {1, 1, 1, 0, 0, 0, 0, 0, 0}};
    ClockSnapshot after{0x100000, {2, 2, 2, 0, 0, 0, 0, 0, 0}};
    Session session;
    TogglePlan plan{};
    assert(!session.plan_toggle(after, true, plan));
    assert(session.observe_entry(before, after, true));
    assert(session.plan_toggle(after, true, plan));
    assert(plan.after.pauses == before.pauses && !plan.native_owned_after && plan.playing_after);
    assert(session.commit_toggle(plan) && session.playing());
    // Another owner may add a pause while playback is enabled. Reacquisition
    // adds our one to live counts; it never overwrites that owner's pause.
    auto other_owner = plan.after;
    ++other_owner.pauses[0];
    assert(session.plan_toggle(other_owner, false, plan));
    assert(plan.after.pauses[0] == 3 && plan.after.pauses[1] == 2);
    assert(session.commit_toggle(plan) && !session.playing());
    assert(!session.plan_toggle(plan.after, false, plan)); // Native ownership disagrees.
    auto relocated = after;
    ++relocated.manager;
    assert(!session.plan_toggle(relocated, true, plan));
    auto empty = after;
    empty.pauses[1] = 0;
    assert(!session.plan_toggle(empty, true, plan));
    auto invalid = after;
    invalid.pauses[8] = -1;
    assert(!session.plan_toggle(invalid, true, plan));
    assert(session.plan_toggle(after, true, plan));
    auto tampered = plan;
    tampered.after.pauses[8] = 1;
    assert(!session.commit_toggle(tampered));
    assert(session.commit_toggle(plan));
    auto overflow = plan.after;
    overflow.pauses[0] = 32767;
    assert(!session.plan_toggle(overflow, false, plan));

    auto normal_after = after;
    normal_after.pauses[5] = 1;
    assert(session.observe_entry(before, normal_after, true));
    assert(session.plan_toggle(normal_after, true, plan));
    assert(plan.after.pauses == before.pauses);
    auto ambiguous = after;
    ambiguous.pauses[7] = 1;
    assert(!session.observe_entry(before, ambiguous, true));
    assert(!session.established());
    assert(!session.observe_entry(before, after, false));
    assert(!session.observe_entry(before, relocated, true));
    ambiguous = after;
    ambiguous.pauses[2] = 3;
    assert(!session.observe_entry(before, ambiguous, true));

    FreshKeyPress space;
    assert(!space.update(false, true, true));
    assert(!space.update(true, true, true)); // Held before entry.
    assert(!space.update(true, true, false));
    assert(space.update(true, true, true));
    assert(!space.update(true, true, true)); // No repeat.
    assert(!space.update(true, false, true)); // Overlay/focus loss.
    assert(!space.update(true, true, true));
    assert(!space.update(true, true, false));
    assert(space.update(true, true, true));
    assert(!space.update(false, true, false));
    assert(!space.update(true, true, true));
    session.reset(); // Native exit owns cleanup; this does not touch counters.
    assert(!session.established() && !session.playing());
    std::cout << "Photo playback pause ownership, boundary, and Space input tests passed.\n";
}
