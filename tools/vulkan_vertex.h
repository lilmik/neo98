// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "vulkan_fixed.h"
#include <vulkan/vulkan.h>
#include <type_traits>

namespace HostVulkan::Raw
{
// Attribute formats expand each FVF component to the shader's input vector.
// Unused inputs still get a valid descriptor, so every pipeline has the same
// shader interface regardless of which components the guest supplied.
inline bool Layout(const Gpu::Draw &draw, VkVertexInputBindingDescription &binding,
                   VkVertexInputAttributeDescription *attrs, unsigned &count)
{
    const auto f = Gpu::VertexLayout::Of(draw.fvf);
    count = 0;
    if (draw.shader_inputs || f.clip_space || !(draw.fvf & 0xe) ||
        f.texture_sets > 8 || f.stride > draw.stride || draw.stride > 2048 || draw.stride % 4)
        return false;

    binding = {0, draw.stride, VK_VERTEX_INPUT_RATE_VERTEX};
    constexpr VkFormat floats[] = {VK_FORMAT_R32_SFLOAT, VK_FORMAT_R32G32_SFLOAT,
                                   VK_FORMAT_R32G32B32_SFLOAT, VK_FORMAT_R32G32B32A32_SFLOAT};
    const auto add = [&](int offset, VkFormat format)
    {
        attrs[count] = {count, 0, offset < 0 ? VK_FORMAT_R32_SFLOAT : format,
                        offset < 0 ? 0u : unsigned(offset)};
        ++count;
    };
    add(0, floats[f.transformed ? 3 : 2]);
    add(f.weights ? 12 : -1, floats[std::max(1u, std::min(f.weights, 3u)) - 1]);
    add(f.normal, floats[2]);
    add(f.diffuse, VK_FORMAT_R8G8B8A8_UNORM);
    add(f.specular, VK_FORMAT_R8G8B8A8_UNORM);
    add(f.point_size, floats[0]);
    for (unsigned i = 0; i < 8; ++i)
        add(f.texture[i], floats[std::max(1u, f.texture_size[i]) - 1]);
    return true;
}

struct alignas(16) Light
{
    float diffuse[4], specular[4], ambient[4];
    float position_range[4], direction_falloff[4], attenuation_type[4], cone[4];
};

// Matches the std140 block in android_vertex.vert. Every member (including
// each element of an array) occupies an integral number of 16-byte slots.
// A D3DMATRIX in memory is the transpose of the GLSL column-vector matrix.
struct alignas(16) Uniforms
{
    float world[4][16], worldview[4][16], normals[4][16];
    float projection[16], texture[8][16], clip_planes[6][4];
    float viewport[4], point_fog[4], density_power[4];
    float material[4][4], ambient[4];
    unsigned attributes[4];       // transformed, has diffuse, has specular, has point size
    unsigned blend_lighting[4];   // blend count, has normal, normalize, lighting
    unsigned light_flags[4];       // light count, local viewer, specular, vertex fog mode
    unsigned material_source[4];  // diffuse, specular, ambient, emissive
    unsigned depth_clip_tex[4];    // perspective, W depth for XYZRHW, clip mask, texture stages
    unsigned texture_stage[8][4]; // input index, generated mode, input size, matrix enabled
    Light lights[Gpu::State::Lights];
};
static_assert(sizeof(unsigned) == 4 && sizeof(float) == 4);
static_assert(sizeof(Light) == 112);
static_assert(sizeof(Uniforms) % 16 == 0 && sizeof(Uniforms) < 16384);
static_assert(std::is_trivially_copyable_v<Uniforms>);

inline void Fill(Uniforms &out, const Gpu::Draw &draw, const Gpu::State &s, int width, int height,
                 float point_min, float point_max)
{
    out = {};
    const auto f = Gpu::VertexLayout::Of(draw.fvf);
    out.attributes[0] = f.transformed;
    out.attributes[1] = f.diffuse >= 0;
    out.attributes[2] = f.specular >= 0;
    out.attributes[3] = f.point_size >= 0;
    out.viewport[0] = float(s.viewport_x);
    out.viewport[1] = float(s.viewport_y);
    out.viewport[2] = float(s.viewport_width ? s.viewport_width : width);
    out.viewport[3] = float(s.viewport_height ? s.viewport_height : height);
    out.point_fog[0] = point_min;
    out.point_fog[1] = point_max;
    out.point_fog[2] = Fixed::Float(s.render[36]);
    out.point_fog[3] = Fixed::Float(s.render[37]);
    out.density_power[0] = Fixed::Float(s.render[38]);
    out.density_power[1] = s.material.power;
    out.density_power[2] = s.render[48] ? 1.0f : 0.0f;

    out.depth_clip_tex[0] = s.projection[15] == 0 && s.projection[11] != 0;
    out.depth_clip_tex[1] = out.depth_clip_tex[0] || s.w_far > 1;
    out.depth_clip_tex[2] = s.render[136] ? s.render[152] & 63u : 0;
    const auto stages = [&]
    {
        if (s.pixel_shader.tokens)
            return 8u;
        unsigned active = 0;
        while (active < 8 && s.stage[active][1] > 1)
            ++active;
        return active;
    }();
    out.depth_clip_tex[3] = stages;
    for (unsigned stage = 0; stage < stages; ++stage)
    {
        const unsigned index = s.stage[stage][11];
        auto &t = out.texture_stage[stage];
        t[0] = index & 7;
        t[1] = index >> 16;
        t[2] = f.texture_size[t[0]];
        if (!f.transformed && (s.stage[stage][24] & 255))
            for (unsigned i = 0; i < 16; ++i)
                if (s.texture[stage][i] != (i % 5 == 0 ? 1.0f : 0.0f))
                {
                    t[3] = 1;
                    memcpy(out.texture[stage], s.texture[stage], sizeof out.texture[stage]);
                    break;
                }
    }
    if (f.transformed)
        return;

    const unsigned blend = s.render[151] <= 3 ? std::min(s.render[151], std::min(f.weights, 3u)) : 0;
    out.blend_lighting[0] = blend;
    out.blend_lighting[1] = f.normal >= 0;
    out.blend_lighting[2] = s.render[143] != 0;
    out.blend_lighting[3] = s.render[137] != 0;
    out.light_flags[1] = s.render[142] != 0;
    out.light_flags[2] = s.render[29] != 0;
    out.light_flags[3] = s.render[28] && !s.render[35] ? s.render[140] : 0;
    memcpy(out.projection, s.projection, sizeof out.projection);
    if (out.depth_clip_tex[2])
        memcpy(out.clip_planes, s.clip_plane, sizeof out.clip_planes);
    for (unsigned i = 0; i <= blend; ++i)
    {
        memcpy(out.world[i], s.world[i], sizeof out.world[i]);
        Fixed::Multiply(s.world[i], s.view, out.worldview[i]);
        for (unsigned axis = 0; axis < 3; ++axis)
        {
            Fixed::Vec basis;
            basis[axis] = 1;
            const Fixed::Vec n = Fixed::TransformNormal(basis, out.worldview[i]);
            memcpy(out.normals[i] + axis * 4, n.v, 3 * sizeof(float));
        }
    }
    if (!s.render[137])
        return;

    memcpy(out.material[0], s.material.diffuse, sizeof out.material[0]);
    memcpy(out.material[1], s.material.specular, sizeof out.material[1]);
    memcpy(out.material[2], s.material.ambient, sizeof out.material[2]);
    memcpy(out.material[3], s.material.emissive, sizeof out.material[3]);
    const auto ambient = Fixed::Color(s.render[139]);
    memcpy(out.ambient, ambient.v, sizeof out.ambient);
    if (s.render[141])
        for (unsigned i = 0; i < 4; ++i)
            out.material_source[i] = s.render[145 + i];

    for (const auto &l : s.lights)
    {
        if (!l.enabled || l.type < 1 || l.type > 3)
            continue;
        auto &light = out.lights[out.light_flags[0]++];
        memcpy(light.diffuse, l.diffuse, sizeof light.diffuse);
        memcpy(light.specular, l.specular, sizeof light.specular);
        memcpy(light.ambient, l.ambient, sizeof light.ambient);
        const auto position = Fixed::Transform({{l.position[0], l.position[1], l.position[2], 1}}, s.view);
        Fixed::Vec d;
        memcpy(d.v, l.direction, sizeof l.direction);
        const auto direction = Fixed::Normal(Fixed::Transform(d, s.view));
        memcpy(light.position_range, position.v, 3 * sizeof(float));
        light.position_range[3] = l.range;
        memcpy(light.direction_falloff, direction.v, 3 * sizeof(float));
        light.direction_falloff[3] = l.falloff;
        memcpy(light.attenuation_type, l.attenuation, sizeof l.attenuation);
        light.attenuation_type[3] = float(l.type);
        light.cone[0] = std::cos(l.phi * 0.5f);
        light.cone[1] = std::cos(l.theta * 0.5f);
    }
}
} // namespace HostVulkan::Raw
