#include "slic3r/UpdateHelper/InstallPlatform.hpp"
#include "slic3r/UpdateHelper/InstallDecision.hpp"
#include <libslic3r/UpdateHandoff.hpp>
#include <slic3r/UpdateHelper/InstallApply.hpp>

#if defined(_WIN32)

    #ifndef NOMINMAX
        #define NOMINMAX
    #endif
    #include <windows.h>
    #include <shellapi.h>
    #include <tlhelp32.h>

    #include <wchar.h>

    #include <chrono>
    #include <cstdio>
    #include <cwchar>
    #include <ios>
    #include <iterator>
    #include <string>
    #include <thread>
    #include <vector>

    #include <boost/filesystem.hpp>
    #include <boost/log/trivial.hpp>
    #include <boost/nowide/convert.hpp>
    #include <boost/nowide/fstream.hpp>

#endif

namespace Slic3r {
namespace Updater {

#if defined(_WIN32)

namespace {

namespace fs = boost::filesystem;

// Handoff paths travel as UTF-8; boost::filesystem on Windows takes UTF-16.
fs::path to_path(const std::string& utf8)
{
    return fs::path(boost::nowide::widen(utf8));
}

// Checks the installer against the signature the release publishes beside it. This fork's
// installers carry no Authenticode signature, so that is not required here.
bool verify_signature(const std::string& artifact_path, std::string& error)
{
    boost::nowide::ifstream input(artifact_path + kUpdateSignatureSuffix, std::ios::binary);
    const std::string       signature{ std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>() };
    return verify_update_signature(artifact_path, signature, ORCA_UPDATER_PUBLIC_KEY, error);
}

// True when this user can write inside the install root. A tree in the user's
// profile is writable; a protected one under Program Files is not. The probe
// file goes away with its handle.
bool install_root_writable(const std::wstring& root)
{
    std::wstring probe = root;
    if (!probe.empty() && probe.back() != L'\\')
        probe += L'\\';
    probe += L".orca-write-test-" + std::to_wstring(static_cast<unsigned long>(::GetCurrentProcessId()));

    const HANDLE file = ::CreateFileW(probe.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                                      FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_DELETE_ON_CLOSE, nullptr);
    if (file == INVALID_HANDLE_VALUE)
        return false;
    ::CloseHandle(file);
    return true;
}

// The helper's own directory. It is never the install tree: the installer removes
// and rewrites that tree while this process runs.
std::wstring current_directory()
{
    const DWORD size = ::GetCurrentDirectoryW(0, nullptr);
    if (size == 0)
        return std::wstring();

    std::wstring directory(size, L'\0');
    const DWORD  written = ::GetCurrentDirectoryW(size, directory.data());
    if (written == 0 || written >= size)
        return std::wstring();
    directory.resize(written);
    return directory;
}

enum class InstallerResult { Done, Failed, HandedOff, PreviousRemoved };

// Waits for the installer to exit, and takes ownership of its handle. A handoff to an
// elevated copy is not a failure: the tree is being written by something other than this
// process.
InstallerResult wait_for_installer(HANDLE process, std::string& error)
{
    // A timeout is not a result: the installer is still writing the tree, so the install
    // lock and the pending record stay ours until it exits.
    DWORD waited = ::WaitForSingleObject(process, 30u * 60u * 1000u);
    while (waited == WAIT_TIMEOUT) {
        BOOST_LOG_TRIVIAL(warning) << "The installer is still running; still waiting for it.";
        waited = ::WaitForSingleObject(process, 30u * 60u * 1000u);
    }

    DWORD      exit_code = 1;
    const BOOL got_exit  = ::GetExitCodeProcess(process, &exit_code);
    ::CloseHandle(process);

    if (waited != WAIT_OBJECT_0) {
        error = "The installer could not be followed to its end.";
        return InstallerResult::Failed;
    }
    if (!got_exit || exit_code != 0) {
        if (got_exit && exit_code == 4) {
            // The installer could not follow the copy it re-launched elevated. The
            // install may still be running there, so this process has no result.
            return InstallerResult::HandedOff;
        }
        if (got_exit && exit_code == 2) {
            // The installer's own code for "this run changed nothing": a tree was in use,
            // an existing copy could not be started to be removed, a leftover of an older
            // build could not be cleared, or the administrator prompt was declined. Its
            // silent message never reaches the user.
            error = "The installer made no changes: another OrcaSlicer window kept a file in use, "
                    "the administrator prompt was declined, or an earlier install's leftover could not be cleared.";
        } else if (got_exit && exit_code == 3) {
            // The installer's code for a changed tree with the new version not in
            // place: the previous copy was gone or partly gone, or writing the new
            // one stopped over it. An executable may still be there, but the tree
            // is changed, so it must not be started again.
            error = "The installer changed the installation folder, but the new version was not installed "
                    "(exit code 3).";
            return InstallerResult::PreviousRemoved;
        } else {
            error = "The installer reported a failure (exit code " +
                    std::to_string(static_cast<long long>(got_exit ? exit_code : 1)) + ").";
        }
        return InstallerResult::Failed;
    }
    return InstallerResult::Done;
}

InstallerResult run_installer(const std::string& artifact_path, const std::string& install_root, std::string& error)
{
    // Never hand an unverified executable to the administrator prompt.
    if (!verify_signature(artifact_path, error))
        return InstallerResult::Failed;

    // /S silent, /D= the install directory. NSIS requires /D= to be last and
    // unquoted, and it must not have a trailing backslash. --tree-named marks
    // the tree as one the caller chose: NSIS strips /D= from its own command
    // line, so without the marker a named tree reads as its own default.
    // --uninstall names the tree this update replaces. It is the target itself,
    // named so the installer cannot fall back to the tree a registry record
    // names, which may be a second, live install.
    std::string root = install_root;
    while (root.size() > 3 && (root.back() == '\\' || root.back() == '/'))
        root.pop_back();

    const std::wstring directory  = boost::nowide::widen(root);
    std::wstring       parameters = L"/S --tree-named --uninstall=\"" + directory + L"\"";
    parameters += L" /D=" + directory;

    const std::wstring file              = boost::nowide::widen(artifact_path);
    const std::wstring working_directory = current_directory();
    const bool         tree_writable     = install_root_writable(directory);

    // Writability decides who asks for a token, not the scope: this process runs
    // the installer here, and the installer asks for the token itself when the
    // tree turns out to be shared. A tree this user cannot write needs it before
    // a single file can be written, so it is asked for here instead.
    if (!install_needs_elevation(tree_writable)) {
        STARTUPINFOW startup;
        ::ZeroMemory(&startup, sizeof(startup));
        startup.cb = sizeof(startup);
        PROCESS_INFORMATION process;
        ::ZeroMemory(&process, sizeof(process));

        std::wstring command = L'"' + file + L"\" " + parameters;
        // The installer replaces the tree in place, so the tree must not be the
        // working directory: the helper's own folder is used instead.
        if (!::CreateProcessW(file.c_str(), command.data(), nullptr, nullptr, FALSE, 0, nullptr,
                              working_directory.empty() ? nullptr : working_directory.c_str(), &startup, &process)) {
            const DWORD last = ::GetLastError();
            error = "The installer could not be started (error " + std::to_string(static_cast<long long>(last)) + ").";
            return InstallerResult::Failed;
        }
        ::CloseHandle(process.hThread);
        return wait_for_installer(process.hProcess, error);
    }

    SHELLEXECUTEINFOW info;
    ::ZeroMemory(&info, sizeof(info));
    info.cbSize = sizeof(info);
    info.fMask  = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_FLAG_NO_UI;
    info.lpVerb = L"runas";
    info.lpFile = file.c_str();
    // A tree this user cannot write, which an all-users tree always is: the token is
    // taken through the prompt, as the 2.5.x installer took it, and nothing is granted
    // to anyone afterwards.
    info.lpParameters = parameters.c_str();
    // Same working directory as the unelevated branch, for the same reason.
    info.lpDirectory = working_directory.empty() ? nullptr : working_directory.c_str();
    info.nShow       = SW_SHOWNORMAL;

    if (!::ShellExecuteExW(&info)) {
        const DWORD last = ::GetLastError();
        if (last == ERROR_CANCELLED)
            error = "The update was cancelled at the administrator prompt.";
        else
            error = "The installer could not be started (error " + std::to_string(static_cast<long long>(last)) + ").";
        return InstallerResult::Failed;
    }
    if (info.hProcess == nullptr) {
        error = "The installer started but could not be followed, so the update is unconfirmed.";
        return InstallerResult::Failed;
    }

    return wait_for_installer(info.hProcess, error);
}

// True when a process other than this one runs an image under install_root.
// Such a process keeps files locked, and the silent NSIS installer would
// uninstall first and then fail halfway.
bool other_instance_running(const std::string& install_root)
{
    std::wstring prefix = boost::nowide::widen(install_root);
    for (wchar_t& ch : prefix)
        if (ch == L'/')
            ch = L'\\';
    while (!prefix.empty() && prefix.back() == L'\\')
        prefix.pop_back();
    if (prefix.empty())
        return false;
    prefix += L'\\';

    const HANDLE snapshot = ::CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot == INVALID_HANDLE_VALUE)
        return false;

    const DWORD self = ::GetCurrentProcessId();
    bool        found = false;
    PROCESSENTRY32W entry;
    entry.dwSize = sizeof(entry);
    for (BOOL more = ::Process32FirstW(snapshot, &entry); more && !found; more = ::Process32NextW(snapshot, &entry)) {
        if (entry.th32ProcessID == self)
            continue;
        const HANDLE process = ::OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, entry.th32ProcessID);
        if (process == nullptr)
            continue;
        std::wstring image(32768, L'\0');
        DWORD        size = static_cast<DWORD>(image.size());
        if (::QueryFullProcessImageNameW(process, 0, image.data(), &size)) {
            image.resize(size);
            found = image.size() >= prefix.size() && _wcsnicmp(image.c_str(), prefix.c_str(), prefix.size()) == 0;
        }
        ::CloseHandle(process);
    }
    ::CloseHandle(snapshot);
    return found;
}

} // namespace

bool apply_windows_install(const UpdateHandoff& handoff, const std::string& artifact_path, ProgressSink& sink, std::string& error)
{
    if (sink.cancelled && sink.cancelled()) {
        error = "cancelled";
        return false;
    }

    const std::string label = handoff.version_label.empty() ? std::string("the new version") : handoff.version_label;
    sink.say(Stage::Installing, 0, "Installing " + label);

    const std::string install_root = handoff.install_root;
    if (install_root.empty()) {
        error = "The installation folder is not known, so the update cannot be installed.";
        return false;
    }

    boost::system::error_code ec;
    if (!fs::is_directory(to_path(install_root), ec)) {
        error = "The installed application was not found at " + install_root + ".";
        return false;
    }
    if (!fs::is_regular_file(to_path(artifact_path), ec)) {
        error = "The downloaded file is missing, so the update cannot be installed.";
        return false;
    }

    if (other_instance_running(install_root)) {
        sink.say(Stage::Installing, 0, "Waiting for other OrcaSlicer windows to close");
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(30);
        while (other_instance_running(install_root)) {
            if (sink.cancelled && sink.cancelled()) {
                error = "cancelled";
                return false;
            }
            if (std::chrono::steady_clock::now() >= deadline) {
                error = "Another OrcaSlicer window is still open. Close all OrcaSlicer windows, then try the update again.";
                return false;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(500));
        }
    }

    // No backup folder here on purpose: the installer removes the previous copy
    // itself, so a copy made here would only be deleted with it. The pending
    // record still marks the install as in flight.
    PendingInstall pending;
    pending.target  = install_root;
    pending.digest  = handoff.digest;
    pending.channel = handoff.channel;
    pending.version = handoff.version;
    if (!write_pending_install(pending)) {
        error = "The update could not be recorded, so nothing was changed.";
        return false;
    }

    sink.say(Stage::Installing, 30, "Running the installer");
    const InstallerResult installed = run_installer(artifact_path, install_root, error);
    if (installed == InstallerResult::HandedOff) {
        // The installer could not follow the copy it re-launched elevated.
        // It may still be writing the tree, so no install record is written, the
        // pending record stays for the next start to settle, and the install lock is
        // not released here.
        error = "The installer did not report whether the update finished. Start OrcaSlicer to check; "
                "if it does not start, install it again from the release page.";
        sink.say(Stage::Installing, 100, error);
        return true;
    }
    if (installed == InstallerResult::PreviousRemoved) {
        remove_pending_install();
        // Unlike the generic failure below, this is known without looking at the
        // tree: exit code 3 means the folder was changed and the new version is
        // not in place, whether the previous copy is gone, partly gone, or still
        // there under a partial overlay, and even when the executable survived.
        // Name the way back, and tell the helper not to start what is left.
        error += " Run the downloaded installer again: " + artifact_path;
        if (sink.previous_copy_removed)
            sink.previous_copy_removed();
        return false;
    }
    if (installed == InstallerResult::Failed) {
        remove_pending_install();
        // The installer removes the previous copy before it writes the new one, and
        // its own silent message never reaches the user. Only when the tree holds no
        // executable is the application really gone, and the downloaded installer
        // is still the way back.
        const bool new_copy_missing = !fs::is_regular_file(to_path(install_root + "\\orca-slicer.exe"), ec);
        if (new_copy_missing)
            error += " OrcaSlicer is not installed now. Run the downloaded installer again: " + artifact_path;
        return false;
    }

    sink.say(Stage::Launching, 90, "Starting " + label);

    // Recorded before the launch: a crash while the new build starts still
    // leaves the application knowing what it is running.
    InstallRecord record;
    record.digest  = handoff.digest;
    record.channel = handoff.channel;
    record.version = handoff.version;
    record.target  = install_root;
    if (!write_install_record(record))
        BOOST_LOG_TRIVIAL(warning) << "Could not record the installed build " << handoff.version;

    const std::string exe_path = handoff.exe_path.empty() ? install_root + "\\orca-slicer.exe" : handoff.exe_path;
    if (sink.release_lock)
        sink.release_lock();
    if (!launch_detached(exe_path, error)) {
        // The tree is in place and recorded; only starting it failed. Keep both records
        // so the build the user starts knows what it is, and report the start, not the
        // update, as what went wrong.
        sink.say(Stage::Failed, 100, "OrcaSlicer was updated but could not be started. Start it again.");
        return false;
    }
    return true;
}

#else

bool apply_windows_install(const UpdateHandoff&, const std::string&, ProgressSink&, std::string& error)
{
    error = "Windows installs are not supported on this platform.";
    return false;
}

#endif

} // namespace Updater
} // namespace Slic3r
