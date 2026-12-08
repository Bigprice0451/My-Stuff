#pragma once
#include <array>
#include <cstdint>
#include <span>
#include "free_camera_math.hpp"
namespace pose_editor::surface
{
using Vec3=free_camera::Vec3;
struct Affine {std::array<float,12> values{};}; // Three affine rows, metres.
struct Vertex {Vec3 bind;std::uint32_t first;std::uint16_t count;};
struct Influence {std::uint16_t bone;float weight;};
struct Triangle {std::array<std::uint32_t,3> indices;std::uint8_t region;};
struct Node {std::uint32_t first,count,left,right;}; // Parent precedes its children; <=8 triangles per leaf.
struct Mesh
{
    std::span<const Vertex> vertices;std::span<const Influence> influences;
    std::span<const Triangle> triangles;std::span<const Node> nodes;std::span<const Affine> inverse_bind;
};
}
