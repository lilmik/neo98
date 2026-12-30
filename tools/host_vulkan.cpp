// SPDX-License-Identifier: GPL-2.0-or-later
#include "host_vulkan.h"
#include "../src/render_profile.h"
#include "vulkan_fixed.h"
#include "vulkan_program.h"
#include "vulkan_texture.h"
#include <array>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <memory>
#include <vector>
#include <unordered_map>
#if defined(__ANDROID__) && !defined(VK_USE_PLATFORM_ANDROID_KHR)
#define VK_USE_PLATFORM_ANDROID_KHR
#endif
#include <vulkan/vulkan.h>
#ifndef NEO98_VULKAN_SHADERS_HEADER
#define NEO98_VULKAN_SHADERS_HEADER "../build/generated/vulkan_shaders.h"
#endif
#include NEO98_VULKAN_SHADERS_HEADER
#include "vulkan_present.h"
#include "vulkan_batch.h"
#include "vulkan_depth.h"
#ifdef __ANDROID__
#include <optional>
#include "vulkan_android.h"
#include "vulkan_inputs.h"
#include "vulkan_upload.h"
#include "vulkan_vertex.h"
#endif
namespace HostVulkan
{
namespace
{
using Vertex = Fixed::Vertex;
#ifdef __ANDROID__
// As with the Metal screen pipelines, keep warm driver state across guest
// restarts. No Vulkan objects, shader inputs or guest pointers survive.
// A driver may export only a header or decline to export a cache entirely.
struct WarmPipelines
{
    unsigned vendor = 0, device = 0;
    unsigned char uuid[VK_UUID_SIZE]{};
    std::vector<unsigned char> data;
    bool Matches(const VkPhysicalDeviceProperties &p) const
    {
        return vendor == p.vendorID && device == p.deviceID &&
               !memcmp(uuid, p.pipelineCacheUUID, sizeof uuid);
    }
};
WarmPipelines &WarmCache()
{
    static WarmPipelines saved;
    return saved;
}
#endif
struct Uniforms
{
    unsigned stages[8][4] = {}, args[8][4] = {};
    Fixed::Vec bumps[8], luminance[8], factor, fog_color, fog;
    unsigned tests[4] = {}, flags[4] = {};
    Fixed::Vec w_range;
};
static_assert(sizeof(Uniforms) % 16 == 0);
struct GlideUniforms
{
    unsigned color[4] = {}, alpha[4] = {}, tmu_rgb[2][4] = {}, tmu_alpha[2][4] = {};
    Fixed::Vec tex_scale[2], detail[2], constant_color, constant_other, fog_color;
    unsigned flags[4] = {}, tests[4] = {};
    int depth[4] = {};
    float fog_table[64] = {};
};
static_assert(sizeof(GlideUniforms) == 512);
struct Buffer
{
    VkBuffer buffer = VK_NULL_HANDLE;
    VkDeviceMemory memory = VK_NULL_HANDLE;
    void *mapped = nullptr;
    VkDeviceSize capacity = 0;
};
struct Image
{
    VkImage image = VK_NULL_HANDLE;
    VkImageView view = VK_NULL_HANDLE;
    VkDeviceMemory memory = VK_NULL_HANDLE;
#ifdef __ANDROID__
    // Windows uses sampler2DArray, even for a single texture face. Keep
    // attachment views separate, with/without an opaque alpha override.
    VkImageView arrays[2] = {};
#endif
};
class Vulkan final : public Gpu::Backend
{
    VkInstance instance = VK_NULL_HANDLE;
    VkPhysicalDevice physical = VK_NULL_HANDLE;
    VkDevice device = VK_NULL_HANDLE;
    VkPhysicalDeviceProperties properties = {};
    VkPhysicalDeviceFeatures features = {};
    bool cpu_clip_lists = false;
    VkQueue queue = VK_NULL_HANDLE;
    bool presentation_support = false;
#ifdef __ANDROID__
    std::unique_ptr<Presentation::Android> android;
    VkFormat depth_format = VK_FORMAT_D32_SFLOAT_S8_UINT;
    VkShaderModule raw_vertex = VK_NULL_HANDLE;
    bool raw_enabled = !getenv("NEO98_VULKAN_CONVERT_VERTICES");
    unsigned long long direct_tnl = 0, direct_screen = 0;
    unsigned target_limit = 4096;
    uint64_t next_revision = 0, color_revision = 0;
    unsigned long long present_count = 0, resident_count = 0, ram_count = 0, skipped_count = 0;
    unsigned long long alternate_count = 0;
#else
    static constexpr VkFormat depth_format = VK_FORMAT_D32_SFLOAT_S8_UINT;
    bool buffer_support = false, foreign_support = false;
    std::unique_ptr<Presentation::Desktop> desktop;
    std::unique_ptr<Presentation::Buffers> buffers;
#endif
    unsigned family = 0;
    VkCommandPool pool = VK_NULL_HANDLE;
    VkCommandBuffer command = VK_NULL_HANDLE;
    VkFence fence = VK_NULL_HANDLE;
    VkShaderModule clip_vertex = VK_NULL_HANDLE;
    VkShaderModule vertex = VK_NULL_HANDLE, fragment = VK_NULL_HANDLE;
    VkShaderModule glide_vertex = VK_NULL_HANDLE, glide_fragment = VK_NULL_HANDLE;
    VkShaderModule w_fragment = VK_NULL_HANDLE;
    VkShaderModule flat_vertex = VK_NULL_HANDLE, flat_fragment = VK_NULL_HANDLE,
                   flat_w_fragment = VK_NULL_HANDLE;
    std::map<std::vector<unsigned>, std::pair<VkShaderModule, unsigned>> programs;
    VkDescriptorSetLayout descriptors = VK_NULL_HANDLE;
    VkDescriptorPool descriptor_pool = VK_NULL_HANDLE;
    VkPipelineLayout layout = VK_NULL_HANDLE;
    VkDescriptorSetLayout blit_descriptors = VK_NULL_HANDLE;
    VkPipelineLayout blit_layout = VK_NULL_HANDLE;
    VkPipeline blit_pipeline = VK_NULL_HANDLE;
    static constexpr unsigned BlitLimit = 128;
    const bool blits_enabled = !getenv("NEO98_VULKAN_NO_BLIT");
    unsigned blit_sets = 0;
    VkRenderPass pass = VK_NULL_HANDLE;
    VkFramebuffer framebuffer = VK_NULL_HANDLE;
    VkPipelineCache pipeline_cache = VK_NULL_HANDLE;
    Image color, depth_image;
    Buffer pixels, depth_pixels;
#ifndef __ANDROID__
    Image indexed_image;
    Buffer indexed_upload;
    int indexed_width = 0, indexed_height = 0;
#endif
    struct CachedColor
    {
        Image image;
        Buffer pixels;
        VkFramebuffer framebuffer = VK_NULL_HANDLE;
        Gpu::Surface surface;
        bool invalid = true, initialized = false, dirty = false, staging_current = false;
#ifdef __ANDROID__
        uint64_t revision = 0;
#endif
    } spare;
    std::vector<Buffer> draws, uploads;
    size_t draw_at = 0, upload_at = 0;
    static constexpr unsigned FixedConstants = 70;
    std::map<std::array<unsigned, 29 + FixedConstants>, VkPipeline> pipelines;
    std::map<std::array<unsigned, 9>, VkSampler> samplers;
    std::unordered_map<std::string, VkDescriptorSet> descriptor_sets;
    struct CachedTexture
    {
        Image image;
        Gpu::Surface surface;
        bool current = false;
#ifdef __ANDROID__
        VkFormat format = VK_FORMAT_UNDEFINED;
        std::vector<Upload::Input> inputs;
#endif
    };
#ifdef __ANDROID__
    const bool native_textures = !getenv("NEO98_VULKAN_DECODE_TEXTURES");
    std::unordered_multimap<const unsigned char *, CachedTexture *> texture_users;
    void Untrack(CachedTexture &entry)
    {
        for (const auto &source : entry.inputs) {
            const auto range = texture_users.equal_range(source.bits);
            for (auto i = range.first; i != range.second; ++i)
                if (i->second == &entry) { texture_users.erase(i); break; }
        }
        entry.inputs.clear();
    }
    void Track(CachedTexture &entry, const Gpu::Surface &s)
    {
        Untrack(entry);
        Upload::ForEachInput(s, [&](const Upload::Input &input) {
            entry.inputs.push_back(input);
            texture_users.emplace(input.bits, &entry);
            return true;
        });
    }
#endif
    void InvalidateTextures(const unsigned char *bits)
    {
#ifdef __ANDROID__
        if (!bits) return;
        const auto range = texture_users.equal_range(bits);
        for (auto i = range.first; i != range.second; ++i) i->second->current = false;
#else
        for (auto &t : textures)
            if (t->surface.bits == bits) t->current = false;
#endif
    }
#ifdef __ANDROID__
    const bool native_bc = !getenv("NEO98_VULKAN_DECODE_DXT");
    unsigned long long native_bgra_uploads = 0, native_bc_uploads = 0, decoded_uploads = 0, texture_hits = 0;
    const bool merge_draws = !getenv("NEO98_VULKAN_NO_MERGE");
    const bool reuse_bindings = !getenv("NEO98_VULKAN_REBIND");
    DrawCache draw_cache;
    const bool sample_targets = !getenv("NEO98_VULKAN_NO_TARGET_SAMPLE");
    bool spare_sampled = false;
    VkImageView target_views[8] = {};
    Image snapshots[8];
    size_t snapshot_bytes = 0;
    TriangleBatch triangles;
    std::optional<DrawBindings> batch_bindings;
    unsigned long long merged_draws = 0;
#endif
    std::vector<std::unique_ptr<CachedTexture>> textures;
    struct TextureKey
    {
        unsigned owner, handle;
        const unsigned char *bits;
        bool operator==(const TextureKey &other) const
        { return owner == other.owner && handle == other.handle && bits == other.bits; }
    };
    struct TextureHash
    {
        size_t operator()(const TextureKey &key) const
        { return std::hash<const void *>{}(key.bits) ^ (size_t(key.owner) * size_t(0x9e3779b9u)) ^ key.handle; }
    };
    std::unordered_map<TextureKey, CachedTexture *, TextureHash> texture_lookup;
    std::vector<Image> retired;
    Gpu::Surface bound[8], target, depth;
    bool textured[8] = {};
    int width = 0, height = 0;
    bool active = false, recording = false, failed = false, pending = false, dirty = false, depth_dirty = false,
         has_depth = false;
    bool color_invalid = true, depth_invalid = true;
    // The depth buffer of an OpenGL context lives on the GPU only: its `bits`
    // are a name, not memory (gpu_only_depth). What it holds is kept here
    // while another depth buffer is attached.
    struct KeptDepth { unsigned owner = 0, handle = 0; int width = 0, height = 0; std::vector<unsigned char> values; };
    std::vector<KeptDepth> kept_depths;
    void KeepDepth(const unsigned char *values)
    {
        for (size_t i = 0; i < kept_depths.size(); ++i)
            if (kept_depths[i].owner == depth.owner && kept_depths[i].handle == depth.handle)
                kept_depths.erase(kept_depths.begin() + long(i--));
        kept_depths.push_back({depth.owner, depth.handle, width, height, {values, values + size_t(width) * height * 5}});
    }
    bool RestoreDepth(const Gpu::Surface &z, unsigned char *values)
    {
        for (const auto &kept : kept_depths)
            if (kept.owner == z.owner && kept.handle == z.handle && kept.width == width && kept.height == height)
            {
                memcpy(values, kept.values.data(), kept.values.size());
                return true;
            }
        return false;
    }
    bool color_initialized = false;
    bool staging_current = false;
    char name[320] = {};
    unsigned long long submitted = 0, draw_count = 0, pipeline_count = 0, texture_uploads = 0, readbacks = 0,
                       descriptor_count = 0, blit_count = 0;

    bool Good(VkResult result, const char *operation)
    {
        if (result == VK_SUCCESS)
            return true;
        fprintf(stderr, "Vulkan %s failed: %d\n", operation, result);
        failed = true;
        return false;
    }
    unsigned Memory(unsigned types, VkMemoryPropertyFlags flags)
    {
        VkPhysicalDeviceMemoryProperties p;
        vkGetPhysicalDeviceMemoryProperties(physical, &p);
        for (unsigned i = 0; i < p.memoryTypeCount; ++i)
            if ((types & (1u << i)) && (p.memoryTypes[i].propertyFlags & flags) == flags)
                return i;
        return ~0u;
    }
    void Drop(Buffer &b)
    {
        if (b.mapped)
            vkUnmapMemory(device, b.memory);
        if (b.buffer)
            vkDestroyBuffer(device, b.buffer, nullptr);
        if (b.memory)
            vkFreeMemory(device, b.memory, nullptr);
        b = {};
    }
    void Drop(Image &i)
    {
#ifdef __ANDROID__
        for (auto view : i.arrays)
            if (view) vkDestroyImageView(device, view, nullptr);
#endif
        if (i.view)
            vkDestroyImageView(device, i.view, nullptr);
        if (i.image)
            vkDestroyImage(device, i.image, nullptr);
        if (i.memory)
            vkFreeMemory(device, i.memory, nullptr);
        i = {};
    }
    bool MakeBuffer(Buffer &b, VkDeviceSize bytes, VkBufferUsageFlags usage)
    {
        if (b.capacity >= bytes)
            return true;
        Drop(b);
        const auto capacity = std::max<VkDeviceSize>(bytes, 4096);
        VkBufferCreateInfo info{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
        info.size = capacity;
        info.usage = usage;
        if (!Good(vkCreateBuffer(device, &info, nullptr, &b.buffer), "buffer"))
            return false;
        VkMemoryRequirements needs;
        vkGetBufferMemoryRequirements(device, b.buffer, &needs);
        const auto host = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
        // Readback is scanned by the CPU. Uncached coherent memory makes those
        // reads much more expensive on discrete GPUs and AMD integrated GPUs.
        unsigned type = Memory(needs.memoryTypeBits, host | VK_MEMORY_PROPERTY_HOST_CACHED_BIT);
        if (type == ~0u)
            type = Memory(needs.memoryTypeBits, host);
        if (type == ~0u)
            return Good(VK_ERROR_FEATURE_NOT_PRESENT, "host-coherent buffer memory");
        VkMemoryAllocateInfo allocation{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
        allocation.allocationSize = needs.size;
        allocation.memoryTypeIndex = type;
        if (!Good(vkAllocateMemory(device, &allocation, nullptr, &b.memory), "buffer memory") ||
            !Good(vkBindBufferMemory(device, b.buffer, b.memory, 0), "buffer bind") ||
            !Good(vkMapMemory(device, b.memory, 0, VK_WHOLE_SIZE, 0, &b.mapped), "buffer map")) return false;
        b.capacity = capacity;
        return true;
    }
    Buffer *Acquire(std::vector<Buffer> &list, size_t &at, VkDeviceSize bytes, VkBufferUsageFlags usage)
    {
        if (&list == &uploads)
            usage |= VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT;
        if (&list == &draws)
            usage |= VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_INDEX_BUFFER_BIT;
        if (at == list.size())
            list.emplace_back();
        auto &b = list[at++];
        return MakeBuffer(b, bytes, usage) ? &b : nullptr;
    }
    bool MakeImage(Image &out, int w, int h, VkFormat format, VkImageUsageFlags usage,
                   VkImageAspectFlags aspect, unsigned layers = 1, unsigned levels = 1, bool array = false,
                   unsigned volume_depth = 0, bool optional = false)
    {
        auto check = [&](VkResult result, const char *operation)
        { return optional ? result == VK_SUCCESS : Good(result, operation); };
        VkImageCreateInfo info{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
        info.imageType = volume_depth ? VK_IMAGE_TYPE_3D : VK_IMAGE_TYPE_2D;
        info.format = format;
        info.extent = {unsigned(w), unsigned(h), volume_depth ? volume_depth : 1};
        info.arrayLayers = layers;
        info.mipLevels = levels;
        info.samples = VK_SAMPLE_COUNT_1_BIT;
        info.tiling = VK_IMAGE_TILING_OPTIMAL;
        info.usage = usage;
        if (!check(vkCreateImage(device, &info, nullptr, &out.image), "image"))
            return false;
        VkMemoryRequirements needs;
        vkGetImageMemoryRequirements(device, out.image, &needs);
        unsigned type = Memory(needs.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
        if (type == ~0u)
            return check(VK_ERROR_FEATURE_NOT_PRESENT, "device-local image memory");
        VkMemoryAllocateInfo allocation{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
        allocation.allocationSize = needs.size;
        allocation.memoryTypeIndex = type;
        if (!check(vkAllocateMemory(device, &allocation, nullptr, &out.memory), "image memory") ||
            !check(vkBindImageMemory(device, out.image, out.memory, 0), "image bind"))
            return false;
        VkImageViewCreateInfo view{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        view.image = out.image;
        view.viewType = volume_depth ? VK_IMAGE_VIEW_TYPE_3D
                        : array      ? VK_IMAGE_VIEW_TYPE_2D_ARRAY
                                     : VK_IMAGE_VIEW_TYPE_2D;
        view.format = format;
        view.subresourceRange = {aspect, 0, levels, 0, layers};
        return check(vkCreateImageView(device, &view, nullptr, &out.view), "image view");
    }
    void Barrier(const Image &i, VkImageLayout old, VkImageLayout next, VkImageAspectFlags aspect,
                 unsigned layers = 1, unsigned levels = 1)
    {
        VkImageMemoryBarrier b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
        b.oldLayout = old;
        b.newLayout = next;
        b.srcAccessMask =
            old == VK_IMAGE_LAYOUT_UNDEFINED ? 0 : VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
        b.dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
        b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        b.image = i.image;
        b.subresourceRange = {aspect, 0, levels, 0, layers};
        vkCmdPipelineBarrier(command, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
                             0, 0, nullptr, 0, nullptr, 1, &b);
    }
    bool Wait()
    {
        RenderProfile::Scope profile(RenderProfile::GpuWait);
        Submit();
        if (!pending)
            return !failed;
        if (!Good(vkWaitForFences(device, 1, &fence, VK_TRUE, UINT64_MAX), "fence wait"))
            return false;
        pending = false;
        return true;
    }
    void DownloadColor()
    {
        RenderProfile::Scope profile(RenderProfile::GpuReadback);
        Submit(true);
        if (!dirty || !target.bits || !Wait())
            return;
        if (!staging_current)
        {
            if (!StartCommand()) return;
            CopyColorToHost();
            if (!FinishCommand() || !Wait()) return;
            staging_current = true;
        }
        unsigned stride = (target.bit_count + 7) / 8;
        const auto *input = static_cast<unsigned char *>(pixels.mapped);
        if (stride == 2 && target.b_mask == 0x1f && !target.a_mask &&
            ((target.r_mask == 0xf800 && target.g_mask == 0x7e0) ||
             (target.r_mask == 0x7c00 && target.g_mask == 0x3e0)))
        {
            if (target.r_mask == 0xf800)
                Texture::Encode16<6>(input, target);
            else
                Texture::Encode16<5>(input, target);
            dirty = false;
            ++readbacks;
            return;
        }
        if (Texture::PlainBGRA(target))
        {
            Texture::SwapRB32(input, width * 4, target.bits, target.pitch, width, height, target.a_mask != 0, 0);
            dirty = false;
            ++readbacks;
            return;
        }
        if ((stride == 3 || stride == 4) && target.r_mask == 0xff0000 && target.g_mask == 0xff00 &&
            target.b_mask == 0xff && (!target.a_mask || target.a_mask == 0xff000000))
        {
            for (int y = 0; y < height; ++y)
                for (int x = 0; x < width; ++x)
                {
                    const auto *p = input + (size_t(y) * width + x) * 4;
                    auto *q = target.bits + y * target.pitch + x * stride;
                    q[0] = p[2];
                    q[1] = p[1];
                    q[2] = p[0];
                    if (stride == 4)
                        q[3] = target.a_mask ? p[3] : 0;
                }
            dirty = false;
            ++readbacks;
            return;
        }
        auto pack = [](unsigned c, unsigned m) -> unsigned
        {
            if (!m)
                return 0;
            unsigned shift = __builtin_ctz(m), max = m >> shift;
            return unsigned((uint64_t(c) * max + 127) / 255) << shift;
        };
        for (int y = 0; y < height; ++y)
            for (int x = 0; x < width; ++x)
            {
                const auto *p = input + (size_t(y) * width + x) * 4;
                unsigned v = pack(p[0], target.r_mask) | pack(p[1], target.g_mask) |
                             pack(p[2], target.b_mask) | pack(p[3], target.a_mask);
                memcpy(target.bits + y * target.pitch + x * stride, &v, stride);
            }
        dirty = false;
        ++readbacks;
    }
    void DownloadDepth()
    {
        Submit();
        if (!depth_dirty || !depth.bits || !Wait())
            return;
        // Most frames only need color on the CPU. Keep depth tiled on the
        // GPU until a Z lock, surface change or saved state reads it.
        if (!StartCommand())
            return;
        Barrier(depth_image, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
                VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT);
        VkBufferImageCopy copy = {};
        copy.imageSubresource = {VK_IMAGE_ASPECT_DEPTH_BIT, 0, 0, 1};
        copy.imageExtent = {unsigned(width), unsigned(height), 1};
        vkCmdCopyImageToBuffer(command, depth_image.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                               depth_pixels.buffer, 1, &copy);
        copy.imageSubresource.aspectMask = VK_IMAGE_ASPECT_STENCIL_BIT;
        copy.bufferOffset = VkDeviceSize(width) * height * 4;
        vkCmdCopyImageToBuffer(command, depth_image.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                               depth_pixels.buffer, 1, &copy);
        Barrier(depth_image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
                VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT);
        HostReadBarrier();
        if (!FinishCommand() || !Wait())
            return;
        if (depth.gpu_only_depth)
        {
            KeepDepth(static_cast<unsigned char *>(depth_pixels.mapped));
            depth_dirty = false;
            return;
        }
        const unsigned zb = depth.z_bits ? depth.z_bits : depth.bit_count, bytes = (depth.bit_count + 7) / 8;
        const uint64_t mask = zb == 32 ? 0xffffffffull : (1ull << zb) - 1;
        auto *values = static_cast<float *>(depth_pixels.mapped);
        const auto *stencil = static_cast<unsigned char *>(depth_pixels.mapped) + size_t(width) * height * 4;
        for (int y = 0; y < height; ++y)
            for (int x = 0; x < width; ++x)
            {
                const auto offset = size_t(y) * width + x;
                unsigned value = depth_format == VK_FORMAT_D24_UNORM_S8_UINT ?
                    Depth::From24(static_cast<const uint32_t *>(depth_pixels.mapped)[offset], mask) :
                    unsigned(std::clamp(values[offset], 0.0f, 1.0f) * double(mask) + 0.5);
                if (depth.stencil_bits)
                    value |= unsigned(stencil[offset]) << zb;
                memcpy(depth.bits + y * depth.pitch + x * bytes, &value, bytes);
            }
        depth_dirty = false;
    }
    void DropSpare()
    {
        if (spare.framebuffer)
            vkDestroyFramebuffer(device, spare.framebuffer, nullptr);
        Drop(spare.image);
        Drop(spare.pixels);
        spare = {};
    }
    void SwapColor()
    {
        std::swap(color, spare.image);
        std::swap(pixels, spare.pixels);
        std::swap(framebuffer, spare.framebuffer);
        std::swap(target, spare.surface);
        std::swap(color_invalid, spare.invalid);
        std::swap(color_initialized, spare.initialized);
        std::swap(dirty, spare.dirty);
        std::swap(staging_current, spare.staging_current);
#ifdef __ANDROID__
        std::swap(color_revision, spare.revision);
#endif
    }
    bool SelectColor(const Gpu::Surface &surface)
    {
        auto same = [&](const Gpu::Surface &s) {
            return s.bits == surface.bits && s.owner == surface.owner && s.handle == surface.handle;
        };
        if (same(target))
            return true;
        Submit();
        if (!Wait())
            return false;
        if (!same(spare.surface))
        {
            // Eviction must not discard bytes that a later Lock may read.
            SwapColor();
            DownloadColor();
            SwapColor();
            DropSpare();
        }
        SwapColor();
        return color.image || MakeColor(width, height);
    }
    void DropTarget()
    {
        DownloadColor();
        SwapColor();
        DownloadColor();
        SwapColor();
        Wait();
        DropSpare();
#ifdef __ANDROID__
        for (auto &image : snapshots) Drop(image);
        snapshot_bytes = 0;
#endif
        if (framebuffer)
            vkDestroyFramebuffer(device, framebuffer, nullptr);
        framebuffer = VK_NULL_HANDLE;
        Drop(color);
        Drop(depth_image);
        Drop(pixels);
        Drop(depth_pixels);
        width = height = 0;
        color_initialized = false;
    }
    bool MakeColor(int w, int h)
    {
        if (!MakeImage(color, w, h, VK_FORMAT_R8G8B8A8_UNORM,
                       VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT |
                           VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
                       VK_IMAGE_ASPECT_COLOR_BIT))
            return false;
        VkImageView attachments[] = {color.view, depth_image.view};
        VkFramebufferCreateInfo fb{VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO};
        fb.renderPass = pass;
        fb.attachmentCount = 2;
        fb.pAttachments = attachments;
        fb.width = w;
        fb.height = h;
        fb.layers = 1;
        if (!Good(vkCreateFramebuffer(device, &fb, nullptr, &framebuffer), "framebuffer") ||
            !MakeBuffer(pixels, VkDeviceSize(w) * h * 4,
                        VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT))
            return false;
        color_initialized = false;
        return true;
    }
    bool MakeTarget(int w, int h)
    {
        DropTarget();
        if (!MakeImage(depth_image, w, h, depth_format,
                       VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT |
                           VK_IMAGE_USAGE_TRANSFER_DST_BIT,
                       VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT) ||
            !MakeColor(w, h) ||
            !MakeBuffer(depth_pixels, VkDeviceSize(w) * h * 8,
                        VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT))
            return false;
        width = w;
        height = h;
        return true;
    }
    void RenderPass()
    {
#ifdef __ANDROID__
        // Also covers pass restarts after copies, uploads and snapshots.
        draw_cache.Reset();
#endif
        VkRenderPassBeginInfo render{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
        render.renderPass = pass;
        render.framebuffer = framebuffer;
        render.renderArea.extent = {unsigned(width), unsigned(height)};
        vkCmdBeginRenderPass(command, &render, VK_SUBPASS_CONTENTS_INLINE);
    }
    void BindDraw(const DrawBindings &bindings, VkBuffer vertices)
    {
#ifdef __ANDROID__
        if (!reuse_bindings) draw_cache.Reset();
        draw_cache.Bind(command, layout, vertices, bindings);
#else
        bindings.Bind(command, layout, vertices);
#endif
    }
    void BindIndex(VkBuffer index, VkIndexType type)
    {
#ifdef __ANDROID__
        draw_cache.Index(command, index, type);
#else
        vkCmdBindIndexBuffer(command, index, 0, type);
#endif
    }
    bool BeginBuffer(VkCommandBuffer buffer, VkFence done)
    {
        if (!Good(vkResetCommandBuffer(buffer, 0), "command reset") ||
            !Good(vkResetFences(device, 1, &done), "fence reset"))
            return false;
        VkCommandBufferBeginInfo info{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
        info.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        return Good(vkBeginCommandBuffer(buffer, &info), "command begin");
    }
    bool StartCommand() { return Wait() && BeginBuffer(command, fence); }
    static VkCompareOp Compare(unsigned op)
    {
        return op >= 1 && op <= 8 ? VkCompareOp(op - 1) : VK_COMPARE_OP_ALWAYS;
    }
    static VkStencilOp Stencil(unsigned op)
    {
        static const VkStencilOp ops[] = {VK_STENCIL_OP_KEEP,
                                          VK_STENCIL_OP_KEEP,
                                          VK_STENCIL_OP_ZERO,
                                          VK_STENCIL_OP_REPLACE,
                                          VK_STENCIL_OP_INCREMENT_AND_CLAMP,
                                          VK_STENCIL_OP_DECREMENT_AND_CLAMP,
                                          VK_STENCIL_OP_INVERT,
                                          VK_STENCIL_OP_INCREMENT_AND_WRAP,
                                          VK_STENCIL_OP_DECREMENT_AND_WRAP};
        return op < 9 ? ops[op] : VK_STENCIL_OP_KEEP;
    }
    static VkBlendFactor Blend(unsigned op, bool alpha = false)
    {
        static const VkBlendFactor ops[] = {VK_BLEND_FACTOR_ONE,
                                            VK_BLEND_FACTOR_ZERO,
                                            VK_BLEND_FACTOR_ONE,
                                            VK_BLEND_FACTOR_SRC_COLOR,
                                            VK_BLEND_FACTOR_ONE_MINUS_SRC_COLOR,
                                            VK_BLEND_FACTOR_SRC_ALPHA,
                                            VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA,
                                            VK_BLEND_FACTOR_DST_ALPHA,
                                            VK_BLEND_FACTOR_ONE_MINUS_DST_ALPHA,
                                            VK_BLEND_FACTOR_DST_COLOR,
                                            VK_BLEND_FACTOR_ONE_MINUS_DST_COLOR,
                                            VK_BLEND_FACTOR_SRC_ALPHA_SATURATE,
                                            VK_BLEND_FACTOR_SRC_ALPHA,
                                            VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA};
        VkBlendFactor r = op < 14 ? ops[op] : VK_BLEND_FACTOR_ONE;
        if (alpha)
        {
            if (r == VK_BLEND_FACTOR_SRC_COLOR)
                r = VK_BLEND_FACTOR_SRC_ALPHA;
            if (r == VK_BLEND_FACTOR_ONE_MINUS_SRC_COLOR)
                r = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
            if (r == VK_BLEND_FACTOR_DST_COLOR)
                r = VK_BLEND_FACTOR_DST_ALPHA;
            if (r == VK_BLEND_FACTOR_ONE_MINUS_DST_COLOR)
                r = VK_BLEND_FACTOR_ONE_MINUS_DST_ALPHA;
        }
        return r;
    }
    VkShaderModule ShaderModule(const Gpu::Shader &shader, bool pixel, bool wbuffer, bool flat, unsigned &id)
    {
        id = 0;
        if (!shader.tokens || shader.count < 2 || shader.count > 65536)
            return VK_NULL_HANDLE;
        std::vector<unsigned> key(shader.tokens, shader.tokens + shader.count);
        key.push_back(pixel);
        key.push_back(wbuffer);
        key.push_back(flat);
        auto found = programs.find(key);
        if (found != programs.end())
        {
            id = found->second.second;
            return found->second.first;
        }
        std::string source, error;
        std::vector<unsigned> words;
        VkShaderModule module = VK_NULL_HANDLE;
        if (Program::Translate(shader.tokens, shader.count, pixel, wbuffer, source, error, flat,
                               !features.shaderClipDistance) &&
            Program::Compile(source, pixel, words, error))
        {
            VkShaderModuleCreateInfo info{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
            info.codeSize = words.size() * 4;
            info.pCode = words.data();
            Good(vkCreateShaderModule(device, &info, nullptr, &module), "D3D shader module");
        }
        else
            fprintf(stderr, "Vulkan D3D shader: %s\n", error.c_str());
        id = unsigned(programs.size()) + 1;
        programs.emplace(std::move(key), std::make_pair(module, id));
        return module;
    }
    VkPipeline Pipeline(VkPrimitiveTopology topology, const Gpu::State &state, bool glide = false,
                        bool packed = false, [[maybe_unused]] const Gpu::Draw *raw = nullptr)
    {
        std::array<unsigned, 29 + FixedConstants> key = {unsigned(topology), unsigned(has_depth)};
        key[24] = glide;
        const bool flat = state.render[9] == 1;
        key[27] = flat;
        key[28 + FixedConstants] = packed;
        VkShaderModule vs = glide ? glide_vertex : packed ? clip_vertex : flat ? flat_vertex : vertex;
#ifdef __ANDROID__
        if (raw)
        {
            // The direct fixed-function path never binds guest shader tokens.
            // Reuse their otherwise empty key slots for the input layout.
            key[28 + FixedConstants] = 2;
            key[25] = raw->fvf;
            key[26] = raw->stride;
            vs = raw_vertex;
        }
#endif
        VkShaderModule ps = glide                  ? glide_fragment
                            : state.render[7] == 2 ? (flat ? flat_w_fragment : w_fragment)
                                                   : (flat ? flat_fragment : fragment);
        if (!glide && state.vertex_shader.tokens)
            vs = ShaderModule(state.vertex_shader, false, false, flat, key[25]);
        if (!glide && state.pixel_shader.tokens)
            ps = ShaderModule(state.pixel_shader, true, state.render[7] == 2, flat, key[26]);
        if (!vs || !ps)
            return VK_NULL_HANDLE;
        constexpr unsigned states[] = {7,  8,  14, 19, 20, 22,  23,  27,  47,  52,  53,
                                       54, 55, 56, 58, 59, 168, 171, 206, 207, 208, 209};
        for (unsigned i = 0; i < std::size(states); ++i)
        {
            const auto id = states[i];
            auto value = state.render[id];
#ifdef __ANDROID__
            // Like Metal, opaque draws share a pipeline even if a game sets
            // new blend factors. Only bias enable is static, bias is dynamic.
            if (!state.render[27] && (id == 19 || id == 20 || id == 171 || (id >= 206 && id <= 209)))
                value = 0;
            if (id == 47) value = value != 0;
#endif
            key[i + 2] = value;
        }
        auto *fixed = key.data() + 28;
        const bool specialize = !glide && !state.pixel_shader.tokens;
        if (specialize)
        {
            for (unsigned i = 0; i < 8 && state.stage[i][1] > 1; ++i)
            {
                ++fixed[0];
                const auto *s = state.stage[i];
                const Gpu::StageOperation color(state, i, false, textured[i]), alpha(state, i, true, textured[i]);
                fixed[1 + i * 4] = color.op; fixed[2 + i * 4] = alpha.op;
                fixed[3 + i * 4] = textured[i] ? (bound[i].slices > 0 ? 3 : bound[i].faces ? 2 : 1) : 0;
                if (textured[i] && bound[i].color_key && state.render[41]) fixed[3 + i * 4] |= 256;
                fixed[4 + i * 4] = (s[24] & 256) ? s[24] & 255 : 0;
                fixed[33 + i * 4] = color.arg1; fixed[34 + i * 4] = color.arg2;
                fixed[35 + i * 4] = alpha.arg1; fixed[36 + i * 4] = alpha.arg2;
            }
            fixed[65] = state.render[15]; fixed[66] = state.render[25];
            fixed[67] = state.render[29]; fixed[68] = state.render[28]; fixed[69] = state.render[35];
        }
        auto found = pipelines.find(key);
        if (found != pipelines.end())
            return found->second;
        VkPipelineShaderStageCreateInfo stages[2] = {};
        for (auto &s : stages)
        {
            s.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
            s.pName = "main";
        }
        stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
        stages[0].module = vs;
        stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
        stages[1].module = ps;
        VkSpecializationMapEntry constants[FixedConstants];
        for (unsigned i = 0; i < FixedConstants; ++i) constants[i] = {i, i * 4, 4};
        VkSpecializationInfo specialization{FixedConstants, constants, FixedConstants * 4, fixed};
        if (specialize) stages[1].pSpecializationInfo = &specialization;
        VkVertexInputBindingDescription binding{0, sizeof(Vertex), VK_VERTEX_INPUT_RATE_VERTEX};
        VkVertexInputAttributeDescription attrs[16] = {
            {0, 0, VK_FORMAT_R32G32B32A32_SFLOAT, unsigned(offsetof(Vertex, position))},
            {1, 0, VK_FORMAT_R32G32B32A32_SFLOAT, unsigned(offsetof(Vertex, color))},
            {2, 0, VK_FORMAT_R32G32B32A32_SFLOAT, unsigned(offsetof(Vertex, specular))}};
        for (unsigned i = 0; i < 8; ++i)
            attrs[3 + i] = {3 + i, 0, VK_FORMAT_R32G32B32A32_SFLOAT,
                            unsigned(offsetof(Vertex, tex) + i * 16)};
        attrs[11] = {11, 0, VK_FORMAT_R32G32_SFLOAT, unsigned(offsetof(Vertex, depth))};
        attrs[12] = {12, 0, VK_FORMAT_R32G32B32A32_SFLOAT, unsigned(offsetof(Vertex, clip))};
        attrs[13] = {13, 0, VK_FORMAT_R32G32_SFLOAT, unsigned(offsetof(Vertex, clip) + 16)};
        const bool programmable_vertex = !glide && state.vertex_shader.tokens;
        if (programmable_vertex)
        {
            binding.stride = 256;
            for (unsigned i = 0; i < 16; ++i)
                attrs[i] = {i, 0, VK_FORMAT_R32G32B32A32_SFLOAT, i * 16};
        }
        if (packed)
        {
            binding.stride = 56;
            attrs[0] = {0,0,VK_FORMAT_R32G32B32A32_SFLOAT,0};
            attrs[1] = {1,0,VK_FORMAT_R8G8B8A8_UNORM,16};
            attrs[2] = {2,0,VK_FORMAT_R8G8B8A8_UNORM,20};
            attrs[3] = {3,0,VK_FORMAT_R32G32B32A32_SFLOAT,24};
            attrs[4] = {4,0,VK_FORMAT_R32G32B32A32_SFLOAT,40};
        }
        VkPipelineVertexInputStateCreateInfo input{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
        input.vertexBindingDescriptionCount = 1;
        input.pVertexBindingDescriptions = &binding;
        input.vertexAttributeDescriptionCount = packed ? 5 : programmable_vertex ? 16 : 14;
#ifdef __ANDROID__
        if (raw && !Raw::Layout(*raw, binding, attrs, input.vertexAttributeDescriptionCount))
            return VK_NULL_HANDLE;
#endif
        input.pVertexAttributeDescriptions = attrs;
        VkPipelineInputAssemblyStateCreateInfo assembly{
            VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
        assembly.topology = topology;
        VkPipelineViewportStateCreateInfo viewport{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
        viewport.viewportCount = viewport.scissorCount = 1;
        VkPipelineRasterizationStateCreateInfo raster{
            VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
        raster.lineWidth = 1;
        raster.polygonMode = features.fillModeNonSolid && state.render[8] == 1   ? VK_POLYGON_MODE_POINT
                             : features.fillModeNonSolid && state.render[8] == 2 ? VK_POLYGON_MODE_LINE
                                                                                 : VK_POLYGON_MODE_FILL;
        raster.frontFace = VK_FRONT_FACE_CLOCKWISE;
        raster.cullMode = state.render[22] == 2   ? VK_CULL_MODE_FRONT_BIT
                          : state.render[22] == 3 ? VK_CULL_MODE_BACK_BIT
                                                  : VK_CULL_MODE_NONE;
        raster.depthBiasEnable = state.render[47] != 0;
        VkPipelineMultisampleStateCreateInfo samples{
            VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
        samples.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
        VkPipelineColorBlendAttachmentState attachment = {};
        attachment.colorWriteMask = state.render[168] & 15;
        attachment.blendEnable = state.render[27] != 0;
        attachment.srcColorBlendFactor = Blend(state.render[19]);
        attachment.dstColorBlendFactor = state.render[19] == 12   ? VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA
                                         : state.render[19] == 13 ? VK_BLEND_FACTOR_SRC_ALPHA
                                                                  : Blend(state.render[20]);
        attachment.srcAlphaBlendFactor =
            Blend(state.render[206] ? state.render[207] : state.render[19], true);
        attachment.dstAlphaBlendFactor =
            Blend(state.render[206] ? state.render[208] : state.render[20], true);
        if (state.render[19] == 12)
            attachment.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
        if (state.render[19] == 13)
            attachment.dstAlphaBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA;
        auto blendop = [](unsigned v) { return v >= 1 && v <= 5 ? VkBlendOp(v - 1) : VK_BLEND_OP_ADD; };
        attachment.colorBlendOp = blendop(state.render[171]);
        attachment.alphaBlendOp = blendop(state.render[206] ? state.render[209] : state.render[171]);
        VkPipelineColorBlendStateCreateInfo blend{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
        blend.attachmentCount = 1;
        blend.pAttachments = &attachment;
        VkPipelineDepthStencilStateCreateInfo z{VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
        z.depthTestEnable = has_depth && state.render[7];
        z.depthWriteEnable = has_depth && state.render[14];
        z.depthCompareOp = Compare(state.render[23]);
        z.stencilTestEnable = has_depth && depth.stencil_bits && state.render[52];
        z.front = {Stencil(state.render[53]),
                   Stencil(state.render[55]),
                   Stencil(state.render[54]),
                   Compare(state.render[56]),
                   state.render[58],
                   state.render[59],
                   0};
        z.back = z.front;
        VkDynamicState dyns[] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR,
                                 VK_DYNAMIC_STATE_DEPTH_BIAS, VK_DYNAMIC_STATE_STENCIL_REFERENCE};
        VkPipelineDynamicStateCreateInfo dyn{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
        dyn.dynamicStateCount = 4;
        dyn.pDynamicStates = dyns;
        VkGraphicsPipelineCreateInfo info{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
        info.stageCount = 2;
        info.pStages = stages;
        info.pVertexInputState = &input;
        info.pInputAssemblyState = &assembly;
        info.pViewportState = &viewport;
        info.pRasterizationState = &raster;
        info.pMultisampleState = &samples;
        info.pColorBlendState = &blend;
        info.pDepthStencilState = &z;
        info.pDynamicState = &dyn;
        info.layout = layout;
        info.renderPass = pass;
        VkPipeline result = VK_NULL_HANDLE;
        const VkResult built = vkCreateGraphicsPipelines(device, pipeline_cache, 1, &info, nullptr, &result);
#ifdef __ANDROID__
        if (raw && built != VK_SUCCESS)
        {
            raw_enabled = false;
            return VK_NULL_HANDLE;
        }
#endif
        if (!Good(built, "pipeline"))
            return VK_NULL_HANDLE;
        pipelines.emplace(key, result);
        ++pipeline_count;
        return result;
    }
    VkSampler Sampler(const Gpu::State &state, unsigned stage)
    {
        const auto *s = state.stage[stage];
        std::array<unsigned, 9> key = {s[13] ? s[13] : s[12],
                                       s[14] ? s[14] : s[12],
                                       s[16],
                                       s[17],
                                       s[18],
                                       s[21],
                                       s[25] ? s[25] : s[12],
                                       s[19],
                                       s[20]};
        auto found = samplers.find(key);
        if (found != samplers.end())
            return found->second;
        auto address = [](unsigned a)
        {
            return a == 2   ? VK_SAMPLER_ADDRESS_MODE_MIRRORED_REPEAT
                   : a == 3 ? VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE
                   : a == 4 ? VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER
                            : VK_SAMPLER_ADDRESS_MODE_REPEAT;
        };
        VkSamplerCreateInfo info{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
        info.magFilter = key[2] >= 2 ? VK_FILTER_LINEAR : VK_FILTER_NEAREST;
        info.minFilter = key[3] >= 2 ? VK_FILTER_LINEAR : VK_FILTER_NEAREST;
        info.mipmapMode = key[4] == 3 ? VK_SAMPLER_MIPMAP_MODE_LINEAR : VK_SAMPLER_MIPMAP_MODE_NEAREST;
        info.maxLod = key[4] >= 2 ? 12.0f : 0.0f;
        info.addressModeU = address(key[0]);
        info.addressModeV = address(key[1]);
        info.addressModeW = address(key[6]);
        info.mipLodBias = std::clamp(Fixed::Float(key[7]), -properties.limits.maxSamplerLodBias,
                                     properties.limits.maxSamplerLodBias);
        info.minLod = std::min(float(key[8]), info.maxLod);
        info.anisotropyEnable = features.samplerAnisotropy && (key[3] == 3 || key[2] == 5);
        info.maxAnisotropy =
            std::clamp(float(key[5] ? key[5] : 1), 1.0f, properties.limits.maxSamplerAnisotropy);
        VkSampler result = VK_NULL_HANDLE;
        if (!Good(vkCreateSampler(device, &info, nullptr, &result), "sampler"))
            return VK_NULL_HANDLE;
        samplers.emplace(key, result);
        return result;
    }
#ifdef __ANDROID__
    bool NativeTextureSupported(const Gpu::Surface &s, VkFormat format, unsigned layers, unsigned levels)
    {
        if (format == VK_FORMAT_UNDEFINED ||
            (format != VK_FORMAT_B8G8R8A8_UNORM && (!native_bc || !features.textureCompressionBC)))
            return false;
        VkFormatProperties formats{};
        vkGetPhysicalDeviceFormatProperties(physical, format, &formats);
        const auto required = VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT | VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT;
        if ((formats.optimalTilingFeatures & required) != required)
            return false;
        VkImageFormatProperties limits{};
        return vkGetPhysicalDeviceImageFormatProperties(physical, format,
                    s.slices > 0 ? VK_IMAGE_TYPE_3D : VK_IMAGE_TYPE_2D, VK_IMAGE_TILING_OPTIMAL,
                    VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT, 0, &limits) == VK_SUCCESS &&
               unsigned(s.width) <= limits.maxExtent.width && unsigned(s.height) <= limits.maxExtent.height &&
               unsigned(std::max(s.slices, 1)) <= limits.maxExtent.depth && levels <= limits.maxMipLevels &&
               layers <= limits.maxArrayLayers && (limits.sampleCounts & VK_SAMPLE_COUNT_1_BIT);
    }
#endif
    CachedTexture *TextureImage(const Gpu::Surface &given)
    {
        RenderProfile::Scope profile(RenderProfile::GpuTextures);
        const bool volume = given.slices > 0;
        if (given.width <= 0 || given.height <= 0 || given.width > 4096 || given.height > 4096 ||
            given.slices < 0 ||
            (volume && (given.faces || unsigned(std::max({given.width, given.height, given.slices})) >
                                           properties.limits.maxImageDimension3D)))
            return nullptr;
        const unsigned layers = given.faces ? 6 : 1, levels = given.level_count + 1;
        unsigned maximum_levels = 1;
        for (unsigned size = unsigned(std::max({given.width, given.height, given.slices})); size > 1;
             size >>= 1)
            ++maximum_levels;
        if (levels > maximum_levels || given.level_count > Gpu::Surface::MaxLevels)
            return nullptr;
        const TextureKey key{given.owner, given.handle, given.bits};
        auto found = texture_lookup.find(key);
        CachedTexture *entry = found == texture_lookup.end() ? nullptr : found->second;
        if (!entry)
        {
            textures.push_back(std::make_unique<CachedTexture>());
            entry = textures.back().get();
            texture_lookup.emplace(key, entry);
        }
        bool fresh = !entry->image.image || entry->surface.width != given.width ||
                     entry->surface.height != given.height || entry->surface.slices != given.slices ||
                     entry->surface.level_count != given.level_count ||
                     bool(entry->surface.faces) != bool(given.faces);
        if (!fresh && entry->current && entry->surface.generation == given.generation &&
            entry->surface.color_key == given.color_key && entry->surface.key_low == given.key_low &&
            entry->surface.key_high == given.key_high
#ifdef __ANDROID__
            && entry->surface.fourcc == given.fourcc && entry->surface.bit_count == given.bit_count &&
            entry->surface.r_mask == given.r_mask && entry->surface.g_mask == given.g_mask &&
            entry->surface.b_mask == given.b_mask && entry->surface.a_mask == given.a_mask &&
            entry->surface.bump == given.bump && entry->surface.bump_luminance == given.bump_luminance &&
            entry->surface.indexed == given.indexed && entry->surface.palette == given.palette &&
            entry->surface.palette_alpha == given.palette_alpha && entry->surface.pitch == given.pitch &&
            Upload::SameInputs(entry->inputs, given)
#endif
            )
        {
#ifdef __ANDROID__
            ++texture_hits;
#endif
            return entry;
        }
        VkFormat format = VK_FORMAT_R8G8B8A8_UNORM;
        bool native = false;
#ifdef __ANDROID__
        std::vector<Upload::Region> regions;
        const VkFormat candidate = Upload::Format(given);
        if (native_textures && NativeTextureSupported(given, candidate, layers, levels) &&
            Upload::MakePlan(given, candidate, layers, levels, regions))
        {
            format = candidate;
            native = true;
        }
#endif
        std::vector<std::vector<unsigned char>> decoded;
        auto decode = [&]() {
            decoded.resize(layers * levels);
            for (unsigned layer = 0; layer < layers; ++layer)
                for (unsigned level = 0; level < levels; ++level)
                {
                    Gpu::Surface source = given.faces ? given.faces[layer] : given;
                    if (source.level_count + 1 < levels)
                        return false;
                    if (level)
                    {
                        const auto &l = source.levels[level - 1];
                        source.bits = l.bits;
                        source.width = l.width;
                        source.height = l.height;
                        source.pitch = l.pitch;
                        source.slices = l.slices;
                    }
                    if (source.width != std::max(given.width >> level, 1) ||
                        source.height != std::max(given.height >> level, 1) ||
                        (volume && source.slices != std::max(given.slices >> level, 1)) ||
                        !Texture::DecodeVolume(source, decoded[layer * levels + level]))
                        return false;
                }
            return true;
        };
        if (!native && !decode()) return nullptr;
        const auto usage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
#ifdef __ANDROID__
        const bool geometry_changed = fresh;
        fresh |= entry->format != format;
        Image native_image;
        if (fresh && native && !MakeImage(native_image, given.width, given.height, format, usage,
                    VK_IMAGE_ASPECT_COLOR_BIT, layers, levels, true, volume ? unsigned(given.slices) : 0, true))
        {
            Drop(native_image);
            native = false;
            format = VK_FORMAT_R8G8B8A8_UNORM;
            fresh = geometry_changed || entry->format != format;
            if (!decode()) return nullptr;
        }
#endif
        if (fresh)
        {
            if (entry->image.image)
            {
                retired.push_back(entry->image);
                entry->image = {};
            }
#ifdef __ANDROID__
            if (native)
                entry->image = native_image;
            else
#endif
            if (!MakeImage(entry->image, given.width, given.height, format, usage,
                           VK_IMAGE_ASPECT_COLOR_BIT, layers, levels, true,
                           volume ? unsigned(given.slices) : 0))
                return nullptr;
        }
        EmitTriangles();
        vkCmdEndRenderPass(command);
        Barrier(entry->image, fresh ? VK_IMAGE_LAYOUT_UNDEFINED : VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_ASPECT_COLOR_BIT, layers, levels);
        for (unsigned layer = 0; layer < layers; ++layer)
            for (unsigned level = 0; level < levels; ++level)
            {
                Gpu::Surface source = given.faces ? given.faces[layer] : given;
                if (level)
                {
                    const auto &l = source.levels[level - 1];
                    source.bits = l.bits;
                    source.width = l.width;
                    source.height = l.height;
                    source.pitch = l.pitch;
                }
                const unsigned index = layer * levels + level;
                size_t bytes;
#ifdef __ANDROID__
                if (native)
                    bytes = regions[index].Bytes();
                else
#endif
                    bytes = decoded[index].size();
                Buffer *buffer =
                    Acquire(uploads, upload_at, bytes, VK_BUFFER_USAGE_TRANSFER_SRC_BIT);
                if (!buffer)
                {
                    RenderPass();
                    return nullptr;
                }
#ifdef __ANDROID__
                if (native)
                    Upload::Copy(regions[index], buffer->mapped);
                else
#endif
                    memcpy(buffer->mapped, decoded[index].data(), bytes);
                VkBufferImageCopy copy = {};
                copy.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, level, layer, 1};
                copy.imageExtent = {unsigned(source.width), unsigned(source.height),
                                    volume ? unsigned(std::max(given.slices >> level, 1)) : 1};
                vkCmdCopyBufferToImage(command, buffer->buffer, entry->image.image,
                                       VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &copy);
            }
        Barrier(entry->image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                VK_IMAGE_ASPECT_COLOR_BIT, layers, levels);
        RenderPass();
        entry->surface = given;
        entry->current = true;
        ++texture_uploads;
#ifdef __ANDROID__
        entry->format = format;
        Track(*entry, given);
        if (!native) ++decoded_uploads;
        else if (format == VK_FORMAT_B8G8R8A8_UNORM) ++native_bgra_uploads;
        else ++native_bc_uploads;
#endif
        return entry;
    }
#ifdef __ANDROID__
    VkImageView SampleView(Image &image, bool alpha)
    {
        auto &view = image.arrays[alpha];
        if (view) return view;
        VkImageViewCreateInfo info{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        info.image = image.image;
        info.viewType = VK_IMAGE_VIEW_TYPE_2D_ARRAY;
        info.format = VK_FORMAT_R8G8B8A8_UNORM;
        info.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        if (!alpha) info.components.a = VK_COMPONENT_SWIZZLE_ONE;
        VkImageView made = VK_NULL_HANDLE;
        if (vkCreateImageView(device, &info, nullptr, &made) != VK_SUCCESS) return VK_NULL_HANDLE;
        return view = made;
    }
    // When A is used to draw B, A can be sampled in place. When drawing
    // back into A, take an ordered GPU snapshot at SetTexture, preserving
    // the binding even if a later draw in the pass changes A again.
    VkImageView SampleTarget(unsigned stage, const Gpu::Surface &s, bool self)
    {
        if (!sample_targets || !active || !recording || !Texture::PlainBGRA(s) ||
            s.level_count || s.faces || s.slices || s.depth ||
            s.width != width || s.height != height || target.bits == spare.surface.bits)
            return VK_NULL_HANDLE;
        const auto &src = self ? target : spare.surface;
        if (!Texture::PlainBGRA(src) || s.bits != src.bits || src.pitch != s.pitch ||
            src.a_mask != s.a_mask || src.owner != s.owner || src.handle != s.handle ||
            src.generation != s.generation) return VK_NULL_HANDLE;
        if (!self) {
            if (!spare.initialized || spare.invalid) return VK_NULL_HANDLE;
            return SampleView(spare.image, s.a_mask != 0);
        }
        if (!color_initialized || color_invalid) return VK_NULL_HANDLE;
        auto &copy = snapshots[stage];
        const bool fresh = !copy.image;
        if (fresh) {
            const size_t bytes = size_t(width) * height * 4;
            if (snapshot_bytes + bytes > (64u << 20)) return VK_NULL_HANDLE;
            if (!MakeImage(copy, width, height, VK_FORMAT_R8G8B8A8_UNORM,
                           VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
                           VK_IMAGE_ASPECT_COLOR_BIT, 1, 1, false, 0, true)) {
                Drop(copy);
                return VK_NULL_HANDLE;
            }
            snapshot_bytes += bytes;
        }
        const auto view = SampleView(copy, s.a_mask != 0);
        if (!view) {
            if (fresh) {
                Drop(copy);
                snapshot_bytes -= size_t(width) * height * 4;
            }
            return VK_NULL_HANDLE;
        }
        EmitTriangles();
        vkCmdEndRenderPass(command);
        Barrier(color, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                VK_IMAGE_ASPECT_COLOR_BIT);
        Barrier(copy, fresh ? VK_IMAGE_LAYOUT_UNDEFINED : VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_ASPECT_COLOR_BIT);
        VkImageCopy region{};
        region.srcSubresource = region.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        region.extent = {unsigned(width), unsigned(height), 1};
        vkCmdCopyImage(command, color.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                       copy.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
        Barrier(copy, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                VK_IMAGE_ASPECT_COLOR_BIT);
        Barrier(color, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                VK_IMAGE_ASPECT_COLOR_BIT);
        RenderPass();
        return view;
    }
    void RestoreSpare()
    {
        if (!spare_sampled) return;
        Barrier(spare.image, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                VK_IMAGE_ASPECT_COLOR_BIT);
        spare_sampled = false;
    }
#endif
    VkDescriptorSet BindTextures(const Gpu::State &state, const GlideUniforms *glide = nullptr,
                                 const void *vertex_data = nullptr, size_t vertex_bytes = 0)
    {
        RenderProfile::Scope profile(RenderProfile::GpuBindings);
        static unsigned white = 0xffffffff;
        Gpu::Surface blank;
        blank.bits = reinterpret_cast<unsigned char *>(&white);
        blank.width = blank.height = 1;
        blank.pitch = 4;
        blank.bit_count = 32;
        blank.r_mask = 0xff0000;
        blank.g_mask = 0xff00;
        blank.b_mask = 0xff;
        blank.a_mask = 0xff000000;
        static unsigned volume_white = 0xffffffff;
        Gpu::Surface volume_blank = blank;
        volume_blank.bits = reinterpret_cast<unsigned char *>(&volume_white);
        volume_blank.slices = 1;
        VkDescriptorImageInfo images[8] = {}, volumes[8] = {};
        Uniforms u;
        unsigned stages = 8;
        if (!glide && !state.pixel_shader.tokens)
        {
            stages = 0;
            while (stages < 8 && state.stage[stages][1] > 1) ++stages;
        }
        auto *white_texture = TextureImage(blank);
        auto *white_volume = TextureImage(volume_blank);
        const auto white_sampler = Sampler(state, 0);
        if (!white_texture || !white_volume || !white_sampler) return VK_NULL_HANDLE;
        for (unsigned i = 0; i < 8; ++i)
        {
            if (i >= stages)
            {
                images[i] = {white_sampler, white_texture->image.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
                volumes[i] = {white_sampler, white_volume->image.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
                continue;
            }
            const auto *s = state.stage[i];
            Gpu::Surface source = textured[i] ? bound[i] : blank;
            source.color_key = source.color_key && state.render[41];
            const bool volume = source.slices > 0;
            VkImageView view = VK_NULL_HANDLE;
#ifdef __ANDROID__
            if (textured[i] && target_views[i]) {
                view = target_views[i];
                if (source.bits != target.bits && !spare_sampled) {
                    EmitTriangles();
                    vkCmdEndRenderPass(command);
                    Barrier(spare.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                            VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_IMAGE_ASPECT_COLOR_BIT);
                    RenderPass();
                    spare_sampled = true;
                }
            }
#endif
            if (!view) {
                CachedTexture *texture = volume || !textured[i] ? white_texture : TextureImage(source);
                if (!texture) return VK_NULL_HANDLE;
                view = texture->image.view;
            }
            images[i] = {Sampler(state, i), view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
            if (!images[i].sampler)
                return VK_NULL_HANDLE;
            CachedTexture *volume_texture = volume ? TextureImage(source) : white_volume;
            if (!volume_texture)
                return VK_NULL_HANDLE;
            volumes[i] = {images[i].sampler, volume_texture->image.view,
                          VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
            const Gpu::StageOperation color(state, i, false, textured[i]), alpha(state, i, true, textured[i]);
            u.stages[i][0] = color.op;
            u.stages[i][1] = alpha.op;
            u.stages[i][2] = textured[i] ? (volume ? 3 : bound[i].faces ? 2 : 1) : 0;
            // A bump map: du and dv are signed (512); Q8W8V8U8: all four
            // channels are (1024).
            if (textured[i] && bound[i].bump)
                u.stages[i][2] |= bound[i].SignedBytes() ? 1024 | 512 : 512;
            if (textured[i] && bound[i].color_key && state.render[41])
                u.stages[i][2] |= 256;
            u.stages[i][3] = (s[24] & 256) ? s[24] & 255 : 0;
            u.args[i][0] = color.arg1;
            u.args[i][1] = color.arg2;
            u.args[i][2] = alpha.arg1;
            u.args[i][3] = alpha.arg2;
            for (unsigned j = 0; j < 4; ++j)
                u.bumps[i][j] = Fixed::Float(s[7 + j]);
            u.luminance[i][0] = Fixed::Float(s[22]);
            u.luminance[i][1] = Fixed::Float(s[23]);
        }
        u.factor = Fixed::Color(state.render[60]);
        u.fog_color = Fixed::Color(state.render[34]);
        u.fog = {{Fixed::Float(state.render[36]), Fixed::Float(state.render[37]),
                  Fixed::Float(state.render[38]), float(state.render[35])}};
        u.tests[0] = state.render[25];
        u.tests[1] = state.render[24] & 255;
        u.tests[2] = state.render[15];
        u.tests[3] = state.render[29];
        u.flags[0] = state.render[28];
        u.w_range = {{state.w_near, state.w_far > state.w_near ? state.w_far : state.w_near + 1, 0, 0}};
        const size_t uniform_size = glide ? sizeof *glide : sizeof u;
        std::string key;
        auto append = [&](const void *data, size_t size)
        { key.append(static_cast<const char *>(data), size); };
        const unsigned kind[] = {unsigned(glide != nullptr), vertex_data ? 2u : unsigned(state.vertex_shader.tokens != nullptr),
                                 unsigned(state.pixel_shader.tokens != nullptr)};
        append(kind, sizeof kind);
        for (unsigned i = 0; i < 8; ++i)
        {
            append(&images[i].sampler, sizeof images[i].sampler);
            append(&images[i].imageView, sizeof images[i].imageView);
            append(&volumes[i].imageView, sizeof volumes[i].imageView);
        }
        append(glide ? static_cast<const void *>(glide) : &u, uniform_size);
        if (vertex_data) append(vertex_data, vertex_bytes);
        if (!glide && state.vertex_shader.tokens)
        {
            append(state.vs_constants, sizeof state.vs_constants);
            append(state.vs_integers, sizeof state.vs_integers);
            append(state.vs_booleans, sizeof state.vs_booleans);
            append(&state.viewport_width, sizeof state.viewport_width);
            append(&state.viewport_height, sizeof state.viewport_height);
        }
        if (!glide && state.pixel_shader.tokens)
        {
            append(state.ps_constants, sizeof state.ps_constants);
            append(state.ps_integers, sizeof state.ps_integers);
            append(state.ps_booleans, sizeof state.ps_booleans);
        }
        auto cached = descriptor_sets.find(key);
        if (cached != descriptor_sets.end())
            return cached->second;
        Buffer *buffer = Acquire(uploads, upload_at, uniform_size,
                                 VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT);
        if (!buffer)
            return VK_NULL_HANDLE;
        memcpy(buffer->mapped, glide ? static_cast<const void *>(glide) : &u, uniform_size);
        VkDescriptorSetAllocateInfo allocation{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
        allocation.descriptorPool = descriptor_pool;
        allocation.descriptorSetCount = 1;
        allocation.pSetLayouts = &descriptors;
        VkDescriptorSet set;
        if (!Good(vkAllocateDescriptorSets(device, &allocation, &set), "descriptor set"))
            return VK_NULL_HANDLE;
        VkDescriptorBufferInfo uniform{buffer->buffer, 0, uniform_size};
        VkWriteDescriptorSet writes[3] = {};
        for (auto &w : writes)
        {
            w.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
            w.dstSet = set;
        }
        writes[0].dstBinding = 0;
        writes[0].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        writes[0].descriptorCount = 8;
        writes[0].pImageInfo = images;
        writes[1].dstBinding = 1;
        writes[1].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
        writes[1].descriptorCount = 1;
        writes[1].pBufferInfo = &uniform;
        writes[2].dstBinding = 4;
        writes[2].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        writes[2].descriptorCount = 8;
        writes[2].pImageInfo = volumes;
        vkUpdateDescriptorSets(device, 3, writes, 0, nullptr);
        if (vertex_data)
        {
            Buffer *storage = Acquire(uploads, upload_at, vertex_bytes, VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT);
            if (!storage) return VK_NULL_HANDLE;
            memcpy(storage->mapped, vertex_data, vertex_bytes);
            VkDescriptorBufferInfo info{storage->buffer, 0, vertex_bytes};
            VkWriteDescriptorSet write{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
            write.dstSet = set;
            write.dstBinding = 2;
            write.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
            write.descriptorCount = 1;
            write.pBufferInfo = &info;
            vkUpdateDescriptorSets(device, 1, &write, 0, nullptr);
        }
        if (!glide && (state.vertex_shader.tokens || state.pixel_shader.tokens))
        {
            for (unsigned stage = 0; stage < 2; ++stage)
            {
                if (stage ? !state.pixel_shader.tokens : !state.vertex_shader.tokens)
                    continue;
                const unsigned constants = stage ? Gpu::State::PixelConstants : Gpu::State::VertexConstants;
                const size_t size = constants * 16 + 256 + 64 + (stage ? 0 : 32);
                Buffer *storage = Acquire(uploads, upload_at, size, VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT);
                if (!storage)
                    return VK_NULL_HANDLE;
                auto *data = static_cast<unsigned char *>(storage->mapped);
                memcpy(data, stage ? state.ps_constants : state.vs_constants, constants * 16);
                memcpy(data + constants * 16, stage ? state.ps_integers : state.vs_integers, 256);
                memcpy(data + constants * 16 + 256, stage ? state.ps_booleans : state.vs_booleans, 64);
                if (!stage)
                {
                    const float viewport[] = {float(state.viewport_width ? state.viewport_width : width),
                                              float(state.viewport_height ? state.viewport_height : height),
                                              features.largePoints ? properties.limits.pointSizeRange[0] : 1,
                                              features.largePoints ? properties.limits.pointSizeRange[1] : 1};
                    memcpy(data + size - 32, viewport, 16);
                    unsigned flags[] = {unsigned(state.render[28] && !state.render[35]), 0, 0, 0};
                    memcpy(data + size - 16, flags, 16);
                }
                VkDescriptorBufferInfo info{storage->buffer, 0, size};
                VkWriteDescriptorSet write{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
                write.dstSet = set;
                write.dstBinding = stage ? 3 : 2;
                write.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
                write.descriptorCount = 1;
                write.pBufferInfo = &info;
                vkUpdateDescriptorSets(device, 1, &write, 0, nullptr);
            }
        }
        descriptor_sets.emplace(std::move(key), set);
        ++descriptor_count;
        return set;
    }

  public:
#ifdef __ANDROID__
    void SavePipelines()
    {
        if (!pipeline_cache || failed) return;
        auto &cache = WarmCache();
        size_t bytes = 0;
        if (vkGetPipelineCacheData(device, pipeline_cache, &bytes, nullptr) != VK_SUCCESS ||
            bytes <= 32 || bytes > (16u << 20)) return;
        std::vector<unsigned char> data(bytes);
        if (vkGetPipelineCacheData(device, pipeline_cache, &bytes, data.data()) != VK_SUCCESS) return;
        data.resize(bytes);
        cache.data.swap(data);
        cache.vendor = properties.vendorID;
        cache.device = properties.deviceID;
        memcpy(cache.uuid, properties.pipelineCacheUUID, sizeof cache.uuid);
        if (getenv("NEO98_GPU_STATS")) fprintf(stderr, "VULKAN warm cache saved=%zu\n", bytes);
    }
#endif
    ~Vulkan() override
    {
#ifdef __ANDROID__
        // Submission uses only Vulkan allocations. Do not write the last
        // cached pictures to guest addresses that might have been freed.
        target = depth = spare.surface = {};
        for (auto &s : bound) s = {};
        dirty = depth_dirty = spare.dirty = false;
#endif
        if (device)
        {
            Wait();
#ifdef __ANDROID__
            android.reset();
#else
            desktop.reset();
            buffers.reset();
            Drop(indexed_image);
            Drop(indexed_upload);
#endif
            DropTarget();
            for (auto &t : textures)
                Drop(t->image);
            for (auto &image : retired)
                Drop(image);
            for (auto &b : draws)
                Drop(b);
            for (auto &b : uploads)
                Drop(b);
            for (auto &p : pipelines)
                vkDestroyPipeline(device, p.second, nullptr);
            if (blit_pipeline) vkDestroyPipeline(device, blit_pipeline, nullptr);
            if (blit_layout) vkDestroyPipelineLayout(device, blit_layout, nullptr);
            if (blit_descriptors) vkDestroyDescriptorSetLayout(device, blit_descriptors, nullptr);
            for (auto &s : samplers)
                vkDestroySampler(device, s.second, nullptr);
            if (framebuffer)
                vkDestroyFramebuffer(device, framebuffer, nullptr);
            if (pass)
                vkDestroyRenderPass(device, pass, nullptr);
            if (layout)
                vkDestroyPipelineLayout(device, layout, nullptr);
            if (descriptor_pool)
                vkDestroyDescriptorPool(device, descriptor_pool, nullptr);
            if (descriptors)
                vkDestroyDescriptorSetLayout(device, descriptors, nullptr);
            if (clip_vertex) vkDestroyShaderModule(device, clip_vertex, nullptr);
#ifdef __ANDROID__
            if (raw_vertex) vkDestroyShaderModule(device, raw_vertex, nullptr);
#endif
            if (vertex)
                vkDestroyShaderModule(device, vertex, nullptr);
            if (fragment)
                vkDestroyShaderModule(device, fragment, nullptr);
            if (glide_vertex)
                vkDestroyShaderModule(device, glide_vertex, nullptr);
            if (glide_fragment)
                vkDestroyShaderModule(device, glide_fragment, nullptr);
            if (w_fragment)
                vkDestroyShaderModule(device, w_fragment, nullptr);
            if (flat_vertex)
                vkDestroyShaderModule(device, flat_vertex, nullptr);
            if (flat_fragment)
                vkDestroyShaderModule(device, flat_fragment, nullptr);
            if (flat_w_fragment)
                vkDestroyShaderModule(device, flat_w_fragment, nullptr);
            for (auto &p : programs)
                if (p.second.first)
                    vkDestroyShaderModule(device, p.second.first, nullptr);
            if (pipeline_cache)
                vkDestroyPipelineCache(device, pipeline_cache, nullptr);
            if (fence)
                vkDestroyFence(device, fence, nullptr);
            if (pool)
                vkDestroyCommandPool(device, pool, nullptr);
            vkDestroyDevice(device, nullptr);
        }
        if (instance)
            vkDestroyInstance(instance, nullptr);
        if (getenv("NEO98_GPU_STATS"))
            fprintf(stderr,
                    "VULKAN STATS batches=%llu draws=%llu pipelines=%llu texture_uploads=%llu readbacks=%llu "
                    "descriptors=%llu blits=%llu\n",
                    submitted, draw_count, pipeline_count, texture_uploads, readbacks, descriptor_count, blit_count);
    }
    bool Open()
    {
        VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
        app.pApplicationName = "NEO98";
        app.apiVersion = VK_API_VERSION_1_0;
        VkInstanceCreateInfo info{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
        info.pApplicationInfo = &app;
        unsigned extension_count = 0;
        vkEnumerateInstanceExtensionProperties(nullptr, &extension_count, nullptr);
        std::vector<VkExtensionProperties> available(extension_count);
        vkEnumerateInstanceExtensionProperties(nullptr, &extension_count, available.data());
        auto extension = [&](const char *name) { return std::any_of(available.begin(), available.end(),
            [&](auto &e) { return !strcmp(e.extensionName, name); }); };
        std::vector<const char *> extensions;
#ifdef __ANDROID__
        const char *platform_surface = VK_KHR_ANDROID_SURFACE_EXTENSION_NAME;
#else
        const char *platform_surface = VK_KHR_XLIB_SURFACE_EXTENSION_NAME;
#endif
        if (extension(VK_KHR_SURFACE_EXTENSION_NAME) && extension(platform_surface))
        {
            extensions = {VK_KHR_SURFACE_EXTENSION_NAME, platform_surface};
            presentation_support = true;
        }
#ifndef __ANDROID__
        buffer_support = std::all_of(std::begin(Presentation::Buffers::InstanceExtensions), std::end(Presentation::Buffers::InstanceExtensions), extension);
        if (buffer_support)
            extensions.insert(extensions.end(), std::begin(Presentation::Buffers::InstanceExtensions), std::end(Presentation::Buffers::InstanceExtensions));
#endif
        const char *validation = "VK_LAYER_KHRONOS_validation";
        VkValidationFeatureEnableEXT synchronization =
            VK_VALIDATION_FEATURE_ENABLE_SYNCHRONIZATION_VALIDATION_EXT;
        VkValidationFeaturesEXT checks{VK_STRUCTURE_TYPE_VALIDATION_FEATURES_EXT};
        const char *validation_extension = VK_EXT_VALIDATION_FEATURES_EXTENSION_NAME;
        if (getenv("NEO98_VULKAN_VALIDATION"))
        {
            info.enabledLayerCount = 1;
            info.ppEnabledLayerNames = &validation;
            if (!strcmp(getenv("NEO98_VULKAN_VALIDATION"), "sync"))
            {
                checks.enabledValidationFeatureCount = 1;
                checks.pEnabledValidationFeatures = &synchronization;
                info.pNext = &checks;
                extensions.push_back(validation_extension);
            }
        }
        info.enabledExtensionCount = unsigned(extensions.size());
        info.ppEnabledExtensionNames = extensions.data();
        // An empty list of drivers (VK_ICD_FILENAMES= in a shell profile)
        // makes the loader find none at all; it means the installed ones.
        for (const char *name : {"VK_ICD_FILENAMES", "VK_DRIVER_FILES"})
            if (const char *files = getenv(name); files && !*files)
                unsetenv(name);
        if (!Good(vkCreateInstance(&info, nullptr, &instance), "instance"))
            return false;
        unsigned count = 0;
        vkEnumeratePhysicalDevices(instance, &count, nullptr);
        std::vector<VkPhysicalDevice> devices(count);
        vkEnumeratePhysicalDevices(instance, &count, devices.data());
        for (auto candidate : devices)
        {
            VkPhysicalDeviceFeatures f;
            vkGetPhysicalDeviceFeatures(candidate, &f);
#ifndef __ANDROID__
            if (!f.shaderClipDistance) continue;
            VkFormatProperties format;
            vkGetPhysicalDeviceFormatProperties(candidate, depth_format, &format);
            if (!(format.optimalTilingFeatures & VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT))
                continue;
#else
            // Android may expose only one of these combined depth/stencil
            // formats. Check the actual attachment and copy usage together.
            VkImageFormatProperties image_limits{};
            const auto transfer = VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
            const auto supports_depth = [&](VkFormat format) {
                return vkGetPhysicalDeviceImageFormatProperties(candidate, format, VK_IMAGE_TYPE_2D,
                    VK_IMAGE_TILING_OPTIMAL, transfer | VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT,
                    0, &image_limits) == VK_SUCCESS;
            };
            depth_format = VK_FORMAT_D32_SFLOAT_S8_UINT;
            if (getenv("NEO98_VULKAN_D24") || !supports_depth(depth_format))
            {
                depth_format = VK_FORMAT_D24_UNORM_S8_UINT;
                if (!supports_depth(depth_format)) continue;
            }
            const auto depth_limit = std::min(image_limits.maxExtent.width, image_limits.maxExtent.height);
            if (vkGetPhysicalDeviceImageFormatProperties(candidate, VK_FORMAT_R8G8B8A8_UNORM,
                    VK_IMAGE_TYPE_2D, VK_IMAGE_TILING_OPTIMAL,
                    transfer | VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
                    0, &image_limits) != VK_SUCCESS)
                continue;
            target_limit = std::min({4096u, depth_limit, image_limits.maxExtent.width, image_limits.maxExtent.height});
            VkPhysicalDeviceMemoryProperties memory{};
            vkGetPhysicalDeviceMemoryProperties(candidate, &memory);
            bool coherent = false, local = false;
            const auto host = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
            for (unsigned i = 0; i < memory.memoryTypeCount; ++i)
            {
                const auto flags = memory.memoryTypes[i].propertyFlags;
                coherent |= (flags & host) == host;
                local |= bool(flags & VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
            }
            if (!coherent || !local) continue;
#endif
            unsigned queues = 0;
            vkGetPhysicalDeviceQueueFamilyProperties(candidate, &queues, nullptr);
            std::vector<VkQueueFamilyProperties> families(queues);
            vkGetPhysicalDeviceQueueFamilyProperties(candidate, &queues, families.data());
            for (unsigned i = 0; i < queues && !physical; ++i)
                if (families[i].queueFlags & VK_QUEUE_GRAPHICS_BIT)
                {
                    physical = candidate;
                    family = i;
                    features.shaderClipDistance = f.shaderClipDistance;
                    features.fillModeNonSolid = f.fillModeNonSolid;
                    features.largePoints = f.largePoints;
                    features.samplerAnisotropy = f.samplerAnisotropy;
#ifdef __ANDROID__
                    features.textureCompressionBC = f.textureCompressionBC;
#endif
                }
            if (physical)
                break;
        }
        if (!physical)
            return false;
        vkGetPhysicalDeviceProperties(physical, &properties);
        cpu_clip_lists = properties.deviceType == VK_PHYSICAL_DEVICE_TYPE_CPU &&
                         strstr(properties.deviceName, "llvmpipe");
#ifdef __ANDROID__
        if (getenv("NEO98_VULKAN_CPU_CLIP_LISTS")) cpu_clip_lists = true;
        // Lavapipe also corrupts user-plane interpolants on fully on-screen
        // triangles. Frustum clipping on the CPU cannot repair these planes.
        if (cpu_clip_lists || getenv("NEO98_VULKAN_FRAGMENT_CLIP"))
            features.shaderClipDistance = VK_FALSE;
#endif
        float priority = 1;
        VkDeviceQueueCreateInfo qi{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
        qi.queueFamilyIndex = family;
        qi.queueCount = 1;
        qi.pQueuePriorities = &priority;
        VkDeviceCreateInfo di{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
        di.queueCreateInfoCount = 1;
        di.pQueueCreateInfos = &qi;
        di.pEnabledFeatures = &features;
        vkEnumerateDeviceExtensionProperties(physical, nullptr, &extension_count, nullptr);
        available.resize(extension_count);
        vkEnumerateDeviceExtensionProperties(physical, nullptr, &extension_count, available.data());
        presentation_support &= extension(VK_KHR_SWAPCHAIN_EXTENSION_NAME);
        extensions.clear();
        if (presentation_support) extensions.push_back(VK_KHR_SWAPCHAIN_EXTENSION_NAME);
#ifndef __ANDROID__
        buffer_support &= std::all_of(std::begin(Presentation::Buffers::DeviceExtensions), std::end(Presentation::Buffers::DeviceExtensions), extension);
        foreign_support = buffer_support && extension(VK_EXT_QUEUE_FAMILY_FOREIGN_EXTENSION_NAME);
        if (buffer_support)
            extensions.insert(extensions.end(), std::begin(Presentation::Buffers::DeviceExtensions), std::end(Presentation::Buffers::DeviceExtensions));
        if (foreign_support) extensions.push_back(VK_EXT_QUEUE_FAMILY_FOREIGN_EXTENSION_NAME);
#endif
        di.enabledExtensionCount = unsigned(extensions.size());
        di.ppEnabledExtensionNames = extensions.data();
        if (!Good(vkCreateDevice(physical, &di, nullptr, &device), "device"))
            return false;
        vkGetDeviceQueue(device, family, 0, &queue);
        snprintf(name, sizeof name, "Vulkan: %s", properties.deviceName);
#ifdef __ANDROID__
        if (getenv("NEO98_GPU_STATS"))
            fprintf(stderr, "VULKAN clip=%s depth=%s cpu_clip_lists=%d\n",
                    features.shaderClipDistance ? "hardware" : "fragment",
                    depth_format == VK_FORMAT_D24_UNORM_S8_UINT ? "D24S8" : "D32S8", int(cpu_clip_lists));
#endif
        VkCommandPoolCreateInfo pi{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
        pi.queueFamilyIndex = family;
        pi.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
        if (!Good(vkCreateCommandPool(device, &pi, nullptr, &pool), "command pool"))
            return false;
        VkCommandBufferAllocateInfo ci{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
        ci.commandPool = pool;
        ci.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        ci.commandBufferCount = 1;
        if (!Good(vkAllocateCommandBuffers(device, &ci, &command), "command buffer"))
            return false;
        VkFenceCreateInfo fi{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
        if (!Good(vkCreateFence(device, &fi, nullptr, &fence), "fence"))
            return false;
        VkPipelineCacheCreateInfo pci{VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO};
#ifdef __ANDROID__
        const auto &cache = WarmCache();
        if (!cache.data.empty() && cache.Matches(properties))
        {
            pci.initialDataSize = cache.data.size();
            pci.pInitialData = cache.data.data();
            if (vkCreatePipelineCache(device, &pci, nullptr, &pipeline_cache) != VK_SUCCESS)
                pipeline_cache = VK_NULL_HANDLE;
            else if (getenv("NEO98_GPU_STATS"))
                fprintf(stderr, "VULKAN warm cache loaded=%zu\n", cache.data.size());
            pci.initialDataSize = 0;
            pci.pInitialData = nullptr;
        }
#endif
        if (!pipeline_cache && !Good(vkCreatePipelineCache(device, &pci, nullptr, &pipeline_cache), "pipeline cache"))
            return false;
        VkShaderModuleCreateInfo si{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
        auto code = [&](const auto &words) {
            si.codeSize = sizeof words;
            si.pCode = words;
        };
#ifdef __ANDROID__
        // Clip distances are optional on Android. Select a matching pair
        // for every draw path, including runtime-compiled D3D programs.
#define N98_VK_CODE(stage) (features.shaderClipDistance ? code(Vulkan_##stage) : code(Vulkan_fragment_clip_##stage))
#else
#define N98_VK_CODE(stage) code(Vulkan_##stage)
#endif
        N98_VK_CODE(clip_vert);
        if (!Good(vkCreateShaderModule(device, &si, nullptr, &clip_vertex), "clip vertex shader")) return false;
#ifdef __ANDROID__
        if (raw_enabled && properties.limits.maxUniformBufferRange >= sizeof(Raw::Uniforms))
        {
            for (const auto format : {VK_FORMAT_R32_SFLOAT, VK_FORMAT_R32G32_SFLOAT, VK_FORMAT_R32G32B32_SFLOAT,
                                      VK_FORMAT_R32G32B32A32_SFLOAT, VK_FORMAT_R8G8B8A8_UNORM})
            {
                VkFormatProperties flags{};
                vkGetPhysicalDeviceFormatProperties(physical, format, &flags);
                if (!(flags.bufferFeatures & VK_FORMAT_FEATURE_VERTEX_BUFFER_BIT)) raw_enabled = false;
            }
            N98_VK_CODE(android_vertex);
            if (raw_enabled && vkCreateShaderModule(device, &si, nullptr, &raw_vertex) != VK_SUCCESS)
                raw_vertex = VK_NULL_HANDLE;
        }
#endif
        N98_VK_CODE(vert);
        if (!Good(vkCreateShaderModule(device, &si, nullptr, &vertex), "vertex shader"))
            return false;
        N98_VK_CODE(frag);
        if (!Good(vkCreateShaderModule(device, &si, nullptr, &fragment), "fragment shader"))
            return false;
        N98_VK_CODE(w_frag);
        if (!Good(vkCreateShaderModule(device, &si, nullptr, &w_fragment), "W-buffer shader"))
            return false;
        N98_VK_CODE(flat_vert);
        if (!Good(vkCreateShaderModule(device, &si, nullptr, &flat_vertex), "flat vertex shader"))
            return false;
        N98_VK_CODE(flat_frag);
        if (!Good(vkCreateShaderModule(device, &si, nullptr, &flat_fragment), "flat fragment shader"))
            return false;
        N98_VK_CODE(flat_w_frag);
        if (!Good(vkCreateShaderModule(device, &si, nullptr, &flat_w_fragment), "flat W-buffer shader"))
            return false;
        N98_VK_CODE(glide_vert);
        if (!Good(vkCreateShaderModule(device, &si, nullptr, &glide_vertex), "Glide vertex shader"))
            return false;
        N98_VK_CODE(glide_frag);
#undef N98_VK_CODE
        if (!Good(vkCreateShaderModule(device, &si, nullptr, &glide_fragment), "Glide fragment shader"))
            return false;
        VkDescriptorSetLayoutBinding bindings[] = {
            {0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 8, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
            {1, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
            {2, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1, VK_SHADER_STAGE_VERTEX_BIT, nullptr},
            {3, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
            {4, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 8, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr}};
        VkDescriptorSetLayoutCreateInfo dli{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
        dli.bindingCount = 5;
        dli.pBindings = bindings;
        if (!Good(vkCreateDescriptorSetLayout(device, &dli, nullptr, &descriptors), "descriptor layout"))
            return false;
        VkDescriptorPoolSize sizes[] = {{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 16384 + BlitLimit},
                                        {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 3072}};
        VkDescriptorPoolCreateInfo dpi{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
        dpi.maxSets = 1024 + BlitLimit;
        dpi.poolSizeCount = 2;
        dpi.pPoolSizes = sizes;
        if (!Good(vkCreateDescriptorPool(device, &dpi, nullptr, &descriptor_pool), "descriptor pool"))
            return false;
        VkPipelineLayoutCreateInfo li{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
        li.setLayoutCount = 1;
        li.pSetLayouts = &descriptors;
        if (!Good(vkCreatePipelineLayout(device, &li, nullptr, &layout), "pipeline layout"))
            return false;
        VkAttachmentDescription attachments[2] = {};
        for (auto &a : attachments)
        {
            a.samples = VK_SAMPLE_COUNT_1_BIT;
            a.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
            a.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        }
        attachments[0].format = VK_FORMAT_R8G8B8A8_UNORM;
        attachments[0].initialLayout = attachments[0].finalLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        attachments[1].format = depth_format;
        attachments[1].initialLayout = attachments[1].finalLayout =
            VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
        attachments[1].stencilLoadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
        attachments[1].stencilStoreOp = VK_ATTACHMENT_STORE_OP_STORE;
        VkAttachmentReference cr{0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL},
            zr{1, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL};
        VkSubpassDescription sub = {};
        sub.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
        sub.colorAttachmentCount = 1;
        sub.pColorAttachments = &cr;
        sub.pDepthStencilAttachment = &zr;
        VkRenderPassCreateInfo ri{VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO};
        ri.attachmentCount = 2;
        ri.pAttachments = attachments;
        ri.subpassCount = 1;
        ri.pSubpasses = &sub;
        return Good(vkCreateRenderPass(device, &ri, nullptr, &pass), "render pass");
    }
    const char *Name() const override { return name; }
    unsigned Limit(Capability kind, unsigned value) const override
    {
        if (kind == Capability::Filter && !features.samplerAnisotropy)
            return value & ~(0x400u | 0x4000000u);
        if (kind == Capability::Anisotropy)
            return features.samplerAnisotropy
                       ? std::min(value, unsigned(properties.limits.maxSamplerAnisotropy))
                       : 1;
        return value;
    }
    bool CompressedTextures() const override { return true; }
    // Q8W8V8U8 decodes to four biased bytes (Texture::Decode), and the
    // programmable sampling makes them signed again.
    bool SignedByteTextures() const override { return true; }
    bool TransformAndLight() const override { return true; }
    bool DriverModel8() const override { return !getenv("NEO98_D3D_DX7_DRIVER"); }
    bool DriverModel9() const override { return DriverModel8() && !getenv("NEO98_D3D_DX8_DRIVER"); }
    bool PixelShaders() const override
    {
        return !getenv("NEO98_D3D_NO_PIXEL_SHADERS") && Program::Available();
    }
    bool VertexShaders() const override
    {
        return !getenv("NEO98_D3D_NO_VERTEX_SHADERS") && Program::Available();
    }
    bool Glide() const override { return !getenv("NEO98_NO_GLIDE"); }
    unsigned ViewportLimit() const override
    {
        const auto &l = properties.limits;
        return std::min({4096u,
#ifdef __ANDROID__
                         target_limit,
#endif
                         l.maxImageDimension2D, l.maxFramebufferWidth, l.maxFramebufferHeight,
                         l.maxViewportDimensions[0], l.maxViewportDimensions[1]});
    }
  private:
    bool RetainsColor(const Gpu::Surface &surface) const
    {
        return !color_invalid && width == surface.width && height == surface.height &&
               target.bits == surface.bits && target.owner == surface.owner &&
               target.handle == surface.handle && target.generation == surface.generation &&
               target.bit_count == surface.bit_count && target.pitch == surface.pitch &&
               target.r_mask == surface.r_mask && target.g_mask == surface.g_mask &&
               target.b_mask == surface.b_mask && target.a_mask == surface.a_mask;
    }
  public:
    bool Begin(const Gpu::Surface &surface, const Gpu::Surface *z) override
    {
        if (active || failed || !surface.bits || surface.width <= 0 || surface.height <= 0 ||
            unsigned(surface.width) > ViewportLimit() || unsigned(surface.height) > ViewportLimit() ||
            (surface.bit_count != 16 && surface.bit_count != 24 && surface.bit_count != 32) ||
            surface.pitch < surface.width * int((surface.bit_count + 7) / 8) || !surface.r_mask ||
            !surface.g_mask || !surface.b_mask)
            return false;
        // The depth buffer may be larger than the target: Direct3D asks only
        // that it covers it, and a program that renders into a texture keeps
        // the depth buffer of the screen attached (Giants). The target then
        // uses its upper left part, row by row through the pitch.
        if (z && (!z->bits || z->width < surface.width || z->height < surface.height || !z->bit_count ||
                  z->bit_count > 32 || z->pitch < z->width * int((z->bit_count + 7) / 8) ||
                  (z->z_bits && (z->z_bits > z->bit_count || z->z_bits + z->stencil_bits > z->bit_count)) ||
                  z->stencil_bits > 8 || (z->stencil_bits && !z->z_bits)))
            return false;
        if (width == surface.width && height == surface.height && !SelectColor(surface))
            return false;
        const bool keep_color = RetainsColor(surface);
        const bool keep_depth = !depth_invalid && width == surface.width && height == surface.height &&
                                (z ? depth.bits == z->bits && depth.generation == z->generation : !has_depth);
        // DP2 command buffers often continue drawing the same unchanged
        // attachments. Keep their commands together until a CPU access,
        // attachment change or descriptor limit requires a submission.
        if (recording && keep_color && keep_depth)
        {
            for (bool &b : textured)
                b = false;
            active = true;
            return true;
        }
        if (!keep_color)
            DownloadColor();
        if (!keep_depth)
            DownloadDepth();
        if (!Wait())
            return false;
        const bool fresh = width != surface.width || height != surface.height;
        if (fresh && !MakeTarget(surface.width, surface.height))
            return false;
        target = surface;
        depth = z ? *z : Gpu::Surface{};
        has_depth = z != nullptr;
        if (!keep_color)
        {
            if (Texture::PlainBGRA(surface))
                Texture::SwapRB32(surface.bits, surface.pitch, static_cast<unsigned char *>(pixels.mapped),
                                  width * 4, width, height, surface.a_mask != 0, 255);
            else
            {
                if (!Texture::Decode(surface, scratch)) return false;
                memcpy(pixels.mapped, scratch.data(), scratch.size());
            }
        }
        auto *depth_values = static_cast<float *>(depth_pixels.mapped);
        auto *stencil = static_cast<unsigned char *>(depth_pixels.mapped) + size_t(width) * height * 4;
        unsigned zb = depth.z_bits ? depth.z_bits : depth.bit_count, bytes = (depth.bit_count + 7) / 8;
        uint64_t mask = zb == 32 ? 0xffffffffull : zb ? (1ull << zb) - 1 : 0;
        const bool memory_depth = z && !z->gpu_only_depth;
        if (!keep_depth && !(z && z->gpu_only_depth && RestoreDepth(*z, static_cast<unsigned char *>(depth_pixels.mapped))))
            for (int y = 0; y < height; ++y)
                for (int x = 0; x < width; ++x)
                {
                    unsigned value = 0;
                    if (memory_depth)
                        memcpy(&value, z->bits + y * z->pitch + x * bytes, bytes);
                    const auto offset = size_t(y) * width + x;
                    if (depth_format == VK_FORMAT_D24_UNORM_S8_UINT)
                        static_cast<uint32_t *>(depth_pixels.mapped)[offset] =
                            memory_depth ? Depth::To24(value, mask) : Depth::Max24;
                    else
                        depth_values[offset] = memory_depth ? float(double(value & mask) / double(mask)) : 1;
                    stencil[offset] =
                        memory_depth && z->stencil_bits ? static_cast<unsigned char>(value >> zb) : 0;
                }
        if (!StartCommand() || !Good(vkResetDescriptorPool(device, descriptor_pool, 0), "descriptor reset"))
            return false;
        descriptor_sets.clear();
        blit_sets = 0;
        for (auto &image : retired)
            Drop(image);
        retired.clear();
        draw_at = upload_at = 0;
        for (bool &b : textured)
            b = false;
        Barrier(color, color_initialized ? VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL : VK_IMAGE_LAYOUT_UNDEFINED,
                keep_color ? VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL : VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                VK_IMAGE_ASPECT_COLOR_BIT);
        Barrier(depth_image, fresh ? VK_IMAGE_LAYOUT_UNDEFINED : VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
                keep_depth ? VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL
                           : VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT);
        VkBufferImageCopy copy = {};
        copy.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        copy.imageExtent = {unsigned(width), unsigned(height), 1};
        if (!keep_color)
            vkCmdCopyBufferToImage(command, pixels.buffer, color.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                                   1, &copy);
        copy.imageSubresource.aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT;
        if (!keep_depth)
            vkCmdCopyBufferToImage(command, depth_pixels.buffer, depth_image.image,
                                   VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &copy);
        copy.imageSubresource.aspectMask = VK_IMAGE_ASPECT_STENCIL_BIT;
        copy.bufferOffset = VkDeviceSize(width) * height * 4;
        if (!keep_depth)
            vkCmdCopyBufferToImage(command, depth_pixels.buffer, depth_image.image,
                                   VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &copy);
        if (!keep_color)
            Barrier(color, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                    VK_IMAGE_ASPECT_COLOR_BIT);
        if (!keep_depth)
            Barrier(depth_image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                    VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
                    VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT);
        RenderPass();
        color_initialized = true;
        color_invalid = depth_invalid = false;
        recording = active = true;
#ifdef __ANDROID__
        color_revision = ++next_revision;
#endif
        return true;
    }
    void Clear(unsigned flags, unsigned c, float z, unsigned stencil, const int *rects, unsigned count,
               const Gpu::State &state) override
    {
        if (!active)
            return;
        VkClearAttachment attachments[2] = {};
        EmitTriangles();
        unsigned n = 0;
        if (flags & 1)
        {
            auto &a = attachments[n++];
            a.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
            auto color = Fixed::Color(c);
            memcpy(a.clearValue.color.float32, color.v, 16);
        }
        if (flags & 6)
        {
            auto &a = attachments[n++];
            a.aspectMask = ((flags & 2) ? VK_IMAGE_ASPECT_DEPTH_BIT : 0) |
                           ((flags & 4) ? VK_IMAGE_ASPECT_STENCIL_BIT : 0);
            a.clearValue.depthStencil = {std::clamp(z, 0.0f, 1.0f), stencil & 255};
        }
        if (!n)
            return;
        for (unsigned i = 0; i < (count ? count : 1); ++i)
        {
            int x = count && rects ? rects[i * 4] : state.viewport_x,
                y = count && rects ? rects[i * 4 + 1] : state.viewport_y;
            int right = count && rects ? rects[i * 4 + 2]
                                       : x + (state.viewport_width ? state.viewport_width : width),
                bottom = count && rects ? rects[i * 4 + 3]
                                        : y + (state.viewport_height ? state.viewport_height : height);
            x = std::clamp(x, 0, width);
            y = std::clamp(y, 0, height);
            right = std::clamp(right, x, width);
            bottom = std::clamp(bottom, y, height);
            if (x < right && y < bottom)
            {
                VkClearRect r{{{x, y}, {unsigned(right - x), unsigned(bottom - y)}}, 0, 1};
                vkCmdClearAttachments(command, n, attachments, 1, &r);
            }
        }
    }
    void SetTexture(unsigned stage, const Gpu::Surface *s) override
    {
        bool read_target = false, read_spare = false;
        auto inspect = [&](const unsigned char *bits) {
            read_target |= bits && bits == target.bits && (dirty || recording);
            read_spare |= bits && bits == spare.surface.bits && spare.dirty;
        };
        if (s) for (unsigned face = 0; face < (s->faces ? 6u : 1u); ++face)
        {
            const auto &image = s->faces ? s->faces[face] : *s;
            inspect(image.bits);
            for (unsigned level = 0; level < std::min(image.level_count, Gpu::Surface::MaxLevels); ++level)
                inspect(image.levels[level].bits);
        }
#ifdef __ANDROID__
        if (stage >= 8) return;
        target_views[stage] = VK_NULL_HANDLE;
        if (s && (read_target || read_spare)) {
            target_views[stage] = SampleTarget(stage, *s, read_target);
            if (target_views[stage]) {
                bound[stage] = *s;
                textured[stage] = true;
                return;
            }
        }
#endif
        if (read_target || read_spare)
        {
            const auto saved_target = target, saved_depth = depth;
            const bool resume = active, saved_has_depth = has_depth;
            Gpu::Surface saved_bound[8]; bool saved_textured[8];
            memcpy(saved_bound, bound, sizeof bound); memcpy(saved_textured, textured, sizeof textured);
            if (read_target) Sync(saved_target, false);
            if (read_spare) Sync(spare.surface, false);
            if (resume) Begin(saved_target, saved_has_depth ? &saved_depth : nullptr);
            memcpy(bound, saved_bound, sizeof bound); memcpy(textured, saved_textured, sizeof textured);
        }
        if (stage < 8)
        {
            textured[stage] = s != nullptr;
            if (s)
                bound[stage] = *s;
        }
    }
#ifdef __ANDROID__
    // Large, regular FVF streams stay in the guest's compact format. The
    // shader performs the same viewport mapping and transform/lighting as
    // Fixed::Convert. Never upload the whole stream for a bounded sub-draw.
    bool DrawRaw(const Gpu::Draw &draw, const Gpu::State &state, const Gpu::VertexLayout &f,
                 VkPrimitiveTopology topology, unsigned count)
    {
        if (!raw_enabled || !raw_vertex || count <= TriangleBatch::Small || f.clip_space ||
            (cpu_clip_lists && topology == VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST) ||
            state.render[9] == 1 || state.vertex_shader.tokens || state.pixel_shader.tokens ||
            draw.shader_inputs || draw.vertex_count > 1000000 || draw.stride > 256 || (draw.stride & 3))
            return false;
        unsigned first = draw.first_vertex, length = count, minimum = 0;
        if (draw.indices)
        {
            const auto mm = std::minmax_element(draw.indices, draw.indices + count);
            minimum = *mm.first;
            if (uint64_t(draw.base_vertex) + *mm.second >= draw.vertex_count) return false;
            first = draw.base_vertex + minimum;
            length = unsigned(*mm.second) - minimum + 1;
            if (length > 4 * count) return false; // sparse: the remapping path transfers less
        }
        auto pipeline = Pipeline(topology, state, false, false, &draw);
        if (!pipeline) return false;
        Raw::Uniforms data{};
        Raw::Fill(data, draw, state, width, height,
                  features.largePoints ? properties.limits.pointSizeRange[0] : 1.f,
                  features.largePoints ? properties.limits.pointSizeRange[1] : 1.f);
        auto set = BindTextures(state, nullptr, &data, sizeof data);
        if (!set) return false;
        EmitTriangles();
        const auto bytes = size_t(length) * draw.stride;
        auto *vbo = Acquire(draws, draw_at, bytes, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT);
        if (!vbo) return false;
        memcpy(vbo->mapped, draw.vertices + size_t(first) * draw.stride, bytes);
        BindDraw(DrawBindings(pipeline, set, state, width, height), vbo->buffer);
        if (draw.indices)
        {
            auto *ibo = Acquire(draws, draw_at, count * 2, VK_BUFFER_USAGE_INDEX_BUFFER_BIT);
            if (!ibo) return false;
            memcpy(ibo->mapped, draw.indices, count * 2);
            BindIndex(ibo->buffer, VK_INDEX_TYPE_UINT16);
            vkCmdDrawIndexed(command, count, 1, 0, -int(minimum), 0);
        }
        else vkCmdDraw(command, count, 1, 0, 0);
        ++draw_count;
        if (f.transformed) ++direct_screen;
        else ++direct_tnl;
        return true;
    }
#endif
    void Draw(const Gpu::Draw &draw, const Gpu::State &state) override
    {
        RenderProfile::Scope profile(RenderProfile::GpuDraw);
        auto f = Gpu::VertexLayout::Of(draw.fvf);
        const bool programmable_vertex = state.vertex_shader.tokens != nullptr;
        if (!active || failed || !draw.vertices ||
            (programmable_vertex
                 ? !draw.shader_inputs || draw.stride < 16 || draw.stride > 256 || draw.stride % 16
                 : draw.stride < f.stride))
            return;
        if (!ContinueBatch())
            return;
        unsigned count = draw.index_count;
        if (!draw.indices)
        {
            if (!draw.primitive_count || draw.first_vertex >= draw.vertex_count)
                return;
            uint64_t requested = draw.primitive_count;
            switch (draw.primitive)
            {
            case Gpu::PointList: break;
            case Gpu::LineList: requested *= 2; break;
            case Gpu::LineStrip: requested += 1; break;
            case Gpu::TriangleList: requested *= 3; break;
            case Gpu::TriangleStrip:
            case Gpu::TriangleFan: requested += 2; break;
            default: return;
            }
            // DP2 draws share a vertex buffer and each names only its own primitives.
            count = unsigned(std::min<uint64_t>(requested, draw.vertex_count - draw.first_vertex));
        }
        if (!count || count > 1000000)
            return;
        VkPrimitiveTopology topology;
        switch (draw.primitive)
        {
        case Gpu::PointList:
            topology = VK_PRIMITIVE_TOPOLOGY_POINT_LIST;
            break;
        case Gpu::LineList:
            topology = VK_PRIMITIVE_TOPOLOGY_LINE_LIST;
            break;
        case Gpu::LineStrip:
            topology = VK_PRIMITIVE_TOPOLOGY_LINE_STRIP;
            break;
        case Gpu::TriangleList:
            topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
            break;
        case Gpu::TriangleStrip:
            topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP;
            break;
        case Gpu::TriangleFan:
            topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_FAN;
            break;
        default:
            return;
        }
#ifdef __ANDROID__
        if (DrawRaw(draw, state, f, topology, count) || failed) return;
#endif
        const bool packed = draw.fvf == (0x4002 | 0x40 | 0x80 | 0x200 | (2u << 16) | (2u << 18)) &&
                            draw.stride == 56 && draw.vertex_count <= 1000000 && draw.vertex_count <= count * 4 &&
                            !programmable_vertex && !state.pixel_shader.tokens && state.render[9] != 1 &&
                            state.render[7] != 2 && !state.render[136] &&
                            state.stage[2][1] <= 1 && state.stage[0][11] == 0 &&
                            (state.stage[1][1] <= 1 || state.stage[1][11] == 1);
        bool packed_matrices = packed;
        if (packed)
            for (unsigned unit = 0; unit < 2; ++unit)
                if (state.stage[unit][24] & 255)
                    for (unsigned i = 0; i < 16; ++i)
                        if (state.texture[unit][i] != (i % 5 == 0 ? 1.0f : 0.0f)) packed_matrices = false;
        if (packed_matrices)
        {
            for (unsigned i = 0; draw.indices && i < count; ++i)
                if (uint64_t(draw.indices[i]) + draw.base_vertex >= draw.vertex_count) return;
            RenderVertices(topology, state, draw.indices != nullptr, false, nullptr, &draw, count);
            return;
        }
        converted.clear();
        converted.reserve(count);
        shader_vertices.clear();
        if (programmable_vertex)
            shader_vertices.reserve(count);
        index_data.clear();
        const bool indexed = draw.indices && (programmable_vertex || state.render[9] != 1);
        if (draw.vertex_count > 1000000)
            return;
        if (indexed)
        {
            vertex_remap.assign(draw.vertex_count, ~0u);
            index_data.reserve(count);
        }
        std::unique_ptr<Fixed::Prepared> prepared;
        if (!programmable_vertex && !f.transformed && !f.clip_space)
            prepared = std::make_unique<Fixed::Prepared>(state);
        unsigned texture_stages = 8, texture_transforms = 0;
        if (!state.pixel_shader.tokens)
        {
            texture_stages = 0;
            while (texture_stages < 8 && state.stage[texture_stages][1] > 1) ++texture_stages;
        }
        // Vertices that come transformed carry their texture coordinates as
        // they are, whatever matrix the stage still has set (the Touhou games
        // draw their sprites so, right after a scene of their own).
        for (unsigned stage = 0; stage < texture_stages && (!f.transformed || f.clip_space); ++stage)
            if (state.stage[stage][24] & 255)
                for (unsigned i = 0; i < 16; ++i)
                    if (state.texture[stage][i] != (i % 5 == 0 ? 1.0f : 0.0f))
                    { texture_transforms |= 1u << stage; break; }
        for (unsigned i = 0; i < count; ++i)
        {
            const uint64_t raw_index =
                draw.indices ? uint64_t(draw.indices[i]) + draw.base_vertex : uint64_t(i) + draw.first_vertex;
            if (raw_index >= draw.vertex_count)
                return;
            const unsigned index = unsigned(raw_index);
            if (indexed)
            {
                if (vertex_remap[index] != ~0u)
                {
                    index_data.push_back(vertex_remap[index]);
                    continue;
                }
                vertex_remap[index] = unsigned(converted.size());
                index_data.push_back(unsigned(converted.size()));
            }
            if (programmable_vertex)
            {
                ShaderVertex v;
                for (auto &r : v.inputs)
                    r = {{0, 0, 0, 1}};
                memcpy(v.inputs, draw.vertices + size_t(index) * draw.stride, draw.stride);
                shader_vertices.push_back(v);
                converted.emplace_back();
                continue;
            }
            auto v = Fixed::Convert(draw.vertices + size_t(index) * draw.stride, f, state, width, height,
                                    prepared.get(), texture_stages, texture_transforms);
            v.point_size = features.largePoints
                               ? std::clamp(v.point_size, properties.limits.pointSizeRange[0],
                                            properties.limits.pointSizeRange[1])
                               : 1;
            converted.push_back(v);
        }
        if (state.render[9] == 1 && !programmable_vertex)
        {
            flat_vertices.clear();
            auto emit = [&](unsigned first, unsigned second, unsigned third, bool triangle)
            {
                const unsigned indices[] = {first, second, third};
                for (unsigned j = 0; j < (triangle ? 3u : 2u); ++j)
                {
                    auto v = converted[indices[j]];
                    v.color = converted[first].color;
                    v.specular = converted[first].specular;
                    flat_vertices.push_back(v);
                }
            };
            if (draw.primitive == Gpu::TriangleList)
                for (unsigned i = 0; i + 2 < count; i += 3)
                    emit(i, i + 1, i + 2, true);
            else if (draw.primitive == Gpu::TriangleFan)
                for (unsigned i = 1; i + 1 < count; ++i)
                    emit(0, i, i + 1, true);
            else if (draw.primitive == Gpu::TriangleStrip)
                for (unsigned i = 0; i + 2 < count; ++i)
                {
                    const size_t start = flat_vertices.size();
                    emit(i, i + 1, i + 2, true);
                    if (i & 1)
                        std::swap(flat_vertices[start + 1], flat_vertices[start + 2]);
                }
            else if (draw.primitive == Gpu::LineList)
                for (unsigned i = 0; i + 1 < count; i += 2)
                    emit(i, i + 1, 0, false);
            else if (draw.primitive == Gpu::LineStrip)
                for (unsigned i = 0; i + 1 < count; ++i)
                    emit(i, i + 1, 0, false);
            if (draw.primitive != Gpu::PointList)
            {
                converted.swap(flat_vertices);
                topology = draw.primitive <= Gpu::LineStrip ? VK_PRIMITIVE_TOPOLOGY_LINE_LIST
                                                            : VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
            }
        }
        if (converted.empty())
            return;
        RenderVertices(topology, state, indexed);
    }
    void EmitTriangles()
    {
#ifdef __ANDROID__
        if (!batch_bindings) return;
        const auto bytes = triangles.vertices.size() * sizeof(Vertex);
        auto *vbo = Acquire(draws, draw_at, bytes, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT);
        if (vbo)
        {
            memcpy(vbo->mapped, triangles.vertices.data(), bytes);
            BindDraw(*batch_bindings, vbo->buffer);
            vkCmdDraw(command, unsigned(triangles.vertices.size()), 1, 0, 0);
        }
        triangles.vertices.clear();
        batch_bindings.reset();
#endif
    }
    void RenderVertices(VkPrimitiveTopology topology, const Gpu::State &state, bool indexed = false,
                        bool glide = false, const GlideUniforms *uniforms = nullptr,
                        const Gpu::Draw *packed = nullptr, unsigned packed_count = 0)
    {
        // Lavapipe can discard clipped triangle-list primitives and corrupt
        // their interpolants. Clip fixed-function lists on the CPU on that
        // driver; Metal and hardware Vulkan keep their native clipping path.
        if (cpu_clip_lists && !glide && !packed && !state.vertex_shader.tokens &&
            topology == VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST &&
            std::any_of(converted.begin(), converted.end(), [](const Vertex &v) {
                const auto &p = v.position;
                return p[0] < -p[3] || p[0] > p[3] || p[1] < -p[3] || p[1] > p[3] ||
                       p[2] < 0 || p[2] > p[3];
            }))
        {
            std::vector<Vertex> clipped;
            const unsigned count = indexed ? unsigned(index_data.size()) : unsigned(converted.size());
            auto distance = [](const Vertex &v, unsigned plane) -> double {
                const auto &p = v.position;
                switch (plane) {
                case 0: return p[2]; case 1: return double(p[3]) - p[2];
                case 2: return double(p[3]) + p[0]; case 3: return double(p[3]) - p[0];
                case 4: return double(p[3]) + p[1]; default: return double(p[3]) - p[1];
                }
            };
            for (unsigned i = 0; i + 2 < count; i += 3)
            {
                std::vector<Vertex> polygon;
                for (unsigned j = 0; j < 3; ++j)
                    polygon.push_back(converted[indexed ? index_data[i+j] : i+j]);
                for (unsigned plane = 0; plane < 6 && !polygon.empty(); ++plane)
                {
                    std::vector<Vertex> next;
                    Vertex a = polygon.back(); double da = distance(a, plane);
                    for (const auto &b : polygon)
                    {
                        const double db = distance(b, plane);
                        if ((da < 0) != (db < 0))
                        {
                            const double t = da / (da - db);
                            Vertex v;
                            auto mix = [](float a, float b, double t) { return float(a + (double(b)-a)*t); };
                            for (unsigned k=0; k<4; ++k) v.position[k] = mix(a.position[k], b.position[k], t);
                            // Colours are affine in screen space; UVs and the
                            // fog/W varyings use homogeneous interpolation.
                            const double screen_t = v.position[3] != 0 ? t*b.position[3]/v.position[3] : t;
                            for (unsigned k=0; k<4; ++k) {
                                v.color[k] = mix(a.color[k], b.color[k], screen_t);
                                v.specular[k] = mix(a.specular[k], b.specular[k], screen_t);
                                for (unsigned unit=0; unit<8; ++unit)
                                    v.tex[unit][k] = mix(a.tex[unit][k], b.tex[unit][k], t);
                            }
                            v.depth = mix(a.depth,b.depth,t); v.point_size = mix(a.point_size,b.point_size,t);
                            for (unsigned k=0; k<6; ++k) v.clip[k] = mix(a.clip[k],b.clip[k],t);
                            if (plane == 0) v.position[2] = 0;
                            else if (plane == 1) v.position[2] = v.position[3];
                            else v.position[(plane-2)/2] = (plane & 1) ? v.position[3] : -v.position[3];
                            next.push_back(v);
                        }
                        if (db >= 0) next.push_back(b);
                        a = b; da = db;
                    }
                    polygon.swap(next);
                }
                for (unsigned j=1; j+1<polygon.size(); ++j) {
                    clipped.push_back(polygon[0]); clipped.push_back(polygon[j]); clipped.push_back(polygon[j+1]);
                }
            }
            converted.swap(clipped);
            indexed = false;
            if (converted.empty()) return;
        }
        auto primitive = topology;
#ifdef __ANDROID__
        // Only lists passed through the software driver's clipping fix.
        // Keep its native strip/fan topology instead of producing new lists.
        const bool can_list = !cpu_clip_lists || topology == VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
        const auto count = merge_draws && can_list && !glide && !packed && !state.vertex_shader.tokens &&
                           !state.pixel_shader.tokens ?
            TriangleBatch::Count(topology, indexed ? index_data.size() : converted.size()) : 0;
        if (count) primitive = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
#endif
        VkPipeline pipeline = Pipeline(primitive, state, glide, packed != nullptr);
        if (!pipeline)
            return;
        VkDescriptorSet set = BindTextures(state, uniforms);
        if (!set)
            return;
        const DrawBindings bindings(pipeline, set, state, width, height);
#ifdef __ANDROID__
        if (count)
        {
            if (batch_bindings && (!batch_bindings->Matches(bindings) ||
                                   triangles.vertices.size() + count > TriangleBatch::Limit))
                EmitTriangles();
            if (batch_bindings) ++merged_draws;
            else batch_bindings = bindings;
            triangles.Append(topology, count, converted, indexed ? &index_data : nullptr);
            ++draw_count;
            return;
        }
        EmitTriangles();
#endif
        const bool shader_input = !glide && state.vertex_shader.tokens;
        const size_t vertex_bytes = packed ? size_t(packed->vertex_count) * packed->stride
                                  : converted.size() * (shader_input ? sizeof(ShaderVertex) : sizeof(Vertex));
        Buffer *buffer = Acquire(draws, draw_at, vertex_bytes, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT);
        if (!buffer)
            return;
        memcpy(buffer->mapped,
               packed ? static_cast<const void *>(packed->vertices)
                      : shader_input ? static_cast<const void *>(shader_vertices.data()) : converted.data(),
               vertex_bytes);
        const VkBuffer vertex_buffer = buffer->buffer;
        VkBuffer index_buffer = VK_NULL_HANDLE;
        if (indexed)
        {
            Buffer *indices =
                Acquire(draws, draw_at, packed ? packed->index_count * 2 : index_data.size() * 4, VK_BUFFER_USAGE_INDEX_BUFFER_BIT);
            if (!indices)
                return;
            memcpy(indices->mapped, packed ? static_cast<const void *>(packed->indices) : index_data.data(),
                   packed ? packed->index_count * 2 : index_data.size() * 4);
            index_buffer = indices->buffer;
        }
        BindDraw(bindings, vertex_buffer);
        if (indexed)
            BindIndex(index_buffer, packed ? VK_INDEX_TYPE_UINT16 : VK_INDEX_TYPE_UINT32);
        if (indexed)
            vkCmdDrawIndexed(command, packed ? packed->index_count : unsigned(index_data.size()), 1, 0, packed ? packed->base_vertex : 0, 0);
        else
            vkCmdDraw(command, packed ? packed_count : unsigned(converted.size()), 1, packed ? packed->first_vertex : 0, 0);
        ++draw_count;
    }
    bool ContinueBatch()
    {
        if (descriptor_sets.size() < 1024)
            return true;
        const auto saved_target = target, saved_depth = depth;
        Gpu::Surface saved_textures[8];
        bool saved_bound[8];
        memcpy(saved_textures, bound, sizeof bound);
        memcpy(saved_bound, textured, sizeof textured);
        const bool depth_present = has_depth;
        End();
        Submit();
        if (!Begin(saved_target, depth_present ? &saved_depth : nullptr))
            return false;
#ifdef __ANDROID__
        // This is a descriptor rollover, not a new guest SetTexture.
        // In particular, do not refresh a feedback snapshot here.
        memcpy(bound, saved_textures, sizeof bound);
        memcpy(textured, saved_bound, sizeof textured);
#else
        for (unsigned i = 0; i < 8; ++i)
            SetTexture(i, saved_bound[i] ? &saved_textures[i] : nullptr);
#endif
        return true;
    }
    void End() override
    {
        active = false;
    }
#ifdef __ANDROID__
    bool HasPendingWork() const override { return recording; }
    void Flush() override
    {
        if (!active) { Submit(); return; }
        // An event query can flush before the logical End. Preserve all
        // bindings so the caller may continue the same batch afterwards.
        const auto saved_target = target, saved_depth = depth;
        const bool saved_has_depth = has_depth;
        Gpu::Surface saved_bound[8]; bool saved_textured[8];
        memcpy(saved_bound, bound, sizeof bound); memcpy(saved_textured, textured, sizeof textured);
        Submit();
        if (Begin(saved_target, saved_has_depth ? &saved_depth : nullptr))
        {
            memcpy(bound, saved_bound, sizeof bound); memcpy(textured, saved_textured, sizeof textured);
        }
    }
#endif
  private:
    void CopyColorToHost()
    {
        VkBufferImageCopy copy = {};
        copy.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        copy.imageExtent = {unsigned(width), unsigned(height), 1};
        vkCmdCopyImageToBuffer(command, color.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, pixels.buffer, 1, &copy);
        HostReadBarrier();
    }
    void Submit(bool readback = false)
    {
        if (!recording)
            return;
        recording = active = false;
        EmitTriangles();
        vkCmdEndRenderPass(command);
#ifdef __ANDROID__
        RestoreSpare();
#endif
        Barrier(color, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                VK_IMAGE_ASPECT_COLOR_BIT);
        staging_current = readback;
        if (readback) CopyColorToHost();
        MarkRendered();
        FinishCommand();
    }
    void MarkRendered()
    {
        dirty = true;
        depth_dirty = has_depth;
        InvalidateTextures(target.bits);
    }
    void HostReadBarrier()
    {
        VkMemoryBarrier barrier{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
        barrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        barrier.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
        vkCmdPipelineBarrier(command, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0, 1,
                             &barrier, 0, nullptr, 0, nullptr);
    }
    bool SubmitBuffer(VkCommandBuffer buffer, VkFence done, VkSemaphore available, VkSemaphore finished)
    {
        if (!Good(vkEndCommandBuffer(buffer), "command end"))
            return false;
        VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};
        submit.commandBufferCount = 1;
        submit.pCommandBuffers = &buffer;
        VkPipelineStageFlags stage = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
        if (available) { submit.waitSemaphoreCount = 1; submit.pWaitSemaphores = &available; submit.pWaitDstStageMask = &stage; }
        if (finished) { submit.signalSemaphoreCount = 1; submit.pSignalSemaphores = &finished; }
        if (!Good(vkQueueSubmit(queue, 1, &submit, done), "submit"))
            return false;
        ++submitted;
        return true;
    }
    bool FinishCommand(VkSemaphore available = VK_NULL_HANDLE, VkSemaphore finished = VK_NULL_HANDLE)
    {
        if (!SubmitBuffer(command, fence, available, finished)) return false;
        pending = true;
        return true;
    }
  public:
#ifndef __ANDROID__
    bool AttachX11(void *display, unsigned long window)
    {
        if (!presentation_support || failed) return false;
        auto made = std::make_unique<Presentation::Desktop>();
        if (!made->Open(instance, physical, device, queue, family, display, window)) return false;
        desktop = std::move(made);
        return true;
    }
    bool AttachScreen(unsigned w, unsigned h, const std::vector<uint64_t> &layouts)
    {
        // No display engine shows the memory of a software renderer.
        if (!buffer_support || failed || properties.deviceType == VK_PHYSICAL_DEVICE_TYPE_CPU) return false;
        auto made = std::make_unique<Presentation::Buffers>();
        if (!made->Open(instance, physical, device, queue, family, w, h, layouts, foreign_support)) return false;
        buffers = std::move(made);
        return true;
    }
    void Detach()
    {
        Wait(); desktop.reset(); buffers.reset();
        Drop(indexed_image); Drop(indexed_upload);
        indexed_width = indexed_height = 0;
    }
    bool CanPresentIndexed(int w, int h, int pitch) const
    {
        return blits_enabled && desktop && !failed && w >= 256 && w <= 4096 && h > 0 && h <= 4093 && pitch >= w;
    }
    bool PresentIndexed(const unsigned char *bits, int w, int h, int pitch, const unsigned *palette,
                        int ww, int wh, int cw, int ch)
    {
        if (!CanPresentIndexed(w, h, pitch) || !bits || !palette || cw <= 0 || ch <= 0 || active) return false;
        Submit();
        if (!Wait()) return false;
        const bool fresh = w != indexed_width || h != indexed_height;
        if (fresh)
        {
            Drop(indexed_image);
            if (!MakeImage(indexed_image, w, h + 3, VK_FORMAT_R8_UNORM,
                           VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT, VK_IMAGE_ASPECT_COLOR_BIT) ||
                !MakeBuffer(indexed_upload, size_t(w) * (h + 3), VK_BUFFER_USAGE_TRANSFER_SRC_BIT)) return false;
            indexed_width = w;
            indexed_height = h;
        }
        // The page may change palette without changing a single pixel.
        // Copy exactly the valid bytes of each row, excluding any padding.
        auto *p = static_cast<unsigned char *>(indexed_upload.mapped);
        if (pitch == w) memcpy(p, bits, size_t(w) * h);
        else for (int y = 0; y < h; ++y) memcpy(p + size_t(y) * w, bits + size_t(y) * pitch, w);
        p += size_t(w) * h;
        for (int i = 0; i < 256; ++i)
        {
            p[i] = (palette[i] >> 16) & 255;
            p[w + i] = (palette[i] >> 8) & 255;
            p[2 * w + i] = palette[i] & 255;
        }
        if (!desktop->Acquire(ww, wh) || !StartCommand()) return false;
        Barrier(indexed_image, fresh ? VK_IMAGE_LAYOUT_UNDEFINED : VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_ASPECT_COLOR_BIT);
        VkBufferImageCopy copy = {};
        copy.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        copy.imageExtent = {unsigned(w), unsigned(h + 3), 1};
        vkCmdCopyBufferToImage(command, indexed_upload.buffer, indexed_image.image,
                               VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &copy);
        Barrier(indexed_image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                VK_IMAGE_ASPECT_COLOR_BIT);
        const unsigned format[] = {255, 255, 255, 8, unsigned(cw), unsigned(ch), 0, 0};
        desktop->Record(command, indexed_image.view, cw, ch, format);
        return FinishCommand(desktop->Available(), desktop->Finished()) && desktop->Present();
    }
#else
    bool AttachX11(void *, unsigned long) { return false; }
    bool AttachScreen(unsigned, unsigned, const std::vector<uint64_t> &) { return false; }
    void Detach() { InvalidateAndroid(); }
    bool CanPresentIndexed(int, int, int) const { return false; }
    bool PresentIndexed(const unsigned char *, int, int, int, const unsigned *, int, int, int, int) { return false; }
#endif
#ifdef __ANDROID__
    static bool ResidentColor(const unsigned char *bits, const Gpu::Surface &s,
                              bool invalid, bool initialized, bool newer)
    {
        return bits && s.bits == bits && s.session_scanout && !invalid && initialized && newer &&
            ((s.bit_count == 32 && s.r_mask == 0xff0000 && s.g_mask == 0xff00 && s.b_mask == 0xff) ||
             (s.bit_count == 16 && s.r_mask == 0x7c00 && s.g_mask == 0x3e0 && s.b_mask == 0x1f && !s.a_mask));
    }
    bool ResidentTarget(const unsigned char *bits) const
    {
        return ResidentColor(bits, target, color_invalid, color_initialized, dirty || recording);
    }
    bool ResidentSpare(const unsigned char *bits) const
    {
        return ResidentColor(bits, spare.surface, spare.invalid, spare.initialized, spare.dirty);
    }
    bool ShowSpare(const unsigned char *bits) const
    {
        return ResidentSpare(bits) && (!ResidentTarget(bits) || spare.revision > color_revision);
    }
#endif
    bool CanScanout(const unsigned char *bits) const override
    {
#ifdef __ANDROID__
        return CanPresentAndroid() && (ResidentTarget(bits) || ResidentSpare(bits));
#else
        auto usable = [&](const Gpu::Surface &s, bool invalid, bool initialized) {
            return s.bits && s.bits == bits && !invalid && initialized &&
                ((s.bit_count == 16 && s.r_mask == 0x7c00 && s.g_mask == 0x3e0 && s.b_mask == 0x1f) ||
                 (s.bit_count == 32 && s.r_mask == 0xff0000 && s.g_mask == 0xff00 && s.b_mask == 0xff));
        };
        return (desktop || buffers) && !failed && (usable(target, color_invalid, color_initialized) ||
            usable(spare.surface, spare.invalid, spare.initialized));
#endif
    }
    // Draws the picture at `bits` with `record`, behind the commands that are
    // still being recorded, and submits both.
    template <class Record>
    bool Show(const unsigned char *bits, bool append, int canvas_width, int canvas_height, Record &&record,
              VkSemaphore available, VkSemaphore finished)
    {
        if (append)
        {
            recording = active = false;
            EmitTriangles();
            vkCmdEndRenderPass(command);
#ifdef __ANDROID__
            RestoreSpare();
#endif
            Barrier(color, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                    VK_IMAGE_ASPECT_COLOR_BIT);
            staging_current = false;
            MarkRendered();
        }
        else if (!StartCommand()) return false;
#ifdef __ANDROID__
        if (!bits)
        {
            record(VK_NULL_HANDLE, nullptr);
            return FinishCommand(available, finished);
        }
        const bool cached = ShowSpare(bits);
#else
        const bool cached = bits == spare.surface.bits;
#endif
        const auto &s = cached ? spare.surface : target;
        auto &image = cached ? spare.image : color;
        Barrier(image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_IMAGE_ASPECT_COLOR_BIT);
        unsigned maximum[] = {255, 255, 255, 0, unsigned(canvas_width ? canvas_width : s.width),
                              unsigned(canvas_height ? canvas_height : s.height), 0, 0};
        if (s.bit_count == 16) maximum[0] = maximum[1] = maximum[2] = 31;
        record(image.view, maximum);
        Barrier(image, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_ASPECT_COLOR_BIT);
        return FinishCommand(available, finished);
    }
#ifndef __ANDROID__
    bool Present(const unsigned char *bits, int w, int h, int canvas_width, int canvas_height)
    {
        if (!desktop || !CanScanout(bits)) return false;
        // A recording already owns an idle command buffer. Append the desktop
        // pass to it, so presentation needs no intermediate submit/fence wait.
        const bool append = recording;
        if (!append && !Wait()) return false;
        if (!desktop->Acquire(w, h)) return false;
        return Show(bits, append, canvas_width, canvas_height, [&](VkImageView view, unsigned *maximum) {
                   desktop->Record(command, view, int(maximum[4]), int(maximum[5]), maximum);
               }, desktop->Available(), desktop->Finished()) && desktop->Present();
    }
    bool Draw(const unsigned char *bits, const ScreenArea &area, int canvas_width, int canvas_height, ScreenBuffer &shown)
    {
        if (!buffers || !CanScanout(bits) || area.width <= 0 || area.height <= 0) return false;
        const bool append = recording;
        if (!append && !Wait()) return false;
        buffers->Next();
        bool fenced = false;
        if (!Show(bits, append, canvas_width, canvas_height, [&](VkImageView view, unsigned *maximum) {
                maximum[6] = unsigned(area.width); maximum[7] = unsigned(area.height);
                buffers->Record(command, view, {float(area.x), float(area.y), float(area.width), float(area.height), 0, 1}, maximum);
            }, VK_NULL_HANDLE, buffers->Finished()) || !buffers->Take(shown, fenced)) return false;
        return fenced || Wait();
    }
#else
    bool Present(const unsigned char *, int, int, int, int) { return false; }
    bool Draw(const unsigned char *, const ScreenArea &, int, int, ScreenBuffer &) { return false; }
    bool CanPresentAndroid() const { return presentation_support && !failed; }
    void InvalidateAndroid()
    {
        // A native window has only one producer: release the WSI connection
        // before Android's CPU buffer lock can take over.
        if (android) android->Detach();
    }
    AndroidStats Statistics() const
    {
        return {submitted, draw_count, pipeline_count, texture_uploads, readbacks, descriptor_count,
                blit_count, present_count, resident_count, ram_count, skipped_count,
                native_bgra_uploads, native_bc_uploads, decoded_uploads, texture_hits, merged_draws,
                direct_tnl, direct_screen, android ? android->PipelineBuilds() : 0, alternate_count,
                android ? android->ExtraRamBytes() : 0, draw_cache.writes, draw_cache.skipped};
    }
    N98Display::Result PresentAndroid(const N98Display::Frame &frame, ANativeWindow *window)
    {
        // A permanent error can leave an acquire semaphore unconsumed or
        // only part of the presenter initialized. Discard it entirely.
        const auto fallback = [&]() { android.reset(); return N98Display::Fallback; };
        if (!CanPresentAndroid() || !window || !frame.Valid() || active) return fallback();
        uint64_t revision = 0;
        const auto *bits = frame.surface.bits;
        if (frame.resident)
        {
            if (!CanScanout(bits)) return fallback();
            const bool cached = ShowSpare(bits);
            const auto &s = cached ? spare.surface : target;
            if (s.width != frame.surface.width || s.height != frame.surface.height ||
                s.pitch != frame.surface.stride || s.bit_count != unsigned(frame.surface.depth))
                return fallback();
            revision = cached ? spare.revision : color_revision;
        }
#ifdef NEO98_ANDROID_TRIAL
        trialGpu.begin();
#endif
        const bool append = recording;
        if (!android)
        {
            android = std::make_unique<Presentation::Android>();
            if (!android->Open(instance, physical, device, queue, family, pipeline_cache)) return fallback();
        }
        if (!android->SelectSlot(frame, !append && pending, pool)) return fallback();
        if (!append && !android->Extra() && !Wait()) return fallback();
#ifdef NEO98_ANDROID_TRIAL
        trialGpu.mark(TrialGpu::Wait);
#endif
        const auto acquired = android->Acquire(window, frame, revision);
        if (acquired == N98Display::Unchanged)
        {
            ++skipped_count;
            return acquired;
        }
        if (acquired == N98Display::Retry) return acquired;
        if (acquired != N98Display::Ready) return fallback();
#ifdef NEO98_ANDROID_TRIAL
        trialGpu.mark(TrialGpu::Window);
#endif
        // Append the display pass to a retained renderer command, if any.
        // A RAM frame samples the presenter's own uploads instead of a target.
        if (android->Extra()) {
            auto buffer = android->ExtraCommand();
            const auto done = android->ExtraFence();
            if (!BeginBuffer(buffer, done)) return fallback();
            android->Record(buffer, VK_NULL_HANDLE);
            if (!SubmitBuffer(buffer, done, android->Available(), android->Finished())) return fallback();
            android->SubmittedExtra();
        }
        else if (!Show(frame.resident ? bits : nullptr, append, 0, 0, [&](VkImageView view, unsigned *) {
                android->Record(command, view);
            }, android->Available(), android->Finished())) return fallback();
#ifdef NEO98_ANDROID_TRIAL
        trialGpu.mark(TrialGpu::Commands);
#endif
        const auto presented = android->Present();
#ifdef NEO98_ANDROID_TRIAL
        trialGpu.mark(TrialGpu::Present);
#endif
        if (presented == N98Display::Retry) return presented;
        if (presented != N98Display::Ready) return fallback();
        ++present_count;
        if (android->Extra()) ++alternate_count;
        if (frame.resident) ++resident_count;
        else ++ram_count;
        return N98Display::Ready;
    }
#endif
    bool CopyColor(const Gpu::Surface &src, const Gpu::Surface &dst) override
    {
        // OpenGL advertises PFD_SWAP_COPY. Keep the back buffer for the
        // next draw and let the presenter sample a separate front image.
        if (!blits_enabled || active || failed || !color_initialized || !RetainsColor(src) ||
            !Texture::PlainBGRA(src) || !Texture::PlainBGRA(dst) || src.bits == dst.bits ||
            src.width != dst.width || src.height != dst.height || src.a_mask != dst.a_mask ||
            src.pitch != dst.pitch || src.depth || dst.depth || src.faces || dst.faces ||
            src.level_count || dst.level_count || src.slices || dst.slices)
            return false;
        // SelectColor finishes the back buffer and preserves any unrelated
        // spare image before reusing its storage. Both attachments share
        // the existing depth image, which this copy must leave untouched.
        if (!SelectColor(dst) || !StartCommand()) return false;
        Barrier(color, color_initialized ? VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL : VK_IMAGE_LAYOUT_UNDEFINED,
                VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_ASPECT_COLOR_BIT);
        VkImageCopy copy = {};
        copy.srcSubresource = copy.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        copy.extent = {unsigned(width), unsigned(height), 1};
        vkCmdCopyImage(command, spare.image.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                       color.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &copy);
        Barrier(color, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                VK_IMAGE_ASPECT_COLOR_BIT);
        if (!FinishCommand()) return false;
        target = dst;
        color_invalid = staging_current = false;
        color_initialized = dirty = true;
#ifdef __ANDROID__
        color_revision = ++next_revision;
#endif
        InvalidateTextures(dst.bits);
        SwapColor();
        ++blit_count;
        return true;
    }
    bool HasPresentation() const
    {
#ifdef __ANDROID__
        return CanPresentAndroid();
#else
        return desktop || buffers;
#endif
    }
    bool BlitColor(const Gpu::Surface &dst, const int *d, const Gpu::Surface *src, const int *s,
                   unsigned fill, bool flip_buffer) override
    {
        auto valid = [flip_buffer](const Gpu::Surface &image, const int *r) {
            const bool rgb555 = flip_buffer && image.bits && image.width <= 4096 && image.height <= 4096 &&
                !image.fourcc && !image.indexed && !image.bump && !image.color_key &&
                image.bit_count == 16 && image.pitch >= image.width * 2 && image.r_mask == 0x7c00 &&
                image.g_mask == 0x3e0 && image.b_mask == 0x1f && !image.a_mask;
            return r && (rgb555 || Texture::PlainBGRA(image)) && !image.depth && !image.faces &&
                   !image.level_count && !image.slices && size_t(image.pitch) * image.height <= 0xffffffffu &&
                   r[0] >= 0 && r[1] >= 0 && r[2] > r[0] && r[3] > r[1] &&
                   r[2] <= image.width && r[3] <= image.height;
        };
        if (!blits_enabled || failed || active || !valid(dst, d)) return false;
        if (flip_buffer)
        {
            if (!HasPresentation() || !src || !valid(*src, s) || src->bit_count != dst.bit_count ||
                src->a_mask != dst.a_mask ||
                src->bits == dst.bits || recording || !Begin(dst, nullptr)) return false;
            End();
        }
        if (!recording || !RetainsColor(dst)) return false;
        if (!src)
        {
            active = true;
            Clear(1, dst.a_mask ? fill : fill | 0xff000000u, 0, 0, d, 1, {});
            End();
            ++blit_count;
            return true;
        }
        if (!valid(*src, s) || src->a_mask != dst.a_mask || blit_sets >= BlitLimit) return false;
        // Only host-current, disjoint sources may be uploaded without a Sync.
        auto aliases = [&](const Gpu::Surface &other) {
            if (!other.bits) return false;
            const uintptr_t a = uintptr_t(src->bits), b = uintptr_t(other.bits);
            return a >= b ? a - b < size_t(other.pitch) * other.height :
                            b - a < size_t(src->pitch) * src->height;
        };
        if (aliases(target) || aliases(spare.surface) || aliases(depth)) return false;
        if (!blit_pipeline)
        {
            using Presentation::Painter;
            if (blit_descriptors || !Painter::ImageLayout(device, blit_descriptors, blit_layout) ||
                !Painter::ImagePipeline(device, pass, blit_layout, Vulkan_blit_frag, sizeof Vulkan_blit_frag,
                                        blit_pipeline, pipeline_cache)) return false;
        }
        auto *texture = TextureImage(*src);
        VkSampler sampler = Sampler({}, 0);
        if (!texture || !sampler) return false;
        VkDescriptorSetAllocateInfo allocation{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
        allocation.descriptorPool = descriptor_pool;
        allocation.descriptorSetCount = 1;
        allocation.pSetLayouts = &blit_descriptors;
        VkDescriptorSet set;
        if (!Good(vkAllocateDescriptorSets(device, &allocation, &set), "blit descriptor")) return false;
        ++blit_sets;
        VkDescriptorImageInfo image{sampler, texture->image.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        VkWriteDescriptorSet write{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
        write.dstSet = set;
        write.descriptorCount = 1;
        write.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        write.pImageInfo = &image;
        vkUpdateDescriptorSets(device, 1, &write, 0, nullptr);
        const int rects[] = {d[0], d[1], d[2] - d[0], d[3] - d[1], s[0], s[1], s[2] - s[0], s[3] - s[1]};
        EmitTriangles(); // a cached blit source may not have ended the pass
#ifdef __ANDROID__
        draw_cache.Reset(); // the blit owns its pipeline, layout, viewport and scissor
#endif
        VkRect2D scissor{{d[0], d[1]}, {unsigned(rects[2]), unsigned(rects[3])}};
        VkViewport viewport{float(d[0]), float(d[1]), float(rects[2]), float(rects[3]), 0, 1};
        vkCmdSetViewport(command, 0, 1, &viewport);
        vkCmdSetScissor(command, 0, 1, &scissor);
        vkCmdBindPipeline(command, VK_PIPELINE_BIND_POINT_GRAPHICS, blit_pipeline);
        vkCmdBindDescriptorSets(command, VK_PIPELINE_BIND_POINT_GRAPHICS, blit_layout, 0, 1, &set, 0, nullptr);
        vkCmdPushConstants(command, blit_layout, VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof rects, rects);
        vkCmdDraw(command, 3, 1, 0, 0);
        ++blit_count;
        return true;
    }
    void Sync(const Gpu::Surface &surface, bool will_write) override
    {
        // Texture uploads copy their bytes into private staging buffers.
        // CPU access to an unrelated surface need not split a retained pass.
        if (surface.bits == target.bits || surface.bits == spare.surface.bits || surface.bits == depth.bits)
            Submit(surface.bits == target.bits);
        if (surface.bits == target.bits)
        {
            DownloadColor();
            if (will_write)
                color_invalid = true;
        }
        if (surface.bits && surface.bits == spare.surface.bits)
        {
            Wait(); SwapColor(); DownloadColor();
            if (will_write) color_invalid = true;
            SwapColor();
        }
        if (surface.bits == depth.bits)
        {
            DownloadDepth();
            if (will_write)
                depth_invalid = true;
        }
        if (will_write) InvalidateTextures(surface.bits);
    }
    void CpuAccess(const unsigned char *bits, bool write) override
    {
#ifdef __ANDROID__
        if (!bits) return;
        // A bottom-up GDI DC may start on an interior row of a surface.
        // Pass the allocation base to Sync, including for the inactive image.
        for (const auto *image : {&target, &spare.surface, &depth}) {
            if (!image->bits || image->gpu_only_depth || uintptr_t(bits) < uintptr_t(image->bits)) continue;
            if (uintptr_t(bits) - uintptr_t(image->bits) < size_t(image->pitch) * image->height) {
                const auto surface = *image;
                Sync(surface, write);
                return;
            }
        }
        if (write) InvalidateTextures(bits);
#else
        if (!bits || (bits != target.bits && bits != spare.surface.bits && bits != depth.bits)) return;
        Gpu::Surface surface; surface.bits = const_cast<unsigned char *>(bits);
        Sync(surface, write);
#endif
    }
    void SyncDepth(const Gpu::Surface &s) override
    {
        Submit();
        if (s.bits == depth.bits)
        {
            DownloadDepth();
            depth_invalid = true;
        }
    }
    void Forget(unsigned owner, unsigned handle) override
    {
        if (active)
            End();
        Wait();
        for (auto &t : textures)
            if ((t->surface.owner == owner && t->surface.handle == handle)
#ifdef __ANDROID__
                || std::any_of(t->inputs.begin(), t->inputs.end(), [&](const auto &input) {
                    return input.owner == owner && input.handle == handle;
                })
#endif
            )
            {
#ifdef __ANDROID__
                Untrack(*t);
#endif
                Drop(t->image);
                t->current = false;
            }
        if (target.owner == owner && target.handle == handle)
        {
            dirty = false;
            target.bits = nullptr;
            color_invalid = true;
        }
        if (depth.owner == owner && depth.handle == handle)
        {
            depth_dirty = false;
            depth_invalid = true;
        }
        for (size_t i = 0; i < kept_depths.size(); ++i)
            if (kept_depths[i].owner == owner && kept_depths[i].handle == handle)
                kept_depths.erase(kept_depths.begin() + long(i--));
        if (spare.surface.owner == owner && spare.surface.handle == handle)
            DropSpare();
    }
    void Release(const unsigned char *bits, unsigned long bytes) override
    {
        if (active)
            End();
        Wait();
        auto contains = [&](const unsigned char *p)
        { return uintptr_t(p) >= uintptr_t(bits) && uintptr_t(p) - uintptr_t(bits) < bytes; };
        auto overlaps = [&](const Gpu::Surface &s) {
#ifdef __ANDROID__
            if (!s.bits || !bytes) return false;
            if (!s.gpu_only_depth && uintptr_t(s.bits) < uintptr_t(bits))
                return uintptr_t(bits) - uintptr_t(s.bits) < size_t(s.pitch) * s.height;
#endif
            return contains(s.bits);
        };
        if (overlaps(target))
        {
            dirty = false;
            target.bits = nullptr;
            color_invalid = true;
        }
        if (overlaps(depth))
        {
            depth_dirty = false;
            depth_invalid = true;
        }
        if (overlaps(spare.surface))
            DropSpare();
        for (auto &t : textures)
            if (contains(t->surface.bits)
#ifdef __ANDROID__
                || std::any_of(t->inputs.begin(), t->inputs.end(), [&](const auto &input) {
                    return input.Overlaps(bits, bytes);
                })
#endif
            )
            {
#ifdef __ANDROID__
                Untrack(*t);
#endif
                Drop(t->image);
                t->current = false;
            }
    }
    void FillDepth(const Gpu::Surface &s, const int *rect, float value) override
    {
        SyncDepth(s);
        if (!s.bits || !s.bit_count || s.bit_count > 32)
            return;
        unsigned bits = s.z_bits ? s.z_bits : s.bit_count;
        if (bits > 32)
            return;
        uint64_t mask = bits == 32 ? 0xffffffffull : (1ull << bits) - 1;
        unsigned packed = unsigned(std::clamp(value, 0.0f, 1.0f) * double(mask) + 0.5),
                 stride = (s.bit_count + 7) / 8;
        int left = rect ? std::clamp(rect[0], 0, s.width) : 0,
            top = rect ? std::clamp(rect[1], 0, s.height) : 0,
            right = rect ? std::clamp(rect[2], left, s.width) : s.width,
            bottom = rect ? std::clamp(rect[3], top, s.height) : s.height;
        for (int y = top; y < bottom; ++y)
            for (int x = left; x < right; ++x)
            {
                auto *p = s.bits + y * s.pitch + x * stride;
                unsigned old = 0;
                memcpy(&old, p, stride);
                unsigned v = (old & ~unsigned(mask)) | packed;
                memcpy(p, &v, stride);
            }
    }
    void DrawGlide(unsigned primitive, const Gpu::GlideVertex *vertices, unsigned count,
                   const Gpu::GlideState &g) override
    {
        if (!active || failed || !Glide() || !vertices || !count || count > 1000000)
            return;
        if (!ContinueBatch())
            return;
        VkPrimitiveTopology topology;
        switch (primitive)
        {
        case Gpu::PointList:
            topology = VK_PRIMITIVE_TOPOLOGY_POINT_LIST;
            break;
        case Gpu::LineList:
            topology = VK_PRIMITIVE_TOPOLOGY_LINE_LIST;
            break;
        case Gpu::TriangleList:
            topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
            break;
        default:
            return;
        }
        Gpu::State state;
        state.viewport_width = width;
        state.viewport_height = height;
        state.render[7] = g.depth_mode != 0;
        state.render[14] = g.depth_mask;
        state.render[23] = (g.depth_function & 7) + 1;
        state.render[22] = 1;
        state.render[168] = (g.rgb_mask ? 7 : 0) | (g.alpha_mask ? 8 : 0);
        state.render[174] = 1;
        memcpy(state.scissor, g.clip, sizeof state.scissor);
        auto blend = [](unsigned v, bool destination)
        {
            // GR_BLEND_ to D3DBLEND_, with separate color/alpha factors.
            static const unsigned factors[] = {1, 5, 9, 7, 2, 6, 10, 8};
            if (v == 2)
                return destination ? 3u : 9u;
            if (v == 6)
                return destination ? 4u : 10u;
            if (v == 15)
                return destination ? 3u : 11u;
            return v < 8 ? factors[v] : 1u;
        };
        state.render[27] =
            !(g.rgb_source == 4 && g.rgb_destination == 0 && g.alpha_source == 4 && g.alpha_destination == 0);
        state.render[19] = blend(g.rgb_source, false);
        state.render[20] = blend(g.rgb_destination, true);
        state.render[206] = 1;
        state.render[207] = blend(g.alpha_source, false);
        state.render[208] = blend(g.alpha_destination, true);
        GlideUniforms u;
        const unsigned color[] = {g.color_function, g.color_factor, g.color_local, g.color_other};
        const unsigned alpha[] = {g.alpha_function, g.alpha_factor, g.alpha_local, g.alpha_other};
        memcpy(u.color, color, sizeof color);
        memcpy(u.alpha, alpha, sizeof alpha);
        for (unsigned i = 0; i < 2; ++i)
        {
            const auto &t = g.tmu[i];
            u.tmu_rgb[i][0] = t.rgb_function;
            u.tmu_rgb[i][1] = t.rgb_factor;
            u.tmu_rgb[i][2] = unsigned(t.rgb_invert) | (unsigned(t.alpha_invert) << 1);
            u.tmu_rgb[i][3] = t.textured && textured[i];
            u.tmu_alpha[i][0] = t.alpha_function;
            u.tmu_alpha[i][1] = t.alpha_factor;
            u.tmu_alpha[i][3] = t.mipmap != 0;
            const float w = float(std::max(t.width, 1)), h = float(std::max(t.height, 1));
            u.tex_scale[i] = {{(w >= h ? 1 : h / w) / 256, (h >= w ? 1 : w / h) / 256, t.lod_bias,
                               g.scale > 1 ? std::log2(g.scale) : 0}};
            u.detail[i] = {{float(t.detail_bias), float(t.detail_scale), t.detail_max, 0}};
            state.stage[i][13] = t.clamp_s ? 3 : 1;
            state.stage[i][14] = t.clamp_t ? 3 : 1;
            state.stage[i][16] = t.mag_bilinear ? 2 : 1;
            state.stage[i][17] = t.min_bilinear ? 2 : 1;
            state.stage[i][18] = t.mipmap ? 2 : 1;
        }
        u.constant_color = Fixed::Color(g.constant_color);
        u.constant_other = Fixed::Color(g.constant_split ? g.constant_other : g.constant_color);
        u.fog_color = Fixed::Color(g.fog_color);
        u.flags[0] = g.color_invert;
        u.flags[1] = g.alpha_invert;
        u.flags[2] = unsigned(g.chroma_key) | (unsigned(g.alpha_bit_test) << 1);
        u.flags[3] = g.chroma_value & 0xffffff;
        u.tests[0] = g.alpha_test & 7;
        u.tests[1] = g.alpha_reference & 255;
        u.tests[2] = g.fog_mode;
        u.tests[3] = g.depth_mode;
        u.depth[0] = g.depth_bias;
        for (unsigned i = 0; i < 64; ++i)
            u.fog_table[i] = float(g.fog_table[i]);
        converted.clear();
        converted.reserve(count);
        for (unsigned i = 0; i < count; ++i)
        {
            const auto &v = vertices[i];
            Vertex out;
            out.position = {{v.x * g.scale * 2 / width - 1, v.y * g.scale * 2 / height - 1, .5f, 1}};
            out.color = {{v.r, v.g, v.b, v.a}};
            out.specular[0] = v.oow;
            out.depth = v.ooz;
            out.point_size = features.largePoints ? std::clamp(g.scale, properties.limits.pointSizeRange[0],
                                                               properties.limits.pointSizeRange[1])
                                                  : 1;
            out.tex[0] = {{v.s0, v.t0, v.q0, 1}};
            out.tex[1] = {{v.s1, v.t1, v.q1, 1}};
            converted.push_back(out);
        }
        RenderVertices(topology, state, false, true, &u);
    }

  private:
    struct ShaderVertex
    {
        Fixed::Vec inputs[16];
    };
    std::vector<ShaderVertex> shader_vertices;
    std::vector<unsigned char> scratch;
    std::vector<Vertex> converted;
    std::vector<Vertex> flat_vertices;
    std::vector<unsigned> vertex_remap, index_data;
};
Vulkan *installed = nullptr;
#ifdef __ANDROID__
std::unique_ptr<Vulkan> &AndroidBackend()
{
    static std::unique_ptr<Vulkan> backend;
    return backend;
}
#endif
} // namespace
Gpu::Backend *Install()
{
    // Register our destructor after the loader/layers initialized their globals.
    // Otherwise RADV's mapping support can shut down before vkUnmapMemory.
#ifdef __ANDROID__
    if (installed) return installed;
    auto value = std::make_unique<Vulkan>();
    if (!value->Open()) return nullptr;
    // As on Linux, initialize the owning static only after the driver.
    // Explicit EndSession frees it, and the next guest can install anew.
    auto &backend = AndroidBackend();
    backend = std::move(value);
#else
    static std::unique_ptr<Vulkan> backend = []
    {
        auto value = std::make_unique<Vulkan>();
        if (!value->Open())
            value.reset();
        return value;
    }();
#endif
    installed = backend.get();
    return installed;
}
bool AttachX11(void *display, unsigned long window)
{
    auto *backend = static_cast<Vulkan *>(Install());
    return backend && backend->AttachX11(display, window);
}
bool AttachScreen(unsigned width, unsigned height, const unsigned long long *layouts, unsigned count)
{
    auto *backend = static_cast<Vulkan *>(Install());
    return backend && backend->AttachScreen(width, height, {layouts, layouts + count});
}
void Detach() { if (installed) installed->Detach(); }
bool CanPresent(const unsigned char *bits)
{
    return installed && installed->CanScanout(bits);
}
bool CanPresentIndexed(int width, int height, int pitch)
{
    return installed && installed->CanPresentIndexed(width, height, pitch);
}
bool PresentIndexed(const unsigned char *bits, int width, int height, int pitch, const unsigned *palette,
                    int ww, int wh, int cw, int ch)
{
    return installed && installed->PresentIndexed(bits, width, height, pitch, palette, ww, wh, cw, ch);
}
bool Present(const unsigned char *bits, int width, int height, int canvas_width, int canvas_height)
{
    return installed && installed->Present(bits, width, height, canvas_width, canvas_height);
}
bool Draw(const unsigned char *bits, const ScreenArea &area, int canvas_width, int canvas_height, ScreenBuffer &shown)
{
    return installed && installed->Draw(bits, area, canvas_width, canvas_height, shown);
}
void ReadScanout(const unsigned char *bits)
{
    if (auto *b = installed)
    { Gpu::Surface s; s.bits = const_cast<unsigned char *>(bits); b->Sync(s, false); }
}
#ifdef __ANDROID__
AndroidStats Statistics() { return installed ? installed->Statistics() : AndroidStats{}; }
const char *DeviceName() { return installed ? installed->Name() : ""; }
bool CanPresentAndroid() { return installed && installed->CanPresentAndroid(); }
N98Display::Result PresentAndroid(const N98Display::Frame &frame, ANativeWindow *window)
{
    return installed ? installed->PresentAndroid(frame, window) : N98Display::Fallback;
}
void InvalidateAndroid() { if (installed) installed->InvalidateAndroid(); }
void EndSession()
{
    if (!installed) return;
    installed->SavePipelines();
    installed = nullptr;
    AndroidBackend().reset();
}
#endif
} // namespace HostVulkan
