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

    moli::engine::JobRequest job{"media-test", "probe and render", moli::engine::Payload::object()};
    moli::engine::Step probe_step{"probe", "LENS", moli::engine::Payload::object(), 1};
    const moli::engine::StepOutputs prior;
    const moli::engine::ToolContext context{job, probe_step, prior, {}};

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

    const auto outside = root.parent_path() / "outside.mp4";
    const auto denied = lens.execute(context, {{"input_path", outside.string()}});
    assert(!denied.success);

    fs::remove_all(root);
    return 0;
}
