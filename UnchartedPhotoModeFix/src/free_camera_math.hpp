#pragma once

#include <cmath>

namespace free_camera
{
struct Vec3
{
    float x;
    float y;
    float z;
};

struct Quaternion
{
    float x;
    float y;
    float z;
    float w;
};

inline Vec3 operator+(Vec3 left, Vec3 right)
{
    return {left.x + right.x, left.y + right.y, left.z + right.z};
}

inline Vec3 operator*(Vec3 value, float scale)
{
    return {value.x * scale, value.y * scale, value.z * scale};
}

inline float dot(Vec3 left, Vec3 right)
{
    return left.x * right.x + left.y * right.y + left.z * right.z;
}

inline Vec3 cross(Vec3 left, Vec3 right)
{
    return {
        left.y * right.z - left.z * right.y,
        left.z * right.x - left.x * right.z,
        left.x * right.y - left.y * right.x,
    };
}

inline Vec3 normalized(Vec3 value)
{
    const float length_squared = dot(value, value);
    if (!(length_squared > 1.0e-12f) || !std::isfinite(length_squared))
        return {};
    const float inverse_length = 1.0f / std::sqrt(length_squared);
    return value * inverse_length;
}

inline Quaternion normalized(Quaternion value)
{
    const float length_squared = value.x * value.x + value.y * value.y +
                                 value.z * value.z + value.w * value.w;
    if (!(length_squared > 1.0e-12f) || !std::isfinite(length_squared))
        return {0.0f, 0.0f, 0.0f, 1.0f};
    const float inverse_length = 1.0f / std::sqrt(length_squared);
    return {
        value.x * inverse_length,
        value.y * inverse_length,
        value.z * inverse_length,
        value.w * inverse_length,
    };
}

inline Quaternion multiply(Quaternion left, Quaternion right)
{
    return {
        left.w * right.x + left.x * right.w + left.y * right.z - left.z * right.y,
        left.w * right.y - left.x * right.z + left.y * right.w + left.z * right.x,
        left.w * right.z + left.x * right.y - left.y * right.x + left.z * right.w,
        left.w * right.w - left.x * right.x - left.y * right.y - left.z * right.z,
    };
}

inline Quaternion from_axis_angle(Vec3 axis, float radians)
{
    axis = normalized(axis);
    const float half_angle = radians * 0.5f;
    const float scale = std::sin(half_angle);
    return normalized({axis.x * scale, axis.y * scale, axis.z * scale, std::cos(half_angle)});
}

inline Vec3 rotate(Quaternion rotation, Vec3 value)
{
    rotation = normalized(rotation);
    const Vec3 imaginary = {rotation.x, rotation.y, rotation.z};
    const Vec3 doubled_cross = cross(imaginary, value) * 2.0f;
    return value + doubled_cross * rotation.w + cross(imaginary, doubled_cross);
}

// Lost Legacy looks along local +Z, but screen-right is local -X. The
// quaternion algebra itself remains right-handed; positive Y yaw looks left.
inline Vec3 camera_forward(Quaternion rotation)
{
    return rotate(rotation, {0.0f, 0.0f, 1.0f});
}

inline Vec3 camera_right(Quaternion rotation)
{
    return rotate(rotation, {-1.0f, 0.0f, 0.0f});
}

inline Vec3 movement_direction(Quaternion rotation, float forward, float strafe,
                               float vertical, float vertical_multiplier)
{
    // Normalize the requested axes before applying their speeds. Normalizing
    // the final vector unconditionally would cancel the slower Q/E speed.
    const Vec3 input = normalized(Vec3{strafe, vertical, forward});
    const Vec3 movement = camera_forward(rotation) * input.z +
                          camera_right(rotation) * input.x +
                          Vec3{0.0f, input.y * vertical_multiplier, 0.0f};
    // A pitched forward axis can overlap world-up. Keep combined movement
    // within the ordinary speed limit without speeding up smaller vectors.
    return dot(movement, movement) > 1.0f ? normalized(movement) : movement;
}

inline Quaternion mouse_look(Quaternion rotation, float yaw_right, float pitch_down)
{
    rotation = normalized(multiply(from_axis_angle({0.0f, 1.0f, 0.0f}, -yaw_right), rotation));
    const Vec3 pitch_axis = camera_right(rotation) * -1.0f;
    return normalized(multiply(from_axis_angle(pitch_axis, pitch_down), rotation));
}
}
