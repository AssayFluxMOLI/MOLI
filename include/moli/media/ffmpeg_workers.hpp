#pragma once

#include "moli/engine/engine.hpp"
#include "moli/process/process_runner.hpp"

#include <filesystem>
#include <string>
#include <vector>

namespace moli::media {

struct FfmpegConfig {
    std::string ffmpeg_command_id{"ffmpeg"};
    std::string ffprobe_command_id{"ffprobe"};
    std::vector<std::filesystem::path> input_roots;
    std::filesystem::path output_root;
    std::chrono::milliseconds timeout{std::chrono::minutes(5)};
};

class LensWorker final : public engine::Tool {
public:
    LensWorker(process::Runner runner, FfmpegConfig config);
    [[nodiscard]] std::string name() const override;
    [[nodiscard]] std::string codename() const override;
    [[nodiscard]] std::string description() const override;
    [[nodiscard]] engine::Payload input_schema() const override;
    [[nodiscard]] std::uint64_t estimated_memory_bytes(const engine::Payload&) const noexcept override { return 128ULL * 1024ULL * 1024ULL; }
    engine::ToolResult execute(const engine::ToolContext& context,
                               const engine::Payload& inputs) override;
private:
    process::Runner runner_;
    FfmpegConfig config_;
    std::vector<std::filesystem::path> input_roots_;
    std::filesystem::path output_root_;
};

class ForgeWorker final : public engine::Tool {
public:
    ForgeWorker(process::Runner runner, FfmpegConfig config);
    [[nodiscard]] std::string name() const override;
    [[nodiscard]] std::string codename() const override;
    [[nodiscard]] std::string description() const override;
    [[nodiscard]] engine::Payload input_schema() const override;
    [[nodiscard]] std::uint64_t estimated_memory_bytes(const engine::Payload&) const noexcept override { return 512ULL * 1024ULL * 1024ULL; }
    engine::ToolResult execute(const engine::ToolContext& context,
                               const engine::Payload& inputs) override;
private:
    process::Runner runner_;
    FfmpegConfig config_;
    std::vector<std::filesystem::path> input_roots_;
    std::filesystem::path output_root_;
};


class WaveWorker final : public engine::Tool {
public:
    WaveWorker(process::Runner runner, FfmpegConfig config);
    [[nodiscard]] std::string name() const override;
    [[nodiscard]] std::string codename() const override;
    [[nodiscard]] std::string description() const override;
    [[nodiscard]] engine::Payload input_schema() const override;
    [[nodiscard]] std::uint64_t estimated_memory_bytes(const engine::Payload&) const noexcept override {
        return 128ULL * 1024ULL * 1024ULL;
    }
    engine::ToolResult execute(const engine::ToolContext& context,
                               const engine::Payload& inputs) override;
private:
    process::Runner runner_;
    FfmpegConfig config_;
    std::vector<std::filesystem::path> input_roots_;
    std::filesystem::path output_root_;
};

} // namespace moli::media
