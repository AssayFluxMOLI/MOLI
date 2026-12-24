#include "moli/media/ffmpeg_workers.hpp"
#include "moli/media/orbit_worker.hpp"

#include <algorithm>
#include <cmath>
#include <iomanip>
#include <sstream>
#include <stdexcept>
#include <system_error>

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
                    fs::path& resolved, std::string& error) {
    if (!inputs.is_object() || !inputs.contains("output_path") ||
        !inputs["output_path"].is_string()) {
        error = "output_path must be a string";
        return false;
    }
    const fs::path requested(inputs["output_path"].get<std::string>());
    if (!requested.is_absolute() || requested.filename().empty() ||
        requested.extension() != ".mp4") {
        error = "output_path must be an absolute .mp4 file path";
        return false;
    }
    std::error_code ec;
    const auto parent = fs::canonical(requested.parent_path(), ec);
    if (ec || !fs::is_directory(parent, ec) || ec || !is_within(parent, root)) {
        error = "Output directory is outside the configured output root or unavailable";
        return false;
    }
    resolved = parent / requested.filename();
    if (fs::exists(resolved, ec) || ec) {
        error = "Output file already exists or cannot be inspected";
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
    return {{"type", "object"}, {"required", {"input_path", "output_path", "start_seconds", "duration_seconds"}},
        {"properties", {
            {"input_path", {{"type", "string"}, {"format", "absolute-path"}}},
            {"output_path", {{"type", "string"}, {"format", "absolute-mp4-path"}}},
            {"start_seconds", {{"type", "number"}, {"minimum", 0}}},
            {"duration_seconds", {{"type", "number"}, {"exclusiveMinimum", 0}, {"maximum", 86400}}}
        }}};
}
engine::ToolResult ForgeWorker::execute(const engine::ToolContext& context, const engine::Payload& inputs) {
    fs::path input, output;
    std::string error;
    if (!resolve_input(inputs, input_roots_, input, error)) return engine::ToolResult::fail(error);
    if (!resolve_output(inputs, output_root_, output, error)) return engine::ToolResult::fail(error);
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
    if (!has_video_stream(source_metadata))
        return engine::ToolResult::fail("FORGE currently requires a video stream in the source media");

    process::Request render;
    render.executable_id = config_.ffmpeg_command_id;
    render.timeout = config_.timeout;
    render.output_limit_bytes = 256U * 1024U;
    render.arguments = {"-hide_banner", "-nostdin", "-v", "error", "-y",
        "-ss", decimal(start), "-i", input.string(), "-t", decimal(duration),
        "-map", "0:v:0", "-map", "0:a?", "-c:v", "mpeg4", "-q:v", "5",
        "-c:a", "aac", "-movflags", "+faststart", "-f", "mp4", output.string()};
    const auto rendered = runner_.run(render, context.cancellation);
    if (!rendered.launched || rendered.exit_code != 0 || rendered.timed_out || rendered.cancelled) {
        std::error_code ignored;
        fs::remove(output, ignored);
        error = rendered.error.empty() ? "FFmpeg render failed" : rendered.error;
        if (!rendered.output.empty()) error += ": " + rendered.output;
        return engine::ToolResult::fail(error);
    }

    std::error_code ec;
    if (!fs::is_regular_file(output, ec) || ec || fs::file_size(output, ec) == 0 || ec) {
        fs::remove(output, ec);
        return engine::ToolResult::fail("FFmpeg did not produce a non-empty regular output file");
    }
    engine::Payload output_metadata;
    if (!probe_media(runner_, config_, output, output_metadata, error, context.cancellation) ||
        !has_video_stream(output_metadata) || media_duration(output_metadata) <= 0.0) {
        fs::remove(output, ec);
        return engine::ToolResult::fail(error.empty() ? "Rendered artifact failed media validation" : error);
    }
    const auto bytes = fs::file_size(output, ec);
    if (ec) {
        fs::remove(output, ec);
        return engine::ToolResult::fail("Unable to inspect rendered artifact size");
    }
    return engine::ToolResult::ok({{"worker", "FORGE"}, {"input_path", input.string()},
        {"output_path", output.string()}, {"size_bytes", bytes},
        {"duration_seconds", media_duration(output_metadata)},
        {"metadata", std::move(output_metadata)}, {"validated", true}});
}

} // namespace moli::media
