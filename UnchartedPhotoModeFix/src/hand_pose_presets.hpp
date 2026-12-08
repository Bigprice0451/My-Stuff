#pragma once
#include <array>
#include <cstddef>

// Authored, reusable finger shapes. Curl is 0=open, 1=closed, in thumb/index/
// middle/ring/pinky order. Spread is in Genesis 9 source degrees. Native joint
// indices and bind conversion deliberately remain in the game/editor adapter.
namespace hand_poses
{
// The index closes toward the palm rather than keeping the open hand's fan.
// Other fingers retain their established curve. This correction fades in only
// above 70% curl, preserving the open, pointing and claw silhouettes.
inline constexpr std::array<double,3> finger_bend_degrees{80,90,70};
inline constexpr std::array<double,3> closed_index_extra_bend{10,10,10};
inline constexpr double closed_index_spread=10;
enum class Side : unsigned {left,right,both};
struct Preset
{
    const char *id;
    const char *label;
    std::array<float,5> curl;
    std::array<float,4> spread{};
    float thumb_twist=0,thumb_spread=0;
};
inline constexpr std::array<Preset,18> presets{{
    {"relaxed","Relaxed",{.18f,.20f,.26f,.32f,.38f}},
    {"open","Open hand",{0,0,0,0,0}},
    {"wide_open","Spread fingers",{0,0,0,0,0},{10,3,-4,-10},8,12},
    {"loose_fist","Loose fist",{.55f,.7f,.7f,.7f,.7f},{},20,0},
    {"fist","Closed fist",{.65f,1,1,1,1},{},30,0},
    {"point","Point",{.6f,0,1,1,1},{},20,0},
    {"two_fingers","Two fingers",{.6f,0,0,1,1},{},20,0},
    {"peace","Peace / V sign",{.6f,0,0,1,1},{10,-8,0,0},20,0},
    {"middle_finger","Middle finger",{.7f,1,0,1,1},{},30,0},
    {"horns","Rock horns",{.7f,0,1,1,0},{5,0,0,-7},25,0},
    {"shaka","Shaka",{0,1,1,1,0},{0,0,0,-6},0,15},
    {"thumb_out","Thumb out",{0,1,1,1,1},{},0,15},
    {"finger_gun","Finger gun",{0,0,1,1,1},{},0,15},
    {"three_fingers","Three fingers",{.6f,0,0,0,1},{5,0,-5,0},20,0},
    {"four_fingers","Four fingers",{.7f,0,0,0,0},{5,0,-3,-5},25,0},
    {"cupped","Cupped hand",{.4f,.45f,.5f,.55f,.6f},{},10,0},
    {"grip","Handle grip",{.65f,.65f,.7f,.75f,.8f},{},30,0},
    {"claw","Claw",{.45f,.6f,.6f,.6f,.6f},{10,3,-4,-10},15,12},
}};
inline constexpr bool selected(Side side,unsigned hand)
{return hand<2&&(side==Side::both||static_cast<unsigned>(side)==hand);}
}
