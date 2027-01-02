#pragma once

#include "platform/paths.h"
#include "scratch_dir.h"

namespace hailstone::test {

// Publishers share a private cache for the lifetime of one test. The build folder can be on a
// linked or shared drive (including Wine's Z:), where the real client must refuse to store keys.
struct IpcDataDir {
    ScratchDir dir{"ipc"};
    IpcDataDir() { platform::set_data_dir_for_tests(dir.path()); }
    ~IpcDataDir() { platform::set_data_dir_for_tests({}); }
};

} // namespace hailstone::test
