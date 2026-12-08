#include <cmath>
#include <cstdlib>
#include <iostream>

#include "../src/free_camera_math.hpp"

namespace
{
bool approximately_equal(float left, float right, float tolerance = 0.0001f)
{
    return std::fabs(left - right) <= tolerance;
}

void require(bool condition, const char *message)
{
    if (!condition)
    {
        std::cerr << "FAIL: " << message << '\n';
        std::exit(EXIT_FAILURE);
    }
}
}

int main()
{
    using namespace free_camera;
    const Quaternion identity = normalized({0.0f, 0.0f, 0.0f, 1.0f});
    const Vec3 original = {1.0f, 2.0f, 3.0f};
    const Vec3 unchanged = rotate(identity, original);
    require(approximately_equal(unchanged.x, original.x) &&
            approximately_equal(unchanged.y, original.y) &&
            approximately_equal(unchanged.z, original.z),
            "identity quaternion must not rotate a vector");

    constexpr float half_pi = 1.57079632679f;
    const Quaternion positive_yaw = from_axis_angle({0.0f, 1.0f, 0.0f}, half_pi);
    const Vec3 forward_after_yaw = rotate(positive_yaw, {0.0f, 0.0f, 1.0f});
    require(approximately_equal(forward_after_yaw.x, 1.0f) &&
            approximately_equal(forward_after_yaw.y, 0.0f) &&
            approximately_equal(forward_after_yaw.z, 0.0f),
            "positive quaternion yaw must rotate +Z toward +X");

    const Vec3 strafe_right = camera_right(identity);
    require(approximately_equal(strafe_right.x, -1.0f),
            "Lost Legacy D movement must use screen-right, local -X");
    const Quaternion look_right = mouse_look(identity, half_pi, 0.0f);
    require(dot(camera_forward(look_right), strafe_right) > 0.9999f,
            "right mouse motion must look toward the same side as D movement");
    const Vec3 look_down = camera_forward(mouse_look(identity, 0.0f, half_pi));
    require(approximately_equal(look_down.y, -1.0f),
            "downward mouse motion must look toward world-down");
    require(std::fabs(dot(camera_forward(look_right), camera_right(look_right))) < 0.0001f,
            "forward and strafe axes must remain perpendicular after mouse-look");

    const Quaternion recovered = normalized({0.0f, 0.0f, 0.0f, 0.0f});
    require(approximately_equal(recovered.w, 1.0f),
            "invalid engine quaternion must fail safely to identity");

    const Vec3 diagonal = normalized(Vec3{1.0f, 0.0f, 1.0f});
    require(approximately_equal(dot(diagonal, diagonal), 1.0f),
            "diagonal movement must be normalized");

    constexpr float vertical_scale = 2.0f / 3.0f;
    const Vec3 up = movement_direction(identity, 0, 0, 1, vertical_scale);
    const Vec3 down = movement_direction(look_right, 0, 0, -1, vertical_scale);
    require(approximately_equal(up.y, vertical_scale) && approximately_equal(down.y, -vertical_scale) &&
            approximately_equal(up.x, 0) && approximately_equal(down.z, 0),
            "Q/E must retain reduced speed and world vertical direction across orientations");
    const Vec3 forward = movement_direction(look_right, 1, 0, 0, vertical_scale);
    require(approximately_equal(dot(forward, forward), 1.0f),
            "vertical tuning must not slow ordinary forward movement");
    const Vec3 combined = movement_direction(identity, 1, 0, 1, vertical_scale);
    require(approximately_equal(combined.y / combined.z, vertical_scale) && dot(combined, combined) <= 1.0001f,
            "diagonal movement must preserve the vertical speed ratio without exceeding full speed");
    const Vec3 pitched = movement_direction(mouse_look(identity, 0, -half_pi), 1, 0, 1, vertical_scale);
    require(dot(pitched, pitched) <= 1.0001f, "overlapping forward/up axes must stay within the speed limit");
    const Vec3 stopped = movement_direction(identity, 0, 0, 0, vertical_scale);
    require(approximately_equal(dot(stopped, stopped), 0), "released or cancelling keys must stop movement");

    std::cout << "PASS: free-camera math tests\n";
    return EXIT_SUCCESS;
}
