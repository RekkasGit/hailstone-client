// Included by backend.cpp. Each window owns a transparent colour and depth pass and the texture the UI samples.
// The targets live until release_texture, including across frames in which the HUD keeps its image.

Texture Renderer::preview_texture(void* self, std::uint32_t w, std::uint32_t h, Error& error) {
    auto& r = *static_cast<Renderer*>(self);
    if (!r.activate(error)) return {};
    const auto limit = std::min(Preview::kMaxSize, static_cast<std::uint32_t>(std::min(r.texture_limit, r.target_limit)));
    if (w < Preview::kMinSize || h < Preview::kMinSize || w > limit || h > limit) {
        report(error, "Invalid preview dimensions");
        return {};
    }
    const Texture handle{r.next_id++};
    try {
        auto& view = r.preview_targets[handle.id];
        const auto x = static_cast<GLsizei>(w), y = static_cast<GLsizei>(h);
        if (r.begin_pass(view.linear, x, y, false, error, false, false) == Status::Ok) {
            r.image(view.output, x, y, GL_RGBA8);
            // An image requested but not yet drawn (or just recovered) shows through to the window.
            r.gl.ClearColor(0.0f, 0.0f, 0.0f, 0.0f);
            r.gl.Clear(GL_COLOR_BUFFER_BIT);
            if (r.check(error) == Status::Ok) {
                r.textures.emplace(handle.id, view.output.texture);
                return handle;
            }
        }
    } catch (const std::exception& e) {
        if (r.check(error) == Status::Ok) report(error, e.what());
    }
    release_texture(self, handle);
    return {};
}

Status Renderer::draw_preview(const Preview& preview, std::uint32_t msaa, Error& error) {
    const auto it = preview_targets.find(preview.target.id);
    if (it == preview_targets.end() || preview.width != static_cast<std::uint32_t>(it->second.output.width) ||
        preview.height != static_cast<std::uint32_t>(it->second.output.height)) {
        report(error, "Invalid preview target");
        return Status::Failed;
    }
    auto& view = it->second;
    const auto w = view.output.width, h = view.output.height;
    if (auto s = multisample_scene(view.msaa, msaa, GL_RGBA16F, GL_DEPTH_COMPONENT32F, w, h, error);
        s != Status::Ok) return s;

    Frame pass;
    pass.actors = preview.actors;
    pass.particles = preview.particles;
    prepare_actors(pass);
    prepare_particles(pass, true);
    const bool multi = view.msaa.samples > 1;
    gl.BindFramebuffer(GL_FRAMEBUFFER, multi ? view.msaa.fbo : view.linear.fbo);
    gl.Viewport(0, 0, w, h);
    gl.Disable(GL_SCISSOR_TEST);
    gl.DepthMask(GL_TRUE);
    gl.ClearColor(0.0f, 0.0f, 0.0f, 0.0f);
    gl.Clear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    if (actors) {
        draw_actor_parts(actors->opaque, ActorPreview, multi);
        draw_actor_parts(actors->translucent, ActorPreview, multi);
        zone_done();
    }
    if (particles) {
        for (std::uint32_t i = 0; i < particles->stream_count; ++i)
            if (auto s = draw_particles(i, false, 0, error, true); s != Status::Ok) return s;
    }
    resolve_scene(view.msaa, view.linear.fbo, GL_COLOR_BUFFER_BIT);
    if (!preview_resolve) {
        // Vulkan's output attachment encodes sRGB. GL's UI textures hold display bytes directly.
        const std::string fragment = std::string(HAILSTONE_SHARED_SHADER) + HAILSTONE_LIGHTING_SHADER +
            "#define main preview_main\n" HAILSTONE_ITEM_PREVIEW_SHADER
            "\n#undef main\nvoid main() { preview_main(); color.rgb = classic_output(color.rgb); }\n";
        preview_resolve = filter_program(fragment.c_str(), {"image"});
    }
    run_filter(preview_resolve, view.output, nullptr, 0, {view.linear.texture});
    return Status::Ok;
}
