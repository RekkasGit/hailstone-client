#include "app/box_ui_call.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <stdexcept>

#include "core/byte_io.h"
#include "ui/lua/lua_host.h"

namespace hailstone::app {

namespace {

constexpr std::size_t kMaxArgs = 16;
constexpr std::size_t kMaxArgText = 256;

bool one_of(std::string_view name, std::initializer_list<std::string_view> names) {
    return std::ranges::find(names, name) != names.end();
}

} // namespace

bool box_forwarded_call(std::string_view name, std::span<const UiCallArg> args) {
    if (one_of(name, {"ClickChild", "ListClick", "ComboSelect"})) {
        if (args.empty() || args[0].kind != UiCallArg::Kind::String) return false;
        return std::ranges::find(kCharacterScreens, std::string_view(args[0].text)) != kCharacterScreens.end();
    }
    if (name == "SetSetting") // (one of the character's: a HUD window's place set on the display)
        return args.size() == 2 && args[0].kind == UiCallArg::Kind::String &&
               args[1].kind == UiCallArg::Kind::String && ui::lua::LuaUi::character_setting(args[0].text);
    if (name == "ShowWindow")
        return args.size() == 1 && args[0].kind == UiCallArg::Kind::String &&
               std::ranges::find(kBoxManagerScreens, std::string_view(args[0].text)) != kBoxManagerScreens.end();
    if (name == "WalkTo") return args.size() == 1 && args[0].kind == UiCallArg::Kind::Number;
    if (name == "WalkToPoint")
        return args.size() == 3 && std::ranges::all_of(args, [](const UiCallArg& a) {
                   return a.kind == UiCallArg::Kind::Number && std::isfinite(a.number);
               });
    return one_of(name, {"SpellGemClick", "MemorizeSpellSet", "SpellBookMemorize"});
}

std::string encode_ui_call(const UiCall& call) {
    ByteWriter w;
    const auto text = [&w](std::string_view s) {
        const std::size_t n = std::min(s.size(), kMaxArgText);
        w.le(static_cast<std::uint16_t>(n));
        for (std::size_t i = 0; i < n; ++i) w.le(static_cast<std::uint8_t>(s[i]));
    };
    text(call.name);
    const std::size_t n = std::min(call.args.size(), kMaxArgs);
    w.le(static_cast<std::uint8_t>(n));
    for (std::size_t i = 0; i < n; ++i) {
        const UiCallArg& a = call.args[i];
        w.le(static_cast<std::uint8_t>(a.kind));
        if (a.kind == UiCallArg::Kind::String) text(a.text);
        else if (a.kind != UiCallArg::Kind::Nil) w.f64(a.number);
    }
    const auto bytes = w.take();
    return std::string(reinterpret_cast<const char*>(bytes.data()), bytes.size());
}

std::optional<UiCall> decode_ui_call(std::string_view data) {
    try {
        ByteReader r(std::span(reinterpret_cast<const std::byte*>(data.data()), data.size()));
        const auto text = [&r]() {
            const auto n = r.le<std::uint16_t>();
            if (n > kMaxArgText || n > r.remaining()) throw std::out_of_range("ui call text");
            const auto bytes = r.bytes(n);
            return std::string(reinterpret_cast<const char*>(bytes.data()), bytes.size());
        };
        UiCall call;
        call.name = text();
        const auto n = r.le<std::uint8_t>();
        if (n > kMaxArgs) return std::nullopt;
        for (std::uint8_t i = 0; i < n; ++i) {
            UiCallArg a;
            const auto kind = r.le<std::uint8_t>();
            if (kind > static_cast<std::uint8_t>(UiCallArg::Kind::String)) return std::nullopt;
            a.kind = static_cast<UiCallArg::Kind>(kind);
            if (a.kind == UiCallArg::Kind::String) a.text = text();
            else if (a.kind != UiCallArg::Kind::Nil) a.number = r.f64();
            call.args.push_back(std::move(a));
        }
        if (r.remaining() != 0) return std::nullopt;
        return call;
    } catch (const std::exception&) {
        return std::nullopt;
    }
}

} // namespace hailstone::app
