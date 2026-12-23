// The zone's textures (render/zone_renderer.cpp's descriptor array, set 0 binding 0) and how the zone shaders read one:
// ZONE_TEXTURE(i) is a sampler for slot i. With HAILSTONE_ZONE_IMAGES (the Direct3D 12 module, cmake/D3D12Shaders.cmake)
// they are an array of that many images with one sampler, binding 1: Direct3D 12 has no array of combined samplers,
// and a fixed array is a fixed range of the module's root signature. Without it they are the combined samplers they
// always were, declared here, so the Vulkan renderer's SPIR-V is unchanged.
#ifndef HAILSTONE_ZONE_TEXTURES_GLSL
#define HAILSTONE_ZONE_TEXTURES_GLSL

#ifdef HAILSTONE_ZONE_IMAGES
layout(set = 0, binding = 0) uniform texture2D zone_images[HAILSTONE_ZONE_IMAGES];
layout(set = 0, binding = 1) uniform sampler zone_sampler;
#define ZONE_TEXTURE(i) sampler2D(zone_images[i], zone_sampler)
#ifdef HAILSTONE_FXC
// Every slot the zone's shaders read comes from the push block or the Scene block, the same for the whole draw: in
// Direct3D 12's build they are not marked non-uniform (NonUniformResourceIndex), which may cost a loop round each
// read where the driver cannot see the index is the same across a wave.
#define nonuniformEXT(i) (i)
#endif
#else
layout(set = 0, binding = 0) uniform sampler2D textures[];
#define ZONE_TEXTURE(i) textures[i]
#endif

#endif
