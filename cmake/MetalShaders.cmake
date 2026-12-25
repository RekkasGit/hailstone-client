# The Metal renderer's shaders: the shared GLSL, compiled to SPIR-V, translated to Metal's language and compiled with Xcode's
# tools into one library, which goes into the module (generated/metal/library.h). Needs xcrun with metal and metallib.
# Metal 3.0 is what macOS 13, the oldest the client runs on, has.
include("${CMAKE_CURRENT_LIST_DIR}/SpirvCross.cmake")

function(hailstone_metal_shaders target)
  find_program(HAILSTONE_XCRUN NAMES xcrun)
  foreach(tool metal metallib)
    set(status 1)
    if(HAILSTONE_XCRUN)
      execute_process(COMMAND "${HAILSTONE_XCRUN}" --sdk macosx --find ${tool}
        RESULT_VARIABLE status OUTPUT_QUIET ERROR_QUIET)
    endif()
    if(NOT status EQUAL 0)
      message(FATAL_ERROR "HAILSTONE_RENDER_METAL needs Xcode's Metal toolchain: `xcrun --sdk macosx --find ${tool}` "
                          "finds nothing (from Xcode 26: xcodebuild -downloadComponent MetalToolchain)")
    endif()
  endforeach()
  hailstone_spirv_cross(cross cross_dependency)

  set(dir "${PROJECT_BINARY_DIR}/generated/metal")
  set(sources "${PROJECT_SOURCE_DIR}/src/render/metal/depth.metal")
  set(shared rhi_shared.glsl rhi_atmosphere.glsl rhi_fx.glsl) # what they include
  list(TRANSFORM shared PREPEND "${PROJECT_SOURCE_DIR}/shaders/")
  foreach(file rhi.vert rhi.frag rhi_post.vert rhi_post.frag rhi_shadow.vert rhi_shadow.frag)
    hailstone_compile_shader(${file} shaders/${file} -DHAILSTONE_CONVENTIONAL_DEPTH=1) # shaders/scene_clip.glsl
    set(spirv "${HAILSTONE_SHADER_OUT}/${file}.spv")
    add_custom_command(OUTPUT "${spirv}" APPEND DEPENDS ${shared})
    # rhi_post.frag's function is rhi_post_frag. The bindings keep their GLSL numbers (--msl-decoration-binding), and the
    # push constants, which have none, get buffer 0: src/render/metal/backend.mm counts on both.
    string(REPLACE "." "_" entry "${file}")
    string(REGEX REPLACE ".*\\." "" stage "${file}")
    set(source "${dir}/${entry}.metal")
    add_custom_command(OUTPUT "${source}"
      COMMAND "${CMAKE_COMMAND}" -E make_directory "${dir}"
      COMMAND "${cross}" "${spirv}" --msl --msl-version 30000 --msl-decoration-binding
              --rename-entry-point main ${entry} ${stage} --output "${source}"
      DEPENDS "${spirv}" ${cross_dependency}
      COMMENT "Translating ${file} to Metal"
      VERBATIM)
    list(APPEND sources "${source}")
  endforeach()

  set(objects)
  foreach(source IN LISTS sources)
    get_filename_component(entry "${source}" NAME_WE)
    set(object "${dir}/${entry}.air")
    add_custom_command(OUTPUT "${object}"
      COMMAND "${CMAKE_COMMAND}" -E make_directory "${dir}"
      COMMAND "${HAILSTONE_XCRUN}" --sdk macosx metal -std=metal3.0
              "-mmacosx-version-min=${CMAKE_OSX_DEPLOYMENT_TARGET}" -c "${source}" -o "${object}"
      DEPENDS "${source}"
      COMMENT "Compiling ${entry} for Metal"
      VERBATIM)
    list(APPEND objects "${object}")
  endforeach()
  set(library "${dir}/hailstone.metallib")
  set(header "${dir}/library.h")
  set(embed "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/MetalLibrary.cmake")
  add_custom_command(OUTPUT "${header}" BYPRODUCTS "${library}"
    COMMAND "${HAILSTONE_XCRUN}" --sdk macosx metallib ${objects} -o "${library}"
    COMMAND "${CMAKE_COMMAND}" "-DLIBRARY=${library}" "-DHEADER=${header}" -P "${embed}"
    DEPENDS ${objects} "${embed}"
    COMMENT "Linking the Metal shader library"
    VERBATIM)
  target_sources(${target} PRIVATE "${header}")
endfunction()
