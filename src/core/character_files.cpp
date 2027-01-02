#include "core/character_files.h"

#include <algorithm>
#include <cctype>

#include "core/ascii_case.h"
#include "core/game_dir.h"
#include "core/server_profile.h"

namespace hailstone {

std::string profile_id_for_world(std::string_view server_name) {
    std::string id;
    for (char c : server_name) {
        if (std::isalnum(static_cast<unsigned char>(c))) id.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
        else if (!id.empty() && id.back() != '-') id.push_back('-');
    }
    while (!id.empty() && id.back() == '-') id.pop_back();
    if (id.empty()) return "server";
    // A Windows device name (con, nul, com1 ...) is kept from being the folder the same way make_profile_id() does.
    return sanitize_file_name(id) == id ? id : "_" + id;
}

std::string transient_profile_id(std::string_view server_name, std::string_view host, int port,
                                 const std::filesystem::path& servers) {
    std::string id = profile_id_for_world(server_name);
    auto saved = load_profile(id, servers);
    if (!saved || (saved->port == port && saved->host.size() == host.size() &&
                   std::equal(host.begin(), host.end(), saved->host.begin(), [](char a, char b) {
                       return std::tolower(static_cast<unsigned char>(a)) == std::tolower(static_cast<unsigned char>(b));
                   })))
        return id;
    return "_transient-" + id;
}

bool is_kept_character_file(std::string_view name) {
    static constexpr std::string_view kKept[] = {
        "UI.ini", "hotbuttons.ini", "BZR.ini", "BART.ini", "btrlog.txt", "AddressBook.txt", "IgnoreList.txt",
        "GuildNotes.txt", "chat.ini", "options.ini", "chat_history.txt", "scripts.ini", "kept_items.txt",
        "sell_items.txt", "recent_teammates.ini", "broadcast.ini",
        "housing.dat", "bank.dat", "hailstone.ini", "hailstone-windows.ini", "nameplates.txt", "plugin-config",
    };
    for (std::string_view kept : kKept)
        if (iequals(name, kept)) return true;
    return istarts_with(name, "ui-") && iends_with(name, ".txt");
}

CharacterFiles character_files(std::string_view profile, std::string_view world, std::string_view character,
                               const std::filesystem::path& servers) {
    CharacterFiles f;
    if (!profile.empty() && !world.empty() && !character.empty()) f.dir = character_dir(profile, world, character, servers);
    return f;
}

IniFile load_chat_settings(const GameDir& game, const std::filesystem::path& chat_ini) {
    IniFile ini = game.client_defaults();
    if (chat_ini.empty()) return ini;
    IniFile own;
    if (!own.load(chat_ini)) return ini;
    for (const std::string& section : own.sections())
        for (const std::string& key : own.keys(section))
            if (auto v = own.get(section, key)) ini.set(section, key, *v);
    return ini;
}

IniFile load_option_settings(const GameDir& game, const std::filesystem::path& options_ini) {
    return load_chat_settings(game, options_ini);
}

bool save_chat_setting(const std::filesystem::path& chat_ini, std::string_view section, std::string_view key,
                       std::string_view value) {
    return save_chat_settings(chat_ini, section, {{key, std::string(value)}});
}

bool save_chat_settings(const std::filesystem::path& chat_ini, std::string_view section,
                        std::initializer_list<std::pair<std::string_view, std::string>> values) {
    if (chat_ini.empty()) return false;
    IniFile ini;
    ini.load(chat_ini);
    for (const auto& [key, value] : values) ini.set(section, key, value);
    // Not waited for: a toggle or a colour while playing (the file thread logs a failure and tries again; the next
    // load reads the queued text, core/file_writer.h). The save creates the folder.
    ini.save_later(chat_ini);
    return true;

}

} // namespace hailstone
