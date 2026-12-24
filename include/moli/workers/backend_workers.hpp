#pragma once

#include "moli/engine/engine.hpp"
#include "moli/process/process_runner.hpp"
#include "moli/media/ffmpeg_workers.hpp"
#include "moli/media/orbit_worker.hpp"

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace moli::workers {

struct CommandWorkerSpec {
    std::string name;
    std::string codename;
    std::string description;
    std::string command_id;
    std::string input_flag{"--input"};
    std::string output_flag{"--output"};
    std::vector<std::string> fixed_arguments;
    std::map<std::string, std::string> option_flags;
    std::vector<std::filesystem::path> input_roots;
    std::filesystem::path output_root;
    std::chrono::milliseconds timeout{std::chrono::minutes(10)};
    std::uint64_t estimated_memory_bytes{256ULL * 1024ULL * 1024ULL};
    std::uint64_t maximum_input_bytes{8ULL * 1024ULL * 1024ULL * 1024ULL};
    std::uint64_t maximum_output_bytes{2ULL * 1024ULL * 1024ULL * 1024ULL};
};

class CommandWorker final : public engine::Tool {
public:
    CommandWorker(process::Runner runner, CommandWorkerSpec spec);
    [[nodiscard]] std::string name() const override;
    [[nodiscard]] std::string codename() const override;
    [[nodiscard]] std::string description() const override;
    [[nodiscard]] engine::Payload input_schema() const override;
    [[nodiscard]] std::uint64_t estimated_memory_bytes(const engine::Payload&) const noexcept override;
    engine::ToolResult execute(const engine::ToolContext&, const engine::Payload&) override;
private:
    process::Runner runner_;
    CommandWorkerSpec spec_;
};

class ScribeWorker final : public engine::Tool {
public:
    explicit ScribeWorker(std::filesystem::path output_root);
    [[nodiscard]] std::string name() const override;
    [[nodiscard]] std::string codename() const override;
    [[nodiscard]] std::string description() const override;
    [[nodiscard]] engine::Payload input_schema() const override;
    engine::ToolResult execute(const engine::ToolContext&, const engine::Payload&) override;
private:
    std::filesystem::path output_root_;
};

struct LlamaPlannerConfig {
    std::string command_id{"llama-cli"};
    std::filesystem::path model_path;
    std::chrono::milliseconds timeout{std::chrono::minutes(2)};
    std::size_t maximum_steps{32};
};

class LlamaPlanner final : public engine::JobPlanner {
public:
    LlamaPlanner(process::Runner runner, LlamaPlannerConfig config);
    engine::JobPlan create_plan(const engine::JobRequest&, const engine::ToolRegistry&) override;
    engine::JobPlan create_plan(const engine::JobRequest&, const engine::ToolRegistry&,
                                std::stop_token cancellation) override;
private:
    process::Runner runner_;
    LlamaPlannerConfig config_;
};

struct BuiltinWorkerConfig {
    media::FfmpegConfig ffmpeg;
    media::TimelineConfig timeline;
    CommandWorkerSpec pixel;
    CommandWorkerSpec vox;
    CommandWorkerSpec vision;
    CommandWorkerSpec track;
    CommandWorkerSpec flow;
    CommandWorkerSpec upscale;
    CommandWorkerSpec chroma;
    CommandWorkerSpec denoise;
    std::filesystem::path scribe_output_root;
    // Optional advisory telemetry forecaster. Configure only after exporting the pinned ONNX model.
    std::optional<CommandWorkerSpec> granite;
};

// Registers ORBIT, LENS, WAVE, FORGE, the eight configured command-backed workers,
// and the native SCRIBE worker. GRANITE is added only when configured; SAGE is a separate JobPlanner.
void register_builtin_workers(engine::ToolRegistry& registry,
                              const process::Runner& runner,
                              const BuiltinWorkerConfig& config);

} // namespace moli::workers
