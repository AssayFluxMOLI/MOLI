#include "moli/media/ffmpeg_workers.hpp"
#include "moli/media/orbit_worker.hpp"

#include <cassert>
#include <chrono>
#include <filesystem>
#include <string>
#include <unistd.h>

using namespace std::chrono_literals;
namespace fs = std::filesystem;

int main() {
    const auto root = fs::temp_directory_path() /
        ("moli-ffmpeg-worker-" + std::to_string(::getpid()));
    fs::create_directories(root);
    const auto source = root / "source.mp4";
    const auto output = root / "rendered.mp4";
    const auto timeline_output = root / "timeline-rendered.mp4";
    const auto mixed_audio = root / "mixed-audio.m4a";
    const auto final_output = root / "final-with-audio.mp4";

    moli::process::Policy policy;
    policy.executables = {{"ffmpeg", "/usr/bin/ffmpeg"}, {"ffprobe", "/usr/bin/ffprobe"}};
    policy.default_timeout = 60s;
    policy.maximum_timeout = 120s;
    policy.maximum_output_bytes = 2U * 1024U * 1024U;
    policy.maximum_argument_bytes = 64U * 1024U;
    moli::process::Runner runner(policy);

    moli::process::Request fixture;
    fixture.executable_id = "ffmpeg";
    fixture.timeout = 60s;
    fixture.arguments = {"-hide_banner", "-nostdin", "-v", "error", "-y",
        "-f", "lavfi", "-i", "testsrc=size=128x72:rate=12",
        "-f", "lavfi", "-i", "sine=frequency=1000:sample_rate=44100",
        "-t", "1", "-c:v", "mpeg4", "-c:a", "aac", "-shortest", source.string()};
    const auto generated = runner.run(fixture);
    assert(generated.launched && generated.exit_code == 0);

    moli::media::FfmpegConfig config;
    config.input_roots = {root};
    config.output_root = root;
    config.timeout = 60s;
    moli::media::LensWorker lens(runner, config);
    moli::media::ForgeWorker forge(runner, config);
    moli::media::WaveWorker wave(runner, config);

    moli::engine::JobRequest job{"media-test", "probe and render", moli::engine::Payload::object()};
    moli::engine::Step probe_step{"probe", "LENS", moli::engine::Payload::object(), 1};
    const moli::engine::StepOutputs prior;
    const moli::engine::ToolContext context{job, probe_step, prior, {}};

    // A dangling symlink must not be treated as a free output filename.
    const auto escaped_output = root / "dangling-output.mp4";
    std::error_code symlink_error;
    fs::create_symlink(root.parent_path() / "outside-target.mp4",
                       escaped_output, symlink_error);
    assert(!symlink_error);
    const auto symlink_denied = forge.execute(context, {
        {"input_path", source.string()}, {"output_path", escaped_output.string()},
        {"start_seconds", 0.0}, {"duration_seconds", 0.2}
    });
    assert(!symlink_denied.success);
    fs::remove(escaped_output);

    const auto escaped_audio = root / "dangling-audio.m4a";
    fs::create_symlink(root.parent_path() / "outside-target.m4a",
                       escaped_audio, symlink_error);
    assert(!symlink_error);
    const auto audio_symlink_denied = wave.execute(context, {
        {"output_path", escaped_audio.string()},
        {"tracks", moli::engine::Payload::array({
            {{"input_path", source.string()}, {"start_seconds", 0.0}, {"duration_seconds", 0.2}}
        })}
    });
    assert(!audio_symlink_denied.success);
    fs::remove(escaped_audio);

    const auto probed = lens.execute(context, {{"input_path", source.string()}});
    assert(probed.success);
    assert(probed.outputs.at("worker") == "LENS");
    assert(probed.outputs.at("stream_count").get<std::size_t>() >= 1);
    assert(probed.outputs.at("duration_seconds").get<double>() > 0.0);

    moli::engine::Step render_step{"render", "FORGE", moli::engine::Payload::object(), 1};
    const moli::engine::ToolContext render_context{job, render_step, prior, {}};
    const auto rendered = forge.execute(render_context, {
        {"input_path", source.string()}, {"output_path", output.string()},
        {"start_seconds", 0.1}, {"duration_seconds", 0.5}
    });
    assert(rendered.success);
    assert(rendered.outputs.at("worker") == "FORGE");
    assert(rendered.outputs.at("validated") == true);
    assert(fs::is_regular_file(output));
    assert(fs::file_size(output) > 0);

    moli::media::TimelineConfig timeline_config;
    timeline_config.input_roots = {root};
    timeline_config.timeout = 60s;
    moli::media::OrbitWorker orbit(runner, timeline_config);
    const auto timeline_result = orbit.execute(context, {
        {"name", "two sequential cuts"},
        {"clips", moli::engine::Payload::array({
            {{"input_path", source.string()}, {"start_seconds", 0.0}, {"duration_seconds", 0.25}},
            {{"input_path", source.string()}, {"start_seconds", 0.5}, {"duration_seconds", 0.25}}
        })}
    });
    assert(timeline_result.success);
    const moli::engine::ToolContext timeline_render_context{
        job, render_step, prior, {}, &timeline_result.outputs, "timeline"};
    const auto timeline_rendered = forge.execute(timeline_render_context, {
        {"output_path", timeline_output.string()}
    });
    assert(timeline_rendered.success);
    assert(timeline_rendered.outputs.at("clip_count") == 2);
    assert(timeline_rendered.outputs.at("validated") == true);
    assert(fs::is_regular_file(timeline_output) && fs::file_size(timeline_output) > 0);

    // Exercise ORBIT -> WAVE -> FORGE with cross-step output references.
    moli::engine::ToolRegistry registry;
    registry.add(std::make_shared<moli::media::OrbitWorker>(runner, timeline_config));
    registry.add(std::make_shared<moli::media::WaveWorker>(runner, config));
    registry.add(std::make_shared<moli::media::ForgeWorker>(runner, config));
    moli::engine::EngineOptions engine_options;
    engine_options.memory_probe = [] {
        return moli::memory::MemorySnapshot{
            8ULL * 1024ULL * 1024ULL * 1024ULL,
            6ULL * 1024ULL * 1024ULL * 1024ULL,
            256ULL * 1024ULL * 1024ULL, true};
    };
    moli::engine::Engine engine(registry, {}, engine_options);
    moli::engine::JobRequest pipeline_job{
        "orbit-wave-forge-pipeline", "build a two-clip video with a mixed audio bed", moli::engine::Payload::object()};
    moli::engine::JobPlan pipeline_plan{{
        {"timeline", "ORBIT", {
            {"name", "engine integration timeline"},
            {"clips", moli::engine::Payload::array({
                {{"input_path", source.string()}, {"start_seconds", 0.0}, {"duration_seconds", 0.2}},
                {{"input_path", source.string()}, {"start_seconds", 0.4}, {"duration_seconds", 0.2}}
            })}
        }, 1},
        {"audio", "WAVE", {
            {"output_path", mixed_audio.string()},
            {"tracks", moli::engine::Payload::array({
                {{"input_path", source.string()}, {"start_seconds", 0.0}, {"duration_seconds", 0.4}, {"gain_db", -3.0}},
                {{"input_path", source.string()}, {"start_seconds", 0.2}, {"duration_seconds", 0.4}, {"gain_db", -6.0}, {"delay_ms", 50}}
            })}
        }, 1},
        {"render", "FORGE", {
            {"output_path", final_output.string()},
            {"timeline_step_id", "timeline"},
            {"audio_mix_step_id", "audio"}
        }, 1}
    }};
    const auto pipeline = engine.run(pipeline_job, pipeline_plan);
    assert(pipeline.success);
    assert(pipeline.steps.size() == 3);
    assert(pipeline.outputs.at("timeline").at("worker") == "ORBIT");
    assert(pipeline.outputs.at("audio").at("worker") == "WAVE");
    assert(pipeline.outputs.at("render").at("worker") == "FORGE");
    assert(pipeline.outputs.at("render").at("clip_count") == 2);
    assert(fs::is_regular_file(mixed_audio) && fs::file_size(mixed_audio) > 0);
    assert(fs::is_regular_file(final_output) && fs::file_size(final_output) > 0);

    const auto outside = root.parent_path() / "outside.mp4";
    const auto denied = lens.execute(context, {{"input_path", outside.string()}});
    assert(!denied.success);

    fs::remove_all(root);
    return 0;
}
