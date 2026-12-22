#include "render/display.h"

#include <utility>

#include "platform/paths.h"
#include "render/scene_bindings.h"
#include "render/scene_device.h"

namespace hailstone::render {

namespace {

std::unique_ptr<UpscalerProvider> provider(const SceneServices& api, std::string_view name) {
    return api.load_upscaler_setting(name, platform::upscalers_dir(), platform::cache_dir() / "upscalers");
}

} // namespace

Display::Display(const RendererChoice& choice, platform::Window& window, bool validation,
                 DeviceOptions options, std::string_view setting)
    : window_(window), validation_(validation) {
    const auto& api = choice.scene().services();
    scene_ = api.device(window, validation, options, provider(api, setting), default_vk_context_io());
}

Display::~Display() = default;

VkContext& SceneBindings::context(Display& display) { return display.scene_->vk(); }

void Display::release_device(DeviceOptions& options) {
    options.disable_sharing |= scene_->vk().sharing_disabled();
    scene_->discard(scene_->vk().services().window(window_));
}

void Display::recreate(DeviceOptions options, std::string_view setting) {
    const auto& api = scene_->vk().services();
    scene_->recreate(api.window(window_), validation_, options, provider(api, setting), default_vk_context_io());
}

void Display::set_scene_rect(ViewRect r) {
    scene_->vk().set_scene_rect({{r.offset.x, r.offset.y}, {r.extent.width, r.extent.height}});
}

ViewRect Display::active_scene_rect() const {
    const auto r = scene_->vk().active_scene_rect();
    return {{r.offset.x, r.offset.y}, {r.extent.width, r.extent.height}};
}

Extent Display::swapchain_made_for() const {
    const auto size = scene_->vk().swapchain_made_for();
    return {size.width, size.height};
}

Extent Display::swapchain_extent() const {
    const auto extent = scene_->vk().swapchain_extent();
    return {extent.width, extent.height};
}

std::optional<FrameTarget> Display::acquire(bool timing) {
    auto* frame = scene_->acquire(timing);
    if (!frame) return std::nullopt;
    return FrameTarget{{frame->extent.width, frame->extent.height}, frame};
}

FrameOutcome Display::submit(FrameTarget& target) { return scene_->vk().end_frame(*target.recording); }

bool Display::request_screenshot(std::filesystem::path path, std::uint32_t max_width, ScreenshotMode mode) {
    return scene_->vk().request_screenshot(std::move(path), max_width, mode);
}

// The rest is the context's own.
void Display::note_device_lost(std::string_view reason) { scene_->vk().note_device_lost(reason); }
void Display::simulate_device_lost() { scene_->vk().simulate_device_lost(); }
void Display::request_renderer_restart(std::string_view reason) { scene_->vk().request_renderer_restart(reason); }
void Display::set_scene_options(const SceneOptions& options, const std::filesystem::path& shaders) {
    scene_->vk().set_scene_options(options, shaders);
}
void Display::set_zone_post_effects(const std::array<float, 6>& levels, std::uint32_t tint) {
    scene_->vk().set_zone_post_effects(levels, tint);
}
bool Display::device_lost() const { return scene_->vk().device_lost(); }
bool Display::restart_requested() const { return scene_->vk().restart_requested(); }
const std::string& Display::device_lost_reason() const { return scene_->vk().device_lost_reason(); }
const std::string& Display::gpu_name() const { return scene_->vk().gpu_name(); }
const std::string& Display::gpu_description() const { return scene_->vk().gpu_description(); }
GpuProfile Display::gpu_profile() const { return scene_->vk().gpu_profile(); }
std::vector<HeapUse> Display::heap_use() const { return scene_->vk().heap_use(); }
std::uint64_t Display::frames_begun() const { return scene_->vk().frames_begun(); }
PresentStamp Display::last_present() const { return scene_->vk().last_present(); }
const SceneOptions& Display::scene_options() const { return scene_->vk().scene_options(); }
Vsync Display::vsync() const { return scene_->vk().vsync(); }
void Display::set_vsync(Vsync mode) { scene_->vk().set_vsync(mode); }
const UpscalerProvider* Display::upscaler_provider() const { return scene_->vk().upscaler_provider(); }
const UpscalerProvider* Display::active_upscaler_provider() const { return scene_->vk().active_upscaler_provider(); }
FrameGenStats Display::frame_gen_stats() const { return scene_->vk().frame_gen_stats(); }
std::span<const GpuSection> Display::gpu_sections() const { return scene_->vk().gpu_sections(); }
std::uint64_t Display::gpu_sections_serial() const { return scene_->vk().gpu_sections_serial(); }
bool Display::hud_cache_supported() const { return scene_->vk().hud_cache_supported(); }
bool Display::hud_cache_valid() const { return scene_->vk().hud_cache_valid(); }
bool Display::hud_cache_refresh_pending() const { return scene_->vk().hud_cache_refresh_pending(); }
bool Display::timestamp_capable() const { return scene_->vk().timestamp_capable(); }
bool Display::memory_budget() const { return scene_->vk().caps().memory_budget; }
void Display::invalidate_hud_cache() { scene_->vk().invalidate_hud_cache(); }
void Display::wait_idle() { scene_->vk().wait_idle(); }
void Display::reset_history() { scene_->vk().reset_history(); }
void Display::screenshot_generated(bool on) { scene_->vk().screenshot_generated(on); }

} // namespace hailstone::render
