#include "moli/media/orbit_worker.hpp"

#include <algorithm>
#include <cmath>
#include <locale>
#include <stdexcept>
#include <system_error>

namespace moli::media {
namespace fs = std::filesystem;
namespace {
bool within(const fs::path& path, const fs::path& root) {
    const auto relative = path.lexically_relative(root);
    return relative.empty() ? path == root : !relative.is_absolute() && *relative.begin() != "..";
}
fs::path canonical_root(const fs::path& path) {
    if (path.empty() || !path.is_absolute())
        throw std::invalid_argument("ORBIT input roots must be absolute paths");
    std::error_code ec;
    const auto result = fs::canonical(path, ec);
    if (ec || !fs::is_directory(result, ec) || ec)
        throw std::invalid_argument("ORBIT input root must be an existing directory");
    return result;
}
bool resolve_clip_path(const engine::Payload& clip, const std::vector<fs::path>& roots,
                       fs::path& result, std::string& error) {
    if (!clip.is_object() || !clip.contains("input_path") || !clip["input_path"].is_string()) {
        error = "Each clip requires an input_path string";
        return false;
    }
    const fs::path requested(clip["input_path"].get<std::string>());
    if (!requested.is_absolute()) {
        error = "Clip input_path must be absolute";
        return false;
    }
    std::error_code ec;
    result = fs::canonical(requested, ec);
    if (ec || !fs::is_regular_file(result, ec) || ec) {
        error = "A clip source is unavailable or is not a regular file";
        return false;
    }
    if (std::none_of(roots.begin(), roots.end(), [&](const fs::path& root) { return within(result, root); })) {
        error = "A clip source is outside the configured input roots";
        return false;
    }
    return true;
}
bool probe_clip(process::Runner& runner, const TimelineConfig& config, const fs::path& path,
                engine::Payload& metadata, std::string& error, std::stop_token stop) {
    process::Request request;
    request.executable_id = config.ffprobe_command_id;
    request.arguments = {"-v", "error", "-show_streams", "-show_format", "-of", "json", path.string()};
    request.timeout = config.timeout;
    request.output_limit_bytes = 1024U * 1024U;
    const auto result = runner.run(request, stop);
    if (!result.launched || result.exit_code != 0 || result.timed_out || result.cancelled) {
        error = result.error.empty() ? "Unable to inspect a timeline clip" : result.error;
        return false;
    }
    try {
        metadata = engine::Payload::parse(result.output);
        if (!metadata.is_object() || !metadata.contains("streams") || !metadata["streams"].is_array()) {
            error = "ffprobe returned invalid metadata for a timeline clip";
            return false;
        }
    } catch (const std::exception& exception) {
        error = std::string("Unable to parse clip metadata: ") + exception.what();
        return false;
    }
    return true;
}
bool video_stream(const engine::Payload& metadata) {
    for (const auto& stream : metadata["streams"])
        if (stream.is_object() && stream.value("codec_type", std::string{}) == "video") return true;
    return false;
}
bool audio_stream(const engine::Payload& metadata) {
    for (const auto& stream : metadata["streams"])
        if (stream.is_object() && stream.value("codec_type", std::string{}) == "audio") return true;
    return false;
}
double duration_of(const engine::Payload& metadata) {
    if (!metadata.contains("format") || !metadata["format"].is_object() ||
        !metadata["format"].contains("duration")) return 0.0;
    try {
        const auto& d = metadata["format"]["duration"];
        if (d.is_string()) return std::stod(d.get<std::string>());
        if (d.is_number()) return d.get<double>();
    } catch (...) {}
    return 0.0;
}
engine::Payload rational_time(double seconds, double rate) {
    return {{"OTIO_SCHEMA", "RationalTime.1"}, {"value", seconds * rate}, {"rate", rate}};
}
engine::Payload time_range(double start, double duration, double rate) {
    return {{"OTIO_SCHEMA", "TimeRange.1"},
            {"start_time", rational_time(start, rate)},
            {"duration", rational_time(duration, rate)}};
}
}

OrbitWorker::OrbitWorker(process::Runner runner, TimelineConfig config)
    : runner_(std::move(runner)), config_(std::move(config)) {
    if (config_.ffprobe_command_id.empty() || config_.timeout.count() <= 0 ||
        !std::isfinite(config_.frame_rate) || config_.frame_rate <= 0.0 ||
        config_.frame_rate > 240.0 || config_.maximum_clips == 0 || config_.maximum_clips > 128 ||
        config_.input_roots.empty())
        throw std::invalid_argument("Invalid ORBIT timeline configuration");
    for (const auto& root : config_.input_roots) input_roots_.push_back(canonical_root(root));
}
std::string OrbitWorker::name() const { return "timeline.project.build"; }
std::string OrbitWorker::codename() const { return "ORBIT"; }
std::string OrbitWorker::description() const {
    return "Validate source clips and build an OpenTimelineIO-compatible video timeline";
}
engine::Payload OrbitWorker::input_schema() const {
    engine::Payload schema = engine::Payload::object();
    schema["type"] = "object";
    schema["required"] = engine::Payload::array({"name", "clips"});
    schema["properties"] = engine::Payload::object();
    schema["properties"]["name"] = {{"type", "string"}, {"minLength", 1}};
    schema["properties"]["clips"] = {
        {"type", "array"}, {"minItems", 1}, {"maxItems", config_.maximum_clips},
        {"items", {{"type", "object"}, {"required", {"input_path", "start_seconds", "duration_seconds"}}}}
    };
    engine::Payload audio_track_schema = engine::Payload::object();
    audio_track_schema["type"] = "object";
    audio_track_schema["required"] = engine::Payload::array(
        {"input_path", "start_seconds", "duration_seconds", "timeline_start_seconds"});
    audio_track_schema["properties"] = engine::Payload::object();
    audio_track_schema["properties"]["input_path"] = {{"type", "string"}, {"format", "absolute-path"}};
    audio_track_schema["properties"]["start_seconds"] = {{"type", "number"}, {"minimum", 0}};
    audio_track_schema["properties"]["duration_seconds"] = {{"type", "number"}, {"exclusiveMinimum", 0}, {"maximum", 86400}};
    audio_track_schema["properties"]["timeline_start_seconds"] = {{"type", "number"}, {"minimum", 0}};
    schema["properties"]["audio_tracks"] = {
        {"type", "array"}, {"maxItems", 32}, {"items", std::move(audio_track_schema)}
    };
    return schema;
}
engine::ToolResult OrbitWorker::execute(const engine::ToolContext& context, const engine::Payload& inputs) {
    if (!inputs.is_object() || !inputs.contains("name") || !inputs["name"].is_string() ||
        inputs["name"].get<std::string>().empty() || !inputs.contains("clips") ||
        !inputs["clips"].is_array() || inputs["clips"].empty() ||
        inputs["clips"].size() > config_.maximum_clips)
        return engine::ToolResult::fail("Timeline requires a non-empty name and a bounded clips array");

    engine::Payload track_children = engine::Payload::array();
    engine::Payload normalized_clips = engine::Payload::array();
    double timeline_cursor = 0.0;
    std::size_t index = 0;
    for (const auto& clip : inputs["clips"]) {
        if (context.cancellation.stop_requested())
            return engine::ToolResult::fail("Timeline construction cancelled");
        fs::path path;
        std::string error;
        if (!resolve_clip_path(clip, input_roots_, path, error)) return engine::ToolResult::fail(error);
        if (!clip.contains("start_seconds") || !clip["start_seconds"].is_number() ||
            !clip.contains("duration_seconds") || !clip["duration_seconds"].is_number())
            return engine::ToolResult::fail("Each clip requires numeric start_seconds and duration_seconds");
        const double source_start = clip["start_seconds"].get<double>();
        const double clip_duration = clip["duration_seconds"].get<double>();
        if (!std::isfinite(source_start) || !std::isfinite(clip_duration) ||
            source_start < 0.0 || clip_duration <= 0.0 || clip_duration > 86400.0)
            return engine::ToolResult::fail("Clip source range is outside supported bounds");

        engine::Payload metadata;
        if (!probe_clip(runner_, config_, path, metadata, error, context.cancellation))
            return engine::ToolResult::fail(error);
        if (!video_stream(metadata)) return engine::ToolResult::fail("ORBIT currently accepts video clips only");
        const double source_duration = duration_of(metadata);
        if (!std::isfinite(source_duration) || source_duration <= 0.0 ||
            source_start + clip_duration > source_duration + (1.0 / config_.frame_rate))
            return engine::ToolResult::fail("Clip source range exceeds the probed media duration");

        engine::Payload external_reference{
            {"OTIO_SCHEMA", "ExternalReference.1"},
            {"target_url", path.string()},
            {"available_range", time_range(0.0, source_duration, config_.frame_rate)},
            {"metadata", engine::Payload::object()}
        };
        engine::Payload clip_node{
            {"OTIO_SCHEMA", "Clip.2"},
            {"name", path.stem().string()},
            {"media_reference", std::move(external_reference)},
            {"source_range", time_range(source_start, clip_duration, config_.frame_rate)},
            {"effects", engine::Payload::array()},
            {"markers", engine::Payload::array()},
            {"enabled", true},
            {"metadata", engine::Payload::object()}
        };
        track_children.push_back(std::move(clip_node));
        normalized_clips.push_back({
            {"index", index++}, {"input_path", path.string()},
            {"start_seconds", source_start}, {"duration_seconds", clip_duration},
            {"timeline_start_seconds", timeline_cursor}
        });
        timeline_cursor += clip_duration;
    }

    engine::Payload audio_children = engine::Payload::array();
    engine::Payload normalized_audio = engine::Payload::array();
    double audio_cursor = 0.0;
    double timeline_duration = timeline_cursor;
    if (inputs.contains("audio_tracks")) {
        if (!inputs["audio_tracks"].is_array() || inputs["audio_tracks"].size() > 32)
            return engine::ToolResult::fail("audio_tracks must be an array containing at most 32 entries");
        std::size_t audio_index = 0;
        for (const auto& audio : inputs["audio_tracks"]) {
            if (context.cancellation.stop_requested())
                return engine::ToolResult::fail("Timeline construction cancelled");
            fs::path path;
            std::string error;
            if (!resolve_clip_path(audio, input_roots_, path, error)) return engine::ToolResult::fail(error);
            if (!audio.contains("start_seconds") || !audio["start_seconds"].is_number() ||
                !audio.contains("duration_seconds") || !audio["duration_seconds"].is_number() ||
                !audio.contains("timeline_start_seconds") || !audio["timeline_start_seconds"].is_number())
                return engine::ToolResult::fail("Each audio track requires source start, duration and timeline start");
            const double source_start = audio["start_seconds"].get<double>();
            const double duration = audio["duration_seconds"].get<double>();
            const double timeline_start = audio["timeline_start_seconds"].get<double>();
            if (!std::isfinite(source_start) || !std::isfinite(duration) || !std::isfinite(timeline_start) ||
                source_start < 0.0 || duration <= 0.0 || duration > 86400.0 || timeline_start < 0.0 ||
                timeline_start + duration > 86400.0)
                return engine::ToolResult::fail("Audio source range or timeline placement is outside supported bounds");
            if (timeline_start + (1.0 / config_.frame_rate) < audio_cursor)
                return engine::ToolResult::fail("Audio clips must be ordered and may not overlap on the same lane");
            engine::Payload metadata;
            if (!probe_clip(runner_, config_, path, metadata, error, context.cancellation))
                return engine::ToolResult::fail(error);
            const double source_duration = duration_of(metadata);
            if (!audio_stream(metadata) || !std::isfinite(source_duration) || source_duration <= 0.0 ||
                source_start + duration > source_duration + (1.0 / config_.frame_rate))
                return engine::ToolResult::fail("Audio source has no audio stream or exceeds its probed duration");

            if (timeline_start > audio_cursor + (1.0 / config_.frame_rate)) {
                audio_children.push_back({
                    {"OTIO_SCHEMA", "Gap.1"}, {"name", "Audio gap"},
                    {"source_range", time_range(0.0, timeline_start - audio_cursor, config_.frame_rate)},
                    {"effects", engine::Payload::array()}, {"markers", engine::Payload::array()},
                    {"enabled", true}, {"metadata", engine::Payload::object()}
                });
            }
            engine::Payload reference{
                {"OTIO_SCHEMA", "ExternalReference.1"}, {"target_url", path.string()},
                {"available_range", time_range(0.0, source_duration, config_.frame_rate)},
                {"metadata", engine::Payload::object()}
            };
            audio_children.push_back({
                {"OTIO_SCHEMA", "Clip.2"}, {"name", path.stem().string()},
                {"media_reference", std::move(reference)},
                {"source_range", time_range(source_start, duration, config_.frame_rate)},
                {"effects", engine::Payload::array()}, {"markers", engine::Payload::array()},
                {"enabled", true}, {"metadata", engine::Payload::object()}
            });
            normalized_audio.push_back({
                {"index", audio_index++}, {"input_path", path.string()},
                {"start_seconds", source_start}, {"duration_seconds", duration},
                {"timeline_start_seconds", timeline_start}
            });
            audio_cursor = timeline_start + duration;
            timeline_duration = std::max(timeline_duration, audio_cursor);
        }
    }

    engine::Payload video_track{
        {"OTIO_SCHEMA", "Track.1"}, {"name", "Video 1"}, {"kind", "Video"},
        {"children", std::move(track_children)}, {"effects", engine::Payload::array()},
        {"markers", engine::Payload::array()}, {"metadata", engine::Payload::object()}
    };
    engine::Payload track_list = engine::Payload::array({std::move(video_track)});
    if (!normalized_audio.empty()) {
        track_list.push_back({
            {"OTIO_SCHEMA", "Track.1"}, {"name", "Audio 1"}, {"kind", "Audio"},
            {"children", std::move(audio_children)}, {"effects", engine::Payload::array()},
            {"markers", engine::Payload::array()}, {"metadata", engine::Payload::object()}
        });
    }
    engine::Payload tracks{
        {"OTIO_SCHEMA", "Stack.1"}, {"name", "Tracks"},
        {"children", std::move(track_list)},
        {"effects", engine::Payload::array()}, {"markers", engine::Payload::array()},
        {"metadata", engine::Payload::object()}
    };
    engine::Payload timeline{
        {"OTIO_SCHEMA", "Timeline.1"}, {"name", inputs["name"]},
        {"global_start_time", nullptr}, {"tracks", std::move(tracks)},
        {"metadata", {{"moli", {{"format", "otio-json"}, {"version", 1},
                                 {"frame_rate", config_.frame_rate}}}}}
    };
    return engine::ToolResult::ok({
        {"worker", "ORBIT"}, {"timeline_name", inputs["name"]},
        {"frame_rate", config_.frame_rate}, {"duration_seconds", timeline_duration},
        {"clip_count", normalized_clips.size()}, {"clips", std::move(normalized_clips)},
        {"audio_clip_count", normalized_audio.size()}, {"audio_clips", std::move(normalized_audio)},
        {"otio_document", std::move(timeline)}, {"validated", true}
    });
}

} // namespace moli::media
