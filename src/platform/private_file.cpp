#include "platform/private_file.h"

#include "platform/durable_file.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <thread>
#include <system_error>

#if defined(_WIN32)
#include "platform/user_security.h"
#else
#include <cerrno>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace hailstone::platform {

bool write_private_file(const std::filesystem::path& path, std::string_view text) {
    bool ok = false;
#if defined(_WIN32)
    // CREATE_NEW: made here or not at all, never over what is there (no look first and open after, which another
    // process could slip a file or a link in between, as std::filesystem::exists and then std::ofstream did).
    detail::UserSecurity user;
    if (!user.initialize()) return false;
    HANDLE h = CreateFileW(path.c_str(), GENERIC_WRITE, 0, &user.attributes, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    ok = true;
    std::size_t done = 0;
    while (done < text.size()) {
        const DWORD chunk = static_cast<DWORD>(std::min<std::size_t>(text.size() - done, 1u << 30));
        DWORD wrote = 0;
        if (!WriteFile(h, text.data() + done, chunk, &wrote, nullptr) || wrote == 0) {
            ok = false;
            break;
        }
        done += wrote;
    }
    if (!CloseHandle(h)) ok = false;
#else
    const int fd = ::open(path.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, S_IRUSR | S_IWUSR);
    if (fd < 0) return false;
    ok = true;
    std::size_t done = 0;
    while (done < text.size()) {
        const ssize_t n = ::write(fd, text.data() + done, text.size() - done);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) {
            ok = false;
            break;
        }
        done += static_cast<std::size_t>(n);
    }
    if (::close(fd) != 0) ok = false;
#endif
    if (!ok) {
        std::error_code rm;
        std::filesystem::remove(path, rm);
    }
    return ok;
}

bool replace_private_file(const std::filesystem::path& path, std::string_view text) {
    // A status or session file must be private from its first byte, including during replacement.
    static std::atomic<unsigned> serial{0};
    auto tmp = path;
    tmp += ".tmp-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + "-" +
           std::to_string(serial++);
    if (!write_private_file(tmp, text)) return false;
    std::error_code ec;
    replace_file_synced(tmp, path, ec);
#ifdef _WIN32
    // Brief sharing violations while another client reads its peer's status.
    for (int attempt = 0; ec && attempt < 5; ++attempt) {
        std::this_thread::sleep_for(std::chrono::milliseconds(20 << attempt));
        replace_file_synced(tmp, path, ec);
    }
#endif
    if (!ec) return true;
    std::filesystem::remove(tmp, ec);
    return false;
}

bool make_private_dir(const std::filesystem::path& path) {
#if defined(_WIN32)
    detail::UserSecurity user;
    return user.initialize() && CreateDirectoryW(path.c_str(), &user.attributes);
#else
    return ::mkdir(path.c_str(), S_IRWXU) == 0;
#endif
}

} // namespace hailstone::platform
