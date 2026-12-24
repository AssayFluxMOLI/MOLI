#include "moli/process/process_runner.hpp"

#include <algorithm>
#include <cerrno>
#include <csignal>
#include <cstring>
#include <fcntl.h>
#include <poll.h>
#include <spawn.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

#include <chrono>
#include <stdexcept>
#include <utility>

extern char** environ;

namespace moli::process {
namespace {
void close_fd(int& fd) noexcept {
    if (fd >= 0) { ::close(fd); fd = -1; }
}
bool contains_nul(const std::string& value) noexcept {
    return value.find('\0') != std::string::npos;
}
bool move_fd_above_stdio(int& fd) noexcept {
    if (fd >= STDERR_FILENO + 1) return true;
    const int moved = ::fcntl(fd, F_DUPFD_CLOEXEC, STDERR_FILENO + 1);
    if (moved < 0) return false;
    (void)::close(fd);
    fd = moved;
    return true;
}
}

Runner::Runner(Policy policy) : policy_(std::move(policy)) {
    if (policy_.executables.empty() ||
        policy_.default_timeout.count() <= 0 ||
        policy_.maximum_timeout < policy_.default_timeout ||
        policy_.maximum_output_bytes == 0 ||
        policy_.maximum_argument_bytes == 0) {
        throw std::invalid_argument("Invalid process runner policy");
    }
    for (const auto& [id, path] : policy_.executables) {
        if (id.empty() || path.empty() || path.front() != '/' ||
            contains_nul(id) || contains_nul(path)) {
            throw std::invalid_argument("Command IDs must be non-empty and executable paths absolute");
        }
    }
}

Result Runner::run(const Request& request, std::stop_token cancellation) const {
    Result result;
    const auto executable = policy_.executables.find(request.executable_id);
    if (executable == policy_.executables.end()) {
        result.error = "Executable ID is not allowlisted";
        return result;
    }
    if (request.arguments.size() > 256) {
        result.error = "Too many process arguments";
        return result;
    }
    std::size_t argument_bytes = executable->second.size() + 1;
    if (argument_bytes > policy_.maximum_argument_bytes) {
        result.error = "Executable path exceeds the configured argument size limit";
        return result;
    }
    for (const auto& argument : request.arguments) {
        if (contains_nul(argument) ||
            argument.size() > policy_.maximum_argument_bytes ||
            argument_bytes > policy_.maximum_argument_bytes - std::min(argument.size(), policy_.maximum_argument_bytes)) {
            result.error = "Process argument is invalid or exceeds the configured size limit";
            return result;
        }
        argument_bytes += argument.size() + 1;
        if (argument_bytes > policy_.maximum_argument_bytes) {
            result.error = "Total process arguments exceed the configured size limit";
            return result;
        }
    }

    const auto timeout = request.timeout.count() == 0 ? policy_.default_timeout : request.timeout;
    if (timeout.count() <= 0 || timeout > policy_.maximum_timeout) {
        result.error = "Requested process timeout is outside the configured policy";
        return result;
    }
    const auto output_limit = request.output_limit_bytes == 0
        ? policy_.maximum_output_bytes
        : std::min(request.output_limit_bytes, policy_.maximum_output_bytes);

    if (cancellation.stop_requested()) {
        result.cancelled = true;
        result.error = "Process cancelled before launch";
        return result;
    }

    int pipe_fds[2]{-1, -1};
    if (::pipe(pipe_fds) != 0) {
        result.error = std::string("Unable to create process output pipe: ") + std::strerror(errno);
        return result;
    }
    int read_fd = pipe_fds[0], write_fd = pipe_fds[1];
    // Keep internal descriptors above stdin/stdout/stderr even when the caller
    // has closed one of those standard descriptors.
    if (!move_fd_above_stdio(read_fd) || !move_fd_above_stdio(write_fd)) {
        const int descriptor_error = errno;
        result.error = std::string("Unable to reserve process pipe descriptors: ") + std::strerror(descriptor_error);
        close_fd(read_fd); close_fd(write_fd);
        return result;
    }
    const int read_fd_flags = ::fcntl(read_fd, F_GETFD, 0);
    const int write_fd_flags = ::fcntl(write_fd, F_GETFD, 0);
    const int flags = ::fcntl(read_fd, F_GETFL, 0);
    if (read_fd_flags < 0 || write_fd_flags < 0 || flags < 0 ||
        ::fcntl(read_fd, F_SETFD, read_fd_flags | FD_CLOEXEC) < 0 ||
        ::fcntl(write_fd, F_SETFD, write_fd_flags | FD_CLOEXEC) < 0 ||
        ::fcntl(read_fd, F_SETFL, flags | O_NONBLOCK) < 0) {
        result.error = std::string("Unable to configure process output pipe: ") + std::strerror(errno);
        close_fd(read_fd); close_fd(write_fd);
        return result;
    }

    posix_spawn_file_actions_t actions;
    posix_spawnattr_t attributes;
    int spawn_error = ::posix_spawn_file_actions_init(&actions);
    const bool actions_initialized = spawn_error == 0;
    bool attributes_initialized = false;
    if (spawn_error == 0) {
        spawn_error = ::posix_spawnattr_init(&attributes);
        attributes_initialized = spawn_error == 0;
    }
    if (spawn_error == 0) spawn_error = ::posix_spawn_file_actions_adddup2(&actions, write_fd, STDOUT_FILENO);
    if (spawn_error == 0) spawn_error = ::posix_spawn_file_actions_adddup2(&actions, write_fd, STDERR_FILENO);
    // Never let a backend inherit the service's interactive or request stdin.
    if (spawn_error == 0) spawn_error = ::posix_spawn_file_actions_addopen(&actions, STDIN_FILENO, "/dev/null", O_RDONLY, 0);
    if (spawn_error == 0) spawn_error = ::posix_spawn_file_actions_addclose(&actions, read_fd);
    if (spawn_error == 0) spawn_error = ::posix_spawn_file_actions_addclose(&actions, write_fd);
    if (spawn_error == 0) spawn_error = ::posix_spawnattr_setpgroup(&attributes, 0);
    if (spawn_error == 0) spawn_error = ::posix_spawnattr_setflags(&attributes, POSIX_SPAWN_SETPGROUP);

    std::vector<std::string> argument_storage;
    argument_storage.reserve(request.arguments.size() + 1);
    argument_storage.push_back(executable->second);
    argument_storage.insert(argument_storage.end(), request.arguments.begin(), request.arguments.end());
    std::vector<char*> argv;
    argv.reserve(argument_storage.size() + 1);
    for (auto& item : argument_storage) argv.push_back(item.data());
    argv.push_back(nullptr);

    // Deliberately provide a small fixed environment and never invoke a shell.
    char path_env[] = "PATH=/usr/bin:/bin";
    char lang_env[] = "LANG=C";
    char lc_env[] = "LC_ALL=C";
    char* envp[] = {path_env, lang_env, lc_env, nullptr};
    pid_t child = -1;
    if (spawn_error == 0)
        spawn_error = ::posix_spawn(&child, executable->second.c_str(), &actions, &attributes, argv.data(), envp);

    if (actions_initialized) ::posix_spawn_file_actions_destroy(&actions);
    if (attributes_initialized) ::posix_spawnattr_destroy(&attributes);
    close_fd(write_fd);
    if (spawn_error != 0) {
        close_fd(read_fd);
        result.error = std::string("Unable to launch allowlisted process: ") + std::strerror(spawn_error);
        return result;
    }
    result.launched = true;

    const auto deadline = std::chrono::steady_clock::now() + timeout;
    bool child_exited = false;
    bool pipe_eof = false;
    bool termination_sent = false;
    int wait_status = 0;
    bool wait_status_valid = false;
    char buffer[8192];

    while (!child_exited || !pipe_eof) {
        const auto now = std::chrono::steady_clock::now();
        if (!termination_sent && cancellation.stop_requested()) {
            result.cancelled = true;
            termination_sent = true;
            (void)::kill(-child, SIGKILL);
            (void)::kill(child, SIGKILL);
        } else if (!termination_sent && now >= deadline) {
            result.timed_out = true;
            termination_sent = true;
            (void)::kill(-child, SIGKILL);
            (void)::kill(child, SIGKILL);
        }

        if (!child_exited) {
            const pid_t waited = ::waitpid(child, &wait_status, WNOHANG);
            if (waited == child) {
                child_exited = true;
                wait_status_valid = true;
            } else if (waited < 0 && errno != EINTR) {
                // A failed waitpid does not produce a valid wait status. In
                // particular, never interpret the zero-initialized status as
                // a successful exit (WIFEXITED(0) is true on POSIX).
                const int wait_error = errno;
                result.error = std::string("Unable to collect process status: ") + std::strerror(wait_error);
                (void)::kill(-child, SIGKILL);
                (void)::kill(child, SIGKILL);
                pid_t reaped;
                do { reaped = ::waitpid(child, &wait_status, 0); }
                while (reaped < 0 && errno == EINTR);
                if (reaped == child) wait_status_valid = true;
                child_exited = true;
            }
        }

        if (!pipe_eof) {
            pollfd descriptor{read_fd, POLLIN | POLLHUP, 0};
            const int poll_result = ::poll(&descriptor, 1, 20);
            if (poll_result < 0 && errno != EINTR) {
                const int poll_error = errno;
                if (result.error.empty())
                    result.error = std::string("Unable to monitor process output: ") + std::strerror(poll_error);
                if (!termination_sent) {
                    termination_sent = true;
                    (void)::kill(-child, SIGKILL);
                    (void)::kill(child, SIGKILL);
                }
                // A broken poll descriptor must not leave the monitor loop
                // spinning forever. Stop reading and let child reaping finish.
                pipe_eof = true;
            }
            while (!pipe_eof) {
                const auto count = ::read(read_fd, buffer, sizeof(buffer));
                if (count > 0) {
                    const auto remaining = output_limit > result.output.size()
                        ? output_limit - result.output.size() : 0;
                    const auto keep = std::min<std::size_t>(remaining, static_cast<std::size_t>(count));
                    result.output.append(buffer, keep);
                    if (keep < static_cast<std::size_t>(count)) result.output_truncated = true;
                    continue;
                }
                if (count == 0) pipe_eof = true;
                else if (errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR) {
                    const int read_error = errno;
                    if (result.error.empty())
                        result.error = std::string("Unable to read process output: ") + std::strerror(read_error);
                    if (!termination_sent) {
                        termination_sent = true;
                        (void)::kill(-child, SIGKILL);
                        (void)::kill(child, SIGKILL);
                    }
                    pipe_eof = true;
                }
                break;
            }
        }
    }
    close_fd(read_fd);

    if (wait_status_valid && WIFEXITED(wait_status)) result.exit_code = WEXITSTATUS(wait_status);
    else if (wait_status_valid && WIFSIGNALED(wait_status)) result.termination_signal = WTERMSIG(wait_status);
    if (result.error.empty() && !wait_status_valid)
        result.error = "Process exit status could not be verified";
    if (result.error.empty() && result.timed_out)
        result.error = "Process exceeded its execution timeout";
    else if (result.error.empty() && result.cancelled)
        result.error = "Process was cancelled";
    else if (result.error.empty() && result.exit_code != 0)
        result.error = "Process exited with a non-zero status";
    return result;
}

} // namespace moli::process
