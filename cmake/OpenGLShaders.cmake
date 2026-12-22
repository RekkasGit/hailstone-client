# The OpenGL renderer compiles the shared scene shaders on the player's machine: their text goes into the module.
# Reads the files when CMake runs, and runs it again when one changes.
#   hailstone_shader_text(name file [included files, in the order they are met])
#   VULKAN   the file is one of the Vulkan renderer's: written as GLSL 3.30 and GLSL ES 3.00 take it (below)
#   SKIP ... includes the OpenGL renderer has no use for, or puts in front itself
function(hailstone_shader_text name file)
  cmake_parse_arguments(PARSE_ARGV 2 arg "VULKAN" "" "SKIP")
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${PROJECT_SOURCE_DIR}/shaders/${file}")
  file(READ "${PROJECT_SOURCE_DIR}/shaders/${file}" text)
  foreach(part IN LISTS arg_UNPARSED_ARGUMENTS)
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${PROJECT_SOURCE_DIR}/shaders/${part}")
    file(READ "${PROJECT_SOURCE_DIR}/shaders/${part}" body)
    string(REPLACE "#include \"${part}\"" "${body}" text "${text}")
  endforeach()
  foreach(part IN LISTS arg_SKIP)
    string(REPLACE "#include \"${part}\"" "" text "${text}")
  endforeach()
  if(text MATCHES "#include")
    message(FATAL_ERROR "shaders/${file} includes a file the OpenGL renderer does not embed")
  endif()
  string(REPLACE "\r" "" text "${text}")
  if(arg_VULKAN)
    # The module names the version and defines HAILSTONE_OPENGL. No binding numbers, storage buffers, push constants or
    # numbered varyings there: a block is a uniform block (all of them are vec4s and mat4s, which std140 lays out as
    # std430 does), and varyings meet by name. GLSL 3.30 does not continue a line either.
    string(REGEX REPLACE "#(version|extension)[^\n]*" "" text "${text}")
    string(REPLACE "layout(push_constant) uniform" "layout(std140) uniform" text "${text}")
    string(REGEX REPLACE "layout\\(std430, set = [0-9], binding = [0-9]\\) readonly buffer" "layout(std140) uniform" text "${text}")
    string(REGEX REPLACE "layout\\(set = [0-9], binding = [0-9]\\) " "" text "${text}")
    string(REGEX REPLACE "layout\\(location = [0-9]\\) (flat )?(in|out) ([a-z0-9]+ v_)" "\\1\\2 \\3" text "${text}")
    string(REPLACE "gl_VertexIndex" "gl_VertexID" text "${text}")
    string(REPLACE "unpackUnorm4x8" "unpack_unorm4x8" text "${text}") # the module's own: neither version has it
    string(REPLACE "\\\n" " " text "${text}")
  endif()
  # One literal a line: MSVC limits the length of each.
  string(REPLACE "\\" "\\\\" text "${text}")
  string(REPLACE "\"" "\\\"" text "${text}")
  string(REPLACE "\n" "\\n\"\n\"" text "${text}")
  string(TOUPPER "${name}" upper)
  string(REPLACE "\"\n\"" "\" \\\n\"" text "${text}")
  file(CONFIGURE OUTPUT "${PROJECT_BINARY_DIR}/generated/opengl/${name}_shader.h"
    CONTENT "#pragma once\n#define HAILSTONE_${upper}_SHADER \"@text@\"\n" @ONLY)
endfunction()
hailstone_shader_text(surface rhi_shared.glsl rhi_atmosphere.glsl rhi_fx.glsl)
# The flora, the lawn and the target ring: the Vulkan renderer's own shaders. lighting.glsl goes in front of the first
# four in the module (MSVC also limits a whole literal, to 64 KB).
hailstone_shader_text(lighting lighting.glsl shadow_filter.glsl classic_light.glsl VULKAN)
hailstone_shader_text(flora_vert flora.vert VULKAN SKIP lighting.glsl motion.glsl)
hailstone_shader_text(flora_frag flora.frag blade_shadow.glsl VULKAN SKIP lighting.glsl motion.glsl coverage.glsl texture_indexing.glsl)
hailstone_shader_text(lawn_vert lawn.vert lawn_shape.glsl VULKAN SKIP lighting.glsl motion.glsl)
hailstone_shader_text(lawn_frag lawn.frag blade_shadow.glsl VULKAN SKIP lighting.glsl motion.glsl)
hailstone_shader_text(ring_vert target_ring.vert VULKAN)
hailstone_shader_text(ring_frag target_ring.frag VULKAN SKIP reactive.glsl)
