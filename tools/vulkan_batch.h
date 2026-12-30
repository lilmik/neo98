// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "vulkan_fixed.h"
#include <vulkan/vulkan.h>
#include <algorithm>
#include <cstring>
#include <vector>
#ifdef __ANDROID__
#include <optional>
#endif

namespace HostVulkan
{
// The descriptor set captures the uniforms, samplers and image views. The
// pipeline captures all other immutable state. Compare all four dynamic
// states too, so a viewport/scissor, stencil or bias change is a real barrier.
struct DrawBindings
{
    VkPipeline pipeline;
    VkDescriptorSet set;
    VkViewport viewport;
    VkRect2D scissor;
    float bias;
    unsigned stencil;

    DrawBindings(VkPipeline pipeline, VkDescriptorSet set, const Gpu::State &s, int width, int height)
        : pipeline(pipeline), set(set),
          viewport{float(s.viewport_x), float(s.viewport_y),
                   float(s.viewport_width ? s.viewport_width : width),
                   float(s.viewport_height ? s.viewport_height : height), s.z_min, s.z_max},
          bias(-float(int(s.render[47]))), stencil(s.render[57] & 255)
    {
        int left = std::clamp(s.viewport_x, 0, width), top = std::clamp(s.viewport_y, 0, height);
        auto right = int(std::clamp<int64_t>(int64_t(s.viewport_x) + int64_t(viewport.width), left, width));
        auto bottom = int(std::clamp<int64_t>(int64_t(s.viewport_y) + int64_t(viewport.height), top, height));
        if (s.render[174])
        {
            left = std::clamp(s.scissor[0], left, right);
            top = std::clamp(s.scissor[1], top, bottom);
            right = std::clamp(s.scissor[2], left, right);
            bottom = std::clamp(s.scissor[3], top, bottom);
        }
        scissor = {{left, top}, {unsigned(right - left), unsigned(bottom - top)}};
    }
    bool Matches(const DrawBindings &b) const
    {
        return pipeline == b.pipeline && set == b.set && bias == b.bias && stencil == b.stencil &&
               !std::memcmp(&viewport, &b.viewport, sizeof viewport) &&
               !std::memcmp(&scissor, &b.scissor, sizeof scissor);
    }
    void Bind(VkCommandBuffer command, VkPipelineLayout layout, VkBuffer vertices) const
    {
        VkDeviceSize offset = 0;
        vkCmdBindPipeline(command, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
        vkCmdBindDescriptorSets(command, VK_PIPELINE_BIND_POINT_GRAPHICS, layout, 0, 1, &set, 0, nullptr);
        vkCmdBindVertexBuffers(command, 0, 1, &vertices, &offset);
        vkCmdSetViewport(command, 0, 1, &viewport);
        vkCmdSetScissor(command, 0, 1, &scissor);
        vkCmdSetDepthBias(command, bias, 0, 0);
        vkCmdSetStencilReference(command, VK_STENCIL_FACE_FRONT_AND_BACK, stencil);
    }
};

#ifdef __ANDROID__
// Cache only within a render pass and command buffer. Reset when either changes.
struct DrawCache
{
    unsigned long long writes = 0, skipped = 0;

    void Reset()
    {
        bindings.reset();
        index_valid = false;
    }

    void Bind(VkCommandBuffer command, VkPipelineLayout layout, VkBuffer vertices, const DrawBindings &next)
    {
        const bool all = !bindings || cached_layout != layout;
        if (all)
            index_valid = false;
        VkDeviceSize offset = 0;
        if (Changed(all || bindings->pipeline != next.pipeline))
            vkCmdBindPipeline(command, VK_PIPELINE_BIND_POINT_GRAPHICS, next.pipeline);
        if (Changed(all || bindings->set != next.set))
            vkCmdBindDescriptorSets(command, VK_PIPELINE_BIND_POINT_GRAPHICS, layout, 0, 1, &next.set, 0, nullptr);
        if (Changed(all || cached_vertices != vertices))
            vkCmdBindVertexBuffers(command, 0, 1, &vertices, &offset);
        if (Changed(all || std::memcmp(&bindings->viewport, &next.viewport, sizeof next.viewport)))
            vkCmdSetViewport(command, 0, 1, &next.viewport);
        if (Changed(all || std::memcmp(&bindings->scissor, &next.scissor, sizeof next.scissor)))
            vkCmdSetScissor(command, 0, 1, &next.scissor);
        if (Changed(all || bindings->bias != next.bias))
            vkCmdSetDepthBias(command, next.bias, 0, 0);
        if (Changed(all || bindings->stencil != next.stencil))
            vkCmdSetStencilReference(command, VK_STENCIL_FACE_FRONT_AND_BACK, next.stencil);
        bindings = next;
        cached_layout = layout;
        cached_vertices = vertices;
    }

    void Index(VkCommandBuffer command, VkBuffer index, VkIndexType type)
    {
        if (Changed(!index_valid || cached_index != index || cached_index_type != type))
            vkCmdBindIndexBuffer(command, index, 0, type);
        index_valid = true;
        cached_index = index;
        cached_index_type = type;
    }

private:
    std::optional<DrawBindings> bindings;
    VkPipelineLayout cached_layout = VK_NULL_HANDLE;
    VkBuffer cached_vertices = VK_NULL_HANDLE, cached_index = VK_NULL_HANDLE;
    VkIndexType cached_index_type = VK_INDEX_TYPE_UINT16;
    bool index_valid = false;

    bool Changed(bool changed)
    {
        if (changed) ++writes;
        else ++skipped;
        return changed;
    }
};

// D3DIM breaks clipped geometry into many adjacent tiny fans and lists.
// Join *converted* fixed-function vertices only. They are already owned
// by the renderer; no guest buffer or mutable shader constant is retained.
// Preserve primitive order (including strip winding) for alpha and stencil.
struct TriangleBatch
{
    using Vertex = Fixed::Vertex;
    static constexpr unsigned Limit = 6144, Small = 384;
    std::vector<Vertex> vertices;
    static unsigned Count(VkPrimitiveTopology topology, size_t count)
    {
        if (count < 3 || count > Small) return 0;
        if (topology == VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST) return unsigned(count / 3 * 3);
        if (topology == VK_PRIMITIVE_TOPOLOGY_TRIANGLE_FAN ||
            topology == VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP) return unsigned((count - 2) * 3);
        return 0;
    }
    void Append(VkPrimitiveTopology topology, unsigned n, const std::vector<Vertex> &input,
                const std::vector<unsigned> *indices)
    {
        if (vertices.capacity() < Limit) vertices.reserve(Limit);
        auto at = [&](unsigned i) -> const Vertex & { return input[indices ? (*indices)[i] : i]; };
        if (topology == VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST)
        {
            if (!indices) vertices.insert(vertices.end(), input.begin(), input.begin() + n);
            else for (unsigned i = 0; i < n; ++i) vertices.push_back(at(i));
            return;
        }
        for (unsigned i = 0; i < n / 3; ++i)
        {
            const bool fan = topology == VK_PRIMITIVE_TOPOLOGY_TRIANGLE_FAN;
            vertices.push_back(at(fan ? 0 : i + (i & 1)));
            vertices.push_back(at(fan ? i + 1 : i + 1 - (i & 1)));
            vertices.push_back(at(i + 2));
        }
    }
};
#endif
} // namespace HostVulkan
