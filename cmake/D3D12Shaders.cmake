# The shared source for these passes is the Vulkan GLSL. Use the actual
# SPIR-V outputs (including each preset) and ship only bytecode in the DLL.
function(hailstone_dx12_shaders target)
  find_program(HAILSTONE_SPIRV_CROSS NAMES spirv-cross)
  if(HAILSTONE_SPIRV_CROSS)
    set(cross "${HAILSTONE_SPIRV_CROSS}")
    set(cross_dependency "${cross}")
  else()
    # Built for the machine that builds, which under Wine is not the one Hailstone is built for.
    include(ExternalProject)
    set(host_compiler)
    if(CMAKE_CROSSCOMPILING)
      find_program(HAILSTONE_HOST_CXX NAMES c++ g++ clang++ REQUIRED)
      set(host_compiler "-DCMAKE_CXX_COMPILER=${HAILSTONE_HOST_CXX}")
    endif()
    set(cross "${PROJECT_BINARY_DIR}/spirv-cross/bin/spirv-cross${CMAKE_HOST_EXECUTABLE_SUFFIX}")
    ExternalProject_Add(hailstone_spirv_cross
      GIT_REPOSITORY https://github.com/KhronosGroup/SPIRV-Cross.git
      GIT_TAG d8e3e2b141b8c8a167b2e3984736a6baacff316c # vulkan-sdk-1.4.321.0
      GIT_SUBMODULES ""
      PREFIX "${PROJECT_BINARY_DIR}/spirv-cross"
      CMAKE_ARGS ${host_compiler} -DCMAKE_BUILD_TYPE=Release -DCMAKE_CXX_STANDARD=17
        "-DCMAKE_INSTALL_PREFIX=${PROJECT_BINARY_DIR}/spirv-cross"
        -DSPIRV_CROSS_ENABLE_TESTS=OFF -DSPIRV_CROSS_ENABLE_C_API=OFF
      BUILD_BYPRODUCTS "${cross}"
      EXCLUDE_FROM_ALL TRUE)
    set(cross_dependency hailstone_spirv_cross)
  endif()
  set(dir "${PROJECT_BINARY_DIR}/generated/dx12")
  set(passes rhi_reverse rhi_reverse_ms ao post temporal_camera clouds cloud_noise atmosphere atmosphere_vs bloom_down bloom_up smaa_blend fsr_easu fsr_rcas taa_camera target_ring_conventional target_ring_vs
              flora_portable flora_vs lawn_portable lawn_vs)
  foreach(preset low medium high ultra)
    list(APPEND passes smaa_edges_${preset} smaa_weights_${preset})
  endforeach()
  # The portable G-buffer has conventional depth and no per-actor velocities.
  hailstone_compile_shader(taa_camera.frag shaders/taa_resolve.frag -DHAILSTONE_CAMERA_MOTION=1)
  hailstone_compile_shader(rhi_reverse.frag shaders/rhi_reverse.frag)
  hailstone_compile_shader(rhi_reverse_ms.frag shaders/rhi_reverse.frag -DHAILSTONE_MSAA_DEPTH=1)
  hailstone_compile_shader(temporal_camera.frag shaders/temporal_prep.frag -DHAILSTONE_CAMERA_MOTION=1)
  # The target ring writes the portable scene's conventional depth.
  hailstone_compile_shader(target_ring_conventional.frag shaders/target_ring.frag -DHAILSTONE_CONVENTIONAL_DEPTH=1)
  # The flora: its pictures as a fixed array with one sampler (shader model 5.1), and the classic scene's display
  # values. The vertex shaders are the Vulkan renderer's own.
  hailstone_compile_shader(flora_portable.frag shaders/flora.frag -DHAILSTONE_FLORA_TEXTURES=64
                           -DHAILSTONE_DISPLAY_CLASSIC=1)
  hailstone_compile_shader(lawn_portable.frag shaders/lawn.frag -DHAILSTONE_DISPLAY_CLASSIC=1)
  # The sky here marches the atmosphere at each pixel and its clouds over the whole image: no table and no sky mask,
  # so the variants without them.
  hailstone_compile_shader(atmosphere_march.frag shaders/atmosphere.frag -DHAILSTONE_SKY_MARCH_ONLY=1)
  hailstone_compile_shader(atmosphere_march.vert shaders/atmosphere.vert -DHAILSTONE_SKY_MARCH_ONLY=1)
  hailstone_compile_shader(clouds_unmasked.comp shaders/clouds.comp -DHAILSTONE_NO_CLOUD_MASK=1)
  # Direct3D 12 has no sun shaft passes of its own yet: its post pass marches the shafts itself.
  hailstone_compile_shader(post_march.frag shaders/post.frag -DHAILSTONE_SHAFT_MARCH=1)
  foreach(pass IN LISTS passes)
    set(model 50)
    set(flatten)
    set(input "${HAILSTONE_SHADER_OUT}/${pass}.frag.spv")
    set(profile ps_5_0)
    if(pass MATCHES "^(post|temporal_camera)$")
      # Cross gates integer gathers on SM 6.7. These shaders only use
      # GatherRed on the packed AO buffer, which FXC also accepts on 5.0.
      set(model 67)
      if(pass STREQUAL "post")
        set(input "${HAILSTONE_SHADER_OUT}/post_march.frag.spv")
      endif()
      set(flatten COMMAND "${CMAKE_COMMAND}" "-DSOURCE=${dir}/${pass}.hlsl"
          -P "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/D3D12Space.cmake")
    elseif(pass STREQUAL "clouds")
      set(input "${HAILSTONE_SHADER_OUT}/clouds_unmasked.comp.spv")
      set(profile cs_5_0)
    elseif(pass MATCHES "^cloud")
      set(input "${HAILSTONE_SHADER_OUT}/${pass}.comp.spv")
      set(profile cs_5_0)
    elseif(pass STREQUAL "atmosphere")
      set(input "${HAILSTONE_SHADER_OUT}/atmosphere_march.frag.spv")
    elseif(pass STREQUAL "atmosphere_vs")
      set(input "${HAILSTONE_SHADER_OUT}/atmosphere_march.vert.spv")
      set(profile vs_5_0)
    elseif(pass STREQUAL "target_ring_vs")
      set(input "${HAILSTONE_SHADER_OUT}/target_ring.vert.spv")
      set(profile vs_5_0)
    elseif(pass MATCHES "^(flora|lawn)_")
      # Register spaces (the shadow map is set 1) and the pictures' array index need shader model 5.1.
      set(model 51)
      set(profile ps_5_1)
      if(pass MATCHES "_vs$")
        string(REGEX REPLACE "_vs$" "" stage "${pass}")
        set(input "${HAILSTONE_SHADER_OUT}/${stage}.vert.spv")
        set(profile vs_5_1)
      endif()
    endif()
    set(source "${dir}/${pass}.hlsl")
    set(output "${dir}/${pass}.h")
    add_custom_command(OUTPUT "${output}" BYPRODUCTS "${source}"
      COMMAND "${CMAKE_COMMAND}" -E make_directory "${dir}"
      COMMAND "${cross}" "${input}" --hlsl --shader-model ${model} --force-zero-initialized-variables --output "${source}"
      ${flatten}
      COMMAND "${CMAKE_COMMAND}" "-DSOURCE=${source}" -P "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/D3D12Warnings.cmake"
      COMMAND "${HAILSTONE_FXC}" /nologo /T ${profile} /E main /O3 /Vn dxbc_${pass} /Fh "${output}" "${source}"
      DEPENDS "${input}" "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/D3D12Space.cmake"
              "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/D3D12Warnings.cmake" ${cross_dependency} "${HAILSTONE_FXC}"
      COMMENT "Converting ${pass} to Direct3D bytecode"
      VERBATIM)
    target_sources(${target} PRIVATE "${output}")
  endforeach()
  # The characters (render/d3d12/actor_pipelines.inc): the Vulkan renderer's actor shaders with their textures as an
  # array of images (HAILSTONE_ACTOR_IMAGES, rhi::Actors::kMaxTextures) and one sampler and the classic scene's display
  # values, at shader model 5.1 (register
  # spaces, the images' array). One translation each; actor.frag's specialisation constants (SPIRV-Cross's
  # SPIRV_CROSS_CONSTANT_ID_n) are set per variant with FXC's /D, as ActorRenderer::create_pipelines sets them: 0 the
  # opaque pass's coverage, 1 the scene's samples, 2 the additive pass, 4 Character Lamp Light's records (kLampSum).
  # Each entry: the bytecode's name, the translation, the profile, then the defines.
  # HAILSTONE_SHADOW_LEVEL_ZERO: its shadow comparisons at level zero, which FXC takes in the lamps' loops.
  hailstone_compile_shader(actor_portable.frag shaders/actor.frag -DHAILSTONE_ACTOR_IMAGES=4096
                           -DHAILSTONE_DISPLAY_CLASSIC=1 -DHAILSTONE_SHADOW_LEVEL_ZERO=1)
  hailstone_compile_shader(actor_shadow_portable.frag shaders/actor_shadow.frag -DHAILSTONE_ACTOR_IMAGES=4096)
  hailstone_compile_shader(actor_mirror_portable.frag shaders/actor_mirror.frag -DHAILSTONE_ACTOR_IMAGES=4096)
  set(actor_entries
    "actor_vs actor.vert vs_5_1" "actor_shadow_vs actor_shadow.vert vs_5_1" "actor_mirror_vs actor_mirror.vert vs_5_1"
    "actor_shadow_ps actor_shadow_portable.frag ps_5_1" "actor_mirror_ps actor_mirror_portable.frag ps_5_1")
  foreach(lamps 0 1)
    set(suffix)
    set(lamp_define)
    if(lamps)
      set(suffix _lamps)
      set(lamp_define /DSPIRV_CROSS_CONSTANT_ID_4=true)
    endif()
    list(APPEND actor_entries
      "actor_opaque1${suffix} actor_portable.frag ps_5_1 /DSPIRV_CROSS_CONSTANT_ID_1=1 ${lamp_define}"
      "actor_opaque2${suffix} actor_portable.frag ps_5_1 /DSPIRV_CROSS_CONSTANT_ID_0=true /DSPIRV_CROSS_CONSTANT_ID_1=2 ${lamp_define}"
      "actor_opaque4${suffix} actor_portable.frag ps_5_1 /DSPIRV_CROSS_CONSTANT_ID_0=true /DSPIRV_CROSS_CONSTANT_ID_1=4 ${lamp_define}"
      "actor_blended${suffix} actor_portable.frag ps_5_1 ${lamp_define}"
      "actor_additive${suffix} actor_portable.frag ps_5_1 /DSPIRV_CROSS_CONSTANT_ID_2=true ${lamp_define}")
  endforeach()
  # The zone (render/d3d12/zone_pipelines.inc), the same way: zone.frag's textures as an array of images
  # (HAILSTONE_ZONE_IMAGES) and one sampler, the classic scene's display values, its shadow comparisons at level zero.
  # Its constants as ZoneRenderer::create_pipelines sets them: 0 the opaque pass's coverage, 1 the scene's samples (a
  # level of detail's fade shares them out in every pass); 2 and 3 (the light pass) stay off.
  hailstone_compile_shader(zone_portable.frag shaders/zone.frag -DHAILSTONE_ZONE_IMAGES=4096
                           -DHAILSTONE_DISPLAY_CLASSIC=1 -DHAILSTONE_SHADOW_LEVEL_ZERO=1)
  hailstone_compile_shader(zone_shadow_portable.frag shaders/zone_shadow.frag -DHAILSTONE_ZONE_IMAGES=4096)
  hailstone_compile_shader(zone_mirror_portable.frag shaders/zone_mirror.frag -DHAILSTONE_ZONE_IMAGES=4096)
  list(APPEND actor_entries
    "zone_vs zone.vert vs_5_1" "zone_shadow_vs zone_shadow.vert vs_5_1" "zone_mirror_vs zone_mirror.vert vs_5_1"
    "zone_shadow_ps zone_shadow_portable.frag ps_5_1" "zone_mirror_ps zone_mirror_portable.frag ps_5_1")
  # The world's objects (render/d3d12/object_pipelines.inc), the same way: object.frag's textures as an array of images
  # (HAILSTONE_OBJECT_IMAGES) and one sampler, the classic scene's display values, its shadow comparisons at level zero;
  # its constants as ObjectRenderer::create_pipelines sets them: 0 the opaque pass's coverage over 1, the scene's
  # samples (read by the coverage alone). The reflection's pixels are dynamic_mirror.frag's.
  hailstone_compile_shader(object_portable.frag shaders/object.frag -DHAILSTONE_OBJECT_IMAGES=4096
                           -DHAILSTONE_DISPLAY_CLASSIC=1 -DHAILSTONE_SHADOW_LEVEL_ZERO=1)
  hailstone_compile_shader(object_shadow_portable.frag shaders/object_shadow.frag -DHAILSTONE_OBJECT_IMAGES=4096)
  hailstone_compile_shader(object_mirror_portable.frag shaders/dynamic_mirror.frag -DHAILSTONE_OBJECT_IMAGES=4096)
  list(APPEND actor_entries
    "object_vs object.vert vs_5_1" "object_shadow_vs object_shadow.vert vs_5_1"
    "object_mirror_vs object_mirror.vert vs_5_1" "object_shadow_ps object_shadow_portable.frag ps_5_1"
    "object_mirror_ps object_mirror_portable.frag ps_5_1"
    "object_opaque1 object_portable.frag ps_5_1 /DSPIRV_CROSS_CONSTANT_ID_1=1"
    "object_opaque2 object_portable.frag ps_5_1 /DSPIRV_CROSS_CONSTANT_ID_0=true /DSPIRV_CROSS_CONSTANT_ID_1=2"
    "object_opaque4 object_portable.frag ps_5_1 /DSPIRV_CROSS_CONSTANT_ID_0=true /DSPIRV_CROSS_CONSTANT_ID_1=4"
    "object_blended object_portable.frag ps_5_1" "object_additive object_portable.frag ps_5_1")
  foreach(samples 1 2 4)
    set(coverage)
    if(samples GREATER 1)
      set(coverage /DSPIRV_CROSS_CONSTANT_ID_0=true)
    endif()
    list(APPEND actor_entries
      "zone_opaque${samples} zone_portable.frag ps_5_1 ${coverage} /DSPIRV_CROSS_CONSTANT_ID_1=${samples}"
      "zone_blended${samples} zone_portable.frag ps_5_1 /DSPIRV_CROSS_CONSTANT_ID_1=${samples}"
      "zone_additive${samples} zone_portable.frag ps_5_1 /DSPIRV_CROSS_CONSTANT_ID_1=${samples}")
  endforeach()
  set(translated)
  foreach(entry IN LISTS actor_entries)
    string(STRIP "${entry}" entry)
    string(REPLACE " " ";" entry "${entry}")
    list(POP_FRONT entry pass stage profile)
    string(REPLACE "." "_" translation "${stage}")
    set(source "${dir}/${translation}.hlsl")
    if(NOT translation IN_LIST translated)
      list(APPEND translated "${translation}")
      add_custom_command(OUTPUT "${source}"
        COMMAND "${CMAKE_COMMAND}" -E make_directory "${dir}"
        COMMAND "${cross}" "${HAILSTONE_SHADER_OUT}/${stage}.spv" --hlsl --shader-model 51
                --force-zero-initialized-variables --output "${source}"
        COMMAND "${CMAKE_COMMAND}" "-DSOURCE=${source}" -P "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/D3D12Warnings.cmake"
        DEPENDS "${HAILSTONE_SHADER_OUT}/${stage}.spv" "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/D3D12Warnings.cmake"
                ${cross_dependency}
        COMMENT "Translating ${stage} for Direct3D"
        VERBATIM)
    endif()
    set(output "${dir}/${pass}.h")
    add_custom_command(OUTPUT "${output}"
      COMMAND "${HAILSTONE_FXC}" /nologo /T ${profile} /E main /O3 ${entry} /Vn dxbc_${pass} /Fh "${output}" "${source}"
      DEPENDS "${source}" "${HAILSTONE_FXC}"
      COMMENT "Converting ${pass} to Direct3D bytecode"
      VERBATIM)
    target_sources(${target} PRIVATE "${output}")
  endforeach()
  # The scene's own shaders: output, profile, entry point, then options. Water, fire and spells are long noise and march
  # loops that FXC's full optimisation unrolls for seconds each.
  set(hlsl "${PROJECT_SOURCE_DIR}/src/render/d3d12/surface.hlsl")
  set(loops "/O1 /Gfp")
  set(entries
    "classic_vs vs_5_0 vertex /O3" "classic_ps ps_5_0 pixel /O3" "classic_cut ps_5_0 cutout /O3"
    "shadow_vs vs_5_0 shadowVertex /O3" "shadow_cut_vs vs_5_0 maskedVertex /O3" "shadow_cut_ps ps_5_0 shadowCutout /O3"
    "surface_vs vs_5_0 surfaceVertex /O3" "surface_ps ps_5_0 surfacePixel /O3" "surface_cut ps_5_0 surfaceCutout /O3"
    "water_ps ps_5_0 waterPixel ${loops} /DHAILSTONE_WATER_CAPTURE"
    "water_ms_ps ps_5_0 waterPixel ${loops} /DHAILSTONE_WATER_CAPTURE /DHAILSTONE_MSAA_WATER"
    "fire_ps ps_5_0 firePixel ${loops}" "spell_ps ps_5_0 spellPixel ${loops}"
    "screen_vs vs_5_0 screenVertex /O3" "screen_ps ps_5_0 screenPixel /O3"
    "screen_ms_ps ps_5_0 screenPixel /O3 /DHAILSTONE_MSAA_POST")
  foreach(entry IN LISTS entries)
    string(REPLACE " " ";" entry "${entry}")
    list(POP_FRONT entry pass profile function)
    set(output "${dir}/${pass}.h")
    add_custom_command(OUTPUT "${output}"
      COMMAND "${CMAKE_COMMAND}" -E make_directory "${dir}"
      COMMAND "${HAILSTONE_FXC}" /nologo /Ges /T ${profile} /E ${function} ${entry} /I "${PROJECT_SOURCE_DIR}/shaders"
              /Vn dxbc_${pass} /Fh "${output}" "${hlsl}"
      DEPENDS "${hlsl}" shaders/rhi_shared.glsl shaders/rhi_atmosphere.glsl shaders/rhi_fx.glsl
              "${HAILSTONE_FXC}"
      COMMENT "Compiling ${function} (${pass}) to Direct3D bytecode"
      VERBATIM)
    target_sources(${target} PRIVATE "${output}")
  endforeach()
  target_include_directories(${target} PRIVATE "${HAILSTONE_SMAA_DIR}")
endfunction()
