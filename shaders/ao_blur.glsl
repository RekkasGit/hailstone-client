// The AO image (shaders/ao.frag) as the scene takes it: shared by post.frag and, under the temporal upscaler,
// temporal_prep.frag. `terms`: view depth = terms.y / (d + terms.x) (reverse Z, FlyCamera::projection).

#include "ao_pack.glsl"

// The AO over the 4 x 4 block p + (-2..1, -2..1) that holds every turn of ao.frag's pattern, weighted against other
// depths so it does not bleed across edges. Each packed texel (shaders/ao_pack.glsl) holds the term and its depth,
// so four gathers read the block: each is aimed at the corner its 2 x 2 texels share, half a texel from every centre,
// and clamp-to-edge addressing repeats the border texels as clamping the texel coordinate would. A gather returns its
// texels (i, j + 1), (i + 1, j + 1), (i + 1, j), (i, j) as x, y, z, w: the last of the corner past p is p itself.
// Every texel of the block counts alike, so no other order matters.
float blurred_ao(usampler2D ao_map, ivec2 p, vec2 terms) {
    vec2 inv_size = 1.0 / vec2(textureSize(ao_map, 0));
    uvec4 block[4] = uvec4[](textureGather(ao_map, vec2(p + ivec2(-1, -1)) * inv_size),  // texels -2..-1, -2..-1
                             textureGather(ao_map, vec2(p + ivec2(1, -1)) * inv_size),   // 0..1, -2..-1
                             textureGather(ao_map, vec2(p + ivec2(-1, 1)) * inv_size),   // -2..-1, 0..1
                             textureGather(ao_map, vec2(p + ivec2(1, 1)) * inv_size));   // 0..1, 0..1
    uint centre = block[3].w;
    if (!ao_has_surface(centre)) return 1.0;
    float z = ao_view_depth(ao_unpack_depth(centre), terms);
    float sum = 0.0, weight = 0.0;
    for (int i = 0; i < 4; ++i)
        for (int c = 0; c < 4; ++c) {
            float w = ao_texel_weight(block[i][c], z, terms);
            sum += ao_unpack_term(block[i][c]) * w;
            weight += w;
        }
    return weight > 0.0 ? sum / weight : 1.0;
}
