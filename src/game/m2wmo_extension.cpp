// The M2/WMO models extension (docs/m2wmo.md, core/extensions.h): models in the M2 and WMO formats, read from a
// folder of MPQ archives the player points Hailstone at (hailstone.ini assets.mpq). So far it opens the archives
// (assets/mpq/mpq_archive_set.h), decodes BLP textures (assets/blp/blp.h), draws static M2 models in zones and in
// hand (assets/m2/m2_models.h) and runs M2 particle effects as spell effects (game/m2_effects.h); WMO models come
// later. Its entry is in game/, below which the effect hook lies.

#include "assets/blp/blp.h"
#include "assets/m2/m2_models.h"
#include "assets/mpq/mpq_archive_set.h"
#include "game/m2_effects.h"
#include "core/config.h"
#include "core/extensions.h"
#include "core/log.h"

namespace hailstone::extensions {

void m2wmo_start() {
    if (!assets::register_blp_decoder())
        log::warn("m2wmo: the texture decoder list is full: BLP textures will not decode");
    if (!assets::register_m2_models())
        log::warn("m2wmo: a model loader or zone hook list is full: M2 models will not be drawn");
    if (!game::register_m2_effects())
        log::warn("m2wmo: the effect source list is full: M2 spell effects will not play");
}

void m2wmo_configure(const Config& config) {
    // assets.mpq: the archive folder (a game's data folder, or one of archives made with an MPQ tool); empty: none.
    // assets.mpq_locale: the locale folder to search (enUS ...); empty: enUS when there is one, else the first.
    const std::string folder = config.get_string("assets.mpq");
    const std::u8string utf8(folder.begin(), folder.end());
    assets::set_mpq_folder(std::filesystem::path(utf8), config.get_string("assets.mpq_locale"));
}

} // namespace hailstone::extensions
