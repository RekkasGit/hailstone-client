// The player's own light tweaks (app/light_tweak_book.h): kept by name in hailstone.ini, listed after Hailstone's
// presets, and found by name for /hssetting light_tweak.
#include <doctest/doctest.h>

#include <string>
#include <vector>

#include "app/light_tweak_book.h"
#include "core/config.h"
#include "scratch_dir.h"

using namespace hailstone;
using namespace hailstone::app;
using Names = std::vector<std::string>;

namespace {
constexpr LightTweaks kDark{20, 150, 800, 120, 90, 10, 30, 40};
constexpr LightTweaks kBright{100, 200, 900, 150, 110, 20, 90, 95};
} // namespace

TEST_CASE("light tweak book: one added is listed by name before Custom, kept in the file, and removed") {
    Config config;
    LightTweakBook book;
    book.load(config);
    CHECK(book.names() == Names{"Default", "True Dark", "Custom"});
    CHECK(book.own_count() == 0);
    CHECK(book.entry(kDark) == 2); // Custom

    CHECK(book.save(config, "  Dark Mode ", kDark).empty());
    CHECK(book.save(config, "bright", kBright).empty());
    CHECK(book.names() == Names{"Default", "True Dark", "bright", "Dark Mode", "Custom"});
    CHECK(book.own_count() == 2);
    CHECK(book.entry(kDark) == 3);
    CHECK(book.entry(kBright) == 2);
    CHECK(book.values(3) == kDark);
    CHECK(book.values(0) == LightTweaks{});
    CHECK_FALSE(book.values(4)); // Custom
    CHECK_FALSE(book.values(5));

    // From the text again, as the next start reads it.
    Config read;
    read.parse(config.to_string());
    LightTweakBook next;
    next.load(read);
    CHECK(next.names() == book.names());
    CHECK(next.values(3) == kDark);
    CHECK(next.values(2) == kBright);

    CHECK_FALSE(book.remove(config, "True Dark")); // Hailstone's own
    CHECK_FALSE(book.remove(config, "Custom"));
    CHECK_FALSE(book.remove(config, "nothing"));
    CHECK(book.remove(config, "dark mode"));
    CHECK(book.names() == Names{"Default", "True Dark", "bright", "Custom"});
    CHECK(book.entry(kDark) == 3); // the sliders stay: Custom again
    CHECK(book.remove(config, "Bright"));
    CHECK(config.entries().empty());
}

TEST_CASE("light tweak book: a name is found in any case, and saving it again replaces it") {
    Config config;
    LightTweakBook book;
    REQUIRE(book.save(config, "Dark Mode", kDark).empty());
    CHECK(book.find("dark mode") == 2);
    CHECK(book.find("TRUE DARK") == 1);
    CHECK_FALSE(book.find("dark"));
    CHECK_FALSE(book.find("Custom"));
    CHECK_FALSE(book.find(""));
    REQUIRE(book.save(config, "DARK MODE", kBright).empty());
    CHECK(book.names() == Names{"Default", "True Dark", "DARK MODE", "Custom"});
    CHECK(book.values(2) == kBright);
    CHECK(config.entries().size() == 1);
}

TEST_CASE("light tweak book: of entries with the same values, the one chosen last shows") {
    Config config;
    LightTweakBook book;
    const LightTweaks true_dark = kLightTweakPresets[1].values;
    REQUIRE(book.save(config, "Mine", true_dark).empty());
    CHECK(book.entry(true_dark) == 2); // the one just added
    book.choose(1);
    CHECK(book.entry(true_dark) == 1);
    book.choose(2);
    CHECK(book.entry(true_dark) == 2);
    CHECK(book.entry(LightTweaks{}) == 0); // its values are not these: the first that has them
    book.load(config);                     // (settings read again)
    CHECK(book.entry(true_dark) == 2);
    REQUIRE(book.remove(config, "Mine"));
    CHECK(book.entry(true_dark) == 1);
}

TEST_CASE("light tweak book: names that will not do, and the most there can be") {
    Config config;
    LightTweakBook book;
    for (const char* name : {"", "   ", "default", "TRUE DARK", "custom", "a##b", "say \"hi\"", "tab\there",
                             "a name that is longer than thirty-two bytes"}) {
        CAPTURE(name);
        CHECK_FALSE(book.save(config, name, kDark).empty());
    }
    CHECK(config.entries().empty());
    // What the file's own syntax uses is fine in a name, and so are numbers and other scripts.
    for (const char* name : {"a=b", "2 torches | 3", "#1", "Dunkle Höhle"}) {
        CAPTURE(name);
        CHECK(book.save(config, name, kDark).empty());
        Config read;
        read.parse(config.to_string());
        LightTweakBook next;
        next.load(read);
        CHECK(next.find(name).has_value());
    }
    for (std::size_t i = book.own_count(); i < kMaxOwnLightTweaks; ++i)
        REQUIRE(book.save(config, "tweak " + std::to_string(i), kDark).empty());
    CHECK_FALSE(book.save(config, "one more", kDark).empty());
    CHECK(book.save(config, "tweak 9", kBright).empty()); // in place of one there
    CHECK(book.own_count() == kMaxOwnLightTweaks);
}

TEST_CASE("light tweak book: a line that is not one is left out, and an older or newer line still reads") {
    Config config;
    config.parse("light_tweaks.6f6e65=40 300 700 | one\n"               // fewer sliders: the rest at their defaults
                 "light_tweaks.74776f=1 2 300 4 50 6 7 8 9 10 | two\n"  // more: a later version's
                 "light_tweaks.626164=forty | bad\n"
                 "light_tweaks.6e6f626172=40 300\n"
                 "light_tweaks.00=40 | other name\n"
                 "light_tweaks.64656661756c74=40 | default\n");
    LightTweakBook book;
    book.load(config);
    CHECK(book.names() == Names{"Default", "True Dark", "one", "two", "Custom"});
    CHECK(book.values(2) == LightTweaks{40, 300, 700});
    CHECK(book.values(3) == LightTweaks{1, 2, 300, 4, 50, 6, 7, 8});
}

TEST_CASE("light tweak book: every character has them, and two clients that add one each keep both") {
    test::ScratchDir dir("light_tweak_book");
    const auto file = dir.path() / "hailstone.ini";
    Config first, second;
    first.set("ui.name", "modern");
    REQUIRE(first.save_now(file));
    REQUIRE(second.load(file));
    REQUIRE(first.attach_character(dir.path() / "one.ini"));
    LightTweakBook a, b;
    REQUIRE(a.save(first, "From one", kDark).empty());
    CHECK_FALSE(first.character_has("light_tweaks.66726f6d206f6e65")); // hailstone.ini's, not the character's
    REQUIRE(first.save_now(file));
    REQUIRE(b.save(second, "From two", kBright).empty());
    REQUIRE(second.save_now(file));
    Config read;
    REQUIRE(read.load(file));
    REQUIRE(read.attach_character(dir.path() / "two.ini"));
    LightTweakBook book;
    book.load(read);
    CHECK(book.names() == Names{"Default", "True Dark", "From one", "From two", "Custom"});
}
