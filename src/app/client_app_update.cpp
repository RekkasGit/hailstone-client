// ClientApp: the updater (app/updater.h, docs/updater.md). Started with a player's own run, it checks the release
// feed in the background; its news goes into the login view, whose buttons download, skip, open the release's page
// or restart into the new version. A downloaded update is installed when the client has quit (run_client).

#include "app/client_app_internal.h"
#include "app/update_install.h"
#include "core/build_info.h"
#include "core/atomic_file.h"
#include "core/changelog.h"
#include "platform/http_get.h"
#include "platform/open_folder.h"

namespace hailstone::app {

namespace client_internal {

void ClientApp::start_updater() {
    ui::UpdateNotice& n = login_view_.update;
    n.current = release_version();
    const std::filesystem::path install = platform::install_dir();
    // What's new: this release's part of the CHANGELOG.md shipped with it (a nightly's: the unreleased part).
    if (auto text = read_text_file(install / std::string(kChangelogName)))
        login_view_.release_notes = changelog_section(*text, changelog_heading(release_version()));
    login_view_.project_page = default_project_page();
    n.check = "off";
    if (!opts_.updates) {
#if defined(__EMSCRIPTEN__)
        n.off_reason = "the page you start Hailstone from has them";
#else
        n.off_reason = opts_.box_child ? "a box set's window (the first window updates)" : "a test run";
#endif
        return;
    }
    n.message = opts_.update_note;
    update_settings_ = update_settings(config_);
    if (!update_settings_.check) {
        log::info("Updates: not checked (hailstone.ini update.check=0)");
        n.off_reason = "update.check is 0 in hailstone.ini";
        return;
    }
    if (std::string off = updates_off_reason(install); !off.empty()) {
        log::info("Updates: off ({})", off);
        n.off_reason = off;
        return;
    }
    std::string why;
    if (!platform::http_available(&why)) {
        log::warn("Updates: off ({})", why);
        n.off_reason = "no HTTPS on this system";
        return;
    }
    n.check = "checking";
    UpdaterEnv env;
    env.install_dir = install;
    env.data_dir = platform::data_dir();
    env.feed = update_settings_.feed.empty() ? default_update_feed() : update_settings_.feed;
    env.version = release_version();
    env.platform = std::string(update_platform());
    env.key = *update_release_key();
    env.auto_download = update_settings_.download;
    env.skip = update_settings_.skip;
    env.fetch = [](const std::string& url, const std::function<bool(std::span<const std::byte>)>& sink,
                  const std::function<bool(std::uint64_t, std::uint64_t)>& progress,
                  const std::function<bool()>& cancelled) {
        platform::HttpGetOptions options;
        options.user_agent = update_user_agent();
        options.cancelled = cancelled;
        return platform::http_get(url, options, sink, progress);
    };
    log::info("Updates: checking {} for a release newer than {}", env.feed, env.version);
    updater_ = std::make_unique<Updater>(std::move(env));
    updater_->check();
}

void ClientApp::update_updater() {
    if (!opts_.updates) return;
    // The first login screen confirms the pending update. Retiring old release files can hash
    // large files. Keep this job on the writer, drained before we release the running claim.
    if (update_confirmation_.valid() &&
        update_confirmation_.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
        try {
            update_confirmed_ = update_confirmation_.get();
        } catch (const std::exception& e) {
            log::warn("Update: startup cleanup failed: {}", e.what());
        }
    }
    if (!update_confirmed_ && !update_confirmation_.valid() && screen_ == Screen::Login) {
        update_confirmation_ = core::file_writer().run([install = platform::install_dir()] {
            if (!update_started_fine(install, release_version())) return false; // another window holds the lock
            retire_old_release_files(install);
            return true;
        });
    }
    if (!updater_) return;
    const UpdateStatus s = updater_->status();
    ui::UpdateNotice& n = login_view_.update;
    n.version = s.version;
    n.seen = s.seen;
    n.notes = s.notes;
    n.error = s.error;
    n.has_package = s.has_package;
    n.install_on_quit = update_installs_at_quit();
    n.can_restart = box_clients_.running() == 0;
    n.progress = s.total ? static_cast<float>(static_cast<double>(s.done) / static_cast<double>(s.total)) : -1.0f;
    switch (s.state) {
    case UpdateState::Available: n.state = s.skipped ? "" : "available"; break;
    case UpdateState::Downloading: n.state = "downloading"; break;
    case UpdateState::Ready: n.state = "ready"; break;
    // A check that failed (offline, no manifest yet) is only logged; a download that failed can be tried again.
    case UpdateState::Failed: n.state = s.has_package ? "failed" : ""; break;
    default: n.state.clear(); break;
    }
    switch (s.state) {
    case UpdateState::Idle:
    case UpdateState::Checking: n.check = "checking"; break;
    case UpdateState::UpToDate: n.check = "uptodate"; break;
    case UpdateState::FeedBehind: n.check = "behind"; break;
    // A failed check has no version; a failed download does.
    case UpdateState::Failed: n.check = s.version.empty() ? "unknown" : "newer"; break;
    // (a skipped release is still newer than this build: the corner says so, with no buttons, as its state is "")
    default: n.check = "newer"; break;
    }
}

void ClientApp::update_login_action(ui::LoginAction action) {
    if (!updater_) return;
    const UpdateStatus s = updater_->status();
    switch (action) {
    case ui::LoginAction::UpdateDownload:
        update_asked_ = true;
        updater_->download();
        break;
    case ui::LoginAction::UpdateRestart:
        if (s.state == UpdateState::Ready && box_clients_.running() == 0) {
            update_restart_ = true;
            quit_ = true;
        }
        break;
    case ui::LoginAction::UpdateSkip:
        if (!updater_->skip()) break;
        config_.set("update.skip", s.version);
        config_.save(config_path_);
        break;
    case ui::LoginAction::UpdateNotes:
        if (!s.notes.empty() && !platform::open_url(s.notes))
            login_view_.status = {"Could not open " + s.notes, true};
        break;
    default: break;
    }
}

bool ClientApp::update_installs_at_quit() const { return app::update_installs_at_quit(update_settings_, update_asked_); }

ClientApp::UpdateExit ClientApp::update_exit() {
    UpdateExit e;
    if (!updater_) return e;
    const auto status = updater_->status();
    if (!status.ready || status.skipped || config_.get_string("update.skip") == status.version) return e;
    box_clients_.poll();
    // The box set's other windows run this folder's files too: the update waits for a quit without them.
    if (box_clients_.running() > 0) {
        log::info("Update: not installed while the box set's other windows run; it is, at a later quit");
        return e;
    }
    e.restart = update_restart_;
    if (update_restart_ || update_installs_at_quit()) e.install = status.ready;
    return e;
}

} // namespace client_internal

void finish_update_at_exit(bool restart, const StagedUpdate& expected) {
    const std::filesystem::path install = platform::install_dir();
    const InstallResult r = install_staged_update(install, release_version(), {}, &expected);
    // A player who pressed Restart gets a window back even when the update could not go in (another Hailstone runs
    // from the folder, say): this version again, with the update still staged.
    if (!r.ok) log::warn("Update: not installed: {}", r.error);
    if (restart) start_installed_client();
}

void start_installed_client() {
    const std::filesystem::path install = platform::install_dir();
#ifdef _WIN32
    const std::filesystem::path exe = install / "hailstone.exe";
#else
    const std::filesystem::path exe = install / "hailstone";
#endif
    platform::ChildProcesses child; // forgotten, not stopped, as it goes out of scope
    std::string error;
    if (!child.start({exe.string()}, error)) log::warn("Update: cannot start {}: {}", exe.string(), error);
}

} // namespace hailstone::app
