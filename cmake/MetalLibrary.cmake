# cmake -DLIBRARY=x.metallib -DHEADER=library.h -P MetalLibrary.cmake: the library's bytes as a C++ array.
file(READ "${LIBRARY}" bytes HEX)
if(NOT bytes)
  message(FATAL_ERROR "${LIBRARY} is empty")
endif()
string(REGEX REPLACE "(................................)" "\\1\n" bytes "${bytes}")
string(REGEX REPLACE "([0-9a-f][0-9a-f])" "0x\\1," bytes "${bytes}")
file(WRITE "${HEADER}" "#pragma once\n\nalignas(16) constexpr unsigned char kLibrary[] = {\n${bytes}\n};\n")
