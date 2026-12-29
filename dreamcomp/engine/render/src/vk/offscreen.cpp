// See offscreen.h.
#include "dream/render/vk/offscreen.h"

#include <algorithm>
#include <cstdio>
#include <cstring>

#include "dream/render/display_list.h"
#include "oit_resolve_frag.h"
#include "oit_resolve_vert.h"

namespace dream::render::vk {

Offscreen::~Offscreen() {
    destroy();
}

bool Offscreen::create(Context& ctx, std::uint32_t width, std::uint32_t height) {
    destroy();
    ctx_ = &ctx;
    extent_ = {width, height};
    if (width == 0 || height == 0) {
        error_ = "an offscreen target needs a non-empty size";
        return false;
    }

    // TRANSFER_SRC as well as COLOR_ATTACHMENT: the frame is copied back to the host after it is
    // drawn, and on some drivers an image without that usage cannot be a copy source at all.
    if (!colour_.create(ctx, VK_FORMAT_R8G8B8A8_UNORM, extent_,
                        VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT |
                            VK_IMAGE_USAGE_SAMPLED_BIT,
                        VK_IMAGE_ASPECT_COLOR_BIT)) {
        error_ = "could not create the offscreen colour attachment";
        return false;
    }
    const VkFormat depth_format = pick_depth_format(ctx.physical_device());
    {
        VkFormatProperties props{};
        vkGetPhysicalDeviceFormatProperties(ctx.physical_device(), depth_format, &props);
        sampled_depth_ = (props.optimalTilingFeatures & VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT) != 0;
    }
    if (!depth_.create(ctx, depth_format, extent_,
                       VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT |
                           (sampled_depth_ ? VK_IMAGE_USAGE_SAMPLED_BIT : 0u),
                       format_has_stencil(depth_format)
                           ? VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT
                           : VK_IMAGE_ASPECT_DEPTH_BIT)) {
        error_ = "could not create the offscreen depth attachment";
        return false;
    }

    VkAttachmentDescription attachments[2]{};
    attachments[0].format = VK_FORMAT_R8G8B8A8_UNORM;
    attachments[0].samples = VK_SAMPLE_COUNT_1_BIT;
    attachments[0].loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
    attachments[0].storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    attachments[0].stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    attachments[0].stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    attachments[0].initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    attachments[0].finalLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    attachments[1].format = depth_format;
    attachments[1].samples = VK_SAMPLE_COUNT_1_BIT;
    attachments[1].loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
    // Kept when the per-pixel resolve may read it.
    attachments[1].storeOp =
        sampled_depth_ ? VK_ATTACHMENT_STORE_OP_STORE : VK_ATTACHMENT_STORE_OP_DONT_CARE;
    attachments[1].stencilLoadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;  // modifier volumes start clear
    attachments[1].stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    attachments[1].initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    attachments[1].finalLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;

    const VkAttachmentReference colour_ref{0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
    const VkAttachmentReference depth_ref{1, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL};
    VkSubpassDescription subpass{};
    subpass.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
    subpass.colorAttachmentCount = 1;
    subpass.pColorAttachments = &colour_ref;
    subpass.pDepthStencilAttachment = &depth_ref;
    // The copy that follows the render pass reads the colour attachment, so the transfer stage has
    // to wait for the writes the subpass made.
    VkSubpassDependency after{};
    after.srcSubpass = 0;
    after.dstSubpass = VK_SUBPASS_EXTERNAL;
    after.srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    after.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    after.dstStageMask = VK_PIPELINE_STAGE_TRANSFER_BIT;
    after.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;

    VkRenderPassCreateInfo rpci{};
    rpci.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
    rpci.attachmentCount = 2;
    rpci.pAttachments = attachments;
    rpci.subpassCount = 1;
    rpci.pSubpasses = &subpass;
    rpci.dependencyCount = 1;
    rpci.pDependencies = &after;
    if (vkCreateRenderPass(ctx.device(), &rpci, nullptr, &render_pass_) != VK_SUCCESS) {
        error_ = "vkCreateRenderPass failed for the offscreen target";
        return false;
    }

    const VkImageView views[2] = {colour_.view(), depth_.view()};
    VkFramebufferCreateInfo fbci{};
    fbci.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
    fbci.renderPass = render_pass_;
    fbci.attachmentCount = 2;
    fbci.pAttachments = views;
    fbci.width = width;
    fbci.height = height;
    fbci.layers = 1;
    if (vkCreateFramebuffer(ctx.device(), &fbci, nullptr, &framebuffer_) != VK_SUCCESS) {
        error_ = "vkCreateFramebuffer failed for the offscreen target";
        return false;
    }

    VkCommandPoolCreateInfo cpci{};
    cpci.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
    cpci.queueFamilyIndex = ctx.queue_family();
    cpci.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    if (vkCreateCommandPool(ctx.device(), &cpci, nullptr, &pool_) != VK_SUCCESS) {
        error_ = "vkCreateCommandPool failed for the offscreen target";
        return false;
    }
    VkCommandBufferAllocateInfo cbai{};
    cbai.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
    cbai.commandPool = pool_;
    cbai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    cbai.commandBufferCount = 1;
    if (vkAllocateCommandBuffers(ctx.device(), &cbai, &cmd_) != VK_SUCCESS) {
        error_ = "vkAllocateCommandBuffers failed for the offscreen target";
        return false;
    }
    VkFenceCreateInfo fci{};
    fci.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
    if (vkCreateFence(ctx.device(), &fci, nullptr, &fence_) != VK_SUCCESS) {
        error_ = "vkCreateFence failed for the offscreen target";
        return false;
    }
    if (!readback_.ensure(ctx, static_cast<VkDeviceSize>(width) * height * 4,
                          VK_BUFFER_USAGE_TRANSFER_DST_BIT)) {
        error_ = "could not allocate the readback buffer";
        return false;
    }
    return true;
}

void Offscreen::destroy() {
    if (ctx_ && ctx_->device() && pending_)
        wait();
    destroy_oit();
    timer_.destroy();
    if (ctx_ && ctx_->device()) {
        VkDevice dev = ctx_->device();
        if (fence_)
            vkDestroyFence(dev, fence_, nullptr);
        if (pool_)
            vkDestroyCommandPool(dev, pool_, nullptr);  // frees cmd_ with it
        if (framebuffer_)
            vkDestroyFramebuffer(dev, framebuffer_, nullptr);
        if (render_pass_)
            vkDestroyRenderPass(dev, render_pass_, nullptr);
    }
    fence_ = VK_NULL_HANDLE;
    pool_ = VK_NULL_HANDLE;
    cmd_ = VK_NULL_HANDLE;
    framebuffer_ = VK_NULL_HANDLE;
    render_pass_ = VK_NULL_HANDLE;
    readback_.destroy();
    colour_.destroy();
    depth_.destroy();
    have_pixels_ = false;
    ctx_ = nullptr;
}

bool Offscreen::render(Renderer& renderer, const Frame& frame, const FrameGeometry& geometry) {
    if (!ctx_ || !cmd_)
        return false;
    // The previous frame must be finished before its command buffer (and the renderer's per-frame
    // buffers, rewritten in prepare) are reused.
    if (!wait())
        return false;
    vkResetCommandBuffer(cmd_, 0);
    VkCommandBufferBeginInfo bi{};
    bi.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    if (vkBeginCommandBuffer(cmd_, &bi) != VK_SUCCESS) {
        error_ = "vkBeginCommandBuffer failed";
        return false;
    }

    timer_.begin(*ctx_, cmd_, "gpu picture");
    {
        const MeasureScope ms("cpu prepare");
        renderer.prepare(cmd_, frame);  // texture uploads happen outside the render pass
    }

    // Per-pixel translucency (dreamcomp): only for frames the hardware would sort per pixel and
    // that have translucent polygons at all.
    const bool want_oit = geometry.autosort && renderer.oit_supported() &&
                          !frame.lists[static_cast<unsigned>(ListType::Translucent)].empty();
    if (want_oit && oit_state_ == 0)
        oit_state_ = create_oit(renderer) ? 1 : -1;
    const bool oit = want_oit && oit_state_ == 1;
    if (oit && oit_last_frame_) {
        // The previous list frame finished (wait() above): grow the node buffer if it ran out.
        std::uint32_t used = 0;
        std::memcpy(&used, node_count_.mapped(), sizeof used);
        measure().add("transparent pixels stored", used);
        if (used > node_capacity_ && node_capacity_ < node_capacity_max_) {
            const std::uint32_t grown = static_cast<std::uint32_t>(std::min<std::uint64_t>(
                node_capacity_max_, std::max<std::uint64_t>(used, node_capacity_) * 3 / 2));
            std::fprintf(stderr, "[render] per-pixel lists: %u fragments, room for %u: growing to %u\n",
                         used, node_capacity_, grown);
            if (create_nodes(grown))
                write_oit_sets();
            else
                oit_state_ = -1;
        } else if (used > node_capacity_) {
            static bool told = false;
            if (!told)
                std::fprintf(stderr, "[render] per-pixel lists full (%u fragments, room for %u): "
                                     "the farthest are dropped\n", used, node_capacity_);
            told = true;
        }
    }
    oit_last_frame_ = false;
    if (oit && oit_state_ == 1) {
        // Empty lists: every head is "end of list", the node counter is zero.
        VkImageMemoryBarrier hb{};
        hb.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
        hb.srcAccessMask = VK_ACCESS_SHADER_READ_BIT;
        hb.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        hb.oldLayout = heads_cleared_once_ ? VK_IMAGE_LAYOUT_GENERAL : VK_IMAGE_LAYOUT_UNDEFINED;
        hb.newLayout = VK_IMAGE_LAYOUT_GENERAL;
        hb.srcQueueFamilyIndex = hb.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        hb.image = heads_.image();
        hb.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        vkCmdPipelineBarrier(cmd_, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                             VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1, &hb);
        heads_cleared_once_ = true;
        VkClearColorValue end{};
        end.uint32[0] = end.uint32[1] = end.uint32[2] = end.uint32[3] = 0xFFFFFFFFu;
        const VkImageSubresourceRange range{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        vkCmdClearColorImage(cmd_, heads_.image(), VK_IMAGE_LAYOUT_GENERAL, &end, 1, &range);
        const std::uint32_t header[4] = {0u, node_capacity_, 0u, 0u};
        vkCmdUpdateBuffer(cmd_, nodes_, 0, sizeof header, header);
        VkMemoryBarrier mb{};
        mb.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
        mb.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        mb.dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT;
        vkCmdPipelineBarrier(cmd_, VK_PIPELINE_STAGE_TRANSFER_BIT,
                             VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0, 1, &mb, 0, nullptr, 0,
                             nullptr);
    }
    const bool oit_now = oit && oit_state_ == 1;

    // The presenter may still be sampling the previous frame from this image in a command buffer
    // submitted earlier on the same queue: wait for those reads before drawing over it.
    vkCmdPipelineBarrier(cmd_, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT,
                         VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, 0, 0, nullptr, 0, nullptr, 0,
                         nullptr);

    VkClearValue clears[2]{};
    clears[0].color = {{0.0f, 0.0f, 0.0f, 1.0f}};
    clears[1].depthStencil = {0.0f, 0};  // the hardware's depth grows towards the viewer
    VkRenderPassBeginInfo rpbi{};
    rpbi.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
    rpbi.renderPass = render_pass_;
    rpbi.framebuffer = framebuffer_;
    rpbi.renderArea.extent = extent_;
    rpbi.clearValueCount = 2;
    rpbi.pClearValues = clears;
    timer_.mark(cmd_, "gpu uploads and clears");
    vkCmdBeginRenderPass(cmd_, &rpbi, VK_SUBPASS_CONTENTS_INLINE);
    const VkViewport viewport{
        0.0f, 0.0f, static_cast<float>(extent_.width), static_cast<float>(extent_.height),
        0.0f, 1.0f};
    const VkRect2D scissor{{0, 0}, extent_};
    vkCmdSetViewport(cmd_, 0, 1, &viewport);
    vkCmdSetScissor(cmd_, 0, 1, &scissor);
    renderer.timer = &timer_;
    {
        const MeasureScope ms("cpu record draws");
        renderer.draw(cmd_, frame, geometry, extent_, oit_now ? oit_set_ : VK_NULL_HANDLE);
    }
    renderer.timer = nullptr;
    measure().add("draws", renderer.draw_calls);
    vkCmdEndRenderPass(cmd_);

    if (oit_now) {
        // The opaque frame (colour, now a transfer source, and depth) becomes the resolve's input.
        VkImageMemoryBarrier pre[2]{};
        for (auto& b : pre) {
            b.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
            b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        }
        pre[0].srcAccessMask = 0;
        pre[0].dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        pre[0].oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        pre[0].newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        pre[0].image = opaque_copy_.image();
        pre[0].subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        pre[1].srcAccessMask = VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
        pre[1].dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
        pre[1].oldLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
        pre[1].newLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL;
        pre[1].image = depth_.image();
        const VkFormat df = pick_depth_format(ctx_->physical_device());
        pre[1].subresourceRange = {
            static_cast<VkImageAspectFlags>(format_has_stencil(df) ? VK_IMAGE_ASPECT_DEPTH_BIT |
                                                                         VK_IMAGE_ASPECT_STENCIL_BIT
                                                                   : VK_IMAGE_ASPECT_DEPTH_BIT),
            0, 1, 0, 1};
        vkCmdPipelineBarrier(cmd_,
                             VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT |
                                 VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT,
                             VK_PIPELINE_STAGE_TRANSFER_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                             0, 0, nullptr, 0, nullptr, 2, pre);
        VkImageCopy ic{};
        ic.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        ic.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        ic.extent = {extent_.width, extent_.height, 1};
        vkCmdCopyImage(cmd_, colour_.image(), VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                       opaque_copy_.image(), VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &ic);
        VkImageMemoryBarrier post{};
        post.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
        post.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        post.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
        post.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        post.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        post.srcQueueFamilyIndex = post.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        post.image = opaque_copy_.image();
        post.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        // The lists the geometry pass wrote, for the resolve to read.
        VkMemoryBarrier lists{};
        lists.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
        lists.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
        lists.dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_TRANSFER_READ_BIT;
        vkCmdPipelineBarrier(cmd_, VK_PIPELINE_STAGE_TRANSFER_BIT |
                                       VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                             VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT,
                             0, 1, &lists, 0, nullptr, 1, &post);
        // How many fragments the lists wanted, for the next frame to grow the buffer.
        const VkBufferCopy count_copy{0, 0, sizeof(std::uint32_t)};
        vkCmdCopyBuffer(cmd_, nodes_, node_count_.handle(), 1, &count_copy);

        VkRenderPassBeginInfo rb{};
        rb.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
        rb.renderPass = resolve_pass_;
        rb.framebuffer = resolve_framebuffer_;
        rb.renderArea.extent = extent_;
        vkCmdBeginRenderPass(cmd_, &rb, VK_SUBPASS_CONTENTS_INLINE);
        vkCmdSetViewport(cmd_, 0, 1, &viewport);
        vkCmdSetScissor(cmd_, 0, 1, &scissor);
        vkCmdBindPipeline(cmd_, VK_PIPELINE_BIND_POINT_GRAPHICS, resolve_pipeline_);
        vkCmdBindDescriptorSets(cmd_, VK_PIPELINE_BIND_POINT_GRAPHICS, resolve_layout_, 0, 1,
                                &resolve_set_, 0, nullptr);
        vkCmdDraw(cmd_, 3, 1, 0, 0);
        vkCmdEndRenderPass(cmd_);
        timer_.mark(cmd_, "gpu transparent resolve");
        oit_last_frame_ = true;
    }

    // The render pass left the colour image as a transfer source, so the copy needs no barrier of
    // its own; the subpass dependency above orders it.
    if (readback) {
        VkBufferImageCopy copy{};
        copy.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        copy.imageExtent = {extent_.width, extent_.height, 1};
        vkCmdCopyImageToBuffer(cmd_, colour_.image(), VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                               readback_.handle(), 1, &copy);
    } else {
        // Direct present: hand the image to the fragment shader instead of copying it out.
        VkImageMemoryBarrier b{};
        b.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
        b.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
        b.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
        b.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;  // the render pass's final layout
        b.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        b.image = colour_.image();
        b.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        vkCmdPipelineBarrier(cmd_, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                             VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0, 0, nullptr, 0, nullptr, 1, &b);
    }
    if (vkEndCommandBuffer(cmd_) != VK_SUCCESS) {
        error_ = "vkEndCommandBuffer failed";
        return false;
    }

    vkResetFences(ctx_->device(), 1, &fence_);
    const MeasureScope submit_ms("cpu submit");
    VkSubmitInfo si{};
    si.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
    si.commandBufferCount = 1;
    si.pCommandBuffers = &cmd_;
    if (vkQueueSubmit(ctx_->queue(), 1, &si, fence_) != VK_SUCCESS) {
        error_ = "vkQueueSubmit failed";
        return false;
    }
    pending_ = true;
    // With readback on, callers read pixels() straight after: it waits there.
    have_pixels_ = false;
    host_frame_ = readback;
    ++frames;
    return true;
}

bool Offscreen::wait() {
    if (!pending_)
        return true;
    pending_ = false;
    // One second is far longer than any frame takes; waiting for ever would turn a lost device
    // into a hung launcher with nothing on screen to say so.
    if (vkWaitForFences(ctx_->device(), 1, &fence_, VK_TRUE, 1'000'000'000ull) != VK_SUCCESS) {
        error_ = "the GPU did not finish the frame within a second";
        return false;
    }
    return true;
}

bool Offscreen::copy_to_host() {
    if (!ctx_ || !cmd_ || frames == 0 || !wait())
        return false;
    vkResetCommandBuffer(cmd_, 0);
    VkCommandBufferBeginInfo bi{};
    bi.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    if (vkBeginCommandBuffer(cmd_, &bi) != VK_SUCCESS)
        return false;
    VkImageMemoryBarrier b{};
    b.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
    b.srcAccessMask = VK_ACCESS_SHADER_READ_BIT;
    b.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
    b.oldLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    b.newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.image = colour_.image();
    b.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    vkCmdPipelineBarrier(cmd_, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
                         0, 0, nullptr, 0, nullptr, 1, &b);
    VkBufferImageCopy copy{};
    copy.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    copy.imageExtent = {extent_.width, extent_.height, 1};
    vkCmdCopyImageToBuffer(cmd_, colour_.image(), VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                           readback_.handle(), 1, &copy);
    std::swap(b.oldLayout, b.newLayout);
    b.srcAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
    b.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
    vkCmdPipelineBarrier(cmd_, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                         0, 0, nullptr, 0, nullptr, 1, &b);
    if (vkEndCommandBuffer(cmd_) != VK_SUCCESS)
        return false;
    vkResetFences(ctx_->device(), 1, &fence_);
    VkSubmitInfo si{};
    si.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
    si.commandBufferCount = 1;
    si.pCommandBuffers = &cmd_;
    if (vkQueueSubmit(ctx_->queue(), 1, &si, fence_) != VK_SUCCESS)
        return false;
    return vkWaitForFences(ctx_->device(), 1, &fence_, VK_TRUE, 1'000'000'000ull) == VK_SUCCESS;
}

const std::uint32_t* Offscreen::pixels() noexcept {
    if (!have_pixels_ && host_frame_ && wait())
        have_pixels_ = true;  // the render itself copied it; it only had to finish
    if (!have_pixels_ && !host_frame_ && copy_to_host())
        have_pixels_ = true;
    if (!have_pixels_)
        return nullptr;
    return static_cast<const std::uint32_t*>(readback_.mapped());
}

}  // namespace dream::render::vk

namespace dream::render::vk {

// ---- Per-pixel translucency (dreamcomp) -------------------------------------------------------

bool Offscreen::create_nodes(std::uint32_t capacity) {
    VkDevice dev = ctx_->device();
    if (nodes_)
        vkDestroyBuffer(dev, nodes_, nullptr);
    if (nodes_memory_)
        vkFreeMemory(dev, nodes_memory_, nullptr);
    nodes_ = VK_NULL_HANDLE;
    nodes_memory_ = VK_NULL_HANDLE;
    node_capacity_ = 0;
    VkBufferCreateInfo bci{};
    bci.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
    bci.size = 16 + static_cast<VkDeviceSize>(capacity) * 16;
    bci.usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT |
                VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
    bci.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    if (vkCreateBuffer(dev, &bci, nullptr, &nodes_) != VK_SUCCESS)
        return false;
    VkMemoryRequirements req{};
    vkGetBufferMemoryRequirements(dev, nodes_, &req);
    const std::uint32_t type = find_memory_type(ctx_->physical_device(), req.memoryTypeBits,
                                                VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    VkMemoryAllocateInfo mai{};
    mai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    mai.allocationSize = req.size;
    mai.memoryTypeIndex = type;
    if (type == UINT32_MAX || vkAllocateMemory(dev, &mai, nullptr, &nodes_memory_) != VK_SUCCESS) {
        vkDestroyBuffer(dev, nodes_, nullptr);
        nodes_ = VK_NULL_HANDLE;
        return false;
    }
    vkBindBufferMemory(dev, nodes_, nodes_memory_, 0);
    node_capacity_ = capacity;
    return true;
}

void Offscreen::write_oit_sets() {
    const VkDescriptorImageInfo heads{VK_NULL_HANDLE, heads_.view(), VK_IMAGE_LAYOUT_GENERAL};
    const VkDescriptorBufferInfo nodes{nodes_, 0, VK_WHOLE_SIZE};
    const VkDescriptorImageInfo colour{sampler_, opaque_copy_.view(),
                                       VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    const VkDescriptorImageInfo depth{sampler_, depth_sample_view_,
                                      VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL};
    VkWriteDescriptorSet w[6]{};
    for (auto& x : w) {
        x.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        x.descriptorCount = 1;
    }
    w[0].dstSet = oit_set_;
    w[0].dstBinding = 0;
    w[0].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
    w[0].pImageInfo = &heads;
    w[1].dstSet = oit_set_;
    w[1].dstBinding = 1;
    w[1].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    w[1].pBufferInfo = &nodes;
    w[2].dstSet = resolve_set_;
    w[2].dstBinding = 0;
    w[2].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    w[2].pImageInfo = &colour;
    w[3].dstSet = resolve_set_;
    w[3].dstBinding = 1;
    w[3].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    w[3].pImageInfo = &depth;
    w[4].dstSet = resolve_set_;
    w[4].dstBinding = 2;
    w[4].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
    w[4].pImageInfo = &heads;
    w[5].dstSet = resolve_set_;
    w[5].dstBinding = 3;
    w[5].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    w[5].pBufferInfo = &nodes;
    vkUpdateDescriptorSets(ctx_->device(), 6, w, 0, nullptr);
}

bool Offscreen::create_oit(Renderer& renderer) {
    auto fail = [&](const char* why) {
        std::fprintf(stderr, "[render] per-pixel translucency unavailable (%s): per-triangle sort\n",
                     why);
        destroy_oit();
        return false;
    };
    if (!sampled_depth_)
        return fail("the depth format cannot be sampled");
    VkDevice dev = ctx_->device();
    if (!heads_.create(*ctx_, VK_FORMAT_R32_UINT, extent_,
                       VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
                       VK_IMAGE_ASPECT_COLOR_BIT))
        return fail("list heads image");
    if (!opaque_copy_.create(*ctx_, VK_FORMAT_R8G8B8A8_UNORM, extent_,
                             VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
                             VK_IMAGE_ASPECT_COLOR_BIT))
        return fail("opaque copy image");
    VkImageViewCreateInfo vci{};
    vci.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    vci.image = depth_.image();
    vci.viewType = VK_IMAGE_VIEW_TYPE_2D;
    vci.format = pick_depth_format(ctx_->physical_device());
    vci.subresourceRange = {VK_IMAGE_ASPECT_DEPTH_BIT, 0, 1, 0, 1};
    if (vkCreateImageView(dev, &vci, nullptr, &depth_sample_view_) != VK_SUCCESS)
        return fail("depth view");

    // Room for six translucent layers per pixel on average to start with; the buffer grows when
    // a frame needs more, up to what one storage buffer may span (or 512 MiB).
    VkPhysicalDeviceProperties props{};
    vkGetPhysicalDeviceProperties(ctx_->physical_device(), &props);
    const std::uint64_t range_nodes = (static_cast<std::uint64_t>(props.limits.maxStorageBufferRange) - 16) / 16;
    node_capacity_max_ = static_cast<std::uint32_t>(
        std::min<std::uint64_t>(range_nodes, (512ull << 20) / 16));
    const std::uint64_t pixels = static_cast<std::uint64_t>(extent_.width) * extent_.height;
    if (!create_nodes(static_cast<std::uint32_t>(std::min<std::uint64_t>(pixels * 6, node_capacity_max_))))
        return fail("node buffer");
    if (!node_count_.ensure(*ctx_, 16, VK_BUFFER_USAGE_TRANSFER_DST_BIT))
        return fail("node counter readback");

    VkSamplerCreateInfo sci{};
    sci.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
    sci.magFilter = sci.minFilter = VK_FILTER_NEAREST;
    sci.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
    sci.addressModeU = sci.addressModeV = sci.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    if (vkCreateSampler(dev, &sci, nullptr, &sampler_) != VK_SUCCESS)
        return fail("sampler");

    VkDescriptorSetLayoutBinding rb[4]{};
    const VkDescriptorType types[4] = {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
                                       VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
                                       VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,
                                       VK_DESCRIPTOR_TYPE_STORAGE_BUFFER};
    for (std::uint32_t i = 0; i < 4; ++i) {
        rb[i].binding = i;
        rb[i].descriptorType = types[i];
        rb[i].descriptorCount = 1;
        rb[i].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    }
    VkDescriptorSetLayoutCreateInfo dl{};
    dl.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    dl.bindingCount = 4;
    dl.pBindings = rb;
    if (vkCreateDescriptorSetLayout(dev, &dl, nullptr, &resolve_set_layout_) != VK_SUCCESS)
        return fail("resolve set layout");
    const VkDescriptorPoolSize sizes[3] = {{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 2},
                                           {VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 2},
                                           {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 2}};
    VkDescriptorPoolCreateInfo dp{};
    dp.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    dp.maxSets = 2;
    dp.poolSizeCount = 3;
    dp.pPoolSizes = sizes;
    if (vkCreateDescriptorPool(dev, &dp, nullptr, &oit_pool_) != VK_SUCCESS)
        return fail("descriptor pool");
    const VkDescriptorSetLayout layouts[2] = {renderer.oit_set_layout(), resolve_set_layout_};
    VkDescriptorSet sets[2]{};
    VkDescriptorSetAllocateInfo da{};
    da.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    da.descriptorPool = oit_pool_;
    da.descriptorSetCount = 2;
    da.pSetLayouts = layouts;
    if (vkAllocateDescriptorSets(dev, &da, sets) != VK_SUCCESS)
        return fail("descriptor sets");
    oit_set_ = sets[0];
    resolve_set_ = sets[1];
    write_oit_sets();

    VkPipelineLayoutCreateInfo pl{};
    pl.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    pl.setLayoutCount = 1;
    pl.pSetLayouts = &resolve_set_layout_;
    if (vkCreatePipelineLayout(dev, &pl, nullptr, &resolve_layout_) != VK_SUCCESS)
        return fail("resolve pipeline layout");

    // The resolve writes every pixel of the colour image, so it neither loads nor clears it; it
    // ends as a transfer source, as the geometry pass does, so readback and present are unchanged.
    VkAttachmentDescription a{};
    a.format = VK_FORMAT_R8G8B8A8_UNORM;
    a.samples = VK_SAMPLE_COUNT_1_BIT;
    a.loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    a.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    a.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    a.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    a.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    a.finalLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    const VkAttachmentReference ref{0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
    VkSubpassDescription sp{};
    sp.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
    sp.colorAttachmentCount = 1;
    sp.pColorAttachments = &ref;
    VkSubpassDependency deps[2]{};
    // Before: the copy out of the colour image must finish before it is overwritten.
    deps[0].srcSubpass = VK_SUBPASS_EXTERNAL;
    deps[0].dstSubpass = 0;
    deps[0].srcStageMask = VK_PIPELINE_STAGE_TRANSFER_BIT;
    deps[0].dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    deps[0].dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    deps[1].srcSubpass = 0;
    deps[1].dstSubpass = VK_SUBPASS_EXTERNAL;
    deps[1].srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    deps[1].srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    deps[1].dstStageMask = VK_PIPELINE_STAGE_TRANSFER_BIT;
    deps[1].dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
    VkRenderPassCreateInfo rp{};
    rp.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
    rp.attachmentCount = 1;
    rp.pAttachments = &a;
    rp.subpassCount = 1;
    rp.pSubpasses = &sp;
    rp.dependencyCount = 2;
    rp.pDependencies = deps;
    if (vkCreateRenderPass(dev, &rp, nullptr, &resolve_pass_) != VK_SUCCESS)
        return fail("resolve render pass");
    const VkImageView view = colour_.view();
    VkFramebufferCreateInfo fb{};
    fb.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
    fb.renderPass = resolve_pass_;
    fb.attachmentCount = 1;
    fb.pAttachments = &view;
    fb.width = extent_.width;
    fb.height = extent_.height;
    fb.layers = 1;
    if (vkCreateFramebuffer(dev, &fb, nullptr, &resolve_framebuffer_) != VK_SUCCESS)
        return fail("resolve framebuffer");

    auto module = [&](const std::uint32_t* code, std::size_t bytes) {
        VkShaderModuleCreateInfo m{};
        m.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
        m.codeSize = bytes;
        m.pCode = code;
        VkShaderModule out = VK_NULL_HANDLE;
        vkCreateShaderModule(dev, &m, nullptr, &out);
        return out;
    };
    VkShaderModule vs = module(oit_resolve_vert, sizeof oit_resolve_vert);
    VkShaderModule fs = module(oit_resolve_frag, sizeof oit_resolve_frag);
    VkPipelineShaderStageCreateInfo st[2]{};
    st[0].sType = st[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    st[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
    st[0].module = vs;
    st[0].pName = "main";
    st[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
    st[1].module = fs;
    st[1].pName = "main";
    VkPipelineVertexInputStateCreateInfo vi{};
    vi.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
    VkPipelineInputAssemblyStateCreateInfo ia{};
    ia.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
    ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    VkPipelineViewportStateCreateInfo vp{};
    vp.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
    vp.viewportCount = 1;
    vp.scissorCount = 1;
    VkPipelineRasterizationStateCreateInfo rs{};
    rs.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
    rs.polygonMode = VK_POLYGON_MODE_FILL;
    rs.cullMode = VK_CULL_MODE_NONE;
    rs.lineWidth = 1.0f;
    VkPipelineMultisampleStateCreateInfo ms{};
    ms.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
    ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
    VkPipelineColorBlendAttachmentState cba{};
    cba.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
                         VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
    VkPipelineColorBlendStateCreateInfo cb{};
    cb.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
    cb.attachmentCount = 1;
    cb.pAttachments = &cba;
    const VkDynamicState dyn[] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo dy{};
    dy.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
    dy.dynamicStateCount = 2;
    dy.pDynamicStates = dyn;
    VkGraphicsPipelineCreateInfo gp{};
    gp.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
    gp.stageCount = 2;
    gp.pStages = st;
    gp.pVertexInputState = &vi;
    gp.pInputAssemblyState = &ia;
    gp.pViewportState = &vp;
    gp.pRasterizationState = &rs;
    gp.pMultisampleState = &ms;
    gp.pColorBlendState = &cb;
    gp.pDynamicState = &dy;
    gp.layout = resolve_layout_;
    gp.renderPass = resolve_pass_;
    const bool ok = vs && fs &&
                    vkCreateGraphicsPipelines(dev, VK_NULL_HANDLE, 1, &gp, nullptr,
                                              &resolve_pipeline_) == VK_SUCCESS;
    if (vs)
        vkDestroyShaderModule(dev, vs, nullptr);
    if (fs)
        vkDestroyShaderModule(dev, fs, nullptr);
    if (!ok)
        return fail("resolve pipeline");
    std::fprintf(stderr, "[render] per-pixel translucency on: %ux%u, room for %u fragments\n",
                 extent_.width, extent_.height, node_capacity_);
    return true;
}

void Offscreen::destroy_oit() {
    if (ctx_ && ctx_->device()) {
        VkDevice dev = ctx_->device();
        if (resolve_pipeline_)
            vkDestroyPipeline(dev, resolve_pipeline_, nullptr);
        if (resolve_framebuffer_)
            vkDestroyFramebuffer(dev, resolve_framebuffer_, nullptr);
        if (resolve_pass_)
            vkDestroyRenderPass(dev, resolve_pass_, nullptr);
        if (resolve_layout_)
            vkDestroyPipelineLayout(dev, resolve_layout_, nullptr);
        if (oit_pool_)
            vkDestroyDescriptorPool(dev, oit_pool_, nullptr);
        if (resolve_set_layout_)
            vkDestroyDescriptorSetLayout(dev, resolve_set_layout_, nullptr);
        if (sampler_)
            vkDestroySampler(dev, sampler_, nullptr);
        if (depth_sample_view_)
            vkDestroyImageView(dev, depth_sample_view_, nullptr);
        if (nodes_)
            vkDestroyBuffer(dev, nodes_, nullptr);
        if (nodes_memory_)
            vkFreeMemory(dev, nodes_memory_, nullptr);
    }
    resolve_pipeline_ = VK_NULL_HANDLE;
    resolve_framebuffer_ = VK_NULL_HANDLE;
    resolve_pass_ = VK_NULL_HANDLE;
    resolve_layout_ = VK_NULL_HANDLE;
    oit_pool_ = VK_NULL_HANDLE;
    oit_set_ = resolve_set_ = VK_NULL_HANDLE;
    resolve_set_layout_ = VK_NULL_HANDLE;
    sampler_ = VK_NULL_HANDLE;
    depth_sample_view_ = VK_NULL_HANDLE;
    nodes_ = VK_NULL_HANDLE;
    nodes_memory_ = VK_NULL_HANDLE;
    node_capacity_ = 0;
    node_count_.destroy();
    heads_.destroy();
    opaque_copy_.destroy();
    oit_state_ = 0;
    heads_cleared_once_ = false;
    oit_last_frame_ = false;
}

}  // namespace dream::render::vk
