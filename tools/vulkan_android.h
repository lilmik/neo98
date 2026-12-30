// SPDX-License-Identifier: GPL-2.0-or-later
// Included by host_vulkan.cpp. The Android producer shares the rendering
// queue and draws directly into its swapchain, with no CPU readback.
#pragma once
#include "../mobile/core/DisplayFrame.h"
#ifdef NEO98_ANDROID_TRIAL
#include "../mobile/android/native/tests/TrialSurface.h"
#endif
#include <android/native_window.h>
#include <vulkan/vulkan_android.h>
#include <algorithm>

namespace HostVulkan::Presentation
{
class Android final
{
    VkInstance instance = VK_NULL_HANDLE;
    VkPhysicalDevice physical = VK_NULL_HANDLE;
    VkDevice device = VK_NULL_HANDLE;
    VkQueue queue = VK_NULL_HANDLE;
    unsigned family = 0;
    VkDeviceSize max_storage = 0;
    ANativeWindow *window = nullptr;
    VkSurfaceKHR surface = VK_NULL_HANDLE;
    VkSwapchainKHR swapchain = VK_NULL_HANDLE;
    VkExtent2D extent{}, source{};
    VkSurfaceTransformFlagBitsKHR transform{};
    VkRenderPass pass = VK_NULL_HANDLE;
    VkFormat pass_format = VK_FORMAT_UNDEFINED;
    VkPipelineCache cache = VK_NULL_HANDLE;
    unsigned long long pipeline_builds = 0;
    VkPipeline ram_pipeline = VK_NULL_HANDLE, texture_pipeline = VK_NULL_HANDLE;
    VkDescriptorSetLayout descriptors = VK_NULL_HANDLE;
    VkPipelineLayout layout = VK_NULL_HANDLE;
    VkDescriptorPool pool = VK_NULL_HANDLE;
    VkSampler sampler = VK_NULL_HANDLE;
    bool rebuild = false;
    struct Target {
        VkImageView view = VK_NULL_HANDLE;
        VkFramebuffer frame = VK_NULL_HANDLE;
        // Reacquiring this image proves that presentation consumed its wait.
        VkSemaphore finished = VK_NULL_HANDLE;
    };
    std::vector<Target> targets;
    unsigned index = 0;
    struct Buffer {
        VkBuffer buffer = VK_NULL_HANDLE;
        VkDeviceMemory memory = VK_NULL_HANDLE;
        void *mapped = nullptr;
        VkDeviceSize capacity = 0;
    };
    // The renderer owns one submission fence. RAM-only frames can use a
    // second slot without borrowing any renderer images, staging or sets.
    struct Slot {
        Buffer metadata, cursor, ram;
        VkDeviceSize cursor_bytes = 0, ram_bytes = 0;
        VkDescriptorSet set = VK_NULL_HANDLE;
        VkSemaphore available = VK_NULL_HANDLE;
        VkFence acquire_fence = VK_NULL_HANDLE;
        bool acquire_pending = false;
    } primary, extra, *slot = &primary;
    VkCommandPool command_pool = VK_NULL_HANDLE;
    VkCommandBuffer extra_command = VK_NULL_HANDLE;
    VkFence extra_fence = VK_NULL_HANDLE;
    bool extra_pending = false;
    // Experimental. On the tablet emulator a second upload increased CPU
    // cost and tail latency. Allocate it only in an explicit comparison.
    bool overlap = std::getenv("NEO98_VULKAN_OVERLAP_RAM") != nullptr;
    N98Display::TextureKey previous, next;

    static bool Good(VkResult result, const char *operation)
    {
        if (result == VK_SUCCESS) return true;
        fprintf(stderr, "Vulkan Android display %s: %d\n", operation, result);
        return false;
    }
    void DropBuffer(Buffer &b)
    {
        if (b.mapped) vkUnmapMemory(device, b.memory);
        if (b.buffer) vkDestroyBuffer(device, b.buffer, nullptr);
        if (b.memory) vkFreeMemory(device, b.memory, nullptr);
        b = {};
    }
    bool MakeBuffer(Buffer &b, VkDeviceSize bytes)
    {
        if (bytes > max_storage) return false;
        if (b.mapped && b.capacity >= bytes) return true;
        DropBuffer(b);
        VkBufferCreateInfo info{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
        info.size = bytes; info.usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;
        if (!Good(vkCreateBuffer(device, &info, nullptr, &b.buffer), "upload buffer")) return false;
        VkMemoryRequirements needs;
        vkGetBufferMemoryRequirements(device, b.buffer, &needs);
        VkPhysicalDeviceMemoryProperties props;
        vkGetPhysicalDeviceMemoryProperties(physical, &props);
        const auto flags = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
        for (unsigned i = 0; i < props.memoryTypeCount; ++i) {
            if (!(needs.memoryTypeBits & (1u << i)) || (props.memoryTypes[i].propertyFlags & flags) != flags)
                continue;
            VkMemoryAllocateInfo alloc{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
            alloc.allocationSize = needs.size; alloc.memoryTypeIndex = i;
            if (!Good(vkAllocateMemory(device, &alloc, nullptr, &b.memory), "upload memory") ||
                !Good(vkBindBufferMemory(device, b.buffer, b.memory, 0), "upload bind") ||
                !Good(vkMapMemory(device, b.memory, 0, bytes, 0, &b.mapped), "upload map")) return false;
            b.capacity = bytes;
            return true;
        }
        return false;
    }
    bool MakeSlot(Slot &s)
    {
        VkDescriptorSetAllocateInfo ds{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
        ds.descriptorPool = pool; ds.descriptorSetCount = 1; ds.pSetLayouts = &descriptors;
        VkSemaphoreCreateInfo si{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
        VkFenceCreateInfo fi{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
        return Good(vkAllocateDescriptorSets(device, &ds, &s.set), "descriptor set") &&
               Good(vkCreateSemaphore(device, &si, nullptr, &s.available), "acquire semaphore") &&
               Good(vkCreateFence(device, &fi, nullptr, &s.acquire_fence), "acquire fence");
    }
    bool FinishAcquire(Slot &s)
    {
        if (!s.acquire_pending) return true;
        if (!Good(vkWaitForFences(device, 1, &s.acquire_fence, VK_TRUE, UINT64_MAX), "acquire fence")) return false;
        s.acquire_pending = false;
        return Good(vkResetFences(device, 1, &s.acquire_fence), "reset acquire fence");
    }
    void DropSwapchain()
    {
        // The renderer's fence covers drawing, not the queued WSI wait.
        // Drain the presentation queue before releasing any image semaphore.
        if (swapchain || primary.acquire_pending || extra.acquire_pending || extra_pending) {
            vkQueueWaitIdle(queue);
            FinishAcquire(primary);
            FinishAcquire(extra);
            extra_pending = false;
        }
        for (const auto &t : targets) {
            if (t.frame) vkDestroyFramebuffer(device, t.frame, nullptr);
            if (t.view) vkDestroyImageView(device, t.view, nullptr);
            if (t.finished) vkDestroySemaphore(device, t.finished, nullptr);
        }
        targets.clear();
        if (swapchain) vkDestroySwapchainKHR(device, swapchain, nullptr);
        swapchain = VK_NULL_HANDLE;
        extent = {}; source = {}; rebuild = false;
        Invalidate();
    }
    void DropPass()
    {
        if (ram_pipeline) vkDestroyPipeline(device, ram_pipeline, nullptr);
        if (texture_pipeline) vkDestroyPipeline(device, texture_pipeline, nullptr);
        if (pass) vkDestroyRenderPass(device, pass, nullptr);
        ram_pipeline = texture_pipeline = VK_NULL_HANDLE;
        pass = VK_NULL_HANDLE;
        pass_format = VK_FORMAT_UNDEFINED;
    }
    void DropWindow()
    {
        DropSwapchain();
        if (surface) vkDestroySurfaceKHR(instance, surface, nullptr);
        if (window) ANativeWindow_release(window);
        surface = VK_NULL_HANDLE; window = nullptr;
    }
    N98Display::Result WsiFailure(VkResult result, const char *operation)
    {
        if (result == VK_ERROR_SURFACE_LOST_KHR) DropWindow();
        else if (result == VK_ERROR_OUT_OF_DATE_KHR || result == VK_INCOMPLETE) DropSwapchain();
        else if (result != VK_TIMEOUT && result != VK_NOT_READY) {
            Good(result, operation);
            return N98Display::Fallback;
        }
        Invalidate();
        return N98Display::Retry;
    }
    bool MakeLayout()
    {
        VkDescriptorSetLayoutBinding bindings[] = {
            {0, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
            {1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
            {2, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
            {3, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr}
        };
        VkDescriptorSetLayoutCreateInfo dl{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
        dl.bindingCount = 4; dl.pBindings = bindings;
        if (!Good(vkCreateDescriptorSetLayout(device, &dl, nullptr, &descriptors), "descriptor layout")) return false;
        VkPushConstantRange range{VK_SHADER_STAGE_FRAGMENT_BIT, 0, 4 * sizeof(unsigned)};
        VkPipelineLayoutCreateInfo pl{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
        pl.setLayoutCount = 1; pl.pSetLayouts = &descriptors;
        pl.pushConstantRangeCount = 1; pl.pPushConstantRanges = &range;
        if (!Good(vkCreatePipelineLayout(device, &pl, nullptr, &layout), "pipeline layout")) return false;
        const uint32_t slots = overlap ? 2 : 1;
        VkDescriptorPoolSize sizes[] = {{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, slots * 3},
                                        {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, slots}};
        VkDescriptorPoolCreateInfo dp{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
        dp.maxSets = slots; dp.poolSizeCount = 2; dp.pPoolSizes = sizes;
        if (!Good(vkCreateDescriptorPool(device, &dp, nullptr, &pool), "descriptor pool")) return false;
        VkSamplerCreateInfo sp{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
        sp.magFilter = sp.minFilter = VK_FILTER_NEAREST;
        sp.addressModeU = sp.addressModeV = sp.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        return Good(vkCreateSampler(device, &sp, nullptr, &sampler), "sampler");
    }
    bool MakePass(VkFormat format)
    {
        // These pipelines use dynamic viewport and scissor. Keep them on
        // rotation and mode changes as long as the attachment format matches.
        if (pass_format == format && ram_pipeline && texture_pipeline) return true;
        DropPass();
        pass_format = format;
        ++pipeline_builds;
        VkAttachmentDescription attachment{};
        attachment.format = format; attachment.samples = VK_SAMPLE_COUNT_1_BIT;
        attachment.loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE; attachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        attachment.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE; attachment.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        attachment.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED; attachment.finalLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
        VkAttachmentReference reference{0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
        VkSubpassDescription sub{}; sub.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
        sub.colorAttachmentCount = 1; sub.pColorAttachments = &reference;
        VkSubpassDependency dependency{};
        dependency.srcSubpass = VK_SUBPASS_EXTERNAL; dependency.dstSubpass = 0;
        dependency.srcStageMask = dependency.dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
        dependency.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
        VkRenderPassCreateInfo rp{VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO};
        rp.attachmentCount = 1; rp.pAttachments = &attachment; rp.subpassCount = 1; rp.pSubpasses = &sub;
        rp.dependencyCount = 1; rp.pDependencies = &dependency;
        return Good(vkCreateRenderPass(device, &rp, nullptr, &pass), "render pass") &&
               Painter::ImagePipeline(device, pass, layout, Vulkan_android_ram_frag,
                                      sizeof Vulkan_android_ram_frag, ram_pipeline, cache) &&
               Painter::ImagePipeline(device, pass, layout, Vulkan_android_texture_frag,
                                      sizeof Vulkan_android_texture_frag, texture_pipeline, cache);
    }
    VkExtent2D Extent(const VkSurfaceCapabilitiesKHR &caps, VkExtent2D wanted) const
    {
        if (caps.currentExtent.width != UINT32_MAX) return caps.currentExtent;
        return {std::clamp(wanted.width, caps.minImageExtent.width, caps.maxImageExtent.width),
                std::clamp(wanted.height, caps.minImageExtent.height, caps.maxImageExtent.height)};
    }
    static VkSurfaceTransformFlagBitsKHR Transform(const VkSurfaceCapabilitiesKHR &caps)
    {
        return caps.supportedTransforms & VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR ?
            VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR : caps.currentTransform;
    }
    N98Display::Result MakeSwapchain(const VkSurfaceCapabilitiesKHR &caps, VkExtent2D wanted)
    {
        DropSwapchain();
        extent = Extent(caps, wanted);
        source = wanted;
        transform = Transform(caps);
        if (!extent.width || !extent.height) return N98Display::Retry;
        if (!caps.supportedCompositeAlpha || !(caps.supportedUsageFlags & VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT))
            return N98Display::Fallback;
        unsigned count = 0;
        auto result = vkGetPhysicalDeviceSurfaceFormatsKHR(physical, surface, &count, nullptr);
        if (result != VK_SUCCESS) return WsiFailure(result, "format count");
        if (!count) return N98Display::Fallback;
        std::vector<VkSurfaceFormatKHR> formats(count);
        result = vkGetPhysicalDeviceSurfaceFormatsKHR(physical, surface, &count, formats.data());
        if (result != VK_SUCCESS) return WsiFailure(result, "formats");
        formats.resize(count);
        // Keep the producer's RGBA format when supported so that a future
        // synchronous CPU publication sees the same native buffer format.
        auto format = std::find_if(formats.begin(), formats.end(), [](auto f) {
            return (f.format == VK_FORMAT_R8G8B8A8_UNORM || f.format == VK_FORMAT_UNDEFINED) &&
                f.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR;
        });
        if (format == formats.end())
            format = std::find_if(formats.begin(), formats.end(), [](auto f) {
                return f.format == VK_FORMAT_B8G8R8A8_UNORM && f.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR;
            });
        if (format == formats.end()) return N98Display::Fallback;
        const VkFormat pixels = format->format == VK_FORMAT_UNDEFINED ? VK_FORMAT_R8G8B8A8_UNORM : format->format;
        result = vkGetPhysicalDeviceSurfacePresentModesKHR(physical, surface, &count, nullptr);
        if (result != VK_SUCCESS) return WsiFailure(result, "mode count");
        if (!count) return N98Display::Fallback;
        std::vector<VkPresentModeKHR> modes(count);
        result = vkGetPhysicalDeviceSurfacePresentModesKHR(physical, surface, &count, modes.data());
        if (result != VK_SUCCESS) return WsiFailure(result, "modes");
        modes.resize(count);
        const VkPresentModeKHR mode = std::find(modes.begin(), modes.end(), VK_PRESENT_MODE_MAILBOX_KHR) != modes.end() ?
            VK_PRESENT_MODE_MAILBOX_KHR : VK_PRESENT_MODE_FIFO_KHR;
        VkSwapchainCreateInfoKHR sc{VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR};
        sc.surface = surface; sc.minImageCount = std::max(3u, caps.minImageCount);
        if (caps.maxImageCount) sc.minImageCount = std::min(sc.minImageCount, caps.maxImageCount);
        sc.imageFormat = pixels; sc.imageColorSpace = format->colorSpace;
        sc.imageExtent = extent; sc.imageArrayLayers = 1; sc.imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
        sc.preTransform = transform; sc.compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
        if (!(caps.supportedCompositeAlpha & sc.compositeAlpha))
            sc.compositeAlpha = VkCompositeAlphaFlagBitsKHR(caps.supportedCompositeAlpha & -caps.supportedCompositeAlpha);
        sc.presentMode = mode; sc.clipped = VK_TRUE;
        result = vkCreateSwapchainKHR(device, &sc, nullptr, &swapchain);
        if (result != VK_SUCCESS) return WsiFailure(result, "swapchain");
        if (!MakePass(pixels)) return N98Display::Fallback;
        result = vkGetSwapchainImagesKHR(device, swapchain, &count, nullptr);
        if (result != VK_SUCCESS) return WsiFailure(result, "image count");
        if (!count) return N98Display::Fallback;
        std::vector<VkImage> images(count);
        result = vkGetSwapchainImagesKHR(device, swapchain, &count, images.data());
        if (result != VK_SUCCESS) return WsiFailure(result, "images");
        targets.resize(count);
        for (unsigned i = 0; i < count; ++i) {
            auto &t = targets[i];
            VkImageViewCreateInfo iv{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
            iv.image = images[i]; iv.viewType = VK_IMAGE_VIEW_TYPE_2D; iv.format = pixels;
            iv.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
            if (!Good(vkCreateImageView(device, &iv, nullptr, &t.view), "image view")) return N98Display::Fallback;
            VkFramebufferCreateInfo fb{VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO};
            fb.renderPass = pass; fb.attachmentCount = 1; fb.pAttachments = &t.view;
            fb.width = extent.width; fb.height = extent.height; fb.layers = 1;
            VkSemaphoreCreateInfo si{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
            if (!Good(vkCreateFramebuffer(device, &fb, nullptr, &t.frame), "framebuffer") ||
                !Good(vkCreateSemaphore(device, &si, nullptr, &t.finished), "present semaphore")) return N98Display::Fallback;
        }
        fprintf(stderr, "NEO98 Vulkan Android display %ux%u mode=%u\n", extent.width, extent.height, mode);
        return N98Display::Ready;
    }
    N98Display::Result Attach(ANativeWindow *target)
    {
        if (target == window && surface) return N98Display::Ready;
        DropWindow();
        if (!target) return N98Display::Retry;
        ANativeWindow_acquire(target);
        window = target;
        VkAndroidSurfaceCreateInfoKHR info{VK_STRUCTURE_TYPE_ANDROID_SURFACE_CREATE_INFO_KHR};
        info.window = target;
        auto result = vkCreateAndroidSurfaceKHR(instance, &info, nullptr, &surface);
        if (result != VK_SUCCESS) return WsiFailure(result, "surface");
        VkBool32 supported = VK_FALSE;
        result = vkGetPhysicalDeviceSurfaceSupportKHR(physical, family, surface, &supported);
        if (result != VK_SUCCESS) return WsiFailure(result, "queue");
        return supported ? N98Display::Ready : N98Display::Fallback;
    }
    static size_t RamBytes(const N98Display::Frame &f)
    {
        return (size_t(f.surface.width) * f.surface.height * (f.surface.depth / 8) + 3) & ~size_t(3);
    }
    bool PrepareBuffers(Slot &s, const N98Display::Frame &f)
    {
        return MakeBuffer(s.metadata, sizeof(N98Display::Layout)) &&
               MakeBuffer(s.cursor, std::max<size_t>(f.pointer.Bytes(), 4)) &&
               (f.resident || MakeBuffer(s.ram, RamBytes(f)));
    }
    bool Upload(const N98Display::Frame &f, bool same_cursor)
    {
        auto &metadata = slot->metadata, &cursor = slot->cursor, &ram = slot->ram;
        N98Display::Layout data(f);
        const auto bytes = f.pointer.Bytes();
        if (!Extra() && !PrepareBuffers(primary, f)) return false;
        if (!same_cursor) f.pointer.Write(cursor.mapped);
        slot->cursor_bytes = bytes;
        if (!f.resident) {
            // Only copy the visible bytes. Packed rows can be unaligned, so
            // round the final word up without ever reading past the guest row.
            const auto &s = f.surface;
            const size_t row = size_t(s.width) * (s.depth / 8);
            const size_t length = row * s.height;
            const auto ram_bytes = slot->ram_bytes = RamBytes(f);
            auto *out = static_cast<unsigned char *>(ram.mapped);
            if (row == size_t(s.stride)) std::memcpy(out, s.bits, length);
            else for (int y = 0; y < s.height; ++y)
                std::memcpy(out + size_t(y) * row, s.bits + size_t(y) * s.stride, row);
            std::memset(out + length, 0, size_t(ram_bytes) - length);
            data.stride = unsigned(row);
        }
        std::memcpy(metadata.mapped, &data, sizeof data);
        return true;
    }
public:
    Android() = default;
    Android(const Android &) = delete;
    Android &operator=(const Android &) = delete;
    ~Android()
    {
        if (!device) return;
        DropWindow();
        DropPass();
        if (extra_command) vkFreeCommandBuffers(device, command_pool, 1, &extra_command);
        if (extra_fence) vkDestroyFence(device, extra_fence, nullptr);
        for (auto *s : {&primary, &extra}) {
            if (s->acquire_fence) vkDestroyFence(device, s->acquire_fence, nullptr);
            if (s->available) vkDestroySemaphore(device, s->available, nullptr);
            DropBuffer(s->metadata); DropBuffer(s->cursor); DropBuffer(s->ram);
        }
        if (sampler) vkDestroySampler(device, sampler, nullptr);
        if (pool) vkDestroyDescriptorPool(device, pool, nullptr);
        if (layout) vkDestroyPipelineLayout(device, layout, nullptr);
        if (descriptors) vkDestroyDescriptorSetLayout(device, descriptors, nullptr);
    }
    void Detach() { DropWindow(); }
    unsigned long long PipelineBuilds() const { return pipeline_builds; }
    bool Open(VkInstance inst, VkPhysicalDevice phys, VkDevice dev, VkQueue q, unsigned fam,
              VkPipelineCache pipeline_cache)
    {
        cache = pipeline_cache;
        instance = inst; physical = phys; device = dev; queue = q; family = fam;
        VkPhysicalDeviceProperties props;
        vkGetPhysicalDeviceProperties(physical, &props);
        max_storage = props.limits.maxStorageBufferRange;
        return MakeLayout() && MakeSlot(primary);
    }
    bool Extra() const { return slot == &extra; }
    VkDeviceSize ExtraRamBytes() const { return extra.ram.capacity; }
    bool SelectSlot(const N98Display::Frame &f, bool previous_pending, VkCommandPool commands)
    {
        const bool alternate = previous_pending && !Extra() && overlap && !f.resident && RamBytes(f) <= (8u << 20);
        slot = &primary;
        if (!alternate) return true;
        if (!extra_command) {
            command_pool = commands;
            VkCommandBufferAllocateInfo ci{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
            ci.commandPool = commands; ci.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY; ci.commandBufferCount = 1;
            VkFenceCreateInfo fi{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
            if (!MakeSlot(extra) || vkCreateFence(device, &fi, nullptr, &extra_fence) != VK_SUCCESS ||
                vkAllocateCommandBuffers(device, &ci, &extra_command) != VK_SUCCESS) {
                overlap = false; // Optional. Continue using the renderer fence.
                return true;
            }
        }
        if (extra_pending && !Good(vkWaitForFences(device, 1, &extra_fence, VK_TRUE, UINT64_MAX),
                                   "RAM frame wait")) return false;
        extra_pending = false;
        // Reserve optional uploads before skipping the normal renderer wait.
        // Low-memory devices can still use the original, single-slot Vulkan path.
        if (!PrepareBuffers(extra, f)) {
            DropBuffer(extra.ram); DropBuffer(extra.cursor); DropBuffer(extra.metadata);
            overlap = false;
            return true;
        }
        slot = &extra;
        return true;
    }
    N98Display::Result Acquire(ANativeWindow *target, const N98Display::Frame &f, uint64_t revision)
    {
        // Only this slot's previous submission must have completed.
        if (!f.Valid() || !FinishAcquire(*slot)) return N98Display::Fallback;
        auto ready = Attach(target);
        if (ready != N98Display::Ready) return ready;
        const VkExtent2D wanted{unsigned(f.surface.width), unsigned(f.surface.height)};
        VkSurfaceCapabilitiesKHR caps{};
        // A changed Flutter surface is explicitly detached by GuestBridge.
        // For an unchanged producer use WSI's SUBOPTIMAL/OUT_OF_DATE signals
        // instead of round-tripping to the window system every frame.
        VkResult result;
        if (!swapchain || rebuild || wanted.width != source.width || wanted.height != source.height) {
            result = vkGetPhysicalDeviceSurfaceCapabilitiesKHR(physical, surface, &caps);
            if (result != VK_SUCCESS) return WsiFailure(result, "capabilities");
            ready = MakeSwapchain(caps, wanted);
            if (ready != N98Display::Ready) return ready;
        }
        next = N98Display::TextureKey(f, revision);
        const bool same_cursor = !f.pointer.Bytes() || f.pointer.Matches(slot->cursor.mapped, size_t(slot->cursor_bytes));
        if (next.Reuses(previous, same_cursor)) return N98Display::Unchanged;
        previous = {};
#ifdef NEO98_ANDROID_TRIAL
        trialGpu.mark(TrialGpu::Window);
#endif
        if (!Upload(f, same_cursor)) return N98Display::Fallback;
#ifdef NEO98_ANDROID_TRIAL
        trialGpu.mark(TrialGpu::Upload);
#endif
        // Bounded wait when the producer is retired or the app is backgrounded.
        constexpr uint64_t timeout = 100000000;
        result = vkAcquireNextImageKHR(device, swapchain, timeout, slot->available, slot->acquire_fence, &index);
        if (result == VK_ERROR_OUT_OF_DATE_KHR) {
            result = vkGetPhysicalDeviceSurfaceCapabilitiesKHR(physical, surface, &caps);
            if (result != VK_SUCCESS) return WsiFailure(result, "capabilities");
            ready = MakeSwapchain(caps, wanted);
            if (ready != N98Display::Ready) return ready;
            next = N98Display::TextureKey(f, revision);
            result = vkAcquireNextImageKHR(device, swapchain, timeout, slot->available, slot->acquire_fence, &index);
        }
        if (result != VK_SUCCESS && result != VK_SUBOPTIMAL_KHR) return WsiFailure(result, "acquire");
        slot->acquire_pending = true;
        if (index >= targets.size()) return N98Display::Fallback;
        rebuild = result == VK_SUBOPTIMAL_KHR;
        return N98Display::Ready;
    }
    void Record(VkCommandBuffer command, VkImageView resident)
    {
        VkDescriptorBufferInfo buffers[] = {{slot->metadata.buffer, 0, sizeof(N98Display::Layout)},
                                            {slot->cursor.buffer, 0, std::max<VkDeviceSize>(slot->cursor_bytes, 4)},
                                            {slot->ram.buffer, 0, slot->ram_bytes}};
        VkWriteDescriptorSet writes[3]{};
        for (unsigned i = 0; i < 3; ++i) {
            writes[i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
            writes[i].dstSet = slot->set; writes[i].dstBinding = i; writes[i].descriptorCount = 1;
            writes[i].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER; writes[i].pBufferInfo = &buffers[i];
        }
        VkDescriptorImageInfo image{sampler, resident, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        if (resident) {
            writes[2].dstBinding = 3; writes[2].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
            writes[2].pBufferInfo = nullptr; writes[2].pImageInfo = &image;
        }
        vkUpdateDescriptorSets(device, 3, writes, 0, nullptr);
        VkRenderPassBeginInfo rp{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
        rp.renderPass = pass; rp.framebuffer = targets[index].frame; rp.renderArea.extent = extent;
        vkCmdBeginRenderPass(command, &rp, VK_SUBPASS_CONTENTS_INLINE);
        VkRect2D scissor{{0, 0}, extent};
        VkViewport viewport{0, 0, float(extent.width), float(extent.height), 0, 1};
        vkCmdSetViewport(command, 0, 1, &viewport); vkCmdSetScissor(command, 0, 1, &scissor);
        vkCmdBindPipeline(command, VK_PIPELINE_BIND_POINT_GRAPHICS, resident ? texture_pipeline : ram_pipeline);
        vkCmdBindDescriptorSets(command, VK_PIPELINE_BIND_POINT_GRAPHICS, layout, 0, 1, &slot->set, 0, nullptr);
        const unsigned dimensions[] = {source.width, source.height, extent.width, extent.height};
        vkCmdPushConstants(command, layout, VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof dimensions, dimensions);
        vkCmdDraw(command, 3, 1, 0, 0);
        vkCmdEndRenderPass(command);
    }
    VkSemaphore Available() const { return slot->available; }
    VkSemaphore Finished() const { return targets[index].finished; }
    VkCommandBuffer ExtraCommand() const { return extra_command; }
    VkFence ExtraFence() const { return extra_fence; }
    void SubmittedExtra() { extra_pending = true; }
    N98Display::Result Present()
    {
        auto wait = Finished();
        VkPresentInfoKHR info{VK_STRUCTURE_TYPE_PRESENT_INFO_KHR};
        info.waitSemaphoreCount = 1; info.pWaitSemaphores = &wait;
        info.swapchainCount = 1; info.pSwapchains = &swapchain; info.pImageIndices = &index;
        const auto result = vkQueuePresentKHR(queue, &info);
        if (result == VK_SUBOPTIMAL_KHR) rebuild = true;
        else if (result != VK_SUCCESS) return WsiFailure(result, "present");
        if (!rebuild) previous = next;
        return N98Display::Ready;
    }
    void Invalidate() { previous = {}; next = {}; }
};
} // namespace HostVulkan::Presentation
