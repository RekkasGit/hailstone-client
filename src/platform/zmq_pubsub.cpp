#include "platform/zmq_pubsub.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <cstring>
#include <fstream>
#include <limits>
#include <map>

#include "core/byte_io.h"
#include "platform/paths.h"
#include "platform/private_file.h"
#include "platform/process.h"
#include "platform/shared_file.h"

#if HAILSTONE_HAVE_ZMQ
#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <bcrypt.h>
#endif
#include <monocypher.h>
#include <zmq.h>
#endif

namespace hailstone::platform {

namespace {

std::string endpoint(const std::string& host, std::uint16_t port) {
    return "tcp://" + host + ":" + (port ? std::to_string(port) : std::string("*"));
}

} // namespace

#if HAILSTONE_HAVE_ZMQ

namespace {

// A fresh key per publisher lifetime. This folder is shared by clients of one installation and OS user.
// Refuse to operate when that privacy cannot be established, even for a loopback endpoint.
struct Session {
    std::array<std::uint8_t, 32> key{};
    std::uint64_t sequence = 0;

    ~Session() { crypto_wipe(key.data(), key.size()); }
    bool generate() {
#ifdef _WIN32
        return ::BCryptGenRandom(nullptr, key.data(), static_cast<ULONG>(key.size()), BCRYPT_USE_SYSTEM_PREFERRED_RNG) == 0;
#else
        std::ifstream random("/dev/urandom", std::ios::binary);
        return !!random.read(reinterpret_cast<char*>(key.data()), static_cast<std::streamsize>(key.size()));
#endif
    }
};

// topic | NUL | publisher port u16 | increasing sequence u64 | Poly1305 tag | ciphertext.
// The XChaCha20-Poly1305 nonce is the sequence's 8 wire bytes followed by zeros. Each session starts at 1.
constexpr std::size_t kMaxTopic = 1025; // 'u' and a maximum-length actor field
constexpr std::size_t kTag = 16;
constexpr std::size_t kHeader = 1 + 2 + 8;
constexpr std::size_t kOverhead = kMaxTopic + kHeader + kTag;

std::array<std::uint8_t, 24> nonce_for(std::span<const std::byte> header) {
    std::array<std::uint8_t, 24> nonce{};
    std::memcpy(nonce.data(), header.last(8).data(), 8);
    return nonce;
}

// How many messages each socket queues for one peer before it drops (ZeroMQ's high-water mark).
constexpr int kHighWater = 10000;

std::string zmq_error(const char* what) { return std::string(what) + ": " + zmq_strerror(zmq_errno()); }

void set_int(void* socket, int option, int value) { zmq_setsockopt(socket, option, &value, sizeof value); }

} // namespace

// The wake sockets' in-process address: one per context, so one name does for every ZmqPubSub.
constexpr const char* kWakeEndpoint = "inproc://hailstone-wake";

struct ZmqPubSub::Impl {
    std::filesystem::path directory;
    std::filesystem::path published;
    std::unique_ptr<HeldLock> alive;
    bool multipart = false;
    Session publisher;
    std::map<std::uint16_t, Session> peers;
    std::size_t max_body = 0;
    std::filesystem::path live_file(std::uint16_t port) const {
        return directory / (std::to_string(port) + ".live");
    }
    std::filesystem::path session_file(std::uint16_t port) const {
        return directory / (std::to_string(port) + ".session");
    }

    void* context = nullptr;
    void* pub = nullptr;
    void* sub = nullptr;
    void* wake_pull = nullptr; // read by receive()'s thread
    void* wake_push = nullptr; // written by wake()'s
};

ZmqPubSub::ZmqPubSub() : impl_(std::make_unique<Impl>()) {}
ZmqPubSub::~ZmqPubSub() { close(); }

bool ZmqPubSub::available() { return true; }

bool ZmqPubSub::open(const std::string& host, std::uint16_t port, std::size_t max_body, std::string& error) {
    close();
    Impl& m = *impl_;
    if (host != "127.0.0.1" || max_body > std::numeric_limits<int>::max() - kOverhead) {
        error = "invalid local messaging endpoint";
        return false;
    }
    m.directory = cache_dir() / "ipc-v1";
    if (!prepare_private_cache_directory(m.directory) || !m.publisher.generate()) {
        error = "cannot start a private messaging session";
        close();
        return false;
    }
    m.max_body = max_body;
    m.context = zmq_ctx_new();
    if (!m.context) {
        error = zmq_error("zmq_ctx_new");
        close();
        return false;
    }
    zmq_ctx_set(m.context, ZMQ_IO_THREADS, 1);
    zmq_ctx_set(m.context, ZMQ_BLOCKY, 0); // closing never waits for unsent messages
    m.pub = zmq_socket(m.context, ZMQ_PUB);
    m.sub = zmq_socket(m.context, ZMQ_SUB);
    m.wake_pull = zmq_socket(m.context, ZMQ_PULL);
    m.wake_push = zmq_socket(m.context, ZMQ_PUSH);
    if (!m.pub || !m.sub || !m.wake_pull || !m.wake_push) {
        error = zmq_error("zmq_socket");
        close();
        return false;
    }
    for (void* s : {m.pub, m.sub, m.wake_pull, m.wake_push}) set_int(s, ZMQ_LINGER, 0);
    set_int(m.wake_push, ZMQ_SNDHWM, 1); // one wake waiting is as good as many
    if (zmq_bind(m.wake_pull, kWakeEndpoint) != 0 || zmq_connect(m.wake_push, kWakeEndpoint) != 0) {
        error = zmq_error("the wake socket");
        close();
        return false;
    }
    set_int(m.pub, ZMQ_SNDHWM, kHighWater);
    set_int(m.sub, ZMQ_RCVHWM, kHighWater);
    const auto max = static_cast<std::int64_t>(max_body + kOverhead);
    if (zmq_setsockopt(m.sub, ZMQ_MAXMSGSIZE, &max, sizeof max) != 0) {
        error = zmq_error("ZMQ_MAXMSGSIZE");
        close();
        return false;
    }
    if (zmq_bind(m.pub, endpoint(host, port).c_str()) != 0) {
        error = zmq_error("zmq_bind");
        close();
        return false;
    }
    char bound[256] = {};
    std::size_t len = sizeof bound - 1;
    if (zmq_getsockopt(m.pub, ZMQ_LAST_ENDPOINT, bound, &len) != 0) {
        error = zmq_error("ZMQ_LAST_ENDPOINT");
        close();
        return false;
    }
    const std::string_view text(bound);
    const auto colon = text.rfind(':');
    std::uint16_t p = 0;
    if (colon == std::string_view::npos ||
        std::from_chars(text.data() + colon + 1, text.data() + text.size(), p).ec != std::errc{} || p == 0) {
        error = "zmq_bind: no port in " + std::string(text);
        close();
        return false;
    }
    const auto path = m.session_file(p);
    if (!replace_private_file(path, {reinterpret_cast<const char*>(m.publisher.key.data()), m.publisher.key.size()})) {
        error = "cannot publish private messaging session";
        close();
        return false;
    }
    m.published = path;
    // A crash can leave a key behind. A later owner of the port must also hold this private lock.
    m.alive = std::make_unique<HeldLock>();
    if (!m.alive->take(m.live_file(p), error)) {
        close();
        return false;
    }
    port_ = p;
    return true;
}

void ZmqPubSub::close() {
    Impl& m = *impl_;
    {
        std::lock_guard lock(wake_mutex_);
        if (m.wake_push) zmq_close(m.wake_push);
        m.wake_push = nullptr;
    }
    // Drop our key before releasing the port so a new owner of the port cannot lose its own key.
    m.alive.reset();
    if (!m.published.empty()) {
        std::error_code ec;
        std::filesystem::remove(m.published, ec);
    }
    crypto_wipe(m.publisher.key.data(), m.publisher.key.size());
    for (void* s : {m.pub, m.sub, m.wake_pull})
        if (s) zmq_close(s);
    if (m.context) zmq_ctx_term(m.context);
    // Assignment touches wake_push as well. Synchronize it with the other thread's last wake.
    std::lock_guard lock(wake_mutex_);
    m = Impl{};
    port_ = 0;
}

void ZmqPubSub::wake() {
    std::lock_guard lock(wake_mutex_);
    if (impl_->wake_push) zmq_send(impl_->wake_push, "", 0, ZMQ_DONTWAIT);
}

bool ZmqPubSub::is_open() const { return impl_->pub != nullptr; }

void ZmqPubSub::subscribe(std::string_view topic_prefix) {
    if (impl_->sub) zmq_setsockopt(impl_->sub, ZMQ_SUBSCRIBE, topic_prefix.data(), topic_prefix.size());
}

bool ZmqPubSub::connect(const std::string& host, std::uint16_t port) {
    if (!impl_->sub || !port || host != "127.0.0.1") return false;
    if (impl_->peers.contains(port)) return true;
    Session session;
    if (!lock_file_held(impl_->live_file(port))) return false;
    const auto file = ReadOnlyMapping::open(impl_->session_file(port));
    if (!file || file->bytes().size() != session.key.size()) return false;
    std::memcpy(session.key.data(), file->bytes().data(), session.key.size());
    if (zmq_connect(impl_->sub, endpoint(host, port).c_str()) != 0) return false;
    impl_->peers.emplace(port, session);
    return true;
}

void ZmqPubSub::disconnect(const std::string& host, std::uint16_t port) {
    if (impl_->sub && host == "127.0.0.1" && impl_->peers.erase(port))
        zmq_disconnect(impl_->sub, endpoint(host, port).c_str());
}

bool ZmqPubSub::publish(std::string_view topic, std::span<const std::byte> body) {
    Session& session = impl_->publisher;
    if (!impl_->pub || topic.size() > kMaxTopic || topic.find('\0') != std::string_view::npos ||
        body.size() > impl_->max_body || session.sequence == std::numeric_limits<std::uint64_t>::max())
        return false;

    ByteWriter header;
    header.reserve(topic.size() + kHeader);
    header.bytes(std::as_bytes(std::span(topic)));
    header.le<std::uint8_t>(0);
    header.le(port_);
    header.le(++session.sequence);
    const auto nonce = nonce_for(header.data());
    // Allocate everything before sending anything. A failed send cannot leave a topic pending.
    zmq_msg_t msg;
    if (zmq_msg_init_size(&msg, header.size() + kTag + body.size()) != 0) return false;
    auto* wire = static_cast<std::uint8_t*>(zmq_msg_data(&msg));
    std::memcpy(wire, header.data().data(), header.size());
    auto* tag = wire + header.size();
    crypto_aead_lock(tag + kTag, tag, session.key.data(), nonce.data(), wire, header.size(),
                     reinterpret_cast<const std::uint8_t*>(body.data()), body.size());
    const bool sent = zmq_msg_send(&msg, impl_->pub, ZMQ_DONTWAIT) >= 0;
    zmq_msg_close(&msg);
    return sent;
}

std::vector<ZmqPubSub::Message> ZmqPubSub::receive(std::size_t max, int wait_ms) {
    std::vector<Message> out;
    void* sub = impl_->sub;
    if (!sub) return out;
    if (wait_ms > 0) {
        zmq_pollitem_t items[2]{};
        items[0].socket = sub;
        items[0].events = ZMQ_POLLIN;
        items[1].socket = impl_->wake_pull;
        items[1].events = ZMQ_POLLIN;
        zmq_poll(items, 2, wait_ms);
    }
    // Wakes are taken, whatever woke the wait: they say only "look again".
    char none[1];
    while (zmq_recv(impl_->wake_pull, none, sizeof none, ZMQ_DONTWAIT) >= 0) {
    }
    // Bound work even for malformed input. Never assemble an arbitrary number of multipart frames.
    for (std::size_t received = 0; received < max; ++received) {
        struct Frame {
            zmq_msg_t msg;
            Frame() { zmq_msg_init(&msg); }
            ~Frame() { zmq_msg_close(&msg); }
        } frame;
        if (zmq_msg_recv(&frame.msg, sub, ZMQ_DONTWAIT) < 0) break;
        const bool continuation = impl_->multipart;
        impl_->multipart = zmq_msg_more(&frame.msg) != 0;
        if (continuation || impl_->multipart) continue;
        const auto* wire = static_cast<const std::uint8_t*>(zmq_msg_data(&frame.msg));
        const std::size_t size = zmq_msg_size(&frame.msg);
        if (size < kHeader + kTag) continue;
        const auto* end = std::find(wire, wire + std::min(size, kMaxTopic + 1), 0);
        const auto length = static_cast<std::size_t>(end - wire);
        const auto header_size = length + kHeader;
        if (length > kMaxTopic || header_size + kTag > size || size - header_size - kTag > impl_->max_body)
            continue;
        ByteReader r(wire + length + 1, kHeader - 1);
        auto peer = impl_->peers.find(r.le<std::uint16_t>());
        if (peer == impl_->peers.end()) continue;
        const auto sequence = r.le<std::uint64_t>();
        if (sequence <= peer->second.sequence) continue;
        const auto nonce = nonce_for(std::as_bytes(std::span(wire, header_size)));
        auto* tag = wire + header_size;
        std::vector<std::byte> body(size - header_size - kTag);
        if (crypto_aead_unlock(reinterpret_cast<std::uint8_t*>(body.data()), tag, peer->second.key.data(),
                               nonce.data(), wire, header_size, tag + kTag, body.size()) != 0)
            continue;
        peer->second.sequence = sequence;
        out.push_back({std::string(reinterpret_cast<const char*>(wire), length), std::move(body)});
    }
    return out;
}

#else // no ZeroMQ in this build

struct ZmqPubSub::Impl {};

ZmqPubSub::ZmqPubSub() : impl_(std::make_unique<Impl>()) {}
ZmqPubSub::~ZmqPubSub() = default;
bool ZmqPubSub::available() { return false; }
bool ZmqPubSub::open(const std::string& host, std::uint16_t port, std::size_t, std::string& error) {
    error = "this build has no ZeroMQ (HAILSTONE_ACTORS_ZMQ), so no " + endpoint(host, port);
    return false;
}
void ZmqPubSub::close() {}
void ZmqPubSub::wake() {}
bool ZmqPubSub::is_open() const { return false; }
void ZmqPubSub::subscribe(std::string_view) {}
bool ZmqPubSub::connect(const std::string&, std::uint16_t) { return false; }
void ZmqPubSub::disconnect(const std::string&, std::uint16_t) {}
bool ZmqPubSub::publish(std::string_view, std::span<const std::byte>) { return false; }
std::vector<ZmqPubSub::Message> ZmqPubSub::receive(std::size_t, int) { return {}; }

#endif

} // namespace hailstone::platform
