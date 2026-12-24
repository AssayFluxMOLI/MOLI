#include "moli/workers/backend_workers.hpp"

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <cmath>
#include <fstream>
#include <iomanip>
#include <sstream>
#include <stdexcept>
#include <system_error>
#include <unistd.h>

namespace moli::workers {
namespace {

bool path_within(const std::filesystem::path& path, const std::filesystem::path& root) {
    auto p = path.begin();
    auto r = root.begin();
    for (; r != root.end(); ++r, ++p) {
        if (p == path.end() || *p != *r) return false;
    }
    return true;
}

struct DirectoryCleanup {
    std::filesystem::path path;
    ~DirectoryCleanup() {
        std::error_code ignored;
        std::filesystem::remove_all(path, ignored);
    }
};

std::filesystem::path checked_input(const std::string& raw,
                                    const std::vector<std::filesystem::path>& roots) {
    if (raw.empty()) throw std::invalid_argument("input_path cannot be empty");
    const auto path = std::filesystem::canonical(raw);
    if (!std::filesystem::is_regular_file(path))
        throw std::invalid_argument("input_path must be a regular file");
    for (const auto& root : roots) {
        const auto canonical_root = std::filesystem::canonical(root);
        if (path_within(path, canonical_root)) return path;
    }
    throw std::invalid_argument("input_path is outside the configured input roots");
}

std::filesystem::path checked_output(const std::string& raw,
                                     const std::filesystem::path& root) {
    if (raw.empty()) throw std::invalid_argument("output_path cannot be empty");
    const auto canonical_root = std::filesystem::canonical(root);
    const auto requested = std::filesystem::absolute(raw).lexically_normal();
    const auto parent = std::filesystem::canonical(requested.parent_path());
    const auto output = parent / requested.filename();
    if (!path_within(output, canonical_root))
        throw std::invalid_argument("output_path is outside the configured output root");
    std::error_code status_error;
    const auto output_status = std::filesystem::symlink_status(output, status_error);
    if (status_error && status_error != std::errc::no_such_file_or_directory)
        throw std::invalid_argument("unable to inspect output_path safely");
    if (!status_error && output_status.type() != std::filesystem::file_type::not_found)
        throw std::invalid_argument("output_path already exists; refusing to overwrite");
    if (requested.filename().empty() || requested.filename() == "." || requested.filename() == "..")
        throw std::invalid_argument("output_path must name a file");
    return output;
}

std::string scalar_text(const engine::Payload& value) {
    if (value.is_string()) return value.get<std::string>();
    if (value.is_boolean()) return value.get<bool>() ? "true" : "false";
    if (value.is_number()) {
        if (!std::isfinite(value.get<double>()))
            throw std::invalid_argument("worker options must be finite");
        return value.dump();
    }
    throw std::invalid_argument("worker option values must be strings, numbers, or booleans");
}

std::string timestamp_srt(double seconds) {
    if (!std::isfinite(seconds) || seconds < 0.0 || seconds > 8640000.0)
        throw std::invalid_argument("subtitle timestamps must be finite and within 100 days");
    const auto total_ms = static_cast<std::uint64_t>(std::llround(seconds * 1000.0));
    const auto hours = total_ms / 3600000ULL;
    const auto minutes = (total_ms / 60000ULL) % 60ULL;
    const auto secs = (total_ms / 1000ULL) % 60ULL;
    const auto millis = total_ms % 1000ULL;
    std::ostringstream out;
    out << std::setfill('0') << std::setw(2) << hours << ':'
        << std::setw(2) << minutes << ':' << std::setw(2) << secs << ','
        << std::setw(3) << millis;
    return out.str();
}

} // namespace

CommandWorker::CommandWorker(process::Runner runner, CommandWorkerSpec spec)
    : runner_(std::move(runner)), spec_(std::move(spec)) {
    if (spec_.name.empty() || spec_.codename.empty() || spec_.command_id.empty())
        throw std::invalid_argument("command worker name, codename and command_id are required");
    if (spec_.input_roots.empty() || spec_.output_root.empty())
        throw std::invalid_argument("command worker input_roots and output_root are required");
    if (spec_.timeout.count() <= 0 || spec_.estimated_memory_bytes == 0 ||
        spec_.maximum_input_bytes == 0 || spec_.maximum_output_bytes == 0)
        throw std::invalid_argument("command worker timeout and memory estimate must be positive");
    for (const auto& root : spec_.input_roots)
        if (!std::filesystem::is_directory(root))
            throw std::invalid_argument("all command worker input roots must exist");
    if (!std::filesystem::is_directory(spec_.output_root))
        throw std::invalid_argument("command worker output_root must exist");
}

std::string CommandWorker::name() const { return spec_.name; }
std::string CommandWorker::codename() const { return spec_.codename; }
std::string CommandWorker::description() const { return spec_.description; }
std::uint64_t CommandWorker::estimated_memory_bytes(const engine::Payload&) const noexcept {
    return spec_.estimated_memory_bytes;
}
engine::Payload CommandWorker::input_schema() const {
    return engine::Payload{
        {"type", "object"},
        {"required", engine::Payload::array({"input_path", "output_path"})},
        {"properties", {
            {"input_path", {{"type", "string"}, {"minLength", 1}}},
            {"output_path", {{"type", "string"}, {"minLength", 1}}},
            {"options", {{"type", "object"}}}
        }},
        {"additionalProperties", false}
    };
}

engine::ToolResult CommandWorker::execute(const engine::ToolContext& context,
                                           const engine::Payload& inputs) {
    try {
        if (context.cancellation.stop_requested()) return engine::ToolResult::fail("cancelled");
        if (!inputs.is_object() || !inputs.contains("input_path") ||
            !inputs["input_path"].is_string() || !inputs.contains("output_path") ||
            !inputs["output_path"].is_string())
            return engine::ToolResult::fail("input_path and output_path strings are required");
        const auto input = checked_input(inputs["input_path"].get<std::string>(), spec_.input_roots);
        const auto input_bytes = std::filesystem::file_size(input);
        if (input_bytes > spec_.maximum_input_bytes)
            return engine::ToolResult::fail("input media exceeds the configured worker byte limit");
        const auto output = checked_output(inputs["output_path"].get<std::string>(), spec_.output_root);
        // Validate and serialize caller-controlled options before allocating any
        // filesystem resources. Invalid input must not leave staging directories.
        std::vector<std::string> option_arguments;
        if (inputs.contains("options")) {
            if (!inputs["options"].is_object())
                return engine::ToolResult::fail("options must be an object");
            for (auto it = inputs["options"].begin(); it != inputs["options"].end(); ++it) {
                const auto flag = spec_.option_flags.find(it.key());
                if (flag == spec_.option_flags.end())
                    return engine::ToolResult::fail("unsupported option: " + it.key());
                const auto value = scalar_text(it.value());
                if (value.size() > 1024)
                    return engine::ToolResult::fail("option value exceeds 1024 bytes");
                option_arguments.push_back(flag->second);
                option_arguments.push_back(value);
            }
        }
        // Give each backend invocation a private staging directory. A predictable
        // sibling filename could be replaced with a symlink between inspection and
        // backend launch; mkdtemp creates an exclusive 0700 directory atomically.
        std::string staging_template = (output.parent_path() / ".moli-stage-XXXXXX").string();
        std::vector<char> staging_buffer(staging_template.begin(), staging_template.end());
        staging_buffer.push_back('\\0');
        char* staging_directory = ::mkdtemp(staging_buffer.data());
        if (staging_directory == nullptr)
            return engine::ToolResult::fail("unable to create private backend staging directory");
        const auto staging_dir = std::filesystem::path(staging_directory);
        const DirectoryCleanup staging_cleanup{staging_dir};
        const auto staging = staging_dir / ("artifact" + output.extension().string());
        process::Request request;
        request.executable_id = spec_.command_id;
        request.timeout = spec_.timeout;
        request.arguments = spec_.fixed_arguments;
        if (!spec_.input_flag.empty()) request.arguments.push_back(spec_.input_flag);
        request.arguments.push_back(input.string());
        if (!spec_.output_flag.empty()) request.arguments.push_back(spec_.output_flag);
        request.arguments.push_back(staging.string());
        request.arguments.insert(request.arguments.end(), option_arguments.begin(), option_arguments.end());
        const auto result = runner_.run(request, context.cancellation);
        if (!result.launched || result.timed_out || result.cancelled || result.exit_code != 0) {
            return engine::ToolResult::fail(result.error.empty()
                ? "backend failed (exit=" + std::to_string(result.exit_code) + ")" : result.error);
        }
        std::error_code artifact_error;
        const auto artifact_status = std::filesystem::symlink_status(staging, artifact_error);
        if (artifact_error || artifact_status.type() != std::filesystem::file_type::regular ||
            std::filesystem::file_size(staging, artifact_error) == 0 || artifact_error) {
                return engine::ToolResult::fail("backend returned success without producing a regular non-empty output file");
        }
        const auto output_bytes = std::filesystem::file_size(staging);
        if (output_bytes > spec_.maximum_output_bytes)
            return engine::ToolResult::fail("backend output exceeds the configured worker byte limit");
        // Same-filesystem hard-link publication fails if another actor created the destination.
        if (::link(staging.c_str(), output.c_str()) != 0) {
            return engine::ToolResult::fail("unable to publish backend output without replacement");
        }
        return engine::ToolResult::ok({
            {"worker", spec_.codename}, {"backend_command", spec_.command_id},
            {"input_path", input.string()}, {"output_path", output.string()},
            {"output_bytes", output_bytes}, {"backend_output", result.output}
        });
    } catch (const std::exception& error) {
        return engine::ToolResult::fail(error.what());
    }
}

ScribeWorker::ScribeWorker(std::filesystem::path output_root)
    : output_root_(std::move(output_root)) {
    if (!std::filesystem::is_directory(output_root_))
        throw std::invalid_argument("SCRIBE output_root must exist");
    output_root_ = std::filesystem::canonical(output_root_);
}
std::string ScribeWorker::name() const { return "subtitle.srt.generate"; }
std::string ScribeWorker::codename() const { return "SCRIBE"; }
std::string ScribeWorker::description() const {
    return "Generate a validated SubRip subtitle file from timestamped transcript segments.";
}
engine::Payload ScribeWorker::input_schema() const {
    const engine::Payload segment_schema{
        {"type", "object"},
        {"required", engine::Payload::array({"start_seconds", "end_seconds", "text"})},
        {"properties", engine::Payload{
            {"start_seconds", {{"type", "number"}, {"minimum", 0}}},
            {"end_seconds", {{"type", "number"}, {"minimum", 0}}},
            {"text", {{"type", "string"}, {"minLength", 1}, {"maxLength", 10000}}}
        }},
        {"additionalProperties", false}
    };
    engine::Payload schema{
        {"type", "object"},
        {"required", engine::Payload::array({"segments", "output_name"})},
        {"additionalProperties", false}
    };
    schema["properties"] = engine::Payload{
        {"output_name", {{"type", "string"}, {"minLength", 1}, {"maxLength", 120}}},
        {"segments", {
            {"type", "array"}, {"minItems", 1}, {"maxItems", 10000},
            {"items", segment_schema}
        }}
    };
    return schema;
}
engine::ToolResult ScribeWorker::execute(const engine::ToolContext& context,
                                         const engine::Payload& inputs) {
    try {
        if (context.cancellation.stop_requested()) return engine::ToolResult::fail("cancelled");
        if (!inputs.is_object() || !inputs.contains("segments") || !inputs["segments"].is_array() ||
            !inputs.contains("output_name") || !inputs["output_name"].is_string())
            return engine::ToolResult::fail("segments array and output_name are required");
        const auto filename = inputs["output_name"].get<std::string>();
        if (filename.empty() || filename.size() > 120 || filename.find('/') != std::string::npos ||
            filename.find('\\') != std::string::npos || filename == "." || filename == ".." ||
            std::filesystem::path(filename).extension() != ".srt")
            return engine::ToolResult::fail("output_name must be a simple .srt filename");
        const auto output = output_root_ / filename;
        if (std::filesystem::exists(output))
            return engine::ToolResult::fail("subtitle output already exists");
        const auto& segments = inputs["segments"];
        if (segments.empty() || segments.size() > 10000)
            return engine::ToolResult::fail("segments must contain between 1 and 10000 entries");
        std::ostringstream body;
        double previous_start = -1.0;
        for (std::size_t i = 0; i < segments.size(); ++i) {
            const auto& segment = segments[i];
            if (!segment.is_object() || !segment.contains("start_seconds") ||
                !segment.contains("end_seconds") || !segment.contains("text") ||
                !segment["start_seconds"].is_number() || !segment["end_seconds"].is_number() ||
                !segment["text"].is_string())
                return engine::ToolResult::fail("each segment requires numeric start/end and string text");
            const double start = segment["start_seconds"].get<double>();
            const double end = segment["end_seconds"].get<double>();
            const auto text = segment["text"].get<std::string>();
            if (!std::isfinite(start) || !std::isfinite(end) || start < 0.0 || end <= start ||
                start < previous_start || text.empty() || text.size() > 10000)
                return engine::ToolResult::fail("subtitle segments must have ordered, valid timestamps and non-empty text");
            previous_start = start;
            body << (i + 1) << '\n' << timestamp_srt(start) << " --> " << timestamp_srt(end)
                 << '\n' << text << "\n\n";
            if (body.tellp() > 16 * 1024 * 1024)
                return engine::ToolResult::fail("subtitle output exceeds the 16 MiB worker limit");
        }
        static std::atomic<std::uint64_t> temp_sequence{0};
        const auto temp = output_root_ /
            (filename + "." + std::to_string(::getpid()) + "." +
             std::to_string(temp_sequence.fetch_add(1)) + ".tmp");
        const int fd = ::open(temp.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW, 0600);
        if (fd < 0) return engine::ToolResult::fail("unable to create exclusive subtitle staging file");
        const auto content = body.str();
        std::size_t written = 0;
        while (written < content.size()) {
            const auto count = ::write(fd, content.data() + written, content.size() - written);
            if (count < 0 && errno == EINTR) continue;
            if (count <= 0) {
                ::close(fd);
                ::unlink(temp.c_str());
                return engine::ToolResult::fail("failed writing subtitle staging file");
            }
            written += static_cast<std::size_t>(count);
        }
        const int sync_result = ::fsync(fd);
        const int close_result = ::close(fd);
        if (sync_result != 0 || close_result != 0) {
            ::unlink(temp.c_str());
            return engine::ToolResult::fail("failed to flush subtitle staging file");
        }
        // link() publishes atomically without replacing an existing destination.
        if (::link(temp.c_str(), output.c_str()) != 0) {
            ::unlink(temp.c_str());
            return engine::ToolResult::fail("unable to publish subtitle file without replacement");
        }
        ::unlink(temp.c_str());
        return engine::ToolResult::ok({{"worker", "SCRIBE"}, {"output_path", output.string()},
                                       {"segment_count", segments.size()},
                                       {"output_bytes", std::filesystem::file_size(output)}});
    } catch (const std::exception& error) {
        return engine::ToolResult::fail(error.what());
    }
}

LlamaPlanner::LlamaPlanner(process::Runner runner, LlamaPlannerConfig config)
    : runner_(std::move(runner)), config_(std::move(config)) {
    if (config_.command_id.empty() || config_.model_path.empty() ||
        config_.timeout.count() <= 0 || config_.maximum_steps == 0 || config_.maximum_steps > 128)
        throw std::invalid_argument("invalid SAGE planner configuration");
    if (!std::filesystem::is_regular_file(config_.model_path))
        throw std::invalid_argument("SAGE model_path must be an existing model file");
}
engine::JobPlan LlamaPlanner::create_plan(const engine::JobRequest& job,
                                          const engine::ToolRegistry& tools) {
    return create_plan(job, tools, {});
}

engine::JobPlan LlamaPlanner::create_plan(const engine::JobRequest& job,
                                          const engine::ToolRegistry& tools,
                                          std::stop_token cancellation) {
    if (cancellation.stop_requested())
        throw std::runtime_error("SAGE planning cancelled before model launch");
    engine::Payload descriptors = engine::Payload::array();
    for (const auto& tool : tools.describe())
        descriptors.push_back({{"name", tool.name}, {"codename", tool.codename},
                               {"description", tool.description}, {"input_schema", tool.input_schema}});
    const std::string prompt =
        "You are SAGE, the MOLI media workflow planner. Return ONLY JSON with shape "
        "{\"steps\":[{\"id\":\"unique-id\",\"tool\":\"registered-name-or-codename\","
        "\"inputs\":{},\"max_attempts\":1}]}. Use only these registered tools: " +
        descriptors.dump() + "\nUser goal: " + job.goal + "\nJob inputs: " + job.inputs.dump() +
        "\nCreate a safe, ordered plan. Do not invent tools or file paths.";
    process::Request request;
    request.executable_id = config_.command_id;
    request.timeout = config_.timeout;
    request.arguments = {"-m", config_.model_path.string(), "-p", prompt, "-n", "2048", "--temp", "0.1"};
    const auto response = runner_.run(request, cancellation);
    if (response.cancelled || cancellation.stop_requested())
        throw std::runtime_error("SAGE planning cancelled");
    if (!response.launched || response.timed_out || response.exit_code != 0)
        throw std::runtime_error(response.error.empty() ? "SAGE model process failed" : response.error);
    const auto first = response.output.find('{');
    const auto last = response.output.rfind('}');
    if (first == std::string::npos || last == std::string::npos || last < first)
        throw std::runtime_error("SAGE did not return a JSON plan");
    const auto parsed = engine::Payload::parse(response.output.substr(first, last - first + 1));
    if (!parsed.is_object() || !parsed.contains("steps") || !parsed["steps"].is_array() ||
        parsed["steps"].empty() || parsed["steps"].size() > config_.maximum_steps)
        throw std::runtime_error("SAGE plan must contain between 1 and maximum_steps steps");
    engine::JobPlan plan;
    std::map<std::string, bool> ids;
    for (const auto& item : parsed["steps"]) {
        if (!item.is_object() || !item.contains("id") || !item["id"].is_string() ||
            !item.contains("tool") || !item["tool"].is_string() ||
            !item.contains("inputs") || !item["inputs"].is_object())
            throw std::runtime_error("SAGE emitted a malformed step");
        const auto id = item["id"].get<std::string>();
        const auto tool = item["tool"].get<std::string>();
        if (id.empty() || id.size() > 80 || ids.contains(id))
            throw std::runtime_error("SAGE emitted an empty, oversized, or duplicate step id");
        if (!tools.contains(tool)) throw std::runtime_error("SAGE selected an unregistered tool: " + tool);
        std::size_t attempts = 1;
        if (item.contains("max_attempts")) {
            if (!item["max_attempts"].is_number_unsigned() && !item["max_attempts"].is_number_integer())
                throw std::runtime_error("SAGE max_attempts must be an integer");
            const auto raw = item["max_attempts"].get<int>();
            if (raw < 1 || raw > 3) throw std::runtime_error("SAGE max_attempts must be between 1 and 3");
            attempts = static_cast<std::size_t>(raw);
        }
        ids.emplace(id, true);
        plan.steps.push_back({id, tool, item["inputs"], attempts});
    }
    return plan;
}

void register_builtin_workers(engine::ToolRegistry& registry,
                              const process::Runner& runner,
                              const BuiltinWorkerConfig& config) {
    registry.add(std::make_shared<media::OrbitWorker>(runner, config.timeline));
    registry.add(std::make_shared<media::LensWorker>(runner, config.ffmpeg));
    registry.add(std::make_shared<media::WaveWorker>(runner, config.ffmpeg));
    registry.add(std::make_shared<media::ForgeWorker>(runner, config.ffmpeg));
    auto add = [&](const CommandWorkerSpec& spec, const std::string& expected_codename) {
        if (spec.codename != expected_codename)
            throw std::invalid_argument("backend spec codename must be " + expected_codename);
        registry.add(std::make_shared<CommandWorker>(runner, spec));
    };
    add(config.pixel, "PIXEL");
    add(config.vox, "VOX");
    registry.add(std::make_shared<ScribeWorker>(config.scribe_output_root));
    add(config.vision, "VISION");
    add(config.track, "TRACK");
    add(config.flow, "FLOW");
    add(config.upscale, "UPSCALE");
    add(config.chroma, "CHROMA");
    add(config.denoise, "DENOISE");
    if (config.granite) {
        add(*config.granite, "GRANITE");
    }
}

} // namespace moli::workers
