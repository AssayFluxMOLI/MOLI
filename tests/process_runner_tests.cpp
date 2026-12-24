#include "moli/process/process_runner.hpp"

#include <cassert>
#include <chrono>
#include <string>
#include <thread>
#include <unistd.h>

using namespace std::chrono_literals;

int main() {
    moli::process::Policy policy;
    policy.executables = {
        {"printf", "/usr/bin/printf"},
        {"sleep", "/usr/bin/sleep"},
        {"cat", "/usr/bin/cat"},
        {"false", "/usr/bin/false"}
    };
    policy.default_timeout = 2s;
    policy.maximum_timeout = 5s;
    policy.maximum_output_bytes = 64;
    policy.maximum_argument_bytes = 1024;
    moli::process::Runner runner(policy);

    const auto printed = runner.run({"printf", {"%s", "safe;not-a-shell-command"}});
    assert(printed.launched);
    assert(printed.exit_code == 0);
    assert(printed.output == "safe;not-a-shell-command");

    const auto limited = runner.run({"printf", {"%s", "0123456789"}, 2s, 4});
    assert(limited.launched);
    assert(limited.exit_code == 0);
    assert(limited.output == "0123");
    assert(limited.output_truncated);

    // Even a request with no arguments must account for argv[0] in the limit.
    moli::process::Policy tiny_limit = policy;
    tiny_limit.maximum_argument_bytes = 4;
    moli::process::Runner tiny_runner(tiny_limit);
    const auto executable_too_large = tiny_runner.run({"printf", {}});
    assert(!executable_too_large.launched);
    assert(executable_too_large.error.find("argument size limit") != std::string::npos);

    // Backend stdin is detached from the caller and receives immediate EOF.
    const auto no_stdin = runner.run({"cat", {}});
    assert(no_stdin.launched);
    assert(no_stdin.exit_code == 0);
    assert(no_stdin.output.empty());

    const auto nonzero = runner.run({"false", {}});
    assert(nonzero.launched);
    assert(nonzero.exit_code == 1);
    assert(!nonzero.error.empty());

    std::stop_source cancellation;
    std::thread cancel_request([&] {
        std::this_thread::sleep_for(50ms);
        cancellation.request_stop();
    });
    const auto cancelled = runner.run({"sleep", {"2"}, 2s}, cancellation.get_token());
    cancel_request.join();
    assert(cancelled.launched);
    assert(cancelled.cancelled);

    const auto denied = runner.run({"bash", {"-c", "echo unsafe"}});
    assert(!denied.launched);
    assert(!denied.error.empty());

    const auto timeout = runner.run({"sleep", {"2"}, 50ms});
    assert(timeout.launched);
    assert(timeout.timed_out);
    assert(timeout.exit_code == -1 || timeout.termination_signal != 0);

    moli::process::Policy invalid = policy;
    invalid.executables["relative"] = "ffmpeg";
    bool rejected = false;
    try { moli::process::Runner unused(invalid); }
    catch (const std::invalid_argument&) { rejected = true; }
    assert(rejected);

    // The runner must work even if the embedding service has closed all
    // standard descriptors; its private pipe descriptors must not collide.
    (void)::close(STDIN_FILENO);
    (void)::close(STDOUT_FILENO);
    (void)::close(STDERR_FILENO);
    const auto closed_standard_fds = runner.run({"printf", {"%s", "captured"}});
    assert(closed_standard_fds.launched);
    assert(closed_standard_fds.exit_code == 0);
    assert(closed_standard_fds.output == "captured");
    return 0;
}
