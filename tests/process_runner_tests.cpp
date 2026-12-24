#include "moli/process/process_runner.hpp"

#include <cassert>
#include <chrono>
#include <string>
#include <stdexcept>

using namespace std::chrono_literals;

int main() {
    moli::process::Policy policy;
    policy.executables = {
        {"printf", "/usr/bin/printf"},
        {"sleep", "/usr/bin/sleep"}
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
    return 0;
}
