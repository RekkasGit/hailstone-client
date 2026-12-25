#pragma once

// A scene that ships with Hailstone (docs/graphics.md "Character select scene"): a folder under scenes/ beside the
// binary, loaded as a zone so that every renderer, the collision and a lost device's recovery treat it as one. The
// scene behind character select and creation is one; the original's is the game folder's clz.
//
// The folder holds scene.txt, the .glb models it names (assets/gltf_mesh.h) and their .dds textures. scene.txt is a
// line per item, '#' comments, positions in the zone's frame (Z up):
//   scene <file.glb>                          geometry in world coordinates (at least one)
//   place <file.glb> <x y z> <scale> <turn>   a model placed, turned `turn` degrees about Z; its material names are
//                                             its own
//   material <name> bump <normal.dds>         a normal map
//   material <name> blend <second.dds> <mask.dds>
//                                             two textures weighed by the second UV set (EqgShader::Terrain), times
//                                             twice the mask
//   material <name> glow                      added at full brightness (EqgShader::AddAlpha), no collision
//   material <name> fall <u v> <u v>          falling water, its colour and its cover scrolling (UV a second), no
//                                             collision
//   material <name> passable                  no collision
//   flame <x y z> <width> <height>            a fire standing at a point, with <flame.dds> for the classic lighting
//   flame_texture <file.dds>
//   light <x y z> <r g b> <radius>
//   key <r g b>                               times game::char_select_key_light's colour (1 1 1: tuned for noon)
//   hour <h>                                  the scene's time of day, 1..25 (the sky's hours; 12 noon)
//   sky <n>                                   sky.s3d's sky
//   fog <r g b> <near> <far>                  bytes, then world units

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <glm/glm.hpp>

#include "assets/zone.h"

namespace hailstone::assets {

// The name load_zone takes for the scene behind character select (scenes/select). No server's zone has it.
inline constexpr std::string_view kSelectSceneZone = "hailstone_select";

struct ClientSceneFile {
    struct Placed {
        std::string model;
        glm::vec3 position{0.0f};
        float scale = 1.0f, turn = 0.0f;
    };
    struct MaterialRule {
        enum class Kind { Bump, Blend, Glow, Fall, Passable } kind = Kind::Passable;
        std::string name, first, second;
        glm::vec4 slide{0.0f};
    };
    struct Flame {
        glm::vec3 base{0.0f};
        float width = 1.0f, height = 2.0f;
    };
    std::vector<std::string> scenes;
    std::vector<Placed> placed;
    std::vector<MaterialRule> materials;
    std::vector<Flame> flames;
    std::string flame_texture;
    std::vector<PointLight> lights;
    ZoneSceneLook look;
};

// scene.txt's text; nullopt and `error` (with the line's number) when a line is not understood. A file name holds no
// folder.
std::optional<ClientSceneFile> parse_client_scene(std::string_view text, std::string* error = nullptr);

// The scene in `folder` as a zone called `name`. Throws std::runtime_error when a file is missing or malformed.
Zone load_client_scene(const std::filesystem::path& folder, std::string_view name, const ZoneLoadCancel& cancel = {});

// Whether scenes/select is there (an installation may lack it: character select then shows the game's clz).
bool has_select_scene();

} // namespace hailstone::assets
