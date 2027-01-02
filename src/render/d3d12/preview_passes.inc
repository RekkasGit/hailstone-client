// Included by backend.cpp after particle_passes.inc. The output is a normal UI texture. Keeping its depth and
// linear colour beside it makes replacement on resize use the usual texture retirement, with no queue wait.
Texture Renderer::preview_texture(UINT width, UINT height) {
    if (!actor_supported_) fail("preview requires resource binding tier 2");
    if (width < Preview::kMinSize || height < Preview::kMinSize ||
        width > Preview::kMaxSize || height > Preview::kMaxSize)
        fail("invalid preview size");
    if (free_views_.empty()) fail("texture descriptor capacity exceeded");

    Resource resource;
    resource.kind = Kind::Texture;
    resource.size = free_views_.back();
    resource.preview = std::make_unique<PreviewImages>();
    auto& images = *resource.preview;
    images.width = width;
    images.height = height;
    constexpr auto sampled = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
    auto desc = image_desc(width, height, DXGI_FORMAT_R8G8B8A8_TYPELESS);
    desc.Flags = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
    resource.storage.gpu = allocate(desc, D3D12_HEAP_TYPE_DEFAULT, sampled);
    desc.Format = kHdr;
    images.resolved = allocate(desc, D3D12_HEAP_TYPE_DEFAULT, sampled);
    // The preview has no temporal history. Use a sample mask for its edges, falling back under memory pressure.
    for (const UINT samples : {4u, 2u, 1u}) {
        if (!(pipelines_.surface.counts & samples)) continue;
        if (samples > 1) {
            desc.SampleDesc.Count = samples;
            images.msaa = allocate(desc, D3D12_HEAP_TYPE_DEFAULT, D3D12_RESOURCE_STATE_RENDER_TARGET);
            if (!images.msaa) continue;
        }
        images.depth = depth_target(width, height, kPreviewDsv, false, samples).image;
        if (images.depth) {
            images.samples = samples;
            break;
        }
        images.msaa.Reset();
    }
    sample(resource.storage.gpu.Get(), kColor, resource.size);
    const auto id = place(std::move(resource));
    free_views_.pop_back();
    return {id};
}

void Renderer::prepare_previews(const Frame& frame, Slot& slot) {
    if (!frame.previews || frame.preview_count > Preview::kMax) fail("invalid preview list");
    filters_.ensure(device_.Get(), pipelines_, PreviewResolve);
    for (UINT i = 0; i < frame.preview_count; ++i) {
        const auto& preview = frame.previews[i];
        const UINT index = static_cast<UINT>(preview.target.id);
        if (!preview.target.id || index >= resources_.size() || resources_[index].id != preview.target.id ||
            !resources_[index].preview)
            fail("invalid or expired preview target");
        const auto& images = *resources_[index].preview;
        if (preview.width != images.width || preview.height != images.height) fail("wrong preview size");
        for (UINT j = 0; j < i; ++j)
            if (frame.previews[j].target.id == preview.target.id) fail("duplicate preview target");
        Frame view;
        view.actors = preview.actors;
        view.particles = preview.particles;
        // No scene draws, lighting passes, cascades or mirrors. Validate the ranges and handles before recording.
        prepare_actors(view, slot.previews[i], images.samples);
        prepare_particles(view, slot.previews[i], images.samples);
    }
}

void Renderer::draw_previews(const Frame& frame, const Slot& slot) {
    auto* cmd = list();
    constexpr auto sampled = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
    constexpr auto render = D3D12_RESOURCE_STATE_RENDER_TARGET;
    constexpr float transparent[4]{};
    // RTVs and DSVs are consumed as the commands are recorded. The shader-visible resolve SRV, like the actor
    // texture tables, must be distinct for each preview in every frame in flight.
    const auto color = attachment(rtv_.Get(), D3D12_DESCRIPTOR_HEAP_TYPE_RTV, kPreviewRtv);
    const auto out = attachment(rtv_.Get(), D3D12_DESCRIPTOR_HEAP_TYPE_RTV, kPreviewRtv + 1);
    const auto depth = attachment(dsv_.Get(), D3D12_DESCRIPTOR_HEAP_TYPE_DSV, kPreviewDsv);
    D3D12_RENDER_TARGET_VIEW_DESC srgb{};
    srgb.Format = DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
    srgb.ViewDimension = D3D12_RTV_DIMENSION_TEXTURE2D;
    for (UINT i = 0; i < frame.preview_count; ++i) {
        const auto& resource = resources_[static_cast<UINT>(frame.previews[i].target.id)];
        const auto& images = *resource.preview;
        const auto& models = slot.previews[i];
        auto* output = resource.storage.gpu.Get();
        auto* resolved = images.resolved.Get();
        auto* msaa = images.msaa.Get();
        device_->CreateRenderTargetView(msaa ? msaa : resolved, nullptr, color);
        device_->CreateDepthStencilView(images.depth.Get(), nullptr, depth);
        device_->CreateRenderTargetView(output, &srgb, out);
        const D3D12_VIEWPORT vp{0, 0, static_cast<float>(images.width), static_cast<float>(images.height), 0, 1};
        const D3D12_RECT rect{0, 0, static_cast<LONG>(images.width), static_cast<LONG>(images.height)};
        cmd->RSSetViewports(1, &vp);
        cmd->RSSetScissorRects(1, &rect);
        if (!msaa) transition(cmd, resolved, sampled, render);
        cmd->OMSetRenderTargets(1, &color, FALSE, &depth);
        cmd->ClearRenderTargetView(color, transparent, 0, nullptr);
        cmd->ClearDepthStencilView(depth, D3D12_CLEAR_FLAG_DEPTH, 1.0f, 0, 0, nullptr);
        if (models.actors) {
            bind_actors(models, true);
            draw_actor_parts(models, models.actors->opaque, nullptr, false, false, images.samples);
            draw_actor_parts(models, models.actors->translucent, nullptr, false, false, images.samples);
        }
        if (models.particles) {
            UINT drawn = 0;
            particle_streams(models, false, images.samples, 0, drawn);
        }
        cmd->OMSetRenderTargets(0, nullptr, FALSE, nullptr);
        if (msaa) {
            transition(cmd, msaa, render, D3D12_RESOURCE_STATE_RESOLVE_SOURCE);
            transition(cmd, resolved, sampled, D3D12_RESOURCE_STATE_RESOLVE_DEST);
            cmd->ResolveSubresource(resolved, 0, msaa, 0, kHdr);
            transition(cmd, resolved, D3D12_RESOURCE_STATE_RESOLVE_DEST, sampled);
            transition(cmd, msaa, D3D12_RESOURCE_STATE_RESOLVE_SOURCE, render);
        } else {
            transition(cmd, resolved, render, sampled);
        }
        // Unpremultiply before encoding to sRGB. The HUD reads the same bytes through its UNORM view.
        const auto source = sample(resolved, kHdr, kPreviewViews + models.table - kFrames);
        transition(cmd, output, sampled, render);
        filters_.draw(cmd, PreviewResolve, out, images.width, images.height, 0u, source);
        transition(cmd, output, render, sampled);
    }
}
