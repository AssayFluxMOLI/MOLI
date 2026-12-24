#pragma once

#include "moli/engine/engine.hpp"
#include "moli/process/process_runner.hpp"

#include <filesystem>
#include <string>
#include <vector>

namespace moli::media {

struct TimelineConfig {
    std::string ffprobe_command_id{"ffprobe"};
    std::vector<std::filesystem::path> input_roots;
    double frame_rate{30.0};
    std::chrono::milliseconds timeout{std::chrono::minutes(5)};
    std::size_t maximum_clips{128};
};

class OrbitWorker final : public engine::Tool {
public:
    OrbitWorker(process::Runner runner, TimelineConfig config);
    [[nodiscard]] std::string name() const override;
    [[nodiscard]] std::string codename() const override;
    [[nodiscard]] std::string description() const override;
    [[nodiscard]] engine::Payload input_schema() const override;
    [[nodiscard]] std::uint64_t estimated_memory_bytes(const engine::Payload&) const noexcept override {
        return 96ULL * 1024ULL * 1024ULL;
    }
    engine::ToolResult execute(const engine::ToolContext& context,
                               const engine::Payload& inputs) override;
private:
    process::Runner runner_;
    TimelineConfig config_;
    std::vector<std::filesystem::path> input_roots_;
};

} // namespace moli::media
