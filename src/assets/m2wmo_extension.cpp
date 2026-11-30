// The M2/WMO models extension (docs/m2wmo.md, core/extensions.h): models in the M2 and WMO formats, read from a
// folder of MPQ archives the player points Hailstone at (hailstone.ini assets.mpq). So far it opens the archives
// (assets/mpq/mpq_archive_set.h); the M2 and WMO readers and their hooks come next.

#include "assets/mpq/mpq_archive_set.h"
#include "core/config.h"
#include "core/extensions.h"

namespace hailstone::extensions {

void m2wmo_start() {}

void m2wmo_configure(const Config& config) {
    // assets.mpq: the archive folder (a game's data folder, or one of archives made with an MPQ tool); empty: none.
    // assets.mpq_locale: the locale folder to search (enUS ...); empty: enUS when there is one, else the first.
    const std::string folder = config.get_string("assets.mpq");
    const std::u8string utf8(folder.begin(), folder.end());
    assets::set_mpq_folder(std::filesystem::path(utf8), config.get_string("assets.mpq_locale"));
}

} // namespace hailstone::extensions
