#include "app/box_app.h"

#include <algorithm>
#include <cstdlib>
#include <future>
#include <utility>
#include <vector>

#include "app/close_camp.h"
#include "app/login_launch.h"
#include "core/ascii_case.h"
#include "core/asset_folder.h"
#include "core/config.h"
#include "core/file_writer.h"
#include "core/game_dir.h"
#include "core/log.h"
#include "core/path_utf8.h"
#include "core/wipe.h"
#include "platform/crash_log.h"
#include "platform/credentials.h"
#include "platform/paths.h"
#include "platform/precise_sleep.h"
#include "platform/process.h"

namespace hailstone::app {

namespace {

using Clock = std::chrono::steady_clock;

// A box's loop runs at the rate of a window that draws nothing (display.background_fps -1, app/frame_pace.h) until
// it waits on events instead (docs/research/headless-boxes.md "The box's loop", step 1b).
constexpr auto kBoxTick = std::chrono::microseconds(1'000'000 / 30);
constexpr auto kBoxCommandPoll = std::chrono::milliseconds(500); // as a box window looks for one

bool is_arg(std::string_view a, std::string_view name) { return a == name; }

} // namespace

const char* box_usage() {
    return "hailstone_box: plays one character without a window (docs/research/headless-boxes.md)\n"
           "  --server S         the saved server S (its id, the servers/<id> folder, or its name)\n"
           "  --account A        its saved account A, the password from the system keyring\n"
           "  --character C      enter C (default: the character A entered last)\n"
           "  --world W          play the world W (default: the one A played last)\n"
           "  --no-enter         stop at character select\n"
           "  --game-dir D       the asset folder (default: EQ_GAME_DIR, else the client's saved one)\n"
           "  --classic-dir D    the classic folder beside it\n"
           "  --box-child        started by a box set\n";
}

BoxOptions parse_box_args(std::span<const std::string_view> args) {
    BoxOptions o;
    if (const char* env = std::getenv("EQ_GAME_DIR")) o.game_dir = env;
    for (std::size_t i = 0; i < args.size(); ++i) {
        const std::string_view a = args[i];
        auto value = [&](std::string& out) {
            if (i + 1 >= args.size() || args[i + 1].empty()) {
                o.error = std::string(a) + " needs a value.";
                return;
            }
            out = std::string(args[++i]);
        };
        std::string ignored;
        if (is_arg(a, "--server")) value(o.server);
        else if (is_arg(a, "--account")) value(o.account);
        else if (is_arg(a, "--character")) value(o.character);
        else if (is_arg(a, "--world")) value(o.world);
        else if (is_arg(a, "--game-dir")) value(o.game_dir);
        else if (is_arg(a, "--classic-dir")) value(o.classic_dir);
        else if (is_arg(a, "--no-enter")) o.no_enter = true;
        else if (is_arg(a, "--box-child")) o.box_child = true;
        // A box window's own: nothing to show, so the box takes them and does nothing with them, and BoxLauncher
        // can start either with the same arguments.
        else if (is_arg(a, "--minimized")) {}
        else if (is_arg(a, "--background-fps")) value(ignored);
        else if (is_arg(a, "--help") || is_arg(a, "-h")) o.help = true;
        else o.error = "unknown argument " + std::string(a) + ".";
        if (!o.error.empty()) return o;
    }
    if (o.help) return o;
    if (o.server.empty()) o.error = "--server names the saved server to log in to.";
    else if (o.account.empty()) o.error = "--account names the saved account to play.";
    return o;
}

BoxLogin::BoxLogin(const GameDir& game, Setup setup) : game_(game), setup_(std::move(setup)) {
    character_ = setup_.character;
}

BoxLogin::~BoxLogin() { core::wipe(setup_.password); }

void BoxLogin::start() {
    login_ = std::make_unique<net::LoginClient>();
    login_->start(setup_.host, setup_.port, setup_.username, setup_.password);
    core::wipe(setup_.password);
}

void BoxLogin::finish(int code, std::string note) {
    if (done_) return;
    done_ = true;
    exit_code_ = code;
    note_ = std::move(note);
    if (login_) login_->close();
    login_.reset();
}

void BoxLogin::quit() {
    if (done_ || quitting_) return;
    quitting_ = true;
    // In the world a box window's close is a /camp desktop (app/close_camp.h); the box does the same, and ends once
    // camped out. Anywhere else there is nothing to wait for.
    if (conn_ && conn_->state() == net::ConnectionState::InZone) {
        conn_->camp_command("desktop");
        return;
    }
    finish(0, {});
}

void BoxLogin::update() {
    if (done_) return;
    if (login_) update_login();
    else if (conn_) update_connection();
}

void BoxLogin::update_login() {
    login_->update();
    switch (login_->state()) {
    case net::LoginState::LoggedIn:
        if (!play_sent_ && login_->servers_serial() == 0) login_->request_server_list();
        break;
    case net::LoginState::ServerList: {
        if (play_sent_) break;
        const auto pick = auto_play_world(login_->servers(), setup_.world, setup_.saved_world, setup_.last_world,
                                          true);
        if (pick.wait) break;
        if (!pick.world) {
            finish(1, "The world " + (setup_.world.empty() ? setup_.saved_world : setup_.world) +
                          " is missing or ambiguous on the login server's list.");
            break;
        }
        play_sent_ = true;
        login_->request_play(pick.world->id);
        break;
    }
    case net::LoginState::KickOffered:
        // A window asks the player whether to remove the account's character still in the world (302, or 114 for
        // an offline trader). A box has no one to ask, and was started to play this account: it answers yes, and the
        // login plays again once the character is gone (a box crashed and left link dead is the usual case).
        log::info("box: {} Removing it.", net::login_error_text(login_->play_result().error_id));
        login_->answer_kick(true);
        break;
    case net::LoginState::PlayAccepted: {
        auto ticket = *login_->ticket();
        // A world other than the one named is never entered by a box login's character (as the window).
        const std::string& wanted_name = setup_.world.empty() ? setup_.saved_world : setup_.world;
        if (!wanted_name.empty()) {
            const auto* wanted = !setup_.world.empty() ? launcher_world(login_->servers(), setup_.world)
                                                       : saved_character_world(login_->servers(), setup_.saved_world);
            if (!wanted || wanted->id != ticket.server_id) character_.clear();
        }
        login_->close();
        login_.reset();
        if (setup_.adjust_ticket) setup_.adjust_ticket(ticket);
        conn_ = std::make_unique<net::GameConnection>(game_, setup_.options);
        conn_->start(ticket);
        break;
    }
    case net::LoginState::Failed:
        finish(1, login_->error());
        break;
    default:
        break;
    }
}

void BoxLogin::update_connection() {
    conn_->update();
    using S = net::ConnectionState;
    switch (conn_->state()) {
    case S::CharacterSelect:
        if (quitting_) {
            finish(0, {});
            break;
        }
        if (!enter_sent_ && !character_.empty()) {
            enter_sent_ = true;
            const auto& chars = conn_->characters();
            const bool here = std::any_of(chars.begin(), chars.end(), [&](const auto& c) { return c.name == character_; });
            if (here) conn_->enter_world(character_);
            else note_ = character_ + " is not on this account.";
        }
        break;
    case S::Disconnected:
        if (conn_->camped_out()) finish(0, {});
        else finish(quitting_ ? 0 : 3, conn_->error());
        break;
    default:
        break;
    }
}

BoxStatus BoxLogin::status() const {
    BoxStatus s;
    s.beat = box_now_seconds();
    s.character = conn_ && !conn_->character_name().empty() ? conn_->character_name() : character_;
    s.note = note_;
    if (done_) {
        s.state = BoxWindowState::AtLogin;
        return s;
    }
    if (login_) {
        switch (login_->state()) {
        case net::LoginState::ServerList:
        case net::LoginState::RequestingPlay:
        case net::LoginState::KickOffered:
        case net::LoginState::Kicking:
        case net::LoginState::PlayAccepted:
            s.state = BoxWindowState::ServerSelect;
            break;
        default:
            s.state = BoxWindowState::LoggingIn;
            break;
        }
        return s;
    }
    if (!conn_) {
        s.state = BoxWindowState::LoggingIn;
        return s;
    }
    using S = net::ConnectionState;
    switch (conn_->state()) {
    case S::CharacterSelect:
    case S::Creating:
        // its character still to be entered: loading as far as the launcher's queue is concerned (as a window)
        // (a character not on the account stops here, with the reason in the note)
        s.state = !character_.empty() && note_.empty() ? BoxWindowState::Entering : BoxWindowState::CharacterSelect;
        break;
    case S::InZone:
    case S::Camping:
        s.state = BoxWindowState::InWorld;
        break;
    case S::Disconnected:
        s.state = BoxWindowState::AtLogin;
        if (s.note.empty()) s.note = conn_->error();
        break;
    default:
        s.state = BoxWindowState::Entering;
        break;
    }
    return s;
}

namespace {

// --server: a saved server by id (its servers/<id> folder), else by its whole name, any case (as the window's).
const ServerProfile* named_profile(const std::vector<ServerProfile>& profiles, std::string_view id_or_name) {
    if (const ServerProfile* p = find_profile(profiles, id_or_name)) return p;
    for (const auto& p : profiles)
        if (iequals(p.name, id_or_name)) return &p;
    return nullptr;
}

// What the box connection needs that the window sets for its own (ClientApp::start_game), minus the audio, the UI
// and the windows: the character's files under the saved server's folder, and the server's client files.
net::ConnectionOptions box_connection_options(const ServerProfile& profile, const GameDir& game,
                                              const Config& config) {
    net::ConnectionOptions copts;
    copts.profile_id = profile.id;
    copts.bank_snapshot_file = true;
    copts.server_files_dir = profile_dir(profile.id);
    copts.server_files_asset_folder = [&game](std::string_view name) { return game.find_below_overlay(name); };
    copts.server_files_hash_cache = platform::cache_dir() / "asset_folder_hashes.txt";
    auto mb = [&](std::string_view key, std::uint64_t fallback) {
        const int v = config.get_int(key, 0);
        return v > 0 ? static_cast<std::uint64_t>(v) << 20 : fallback;
    };
    copts.server_files_limits.max_file = mb("assets.server_files_max_file_mb", copts.server_files_limits.max_file);
    copts.server_files_limits.max_total = mb("assets.server_files_max_total_mb", copts.server_files_limits.max_total);
    return copts;
}

} // namespace

int run_box(const BoxOptions& options) {
    if (std::string problem = platform::data_dir_problem(); !problem.empty()) {
        log::error("{}", problem);
        return 1;
    }
    if (!log::open_run_log(platform::logs_dir(), "box"))
        log::warn("could not create a log file in {}", path_utf8(platform::logs_dir()));
    platform::install_crash_handler(platform::logs_dir());

    Config config;
    config.load(default_config_path());
    std::string game_dir = options.game_dir, classic_dir = options.classic_dir;
    if (game_dir.empty()) {
        // As the viewers: the asset folder the client's picker saved.
        game_dir = config.get_string("assets.path");
        if (classic_dir.empty()) classic_dir = config.get_string("assets.classic", "");
    }
    std::error_code ec;
    if (game_dir.empty() || !std::filesystem::is_directory(game_dir, ec)) {
        log::error("box: no asset folder (--game-dir, EQ_GAME_DIR, or one chosen in the client).");
        return 1;
    }
    const GameDir game = open_game_dir(game_dir, classic_dir);

    const auto profiles = list_profiles();
    const ServerProfile* profile = named_profile(profiles, options.server);
    if (!profile) {
        log::error("box: no saved server {}.", options.server);
        return 1;
    }
    const SavedAccount* account = find_account(*profile, options.account);
    if (!account) {
        log::error("box: no saved account {} on {}.", options.account, profile->name);
        return 1;
    }

    BoxLogin::Setup setup;
    setup.host = profile->host;
    setup.port = static_cast<std::uint16_t>(profile->port);
    setup.username = account->username;
    if (auto pw = platform::system_credentials().load(platform::credential_server(profile->host, profile->port),
                                                      account->username))
        setup.password = std::move(*pw);
    if (setup.password.empty()) {
        log::error("box: no saved password for {} on {} in the system keyring.", account->username, profile->name);
        return 1;
    }
    setup.world = options.world;
    setup.saved_world = account->world;
    setup.last_world = config.get_string("login.last_world." + profile->id);
    setup.character = box_login_character(account->character, options.character, options.no_enter);
    setup.options = box_connection_options(*profile, game, config);

    // The account's box files (core/box_status.h): its lock for as long as the box runs, its status when it
    // changes, its commands taken every half second, all off the loop's thread but the lock.
    const auto box_dir = box_status_dir(profile->id);
    std::filesystem::create_directories(box_dir, ec);
    platform::HeldLock lock;
    if (std::string error; !lock.take(box_lock_file(box_dir, account->username), error)) {
        log::error("box: {} is already played here ({}).", account->username, error);
        return 1;
    }

    log::info("box: {} on {}, {}", account->username, profile->name,
              setup.character.empty() ? std::string("stopping at character select") : "entering " + setup.character);
    BoxLogin box(game, std::move(setup));
    box.start();

    BoxStatus written;
    written.state = BoxWindowState::Starting;
    std::future<std::optional<std::string>> command;
    auto command_at = Clock::now();
    auto next = Clock::now();
    while (!box.done()) {
        box.update();
        const BoxStatus s = box.status();
        if (s.state != written.state || s.character != written.character || s.note != written.note) {
            save_box_status_later(box_dir, account->username, s);
            // The console (and the run's log) says what the launcher's panel shows from the status file.
            log::info("box: {}{}{}", box_state_name(s.state), s.character.empty() ? "" : " as " + s.character,
                      s.note.empty() ? "" : ": " + s.note);
            written = s;
        }
        if (command.valid() && command.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
            if (auto cmd = command.get()) {
                log::info("box: the launcher asks: {}", *cmd);
                if (*cmd == "quit") box.quit();
                // ("focus" raises a window: a box has none)
            }
        }
        const auto now = Clock::now();
        if (!command.valid() && now >= command_at) {
            command_at = now + kBoxCommandPoll;
            command = core::file_writer().read(
                [box_dir, username = account->username] { return take_box_command(box_dir, username); });
        }
        next += kBoxTick;
        if (next < now) next = now;
        platform::precise_sleep_until(next);
    }
    if (const BoxStatus s = box.status(); !s.note.empty()) log::info("box: ended: {}", s.note);
    if (command.valid()) command.wait();
    remove_box_status_later(box_dir, account->username);
    core::file_writer().flush();
    return box.exit_code();
}

} // namespace hailstone::app
