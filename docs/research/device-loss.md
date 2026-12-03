# Device loss recovery

A design for keeping the game running when the GPU is reset (a Windows TDR, a Linux GPU recovery, a driver crash or
update), instead of ending the session. Not implemented. Today a lost device ends the client:

- Every Vulkan result goes through `vk_check` (`render/vk_util.h`), which throws a plain `std::runtime_error`, so
  `VK_ERROR_DEVICE_LOST` (-4) is handled as any other failure.
- It reaches `main`'s catch (`app/main.cpp`), which logs it, shows the error box and exits with 1.
- `~ClientApp` saves the last Options change and stops plugins and scripts in order, so settings survive. The session,
  the character's place and the zone do not.

The goal: the network, the game state, plugins, scripts and the UI's state carry on; the renderer is rebuilt on a new
device and the current scene is uploaded again behind the loading screen, as a zone change does.

## What a reset looks like

Windows (TDR, "Timeout Detection and Recovery"):

1. A submission does not finish. The main thread is usually waiting in `vkWaitForFences` at the top of
   `VkContext::begin_frame_commands`.
2. After `TdrDelay` (2 seconds by default) Windows resets the adapter and restarts the display driver. The screen
   blanks briefly.
3. Calls on the old device return `VK_ERROR_DEVICE_LOST`: fence waits and status, `vkQueueSubmit2`,
   `vkAcquireNextImageKHR`, `vkQueuePresentKHR`, `vkDeviceWaitIdle`, query results.
4. For a few seconds after, the driver may still be starting: `vkCreateDevice` can fail and
   `vkEnumeratePhysicalDevices` can return nothing or stale handles.

Linux is similar (amdgpu's `lockup_timeout`, NVIDIA's own watchdog), with the vendor's timeout in place of `TdrDelay`.

Two consequences shape the design:

- **The trigger is `VK_ERROR_DEVICE_LOST`, never a timeout.** A slow frame is only slow; a device rebuilt while the old
  one still works through a long submission wastes memory and recovers nothing.
- **A reset with no watchdog never comes.** With TDR switched off (`TdrLevel=0`, used by some compute users) or a
  long Linux timeout, an unbounded wait blocks the main thread for good.

A TDR resets the whole adapter, so every boxed client on that GPU loses its device at once, and so does the texture
broker of "Shared GPU textures" (docs/graphics.md).

What the specification allows after a loss (Vulkan spec, "Lost Device"):

- Destroying and freeing objects of the lost device is valid, and is how it is torn down.
- Memory mapped with `vkMapMemory` stays mapped and may be read and written; its contents are undefined. Renderers
  that keep persistently mapped buffers do not crash by writing to them during teardown.
- Commands that wait may return `VK_ERROR_DEVICE_LOST` instead of waiting, and `vkDeviceWaitIdle` does so.

## Design

### 1. Detection: a latch in `VkContext`

`VkContext` gets a `device_lost()` state. Any Vulkan call it makes that returns `VK_ERROR_DEVICE_LOST` sets the latch
instead of throwing. Once set:

- `begin_frame_commands` returns `std::nullopt`. `ClientApp::run` already handles that as a frame the GPU had no image
  for (a minimised window or a background frame): the game steps, `ui_.end_frame_without_render()` runs, automation is
  told the world is unavailable, effects keep ageing.
- `end_frame`, `wait_idle`, uploads and `collect_retired` do nothing that waits on the GPU. Pending uploads and retired
  objects are dropped without waiting on their fences.
- `~VkContext` skips `vkDeviceWaitIdle`'s result and does not save the pipeline cache (its data may be garbage).

This keeps a loss from unwinding through game logic. `unload_zone` and `load_zone` call `vk_.wait_idle()` in the middle
of world-state changes; an exception there would leave them half done.

As a backstop for calls made outside `VkContext` (renderers and `gpu_shared_cache.cpp` call `vk_check` themselves),
`vk_check` throws `render::DeviceLost`, a subclass of `std::runtime_error`, for `VK_ERROR_DEVICE_LOST`. `gpu_shared_cache.cpp`'s
own check does the same. `ClientApp::run` catches `DeviceLost` around a frame's rendering, sets the latch and moves to
recovery. Any other exception still ends the client as now.

Fence waits get a finite timeout (about one second) in a loop. Each expiry logs "GPU not responding" once, pumps window
events (so Windows does not mark the window Not Responding after 5 seconds) and waits again. The loop ends only on
success or `VK_ERROR_DEVICE_LOST`; a timeout never starts recovery.

On a loss, if the device has `VK_EXT_device_fault`, `vkGetDeviceFaultInfoEXT` is read and logged before teardown. It is
the only clue to which pass hung when the client caused the reset itself. The extension is enabled when present.

### 2. Teardown

Recovery starts at the top of the next loop iteration, never mid-frame, once worker threads have finished recording.

Everything that holds an object of the old device goes, children before `VkContext`:

| Holder | What it holds | After recovery |
|---|---|---|
| Zone objects (`zone_renderer_`, `world_geometry_renderer_`, `world_decal_renderer_`, `flora_renderer_`, `sky_renderer_`, `actor_renderer_`, zone particles) | The zone's buffers and textures | Rebuilt by reloading the zone (step 4) |
| `actor_kept_` | Models kept across zone changes so they are not uploaded again | Dropped; rebuilt on demand |
| Long-lived renderers (`spawn_renderer_`, `world_objects_`, `spell_ui_`, `item_ui_`, `ui_textures_`, `spell_particles_`, `spell_bolts_`, `actor_emitters_`, `actor_glows_`, `weather_renderer_`, `fire_renderer_`, target rings, nameplates, `scene_recorder_`, `shadow_recorder_`) | Pipelines, descriptor pools, textures | Recreated with the same constructor arguments |
| `web_textures_`, `retired_ui_textures_`, Lua UI images | Tab images, the UI pack's art | Recreated, then filled again as the UI asks for them |
| `ui_` (`ui::ImGuiLayer`) | ImGui's Vulkan backend and font atlas | `ImGui_ImplVulkan_Shutdown`, then `Init` on the new device. The ImGui context, windows and their state stay |
| `VkContext` | Device, allocator, swapchain, scene targets, frame sync, post and shadow pipelines, FSR3, frame generation, the external upscaler, the shared-texture link | `recreate_device()` (step 3) |

A teardown method per holder (`release_gpu()`, or reset and remake for those whose constructor only does GPU work)
replaces destroying the holder outright where it also holds CPU state worth keeping, such as `world_objects_`' models
or `spell_particles_`' definitions.

### 3. `VkContext::recreate_device()`

`vk_` is a member by value and `ui_` holds a reference to it, so it is rebuilt in place, not replaced:

1. Destroy the device's objects, as `~VkContext` does, without waiting on the device.
2. Keep the instance, debug messenger and surface. If device creation below fails with `VK_ERROR_SURFACE_LOST_KHR`, or
   finds no usable GPU twice in a row, destroy them too and make them again from the window.
3. Pick the GPU with the same rule as at start (`choose_gpu`, `HAILSTONE_GPU_NAME`), not by handle: the old
   `VkPhysicalDevice` may be stale. The client does not read device UUIDs or LUIDs (AGENTS.md: no real hardware
   identifiers); the model-name match it already uses is enough.
4. Make the device, allocator, swapchain, scene targets and pipelines with the existing `create_device` and
   `recreate_swapchain` paths. The on-disk pipeline cache file is read again, so pipelines build quickly.
5. Retry on failure every second for up to 10 seconds (both settings, `display.device_recovery_*`, since driver restart
   times differ by vendor). The loop iteration keeps running between tries.

The external upscaler (sdk/hailstone_upscaler.h) is dropped with `drop_provider`, which falls back to the client's own
upscaler, as a provider that fails `evaluate` already is. Its `create` is documented as called once; letting it be
called again after `destroy` is a later SDK change, not part of this one.

The shared-texture link detaches (its private-texture fallback already exists) and does not join again this session.

### 4. Reloading the scene

`load_zone()` begins with `unload_zone()`, which also clears world state on purpose: missiles, vehicles, NPC bodies,
collision, weather, the nav mesh (`nav_->zone_unloaded()`), iso clicks, the zone's audio. That follows the original's
`CEverQuest_ClearZoneWorldState` and is right for a real zone change, but a GPU reload must keep it.

So both split:

- `unload_zone_gpu()`: the renderers and GPU-side holders of the table above. `unload_zone()` calls it, then clears
  world state as now.
- `load_zone_gpu()`: the renderers and uploads only, from the zone already in memory (`zone_`, `collision_` and the rest
  stay). `load_zone()` reads the zone and calls it.

Recovery calls `unload_zone_gpu()` (if the teardown did not already), `recreate_device()`, the long-lived renderers'
rebuild, then `load_zone_gpu()`. Spawns get their models back as the actor renderer next sees them, as after zoning.
On the login, server and character screens, the same applies to the character-select scene (`pre_game_world_`).

While it runs:

- The loading screen is shown, with a line saying the graphics driver was reset.
- The game keeps stepping. The session's own thread (`net/session.cpp`) keeps the link alive, as during a zone load.
- Input to the game world is held, as on the loading screen.

### 5. When to give up

- A second loss within 30 seconds of a recovery turns off frame generation and the external upscaler and drops to the
  Low preset for this session, without saving it, and logs it.
- A third within 30 seconds, or a device not made within the retry window, ends the client as now: the log line, the
  error box, exit 1, the Options change saved.

The policy (count, windows, what to switch off) is plain logic, kept apart from Vulkan as `frame_gen_logic.h` is, so
it is tested with `tests/manual_clock.h`.

### Boxed clients

After a TDR every client on the GPU recovers at once and uploads its zone at the same moment. Each client waits a short
random delay (0 to 1 second) before its first `vkCreateDevice` to spread that out. The shared asset cache
(docs/layout.md "Shared archive memory") is CPU memory and is unaffected.

## Out of scope

- `main.cpp`'s tool paths (`--frames` captures, the model viewer) keep ending on a loss.
- Plugins need no ABI change. Textures from `ui_icon` are documented as valid only for the `OnUpdateImGui` that asked;
  the client's ImGui context, which plugins draw into, is kept.
- Recovering the external upscaler provider (needs the SDK change above).

## Testing

- Unit tests: the give-up policy and retry timing (manual clock); `vk_check` throwing `DeviceLost` for -4 and
  `runtime_error` for other results.
- A debug command (`/debug_gpulost`, dev builds) sets the latch as if a call had returned `VK_ERROR_DEVICE_LOST`. The old
  device is still alive, so it tests teardown, the rebuild and the reload, but not a driver restart. Run under the
  validation layers: a leaked or reused object of the old device shows there.
- A real reset:
  - Windows: `dxcap -forcetdr` (Graphics Tools) forces a TDR.
  - Linux amdgpu: reading `/sys/kernel/debug/dri/<n>/amdgpu_gpu_recover` resets the GPU.
  - Either: a dev-build switch that dispatches a shader that never ends, which tests the TDR path from the hang on.
- Live: a session on a stock EQEmu server through a forced TDR, in game and at character select, and with several
  boxed clients.

## Open

- How long each vendor's driver takes to start again after a TDR, and whether the old `VkInstance` survives it, for
  NVIDIA, AMD and Intel on Windows and Linux. The retry window and the instance rebuild in step 3 cover both until it is
  measured.
- Whether frames held by the Steam overlay, OBS or other Vulkan layers recover with the client.
