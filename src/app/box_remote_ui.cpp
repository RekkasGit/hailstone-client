#include "app/box_remote_ui.h"

#include <algorithm>
#include <utility>

#include "core/log.h"

namespace hailstone::app {

void BoxRemoteUi::reset() {
    decoder_.reset();
    last_.reset();
    textures_.clear();
    names_.clear();
    rgba_bytes_ = name_bytes_ = 0;
}

void BoxRemoteUi::frame(const net::box::UiFrame& frame) {
    auto decoded = decoder_.decode(frame);
    if (!decoded) {
        ++dropped_;
        log::debug("box UI: frame {} could not be read (a change from {}); asking for a whole one", frame.number,
                   frame.base);
        return;
    }
    last_ = std::move(decoded);
    ++frames_;
}

void BoxRemoteUi::texture(const net::box::UiTexture& t) {
    using Op = net::box::UiTextureOp;
    auto found = textures_.find(t.id);
    const auto previous = found == textures_.end() ? 0 : std::size_t{found->second.width} * found->second.height * 4;
    if (t.op == Op::Destroy) {
        rgba_bytes_ -= previous;
        textures_.erase(t.id);
        return;
    }
    if (t.op == Op::Create) {
        // Even a tiny rectangle can be the first part of a large texture.
        if (t.width == 0 || t.height == 0 || t.width > net::box::kMaxUiTextureSide || t.height > net::box::kMaxUiTextureSide)
            return;
        const auto bytes = std::size_t{t.width} * t.height * 4;
        if ((found == textures_.end() && textures_.size() >= kMaxTextures) ||
            bytes > kMaxRgbaBytes - (rgba_bytes_ - previous))
            return;
        Texture made;
        made.format = t.format;
        made.width = t.width;
        made.height = t.height;
        made.pixels.resize(std::size_t{t.width} * t.height * net::box::ui_texel_bytes(t.format));
        found = textures_.insert_or_assign(t.id, std::move(made)).first;
        rgba_bytes_ = rgba_bytes_ - previous + bytes;
    }
    // (parse_box_message checked the rectangle against the message's own size; it must be the texture's too)
    if (found == textures_.end() || found->second.width != t.width || found->second.height != t.height ||
        found->second.format != t.format)
        return;
    Texture& tex = found->second;
    const std::size_t texel = net::box::ui_texel_bytes(t.format);
    const std::size_t row = std::size_t{t.w} * texel;
    for (std::uint32_t y = 0; y < t.h; ++y) {
        const std::size_t to = ((std::size_t{t.y} + y) * tex.width + t.x) * texel;
        std::copy_n(t.pixels.begin() + static_cast<std::ptrdiff_t>(y * row), row,
                    tex.pixels.begin() + static_cast<std::ptrdiff_t>(to));
    }
    tex.revision = ++texture_revision_;
}

void BoxRemoteUi::names(std::span<const net::box::UiName> names) {
    for (const auto& n : names) {
        const auto old = names_.find(n.id);
        const auto previous = old == names_.end() ? 0 : old->second.size();
        if ((old == names_.end() && names_.size() >= kMaxNames) ||
            n.name.size() > kMaxNameBytes - (name_bytes_ - previous))
            continue;
        // Replace the storage as well, so shortening a name returns its old allocation.
        names_.insert_or_assign(n.id, std::string(n.name));
        name_bytes_ = name_bytes_ - previous + n.name.size();
    }
}

const BoxRemoteUi::Texture* BoxRemoteUi::texture(std::uint32_t id) const {
    const auto found = textures_.find(id);
    return found == textures_.end() ? nullptr : &found->second;
}

const std::string* BoxRemoteUi::name(std::uint64_t id) const {
    const auto found = names_.find(id);
    return found == names_.end() ? nullptr : &found->second;
}

} // namespace hailstone::app
