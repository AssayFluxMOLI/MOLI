#include "moli/workers/backend_workers.hpp"

#include <cassert>
#include <filesystem>
#include <fstream>
#include <string>
#include <unistd.h>

namespace fs = std::filesystem;

int main() {
    const auto root = fs::temp_directory_path() /
        ("moli-backend-workers-" + std::to_string(::getpid()));
    fs::create_directories(root);
    const auto input = root / "input.wav";
    { std::ofstream stream(input); stream << "fixture"; }

    moli::engine::JobRequest job{"scribe-test", "create subtitles", moli::engine::Payload::object()};
    moli::engine::Step step{"captions", "SCRIBE", moli::engine::Payload::object(), 1};
    const moli::engine::StepOutputs prior;
    const moli::engine::ToolContext context{job, step, prior, {}};

    moli::workers::ScribeWorker scribe(root);
    const auto result = scribe.execute(context, {
        {"output_name", "captions.srt"},
        {"segments", moli::engine::Payload::array({
            {{"start_seconds", 0.0}, {"end_seconds", 1.25}, {"text", "Hello MOLI"}},
            {{"start_seconds", 1.5}, {"end_seconds", 2.0}, {"text", "Second line"}}
        })}
    });
    assert(result.success);
    assert(result.outputs.at("worker") == "SCRIBE");
    assert(result.outputs.at("segment_count") == 2);
    std::ifstream generated(root / "captions.srt");
    const std::string contents((std::istreambuf_iterator<char>(generated)),
                               std::istreambuf_iterator<char>());
    assert(contents.find("00:00:00,000 --> 00:00:01,250") != std::string::npos);
    assert(contents.find("Hello MOLI") != std::string::npos);
    assert(contents.find("Second line") != std::string::npos);

    const auto traversal = scribe.execute(context, {
        {"output_name", "../escape.srt"},
        {"segments", moli::engine::Payload::array({
            {{"start_seconds", 0.0}, {"end_seconds", 1.0}, {"text", "No"}}
        })}
    });
    assert(!traversal.success);

    const auto invalid_timing = scribe.execute(context, {
        {"output_name", "invalid.srt"},
        {"segments", moli::engine::Payload::array({
            {{"start_seconds", 2.0}, {"end_seconds", 1.0}, {"text", "Invalid"}}
        })}
    });
    assert(!invalid_timing.success);

    moli::process::Policy policy;
    policy.executables = {{"true", "/usr/bin/true"}};
    moli::process::Runner runner(policy);
    moli::workers::CommandWorkerSpec spec;
    spec.name = "test.backend";
    spec.codename = "PIXEL";
    spec.description = "Test configured backend";
    spec.command_id = "true";
    spec.input_roots = {root};
    spec.output_root = root;
    spec.input_flag.clear();
    spec.output_flag.clear();
    moli::workers::CommandWorker worker(runner, spec);
    const auto no_artifact = worker.execute(context, {
        {"input_path", input.string()}, {"output_path", (root / "not-created.bin").string()}
    });
    assert(!no_artifact.success); // exit 0 is not accepted without a real output artifact.

    fs::remove_all(root);
    return 0;
}
