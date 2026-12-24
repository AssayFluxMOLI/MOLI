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

    const auto dangling_link = root / "linked.srt";
    std::error_code link_error;
    fs::create_symlink(root / "outside-target.srt", dangling_link, link_error);
    assert(!link_error);
    const auto symlink_denied = scribe.execute(context, {
        {"output_name", "linked.srt"},
        {"segments", moli::engine::Payload::array({
            {{"start_seconds", 0.0}, {"end_seconds", 1.0}, {"text", "No overwrite"}}
        })}
    });
    assert(!symlink_denied.success);
    assert(!fs::exists(root / "outside-target.srt"));
    fs::remove(dangling_link);

    const auto invalid_timing = scribe.execute(context, {
        {"output_name", "invalid.srt"},
        {"segments", moli::engine::Payload::array({
            {{"start_seconds", 2.0}, {"end_seconds", 1.0}, {"text", "Invalid"}}
        })}
    });
    assert(!invalid_timing.success);

    moli::process::Policy policy;
    policy.executables = {{"true", "/usr/bin/true"}, {"cp", "/usr/bin/cp"}};
    moli::process::Runner runner(policy);
    moli::workers::CommandWorkerSpec spec;
    spec.name = "test.backend";
    spec.codename = "PIXEL";
    spec.description = "Test configured backend";
    spec.command_id = "cp";
    spec.input_roots = {root};
    spec.output_root = root;
    spec.input_flag.clear();
    spec.output_flag.clear();
    moli::workers::CommandWorker copy_worker(runner, spec);
    const auto copied = copy_worker.execute(context, {
        {"input_path", input.string()}, {"output_path", (root / "copied.wav").string()}
    });
    assert(copied.success);
    assert(copied.outputs.at("worker") == "PIXEL");
    assert(fs::file_size(root / "copied.wav") == fs::file_size(input));

    auto capped_spec = spec;
    capped_spec.codename = "PIXEL-CAPPED";
    capped_spec.maximum_output_bytes = 3;
    moli::workers::CommandWorker capped_worker(runner, capped_spec);
    const auto capped = capped_worker.execute(context, {
        {"input_path", input.string()}, {"output_path", (root / "capped.wav").string()}
    });
    assert(!capped.success);
    assert(!fs::exists(root / "capped.wav"));
    const auto overwrite_denied = copy_worker.execute(context, {
        {"input_path", input.string()}, {"output_path", (root / "copied.wav").string()}
    });
    assert(!overwrite_denied.success);

    const auto invalid_options = copy_worker.execute(context, {
        {"input_path", input.string()},
        {"output_path", (root / "invalid-options.wav").string()},
        {"options", {{"not_allowlisted", "value"}}}
    });
    assert(!invalid_options.success);
    for (const auto& entry : fs::directory_iterator(root))
        assert(entry.path().filename().string().rfind(".moli-stage-", 0) != 0);

    moli::workers::BuiltinWorkerConfig builtin;
    builtin.ffmpeg.input_roots = {root};
    builtin.ffmpeg.output_root = root;
    builtin.timeline.input_roots = {root};
    builtin.scribe_output_root = root;
    auto configure = [&](moli::workers::CommandWorkerSpec& backend,
                         const std::string& codename) {
        backend.name = "test." + codename;
        backend.codename = codename;
        backend.description = "test backend";
        backend.command_id = "cp";
        backend.input_flag.clear();
        backend.output_flag.clear();
        backend.input_roots = {root};
        backend.output_root = root;
    };
    configure(builtin.pixel, "PIXEL");
    configure(builtin.vox, "VOX");
    configure(builtin.vision, "VISION");
    configure(builtin.track, "TRACK");
    configure(builtin.flow, "FLOW");
    configure(builtin.upscale, "UPSCALE");
    configure(builtin.chroma, "CHROMA");
    configure(builtin.denoise, "DENOISE");
    moli::engine::ToolRegistry registry;
    moli::workers::register_builtin_workers(registry, runner, builtin);
    for (const auto* codename : {"ORBIT", "LENS", "WAVE", "FORGE", "PIXEL", "VOX",
                                 "SCRIBE", "VISION", "TRACK", "FLOW", "UPSCALE",
                                 "CHROMA", "DENOISE"})
        assert(registry.contains(codename));
    assert(registry.describe().size() == 13);

    // Exercise every command-backed role through the registry, not just its
    // registration metadata. The copy executable is a deterministic backend
    // fixture: each adapter must constrain paths, launch, and publish output.
    for (const auto* codename : {"PIXEL", "VOX", "VISION", "TRACK", "FLOW",
                                 "UPSCALE", "CHROMA", "DENOISE"}) {
        const auto output = root / (std::string("adapter-") + codename + ".bin");
        const auto worker = registry.find(codename);
        assert(worker);
        const auto executed = worker->execute(context, {
            {"input_path", input.string()}, {"output_path", output.string()}
        });
        assert(executed.success);
        assert(executed.outputs.at("worker") == codename);
        assert(fs::is_regular_file(output));
        assert(fs::file_size(output) == fs::file_size(input));
    }

    fs::remove_all(root);
    return 0;
}
