#pragma once

#include <chrono>
#include <cstddef>
#include <map>
#include <stop_token>
#include <string>
#include <vector>

namespace moli::process {

struct Policy {
    // Keys are stable command IDs; values must be absolute executable paths.
    std::map<std::string, std::string> executables;
    std::chrono::milliseconds default_timeout{std::chrono::seconds(30)};
    std::chrono::milliseconds maximum_timeout{std::chrono::minutes(10)};
    std::size_t maximum_output_bytes{1024U * 1024U};
    std::size_t maximum_argument_bytes{64U * 1024U};
};

struct Request {
    std::string executable_id;
    std::vector<std::string> arguments;
    std::chrono::milliseconds timeout{0}; // zero selects the policy default
    std::size_t output_limit_bytes{0};     // zero selects the policy maximum
};

struct Result {
    bool launched{false};
    bool timed_out{false};
    bool cancelled{false};
    bool output_truncated{false};
    int exit_code{-1};
    int termination_signal{0};
    std::string output; // stdout and stderr, combined
    std::string error;
};

class Runner {
public:
    explicit Runner(Policy policy);
    [[nodiscard]] Result run(const Request& request,
                             std::stop_token cancellation = {}) const;
private:
    Policy policy_;
};

} // namespace moli::process
