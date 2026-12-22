#pragma once

#include <array>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "render/device_status.h"
#include "render/frame_gen_logic.h"
#include "render/gpu_timer.h"
#include "render/graphics_tier.h"
#include "render/renderer_choice.h"
#include "render/scene_options.h"

namespace hailstone::platform { class Window; }

namespace hailstone::render {

class UpscalerProvider;
class SceneDevice;
struct FrameInfo;

// A frame is borrowed until submission.
struct FrameTarget {
    Extent size;
    FrameInfo* recording = nullptr;
};

// One device for the lifetime of the window. A restart preserves this object
// and the UI's device reference. The client repopulates the scene.
class Display {
public:
    Display(const RendererChoice& choice, platform::Window& window, bool validation,
            DeviceOptions options = {}, std::string_view provider = {});
    ~Display();

    // make_scene: a client class that takes the device. make_resource: one of the module's own renderers.
    template<class T, class... Args> std::unique_ptr<T> make_scene(Args&&... args);
    template<class T, class... Args> std::unique_ptr<T> make_resource(Args&&... args);

    bool device_lost() const;
    void note_device_lost(std::string_view reason);
    void simulate_device_lost();
    bool restart_requested() const;
    void request_renderer_restart(std::string_view reason);
    const std::string& device_lost_reason() const;
    void wait_idle();
    void release_device(DeviceOptions& options);
    void recreate(DeviceOptions options, std::string_view provider);
    void set_vsync(Vsync mode);
    Vsync vsync() const;
    void set_scene_options(const SceneOptions& options, const std::filesystem::path& shaders);
    const SceneOptions& scene_options() const;
    const UpscalerProvider* upscaler_provider() const;
    const UpscalerProvider* active_upscaler_provider() const;
    const std::string& gpu_description() const;
    const std::string& gpu_name() const;
    GpuProfile gpu_profile() const;
    std::vector<HeapUse> heap_use() const;
    bool memory_budget() const;
    bool timestamp_capable() const;
    FrameGenStats frame_gen_stats() const;
    std::span<const GpuSection> gpu_sections() const;
    std::uint64_t gpu_sections_serial() const;
    std::uint64_t frames_begun() const;
    Extent swapchain_extent() const;
    Extent swapchain_made_for() const;
    ViewRect active_scene_rect() const;
    void set_scene_rect(ViewRect rect);
    void set_zone_post_effects(const std::array<float, 6>& levels, std::uint32_t tint);
    void reset_history();
    bool hud_cache_supported() const;
    bool hud_cache_valid() const;
    bool hud_cache_refresh_pending() const;
    void invalidate_hud_cache();
    PresentStamp last_present() const;
    void screenshot_generated(bool on);
    bool request_screenshot(std::filesystem::path path, std::uint32_t max_width = 0,
                            ScreenshotMode mode = ScreenshotMode::File);

    // Acquisition, recording and presentation form one transaction. No
    // drawing callback runs on a skipped frame.
    template<class Prepare, class Scene, class Overlay>
    std::optional<FrameOutcome> frame(bool due, bool timing, Prepare prepare, Scene scene, Overlay overlay) {
        auto target = due ? acquire(timing) : std::nullopt;
        if (!target) return std::nullopt;
        prepare();
        scene(*target);
        overlay(*target);
        return submit(*target);
    }

private:
    friend class SceneBindings;
    std::optional<FrameTarget> acquire(bool timing);
    FrameOutcome submit(FrameTarget& target);

    platform::Window& window_;
    bool validation_;
    std::unique_ptr<SceneDevice> scene_;
};

} // namespace hailstone::render
