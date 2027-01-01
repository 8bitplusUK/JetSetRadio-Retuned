// DREAM_MEASURE=N (dreamcomp): where the time goes, for comparing builds. From guest frame N on
// (1 = all of it), GPU time per pass from timestamp queries, draws, and host time spent preparing
// and recording; boot_main.cpp adds the CPU side and prints everything after the report. Off, no
// query pool exists and nothing is recorded.
#pragma once

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <numeric>
#include <string>
#include <vector>

#include "dream/render/vk/context.h"

namespace dream::render::vk {

struct Measure {
    std::uint64_t from = 0;  // 0: off
    bool on = false;         // reached `from`
    // For the figures on the screen (host_ext.h Stats): the GPU's time of everything drawn, summed up.
    bool live = false;
    double live_gpu_ms = 0.0;
    std::map<std::string, std::vector<float>> samples;

    void add(const char* what, double v) {
        if (on)
            samples[what].push_back(static_cast<float>(v));
    }
    // average, median, 99th percentile and the average of the slowest 1 %.
    static void print(const char* what, std::vector<float> v) {
        if (v.empty())
            return;
        std::sort(v.begin(), v.end());
        const std::size_t n = v.size(), tail = std::max<std::size_t>(1, n / 100);
        const auto avg = [&](std::size_t a) {
            return std::accumulate(v.begin() + static_cast<std::ptrdiff_t>(a), v.end(), 0.0) /
                   static_cast<double>(n - a);
        };
        std::printf("measure: %-28s n %6zu avg %9.3f p50 %9.3f p99 %9.3f slowest1%% %9.3f\n", what, n,
                    avg(0), static_cast<double>(v[n / 2]), static_cast<double>(v[n * 99 / 100]),
                    avg(n - tail));
    }
};

inline Measure& measure() {
    static Measure m = [] {
        Measure x;
        const char* e = std::getenv("DREAM_MEASURE");
        x.from = e ? std::strtoull(e, nullptr, 10) : 0;
        return x;
    }();
    return m;
}

// Host milliseconds of one scope.
struct MeasureScope {
    const char* what;
    std::chrono::steady_clock::time_point t0;
    explicit MeasureScope(const char* w) : what(w) {
        if (measure().on)
            t0 = std::chrono::steady_clock::now();
    }
    ~MeasureScope() {
        if (measure().on && t0.time_since_epoch().count())
            measure().add(what, std::chrono::duration<double, std::milli>(
                                    std::chrono::steady_clock::now() - t0).count());
    }
    MeasureScope(const MeasureScope&) = delete;
    MeasureScope& operator=(const MeasureScope&) = delete;
};

// Timestamps of one command buffer. begin() may only be called once the buffer's previous use has
// finished on the GPU, which is also when that use's times are read.
class GpuTimer {
public:
    static constexpr std::uint32_t kMost = 8;
    ~GpuTimer() { destroy(); }
    void destroy() {
        if (pool_)
            vkDestroyQueryPool(ctx_->device(), pool_, nullptr);
        pool_ = VK_NULL_HANDLE;
        n_ = 0;
    }
    void begin(const Context& ctx, VkCommandBuffer cmd, const char* total) {
        running_ = measure().from || measure().live;
        if (!running_)
            return;
        if (!pool_ && !failed_) {
            ctx_ = &ctx;
            std::uint32_t families = 0;
            vkGetPhysicalDeviceQueueFamilyProperties(ctx.physical_device(), &families, nullptr);
            std::vector<VkQueueFamilyProperties> fam(families);
            vkGetPhysicalDeviceQueueFamilyProperties(ctx.physical_device(), &families, fam.data());
            VkPhysicalDeviceProperties props{};
            vkGetPhysicalDeviceProperties(ctx.physical_device(), &props);
            period_ms_ = static_cast<double>(props.limits.timestampPeriod) * 1e-6;
            VkQueryPoolCreateInfo ci{};
            ci.sType = VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO;
            ci.queryType = VK_QUERY_TYPE_TIMESTAMP;
            ci.queryCount = kMost;
            failed_ = fam[ctx.queue_family()].timestampValidBits != 64 ||
                      vkCreateQueryPool(ctx.device(), &ci, nullptr, &pool_) != VK_SUCCESS;
        }
        if (!pool_)
            return;
        collect();
        total_ = total;
        vkCmdResetQueryPool(cmd, pool_, 0, kMost);
        mark(cmd, nullptr);
    }
    // Everything recorded since the last mark belongs to `what`.
    void mark(VkCommandBuffer cmd, const char* what) {
        if (!running_ || !pool_ || n_ >= kMost)
            return;
        vkCmdWriteTimestamp(cmd, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, pool_, n_);
        what_[n_++] = what;
    }

private:
    void collect() {
        std::uint64_t t[kMost]{};
        if (n_ >= 2 && vkGetQueryPoolResults(ctx_->device(), pool_, 0, n_, sizeof t, t, sizeof t[0],
                                             VK_QUERY_RESULT_64_BIT) == VK_SUCCESS) {
            for (std::uint32_t i = 1; i < n_; ++i)
                measure().add(what_[i], static_cast<double>(t[i] - t[i - 1]) * period_ms_);
            measure().add(total_, static_cast<double>(t[n_ - 1] - t[0]) * period_ms_);
            measure().live_gpu_ms += static_cast<double>(t[n_ - 1] - t[0]) * period_ms_;
        }
        n_ = 0;
    }
    const Context* ctx_ = nullptr;
    VkQueryPool pool_ = VK_NULL_HANDLE;
    bool failed_ = false, running_ = false;
    double period_ms_ = 0.0;
    std::uint32_t n_ = 0;
    const char* what_[kMost]{};
    const char* total_ = "";
};

}  // namespace dream::render::vk
