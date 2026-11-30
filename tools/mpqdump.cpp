// mpqdump [--locale LOCALE] PATH [list | check | find NAME | extract NAME [OUT] | texture NAME [OUT.png]]
// Looks inside MPQ archives (assets/mpq/mpq.h, docs/m2wmo.md "Looking inside"). PATH is one archive or an archive
// folder (searched as hailstone.ini assets.mpq is, assets/mpq/mpq_archive_set.h).
//   (nothing)      an archive: its format and table sizes; a folder: its archives in search order
//   list           the names the archives' own listfiles give
//   check          reads every listed file of every archive, and counts what is read and what is refused, by why
//   find NAME      which archive a name is read from
//   extract NAME   writes the file to OUT, or to its own name (without folders) here
//   texture NAME   decodes a texture (BLP, DDS ...): its format, and with OUT.png its first level as a PNG

#include <cstdint>
#include <cstdio>
#include <exception>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "assets/blp/blp.h"
#include "assets/mpq/mpq_archive_set.h"
#include "assets/texture.h"
#include "core/path_utf8.h"
#include "core/png_write.h"

using namespace hailstone;
using namespace hailstone::assets;

namespace {

int usage() {
    std::fprintf(stderr, "usage: mpqdump [--locale LOCALE] PATH\n"
                         "       [list | check | find NAME | extract NAME [OUT] | texture NAME [OUT.png]]\n");
    return 2;
}

// Reads every name `a`'s listfile gives from `a` itself; prints a line of counts and each kind of refusal. Returns
// how many were refused.
std::size_t check(const MpqArchive& a, const std::string& label) {
    struct Why {
        std::size_t count = 0;
        std::string example;
    };
    std::map<std::string, Why> refused;
    std::size_t read = 0, deleted = 0, missing = 0, failed = 0;
    std::uint64_t bytes = 0;
    for (const std::string& name : a.listfile()) {
        switch (a.entry(name)) {
        case MpqArchive::Entry::Missing: ++missing; continue;
        case MpqArchive::Entry::Deleted: ++deleted; continue;
        case MpqArchive::Entry::Present: break;
        }
        try {
            if (const auto data = a.read(name)) {
                ++read;
                bytes += data->size();
            }
        } catch (const std::exception& e) {
            ++failed;
            // "<archive>: <name>: why" -> why
            std::string why = e.what();
            if (const auto at = why.find(name + ": "); at != std::string::npos) why.erase(0, at + name.size() + 2);
            Why& w = refused[why];
            if (w.count++ == 0) w.example = name;
        }
    }
    std::printf("%-40s  read %7zu (%llu MB)  deleted %5zu  not in archive %5zu  refused %5zu\n", label.c_str(), read,
                static_cast<unsigned long long>(bytes / (1024 * 1024)), deleted, missing, failed);
    for (const auto& [why, w] : refused)
        std::printf("    refused %zu: %s (e.g. %s)\n", w.count, why.c_str(), w.example.c_str());
    return failed;
}

void describe(const MpqArchive& a, const std::string& name) {
    std::printf("%-40s  version %u  sector %6u  hash table %7zu  blocks %7zu\n", name.c_str(),
                static_cast<unsigned>(a.format_version() + 1), static_cast<unsigned>(a.sector_size()),
                a.hash_table_size(), a.block_count());
}

int show_texture(const std::vector<std::byte>& data, const std::string& out) {
    std::printf("%s\n", describe_texture(data).c_str());
    std::string why;
    const auto image = decode_texture(data, {}, &why);
    if (!image) {
        std::fprintf(stderr, "mpqdump: %s\n", why.c_str());
        return 1;
    }
    std::printf("decoded: %ux%u, %zu levels\n", image->width, image->height, image->mips.size());
    if (out.empty()) return 0;
    const Image rgba = to_rgba8(*image);
    if (rgba.mips.empty() || !write_png_rgba(out, rgba.mips[0], rgba.width, rgba.height)) {
        std::fprintf(stderr, "mpqdump: cannot write %s\n", out.c_str());
        return 1;
    }
    std::printf("level 0 to %s\n", out.c_str());
    return 0;
}

int write_file(const std::vector<std::byte>& data, const std::string& name, const std::string& out_arg) {
    std::string out = out_arg.empty() ? name : out_arg;
    if (out_arg.empty())
        if (const auto slash = out.find_last_of("\\/"); slash != std::string::npos) out.erase(0, slash + 1);
    std::ofstream file(out, std::ios::binary);
    file.write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));
    if (!file) {
        std::fprintf(stderr, "mpqdump: cannot write %s\n", out.c_str());
        return 1;
    }
    std::printf("%zu bytes to %s\n", data.size(), out.c_str());
    return 0;
}

} // namespace

int main(int argc, char** argv) {
    std::vector<std::string_view> args(argv + 1, argv + argc);
    std::string locale;
    if (args.size() >= 2 && args[0] == "--locale") {
        locale = args[1];
        args.erase(args.begin(), args.begin() + 2);
    }
    if (args.empty()) return usage();
    const std::filesystem::path path{std::string(args[0])};
    const std::string_view command = args.size() > 1 ? args[1] : std::string_view{};
    const std::string name = args.size() > 2 ? std::string(args[2]) : std::string();
    const std::string out = args.size() > 3 ? std::string(args[3]) : std::string();
    if ((command == "find" || command == "extract" || command == "texture") && name.empty()) return usage();
    register_blp_decoder();
    if (!command.empty() && command != "list" && command != "check" && command != "find" && command != "extract" &&
        command != "texture")
        return usage();

    try {
        std::error_code ec;
        if (std::filesystem::is_regular_file(path, ec)) {
            const MpqArchive a = MpqArchive::open(path);
            if (command.empty()) {
                describe(a, path_utf8(path.filename()));
                return 0;
            }
            if (command == "list") {
                for (const std::string& n : a.listfile()) std::printf("%s\n", n.c_str());
                return 0;
            }
            if (command == "check") return check(a, path_utf8(path.filename())) ? 1 : 0;
            const auto entry = a.entry(name);
            if (command == "find") {
                std::printf("%s\n", entry == MpqArchive::Entry::Present   ? "present"
                                    : entry == MpqArchive::Entry::Deleted ? "deleted (a delete marker)"
                                                                          : "missing");
                return entry == MpqArchive::Entry::Present ? 0 : 1;
            }
            const auto data = a.read(name);
            if (!data) {
                std::fprintf(stderr, "mpqdump: no file %s\n", name.c_str());
                return 1;
            }
            return command == "texture" ? show_texture(*data, out) : write_file(*data, name, out);
        }

        const auto set = MpqArchiveSet::open(path, locale);
        if (command.empty()) {
            std::printf("%s, locale %s, searched first to last:\n", path_utf8(set->data_folder()).c_str(),
                        set->locale().empty() ? "(none)" : set->locale().c_str());
            for (const auto& a : set->archives()) describe(a.mpq, a.name);
            return 0;
        }
        if (command == "list") {
            for (const std::string& n : set->listed_names()) std::printf("%s\n", n.c_str());
            return 0;
        }
        if (command == "check") {
            std::size_t failed = 0;
            for (const auto& a : set->archives()) failed += check(a.mpq, a.name);
            return failed ? 1 : 0;
        }
        const auto* source = set->source(name);
        if (command == "find") {
            if (!source) {
                std::printf("not found (or hidden by a delete marker)\n");
                return 1;
            }
            std::printf("%s\n", source->name.c_str());
            return 0;
        }
        const auto data = set->read(name);
        if (!data) {
            std::fprintf(stderr, "mpqdump: no file %s\n", name.c_str());
            return 1;
        }
        return command == "texture" ? show_texture(*data, out) : write_file(*data, name, out);
    } catch (const std::exception& e) {
        std::fprintf(stderr, "mpqdump: %s\n", e.what());
        return 1;
    }
}
