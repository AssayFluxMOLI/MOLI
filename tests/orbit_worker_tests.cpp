#include "moli/media/orbit_worker.hpp"

#include <cassert>
#include <chrono>
#include <filesystem>
#include <string>
#include <stdexcept>
#include <unistd.h>

using namespace std::chrono_literals;
namespace fs = std::filesystem;

int main() {
    const auto root = fs::temp_directory_path() / ("moli-orbit-" + std::to_string(::getpid()));
    fs::create_directories(root);
    const auto source = root / "source.mp4";
    const auto audio_source = root / "source.wav";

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
        "-f", "lavfi", "-i", "testsrc=size=128x72:rate=12", "-t", "2",
        "-c:v", "mpeg4", source.string()};
    const auto generated = runner.run(fixture);
    assert(generated.launched && generated.exit_code == 0);

    moli::process::Request audio_fixture;
    audio_fixture.executable_id = "ffmpeg";
    audio_fixture.timeout = 60s;
    audio_fixture.arguments = {"-hide_banner", "-nostdin", "-v", "error", "-y",
        "-f", "lavfi", "-i", "sine=frequency=440:sample_rate=48000", "-t", "2",
        "-c:a", "pcm_s16le", audio_source.string()};
    const auto generated_audio = runner.run(audio_fixture);
    assert(generated_audio.launched && generated_audio.exit_code == 0);

    moli::media::TimelineConfig config;
    config.input_roots = {root};
    config.frame_rate = 24.0;
    config.timeout = 60s;
    moli::media::OrbitWorker orbit(runner, config);
    moli::engine::JobRequest job{"orbit-test", "build a two-clip timeline", moli::engine::Payload::object()};
    moli::engine::Step step{"timeline", "ORBIT", moli::engine::Payload::object(), 1};
    const moli::engine::StepOutputs prior;
    const moli::engine::ToolContext context{job, step, prior, {}};

    const auto built = orbit.execute(context, {
        {"name", "Two clip edit"},
        {"clips", moli::engine::Payload::array({
            {{"input_path", source.string()}, {"start_seconds", 0.0}, {"duration_seconds", 0.5}},
            {{"input_path", source.string()}, {"start_seconds", 0.75}, {"duration_seconds", 0.5}}
        })},
        {"audio_tracks", moli::engine::Payload::array({
            {{"input_path", audio_source.string()}, {"start_seconds", 0.25},
             {"duration_seconds", 0.5}, {"timeline_start_seconds", 0.25}}
        })}
    });
    assert(built.success);
    assert(built.outputs.at("worker") == "ORBIT");
    assert(built.outputs.at("clip_count") == 2);
    assert(built.outputs.at("duration_seconds").get<double>() == 1.0);
    const auto& document = built.outputs.at("otio_document");
    assert(document.at("OTIO_SCHEMA") == "Timeline.1");
    assert(document.at("tracks").at("children").size() == 2);
    assert(document.at("tracks").at("children").at(0).at("children").size() == 2);
    assert(document.at("tracks").at("children").at(0).at("children").at(1)
        .at("source_range").at("start_time").at("value").get<double>() == 18.0);
    const auto& audio_track = document.at("tracks").at("children").at(1);
    assert(audio_track.at("kind") == "Audio");
    assert(audio_track.at("children").size() == 2);
    assert(audio_track.at("children").at(0).at("OTIO_SCHEMA") == "Gap.1");
    assert(audio_track.at("children").at(1).at("OTIO_SCHEMA") == "Clip.2");
    assert(built.outputs.at("audio_clip_count") == 1);

    const auto overlapping_audio = orbit.execute(context, {
        {"name", "Overlapping audio lane"},
        {"clips", moli::engine::Payload::array({
            {{"input_path", source.string()}, {"start_seconds", 0.0}, {"duration_seconds", 0.5}}
        })},
        {"audio_tracks", moli::engine::Payload::array({
            {{"input_path", audio_source.string()}, {"start_seconds", 0.0},
             {"duration_seconds", 0.75}, {"timeline_start_seconds", 0.0}},
            {{"input_path", audio_source.string()}, {"start_seconds", 0.0},
             {"duration_seconds", 0.5}, {"timeline_start_seconds", 0.5}}
        })}
    });
    assert(!overlapping_audio.success);

    const auto invalid = orbit.execute(context, {
        {"name", "Invalid range"},
        {"clips", moli::engine::Payload::array({
            {{"input_path", source.string()}, {"start_seconds", 1.9}, {"duration_seconds", 1.0}}
        })}
    });
    assert(!invalid.success);

    bool rejected_oversized_timeline = false;
    try {
        auto invalid_config = config;
        invalid_config.maximum_clips = 129;
        moli::media::OrbitWorker invalid_orbit(runner, invalid_config);
    } catch (const std::invalid_argument&) {
        rejected_oversized_timeline = true;
    }
    assert(rejected_oversized_timeline);

    fs::remove_all(root);
    return 0;
}
