#include "moli/media/ffmpeg_workers.hpp"
#include "moli/media/orbit_worker.hpp"

#include <algorithm>
#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <cmath>
#include <iomanip>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <system_error>
#include <sys/stat.h>
#include <unistd.h>

namespace moli::media {
namespace fs = std::filesystem;
namespace {
bool is_within(const fs::path& candidate, const fs::path& root) {
    const auto relative = candidate.lexically_relative(root);
    if (relative.empty()) return candidate == root;
    return !relative.is_absolute() && *relative.begin() != "..";
}

fs::path canonical_directory(const fs::path& path, const char* label) {
    if (path.empty() || !path.is_absolute())
        throw std::invalid_argument(std::string(label) + " must be an absolute path");
    std::error_code ec;
    const auto canonical = fs::canonical(path, ec);
    if (ec || !fs::is_directory(canonical, ec) || ec)
        throw std::invalid_argument(std::string(label) + " must be an existing directory");
    return canonical;
}

bool resolve_input(const engine::Payload& inputs,
                   const std::vector<fs::path>& roots,
                   fs::path& resolved,
                   std::string& error) {
    if (!inputs.is_object() || !inputs.contains("input_path") ||
        !inputs["input_path"].is_string()) {
        error = "input_path must be a string";
        return false;
    }
    const fs::path requested(inputs["input_path"].get<std::string>());
    if (!requested.is_absolute()) {
        error = "input_path must be absolute";
        return false;
    }
    std::error_code ec;
    resolved = fs::canonical(requested, ec);
    if (ec || !fs::is_regular_file(resolved, ec) || ec) {
        error = "Input media file does not exist or is not a regular file";
        return false;
    }
    if (std::none_of(roots.begin(), roots.end(), [&](const fs::path& root) {
            return is_within(resolved, root);
        })) {
        error = "Input media path is outside the configured media roots";
        return false;
    }
    return true;
}

bool resolve_output(const engine::Payload& inputs, const fs::path& root,
                    fs::path& resolved, std::string& error, const std::string& extension = ".mp4") {
    if (!inputs.is_object() || !inputs.contains("output_path") ||
        !inputs["output_path"].is_string()) {
        error = "output_path must be a string";
        return false;
    }
    const fs::path requested(inputs["output_path"].get<std::string>());
    if (!requested.is_absolute() || requested.filename().empty() ||
        requested.extension() != extension) {
        error = "output_path must be an absolute file path with extension " + extension;
        return false;
    }
    std::error_code ec;
    const auto parent = fs::canonical(requested.parent_path(), ec);
    if (ec || !fs::is_directory(parent, ec) || ec || !is_within(parent, root)) {
        error = "Output directory is outside the configured output root or unavailable";
        return false;
    }
    resolved = parent / requested.filename();
    // symlink_status inspects the directory entry itself instead of following
    // it. In particular, fs::exists() follows links and reports a dangling
    // symlink as absent, allowing an output path to escape the output root.
    const auto entry_status = fs::symlink_status(resolved, ec);
    if (ec && ec != std::errc::no_such_file_or_directory) {
        error = "Output file cannot be inspected safely";
        return false;
    }
    if (!ec && entry_status.type() != fs::file_type::not_found) {
        error = "Output file already exists";
        return false;
    }
    return true;
}

bool probe_media(process::Runner& runner, const FfmpegConfig& config,
                const fs::path& input, engine::Payload& metadata,
                std::string& error, std::stop_token cancellation) {
    process::Request request;
    request.executable_id = config.ffprobe_command_id;
    request.arguments = {"-v", "error", "-show_streams", "-show_format", "-of", "json", input.string()};
    request.timeout = config.timeout;
    request.output_limit_bytes = 1024U * 1024U;
    const auto result = runner.run(request, cancellation);
    if (!result.launched || result.exit_code != 0 || result.timed_out || result.cancelled) {
        error = result.error.empty() ? "ffprobe failed" : result.error;
        if (!result.output.empty()) error += ": " + result.output;
        return false;
    }
    try {
        metadata = engine::Payload::parse(result.output);
        if (!metadata.is_object() || !metadata.contains("streams") || !metadata["streams"].is_array()) {
            error = "ffprobe returned an invalid media metadata document";
            return false;
        }
    } catch (const std::exception& exception) {
        error = std::string("Unable to parse ffprobe metadata: ") + exception.what();
        return false;
    }
    return true;
}

bool has_audio_stream(const engine::Payload& metadata) {
    for (const auto& stream : metadata["streams"])
        if (stream.is_object() && stream.value("codec_type", std::string{}) == "audio") return true;
    return false;
}

bool has_video_stream(const engine::Payload& metadata) {
    for (const auto& stream : metadata["streams"])
        if (stream.is_object() && stream.value("codec_type", std::string{}) == "video") return true;
    return false;
}

double media_duration(const engine::Payload& metadata) {
    if (!metadata.contains("format") || !metadata["format"].is_object() ||
        !metadata["format"].contains("duration")) return 0.0;
    try {
        const auto& value = metadata["format"]["duration"];
        if (value.is_string()) return std::stod(value.get<std::string>());
        if (value.is_number()) return value.get<double>();
    } catch (...) {}
    return 0.0;
}

std::string decimal(double value) {
    std::ostringstream stream;
    stream.imbue(std::locale::classic());
    stream << std::fixed << std::setprecision(3) << value;
    return stream.str();
}

void initialize_roots(const FfmpegConfig& config,
                      std::vector<fs::path>& inputs, fs::path& output) {
    if (config.ffmpeg_command_id.empty() || config.ffprobe_command_id.empty() ||
        config.timeout.count() <= 0 || config.input_roots.empty())
        throw std::invalid_argument("Invalid FFmpeg worker configuration");
    output = canonical_directory(config.output_root, "output_root");
    for (const auto& root : config.input_roots)
        inputs.push_back(canonical_directory(root, "input_root"));
}
}

LensWorker::LensWorker(process::Runner runner, FfmpegConfig config)
    : runner_(std::move(runner)), config_(std::move(config)) {
    initialize_roots(config_, input_roots_, output_root_);
}
std::string LensWorker::name() const { return "ffmpeg.media.probe"; }
std::string LensWorker::codename() const { return "LENS"; }
std::string LensWorker::description() const { return "Inspect media streams and container metadata with ffprobe"; }
engine::Payload LensWorker::input_schema() const {
    return {{"type", "object"}, {"required", {"input_path"}},
            {"properties", {{"input_path", {{"type", "string"}, {"format", "absolute-path"}}}}}};
}
engine::ToolResult LensWorker::execute(const engine::ToolContext& context, const engine::Payload& inputs) {
    fs::path input;
    std::string error;
    if (!resolve_input(inputs, input_roots_, input, error)) return engine::ToolResult::fail(error);
    engine::Payload metadata;
    if (!probe_media(runner_, config_, input, metadata, error, context.cancellation))
        return engine::ToolResult::fail(error);
    std::error_code ec;
    const auto bytes = fs::file_size(input, ec);
    if (ec) return engine::ToolResult::fail("Unable to read input media file size");
    return engine::ToolResult::ok({{"worker", "LENS"}, {"input_path", input.string()},
        {"size_bytes", bytes}, {"duration_seconds", media_duration(metadata)},
        {"stream_count", metadata["streams"].size()}, {"metadata", std::move(metadata)}});
}

ForgeWorker::ForgeWorker(process::Runner runner, FfmpegConfig config)
    : runner_(std::move(runner)), config_(std::move(config)) {
    initialize_roots(config_, input_roots_, output_root_);
}
std::string ForgeWorker::name() const { return "ffmpeg.media.render"; }
std::string ForgeWorker::codename() const { return "FORGE"; }
std::string ForgeWorker::description() const { return "Render a bounded MP4 trim and verify the resulting media artifact"; }
engine::Payload ForgeWorker::input_schema() const {
    engine::Payload schema = engine::Payload::object();
    schema["type"] = "object";
    schema["required"] = engine::Payload::array({"output_path"});
    schema["properties"] = engine::Payload::object();
    schema["properties"]["input_path"] = {{"type", "string"}, {"format", "absolute-path"}};
    schema["properties"]["output_path"] = {{"type", "string"}, {"format", "absolute-mp4-path"}};
    schema["properties"]["start_seconds"] = {{"type", "number"}, {"minimum", 0}};
    schema["properties"]["duration_seconds"] = {{"type", "number"}, {"exclusiveMinimum", 0}, {"maximum", 86400}};
    schema["properties"]["clips"] = {
        {"type", "array"}, {"minItems", 1}, {"maxItems", 128},
        {"items", {{"type", "object"}, {"required", {"input_path", "start_seconds", "duration_seconds"}}}}
    };
    schema["properties"]["timeline_step_id"] = {{"type", "string"}};
    schema["properties"]["audio_mix_step_id"] = {{"type", "string"}};
    schema["anyOf"] = engine::Payload::array({
        engine::Payload{{"required", {"input_path", "start_seconds", "duration_seconds"}}},
        engine::Payload{{"required", {"clips"}}},
        engine::Payload{{"required", {"timeline_step_id"}}}
    });
    return schema;
}
engine::ToolResult ForgeWorker::execute(const engine::ToolContext& context, const engine::Payload& inputs) {
    fs::path output;
    std::string error;
    if (!resolve_output(inputs, output_root_, output, error)) return engine::ToolResult::fail(error);

    struct SourceClip { fs::path path; double start; double duration; };
    std::vector<SourceClip> clips;
    const engine::Payload* clip_array = nullptr;
    if (inputs.contains("clips") && inputs["clips"].is_array()) clip_array = &inputs["clips"];
    if (!clip_array && inputs.contains("timeline_step_id") && inputs["timeline_step_id"].is_string()) {
        const auto it = context.prior_outputs.find(inputs["timeline_step_id"].get<std::string>());
        if (it != context.prior_outputs.end() && it->second.contains("clips") && it->second["clips"].is_array())
            clip_array = &it->second;
    }
    if (!clip_array && context.previous_output && context.previous_output->contains("clips") &&
        context.previous_output->at("clips").is_array()) clip_array = context.previous_output;
    if (clip_array) {
        const auto& list = clip_array->at("clips");
        if (list.empty() || list.size() > 128)
            return engine::ToolResult::fail("FORGE accepts between 1 and 128 timeline clips");
        for (const auto& item : list) {
            if (!item.is_object() || !item.contains("start_seconds") ||
                !item["start_seconds"].is_number() || !item.contains("duration_seconds") ||
                !item["duration_seconds"].is_number())
                return engine::ToolResult::fail("Each timeline clip requires numeric source start and duration");
            fs::path path;
            if (!resolve_input(item, input_roots_, path, error)) return engine::ToolResult::fail(error);
            const double clip_start = item["start_seconds"].get<double>();
            const double clip_duration = item["duration_seconds"].get<double>();
            if (!std::isfinite(clip_start) || !std::isfinite(clip_duration) ||
                clip_start < 0.0 || clip_duration <= 0.0 || clip_duration > 86400.0)
                return engine::ToolResult::fail("A timeline clip range is outside supported bounds");
            engine::Payload source_metadata;
            if (!probe_media(runner_, config_, path, source_metadata, error, context.cancellation))
                return engine::ToolResult::fail(error);
            if (!has_video_stream(source_metadata) ||
                media_duration(source_metadata) <= 0.0 ||
                clip_start + clip_duration > media_duration(source_metadata) + 0.05)
                return engine::ToolResult::fail("A timeline clip has no video or exceeds its source duration");
            clips.push_back({std::move(path), clip_start, clip_duration});
        }
    } else {
        fs::path input;
        if (!resolve_input(inputs, input_roots_, input, error)) return engine::ToolResult::fail(error);
        if (!inputs.contains("start_seconds") || !inputs["start_seconds"].is_number() ||
            !inputs.contains("duration_seconds") || !inputs["duration_seconds"].is_number())
            return engine::ToolResult::fail("start_seconds and duration_seconds must be numeric");
        const double start = inputs["start_seconds"].get<double>();
        const double duration = inputs["duration_seconds"].get<double>();
        if (!std::isfinite(start) || !std::isfinite(duration) || start < 0.0 ||
            duration <= 0.0 || duration > 86400.0)
            return engine::ToolResult::fail("Render range is outside the supported bounds");
        engine::Payload source_metadata;
        if (!probe_media(runner_, config_, input, source_metadata, error, context.cancellation))
            return engine::ToolResult::fail(error);
        if (!has_video_stream(source_metadata) || start + duration > media_duration(source_metadata) + 0.05)
            return engine::ToolResult::fail("Render range exceeds the source video duration");
        clips.push_back({std::move(input), start, duration});
    }

    // FFmpeg's concat demuxer uses its own quoting grammar. Reject characters
    // that could alter manifest parsing instead of attempting ambiguous escaping.
    std::ostringstream manifest;
    manifest.imbue(std::locale::classic());
    manifest << "ffconcat version 1.0\n";
    double requested_duration = 0.0;
    for (const auto& clip : clips) {
        const auto path = clip.path.string();
        if (path.find_first_of("'\\\\\r\n") != std::string::npos)
            return engine::ToolResult::fail("A clip path contains characters unsupported by the safe concat manifest");
        manifest << "file '" << path << "'\n"
                 << "inpoint " << decimal(clip.start) << "\n"
                 << "outpoint " << decimal(clip.start + clip.duration) << "\n";
        requested_duration += clip.duration;
    }

    std::string temporary_pattern = (output_root_ / "moli-concat-XXXXXX").string();
    std::vector<char> temporary_name(temporary_pattern.begin(), temporary_pattern.end());
    temporary_name.push_back('\0');
    const int manifest_fd = ::mkstemp(temporary_name.data());
    if (manifest_fd < 0)
        return engine::ToolResult::fail(std::string("Unable to create private concat manifest: ") + std::strerror(errno));
    const fs::path manifest_path(temporary_name.data());
    struct ManifestGuard {
        fs::path path;
        ~ManifestGuard() { std::error_code ignored; fs::remove(path, ignored); }
    } manifest_guard{manifest_path};
    (void)::fchmod(manifest_fd, 0600);
    const std::string manifest_text = manifest.str();
    std::size_t written = 0;
    while (written < manifest_text.size()) {
        const auto count = ::write(manifest_fd, manifest_text.data() + written, manifest_text.size() - written);
        if (count < 0 && errno == EINTR) continue;
        if (count <= 0) {
            const auto message = std::string("Unable to write concat manifest: ") + std::strerror(errno);
            ::close(manifest_fd);
            return engine::ToolResult::fail(message);
        }
        written += static_cast<std::size_t>(count);
    }
    if (::close(manifest_fd) != 0)
        return engine::ToolResult::fail("Unable to close concat manifest");

    process::Request render;
    render.executable_id = config_.ffmpeg_command_id;
    render.timeout = config_.timeout;
    render.output_limit_bytes = 256U * 1024U;
    std::optional<fs::path> audio_mix;
    if (inputs.contains("audio_mix_step_id") && inputs["audio_mix_step_id"].is_string()) {
        const auto it = context.prior_outputs.find(inputs["audio_mix_step_id"].get<std::string>());
        if (it == context.prior_outputs.end() || !it->second.contains("output_path") ||
            !it->second["output_path"].is_string())
            return engine::ToolResult::fail("The requested audio mix step has no output_path");
        std::error_code audio_ec;
        const fs::path requested_audio(it->second["output_path"].get<std::string>());
        const auto canonical_audio = fs::canonical(requested_audio, audio_ec);
        if (audio_ec || !fs::is_regular_file(canonical_audio, audio_ec) || audio_ec ||
            !is_within(canonical_audio, output_root_))
            return engine::ToolResult::fail("Audio mix artifact is unavailable or outside the configured output root");
        audio_mix = canonical_audio;
    }
    // Render inside a private directory on the destination filesystem. The
    // final name is published with an atomic no-replace hard link only after
    // the artifact has passed validation; FFmpeg never opens the user path.
    std::string staging_pattern = (output.parent_path() / ".moli-render-XXXXXX").string();
    std::vector<char> staging_name(staging_pattern.begin(), staging_pattern.end());
    staging_name.push_back('\0');
    char* created_staging = ::mkdtemp(staging_name.data());
    if (!created_staging)
        return engine::ToolResult::fail(std::string("Unable to create private render directory: ") + std::strerror(errno));
    const fs::path staging_directory(created_staging);
    struct StagingGuard {
        fs::path path;
        ~StagingGuard() { std::error_code ignored; fs::remove_all(path, ignored); }
    } staging_guard{staging_directory};
    const fs::path staged_output = staging_directory / "render.mp4";

    render.arguments = {"-hide_banner", "-nostdin", "-v", "error", "-n",
        "-f", "concat", "-safe", "0", "-i", manifest_path.string()};
    if (audio_mix) {
        render.arguments.insert(render.arguments.end(), {"-i", audio_mix->string(),
            "-map", "0:v:0", "-map", "1:a:0", "-shortest"});
    } else {
        render.arguments.insert(render.arguments.end(), {"-map", "0:v:0", "-map", "0:a?"});
    }
    render.arguments.insert(render.arguments.end(), {"-c:v", "mpeg4", "-q:v", "5",
        "-c:a", "aac", "-movflags", "+faststart", "-f", "mp4", staged_output.string()});
    const auto rendered = runner_.run(render, context.cancellation);
    if (!rendered.launched || rendered.exit_code != 0 || rendered.timed_out || rendered.cancelled) {
        std::error_code ignored;
        error = rendered.error.empty() ? "FFmpeg render failed" : rendered.error;
        if (!rendered.output.empty()) error += ": " + rendered.output;
        return engine::ToolResult::fail(error);
    }

    std::error_code ec;
    if (!fs::is_regular_file(staged_output, ec) || ec || fs::file_size(staged_output, ec) == 0 || ec)
        return engine::ToolResult::fail("FFmpeg did not produce a non-empty regular output file");
    engine::Payload output_metadata;
    if (!probe_media(runner_, config_, staged_output, output_metadata, error, context.cancellation) ||
        !has_video_stream(output_metadata) || media_duration(output_metadata) <= 0.0)
        return engine::ToolResult::fail(error.empty() ? "Rendered artifact failed media validation" : error);
    const auto bytes = fs::file_size(staged_output, ec);
    if (ec) return engine::ToolResult::fail("Unable to inspect rendered artifact size");

    // link(2) is atomic and fails if the destination exists (including a
    // symlink), closing the check/use race without following the destination.
    if (::link(staged_output.c_str(), output.c_str()) != 0) {
        if (errno == EEXIST)
            return engine::ToolResult::fail("Output file already exists");
        return engine::ToolResult::fail(std::string("Unable to publish rendered artifact: ") + std::strerror(errno));
    }
    return engine::ToolResult::ok({{"worker", "FORGE"}, {"output_path", output.string()},
        {"size_bytes", bytes}, {"requested_duration_seconds", requested_duration},
        {"duration_seconds", media_duration(output_metadata)}, {"clip_count", clips.size()},
        {"metadata", std::move(output_metadata)}, {"validated", true}});
}


WaveWorker::WaveWorker(process::Runner runner, FfmpegConfig config)
    : runner_(std::move(runner)), config_(std::move(config)) {
    initialize_roots(config_, input_roots_, output_root_);
}
std::string WaveWorker::name() const { return "ffmpeg.audio.mix"; }
std::string WaveWorker::codename() const { return "WAVE"; }
std::string WaveWorker::description() const {
    return "Trim, gain-adjust and mix multiple audio sources into a validated AAC artifact";
}
engine::Payload WaveWorker::input_schema() const {
    engine::Payload schema = engine::Payload::object();
    schema["type"] = "object";
    schema["required"] = engine::Payload::array({"tracks", "output_path"});
    schema["properties"] = engine::Payload::object();
    schema["properties"]["output_path"] = {{"type", "string"}, {"format", "absolute-m4a-path"}};
    engine::Payload track_schema = engine::Payload::object();
    track_schema["type"] = "object";
    track_schema["required"] = engine::Payload::array({"input_path", "start_seconds", "duration_seconds"});
    track_schema["properties"] = engine::Payload::object();
    track_schema["properties"]["input_path"] = {{"type", "string"}, {"format", "absolute-path"}};
    track_schema["properties"]["start_seconds"] = {{"type", "number"}, {"minimum", 0}};
    track_schema["properties"]["duration_seconds"] = {{"type", "number"}, {"exclusiveMinimum", 0}, {"maximum", 86400}};
    track_schema["properties"]["gain_db"] = {{"type", "number"}, {"minimum", -60}, {"maximum", 12}};
    track_schema["properties"]["delay_ms"] = {{"type", "integer"}, {"minimum", 0}, {"maximum", 60000}};
    schema["properties"]["tracks"] = engine::Payload{
        {"type", "array"}, {"minItems", 1}, {"maxItems", 32},
        {"items", std::move(track_schema)}
    };
    return schema;
}
engine::ToolResult WaveWorker::execute(const engine::ToolContext& context, const engine::Payload& inputs) {
    fs::path output;
    std::string error;
    if (!resolve_output(inputs, output_root_, output, error, ".m4a"))
        return engine::ToolResult::fail(error);
    if (!inputs.contains("tracks") || !inputs["tracks"].is_array() ||
        inputs["tracks"].empty() || inputs["tracks"].size() > 32)
        return engine::ToolResult::fail("WAVE requires between 1 and 32 audio tracks");

    std::vector<fs::path> sources;
    std::ostringstream filter;
    filter.imbue(std::locale::classic());
    for (std::size_t i = 0; i < inputs["tracks"].size(); ++i) {
        if (context.cancellation.stop_requested())
            return engine::ToolResult::fail("Audio mix cancelled");
        const auto& track = inputs["tracks"][i];
        fs::path source;
        if (!resolve_input(track, input_roots_, source, error)) return engine::ToolResult::fail(error);
        if (!track.contains("start_seconds") || !track["start_seconds"].is_number() ||
            !track.contains("duration_seconds") || !track["duration_seconds"].is_number())
            return engine::ToolResult::fail("Each audio track requires numeric start_seconds and duration_seconds");
        const double start = track["start_seconds"].get<double>();
        const double duration = track["duration_seconds"].get<double>();
        if ((track.contains("gain_db") && !track["gain_db"].is_number()) ||
            (track.contains("delay_ms") && !track["delay_ms"].is_number_integer()))
            return engine::ToolResult::fail("gain_db must be numeric and delay_ms must be an integer");
        const double gain = track.value("gain_db", 0.0);
        const int delay = track.value("delay_ms", 0);
        if (!std::isfinite(start) || !std::isfinite(duration) || !std::isfinite(gain) ||
            start < 0.0 || duration <= 0.0 || duration > 86400.0 ||
            gain < -60.0 || gain > 12.0 || delay < 0 || delay > 60000)
            return engine::ToolResult::fail("Audio track timing, gain or delay is outside supported bounds");
        engine::Payload metadata;
        if (!probe_media(runner_, config_, source, metadata, error, context.cancellation))
            return engine::ToolResult::fail(error);
        if (!has_audio_stream(metadata) || media_duration(metadata) <= 0.0 ||
            start + duration > media_duration(metadata) + 0.05)
            return engine::ToolResult::fail("An audio track has no audio stream or exceeds its source duration");
        sources.push_back(source);
        filter << "[" << i << ":a:0]atrim=start=" << decimal(start)
               << ":duration=" << decimal(duration)
               << ",asetpts=PTS-STARTPTS,volume=" << decimal(gain)
               << "dB,adelay=delays=" << delay << ":all=1[a" << i << "];";
    }
    for (std::size_t i = 0; i < sources.size(); ++i) filter << "[a" << i << "]";
    filter << "amix=inputs=" << sources.size()
           << ":duration=longest:dropout_transition=0:normalize=0,alimiter=limit=0.95[outa]";

    // Keep the final destination out of FFmpeg's control. Render and validate
    // in a private sibling directory, then publish atomically without replace.
    std::string staging_pattern = (output.parent_path() / ".moli-audio-XXXXXX").string();
    std::vector<char> staging_name(staging_pattern.begin(), staging_pattern.end());
    staging_name.push_back('\\0');
    char* created_staging = ::mkdtemp(staging_name.data());
    if (!created_staging)
        return engine::ToolResult::fail(std::string("Unable to create private audio directory: ") + std::strerror(errno));
    const fs::path staging_directory(created_staging);
    struct StagingGuard {
        fs::path path;
        ~StagingGuard() { std::error_code ignored; fs::remove_all(path, ignored); }
    } staging_guard{staging_directory};
    const fs::path staged_output = staging_directory / "render.m4a";

    process::Request render;
    render.executable_id = config_.ffmpeg_command_id;
    render.timeout = config_.timeout;
    render.output_limit_bytes = 256U * 1024U;
    render.arguments = {"-hide_banner", "-nostdin", "-v", "error", "-n"};
    for (const auto& source : sources) {
        render.arguments.push_back("-i");
        render.arguments.push_back(source.string());
    }
    render.arguments.insert(render.arguments.end(), {"-filter_complex", filter.str(),
        "-map", "[outa]", "-c:a", "aac", "-b:a", "192k", "-movflags", "+faststart",
        "-f", "ipod", staged_output.string()});
    const auto rendered = runner_.run(render, context.cancellation);
    if (!rendered.launched || rendered.exit_code != 0 || rendered.timed_out || rendered.cancelled) {
        error = rendered.error.empty() ? "FFmpeg audio mix failed" : rendered.error;
        if (!rendered.output.empty()) error += ": " + rendered.output;
        return engine::ToolResult::fail(error);
    }
    std::error_code ec;
    if (!fs::is_regular_file(staged_output, ec) || ec ||
        fs::file_size(staged_output, ec) == 0 || ec)
        return engine::ToolResult::fail("WAVE did not produce a non-empty regular audio artifact");
    engine::Payload output_metadata;
    if (!probe_media(runner_, config_, staged_output, output_metadata, error, context.cancellation) ||
        !has_audio_stream(output_metadata) || media_duration(output_metadata) <= 0.0)
        return engine::ToolResult::fail(error.empty() ? "Mixed audio artifact failed media validation" : error);
    const auto bytes = fs::file_size(staged_output, ec);
    if (ec) return engine::ToolResult::fail("Unable to inspect mixed audio artifact size");
    if (::link(staged_output.c_str(), output.c_str()) != 0) {
        if (errno == EEXIST)
            return engine::ToolResult::fail("Output file already exists");
        return engine::ToolResult::fail(std::string("Unable to publish mixed audio artifact: ") + std::strerror(errno));
    }
    return engine::ToolResult::ok({{"worker", "WAVE"}, {"output_path", output.string()},
        {"size_bytes", bytes}, {"track_count", sources.size()},
        {"duration_seconds", media_duration(output_metadata)}, {"validated", true},
        {"metadata", std::move(output_metadata)}});
}

} // namespace moli::media
