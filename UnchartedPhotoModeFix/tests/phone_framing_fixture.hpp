#pragma once
#include <array>
namespace phone_framing_fixture {
// capture-20260921-084941-413-60921d.json; SHA256 1eb78acd39f15d28916dbcac42782a98b022111cb2ff51d650f750f241f56d51
// Entry 4.06107s; before 7.70037s; held 15.50056s.
// Position calibration only; does not simulate native world collision.
inline constexpr std::array<float,16> root{8.539484143e-01f,0.000000000e+00f,5.203576684e-01f,0.000000000e+00f,0.000000000e+00f,1.000000000e+00f,0.000000000e+00f,0.000000000e+00f,-5.203576684e-01f,0.000000000e+00f,8.539484143e-01f,0.000000000e+00f,-3.887801514e+02f,-1.496823311e+01f,6.145819092e+02f,1.000000000e+00f};
inline constexpr std::array<float,4> entry_back{5.338631868e-01f,0.000000000e+00f,-8.455708623e-01f,0.000000000e+00f};
inline constexpr std::array<float,4> observed_back{6.060242653e-01f,0.000000000e+00f,-7.954461575e-01f,0.000000000e+00f};
inline constexpr std::array<float,4> observed_eye{-3.890462952e+02f,-1.405846977e+01f,6.132333374e+02f,1.000000000e+00f};
inline constexpr std::array<float,4> desired_eye{-3.886163025e+02f,-1.400285053e+01f,6.132478027e+02f,1.000000000e+00f};
inline constexpr std::array<float,4> old_profile{-7.135100000e-01f,9.061100000e-01f,-9.681100000e-01f,1.000000000e+00f};
inline constexpr std::array<float,4> corrected_profile{-3.587934821e-01f,9.617292398e-01f,-1.211583076e+00f,1.000000000e+00f};
}
