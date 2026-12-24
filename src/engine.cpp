#include "moli/engine/engine.hpp"
#include <cmath>
#include <exception>
#include <stdexcept>
#include <utility>

namespace moli::engine {
namespace {
bool schema_type_matches(const Payload& value, const std::string& type) {
    if (type == "object") return value.is_object();
    if (type == "array") return value.is_array();
    if (type == "string") return value.is_string();
    if (type == "number") return value.is_number();
    if (type == "integer") return value.is_number_integer() || value.is_number_unsigned();
    if (type == "boolean") return value.is_boolean();
    if (type == "null") return value.is_null();
    return false;
}

bool validate_schema(const Payload& schema, const Payload& value,
                     const std::string& path, std::string& error) {
    if (!schema.is_object() || schema.empty()) return true;
    if (schema.contains("type") && schema["type"].is_string() &&
        !schema_type_matches(value, schema["type"].get<std::string>())) {
        error = path + " must be " + schema["type"].get<std::string>();
        return false;
    }
    if (schema.contains("enum") && schema["enum"].is_array()) {
        bool found = false;
        for (const auto& allowed : schema["enum"]) found = found || allowed == value;
        if (!found) { error = path + " is not an allowed value"; return false; }
    }
    if (value.is_object()) {
        if (schema.contains("required") && schema["required"].is_array()) {
            for (const auto& key : schema["required"]) {
                if (!key.is_string() || !value.contains(key.get<std::string>())) {
                    error = path + " is missing a required property";
                    return false;
                }
            }
        }
        if (schema.contains("properties") && schema["properties"].is_object()) {
            for (auto it = schema["properties"].begin(); it != schema["properties"].end(); ++it) {
                if (value.contains(it.key()) &&
                    !validate_schema(it.value(), value.at(it.key()), path + "." + it.key(), error))
                    return false;
            }
        }
        if (schema.value("additionalProperties", true) == false &&
            schema.contains("properties") && schema["properties"].is_object()) {
            for (auto it = value.begin(); it != value.end(); ++it) {
                if (!schema["properties"].contains(it.key())) {
                    error = path + " contains an unsupported property: " + it.key();
                    return false;
                }
            }
        }
    }
    if (value.is_array()) {
        if (schema.contains("minItems") && schema["minItems"].is_number_integer() &&
            value.size() < schema["minItems"].get<std::size_t>()) {
            error = path + " has fewer items than permitted";
            return false;
        }
        if (schema.contains("maxItems") && schema["maxItems"].is_number_integer() &&
            value.size() > schema["maxItems"].get<std::size_t>()) {
            error = path + " has more items than permitted";
            return false;
        }
        if (schema.contains("items") && schema["items"].is_object()) {
            for (std::size_t i = 0; i < value.size(); ++i) {
                if (!validate_schema(schema["items"], value[i],
                                     path + "[" + std::to_string(i) + "]", error))
                    return false;
            }
        }
    }
    if (value.is_string()) {
        const auto length = value.get_ref<const std::string&>().size();
        if (schema.contains("minLength") && schema["minLength"].is_number_integer() &&
            length < schema["minLength"].get<std::size_t>()) {
            error = path + " is shorter than permitted";
            return false;
        }
        if (schema.contains("maxLength") && schema["maxLength"].is_number_integer() &&
            length > schema["maxLength"].get<std::size_t>()) {
            error = path + " is longer than permitted";
            return false;
        }
    }
    if (value.is_number()) {
        const double number = value.get<double>();
        if (!std::isfinite(number)) { error = path + " must be finite"; return false; }
        if (schema.contains("minimum") && schema["minimum"].is_number() &&
            number < schema["minimum"].get<double>()) {
            error = path + " is below the permitted minimum";
            return false;
        }
        if (schema.contains("maximum") && schema["maximum"].is_number() &&
            number > schema["maximum"].get<double>()) {
            error = path + " exceeds the permitted maximum";
            return false;
        }
        if (schema.contains("exclusiveMinimum") && schema["exclusiveMinimum"].is_number() &&
            number <= schema["exclusiveMinimum"].get<double>()) {
            error = path + " must be greater than the exclusive minimum";
            return false;
        }
    }
    if (schema.contains("anyOf") && schema["anyOf"].is_array()) {
        bool matched = false;
        for (const auto& option : schema["anyOf"]) {
            std::string ignored;
            if (validate_schema(option, value, path, ignored)) { matched = true; break; }
        }
        if (!matched) { error = path + " does not match any permitted input shape"; return false; }
    }
    return true;
}

struct PermitGuard {
    std::shared_ptr<memory::MemoryAdmissionController> controller;
    std::string id;
    ~PermitGuard() { if (controller) (void)controller->release(id); }
};
}
ToolResult ToolResult::ok(Payload outputs) { return ToolResult{true, std::move(outputs), {}}; }
ToolResult ToolResult::fail(std::string error) { return ToolResult{false, Payload::object(), std::move(error)}; }

void ToolRegistry::add(std::shared_ptr<Tool> tool) {
    if (!tool) throw std::invalid_argument("Cannot register a null tool");
    const auto tool_name = tool->name();
    const auto code = tool->codename();
    if (tool_name.empty()) throw std::invalid_argument("Tool name cannot be empty");
    if (code.empty()) throw std::invalid_argument("Worker codename cannot be empty");
    if (tools_.contains(tool_name) || codenames_.contains(tool_name))
        throw std::invalid_argument("Tool name or codename already registered: " + tool_name);
    if (tools_.contains(code) || codenames_.contains(code))
        throw std::invalid_argument("Worker codename already registered: " + code);
    tools_.emplace(tool_name, tool);
    codenames_.emplace(code, tool_name);
}
std::shared_ptr<Tool> ToolRegistry::find(const std::string& key) const {
    if (const auto it = tools_.find(key); it != tools_.end()) return it->second;
    if (const auto alias = codenames_.find(key); alias != codenames_.end()) {
        const auto it = tools_.find(alias->second);
        if (it != tools_.end()) return it->second;
    }
    return nullptr;
}
bool ToolRegistry::contains(const std::string& key) const { return static_cast<bool>(find(key)); }
std::vector<ToolDescriptor> ToolRegistry::describe() const {
    std::vector<ToolDescriptor> descriptors;
    descriptors.reserve(tools_.size());
    for (const auto& [name, tool] : tools_)
        descriptors.push_back(ToolDescriptor{name, tool->codename(), tool->description(), tool->input_schema()});
    return descriptors;
}
Engine::Engine(const ToolRegistry& tools, EventHandler events, EngineOptions options)
    : tools_(tools), events_(std::move(events)),
      admission_controller_(options.admission_controller ? std::move(options.admission_controller)
          : std::make_shared<memory::MemoryAdmissionController>(
                memory::MemoryGovernor(options.memory_policy), std::move(options.memory_probe))),
      limits_(options.limits) {
    if (limits_.max_plan_steps == 0 || limits_.max_attempts_per_step == 0 ||
        limits_.max_total_attempts == 0 || limits_.max_job_input_bytes == 0 ||
        limits_.max_step_input_bytes == 0 || limits_.max_step_output_bytes == 0 ||
        limits_.max_total_output_bytes == 0) {
        throw std::invalid_argument("Engine limits must all be positive");
    }
}
void Engine::emit(const JobRequest& job, const Step& step, StepStatus status,
                  std::size_t attempt, const std::string& message) const noexcept {
    if (!events_) return;
    try { events_(EngineEvent{job.id, step.id, status, attempt, message}); } catch (...) {}
}
JobResult Engine::run(const JobRequest& job, JobPlanner& planner, std::stop_token cancellation) const {
    try {
        if (cancellation.stop_requested()) {
            JobResult result; result.job_id = job.id; result.cancelled = true;
            result.error = "Job cancelled before planning"; return result;
        }
        auto plan = planner.create_plan(job, tools_, cancellation);
        if (cancellation.stop_requested()) {
            JobResult result; result.job_id = job.id; result.cancelled = true;
            result.error = "Job cancelled during planning"; return result;
        }
        return run(job, plan, cancellation);
    } catch (const std::exception& error) {
        JobResult result; result.job_id = job.id;
        result.cancelled = cancellation.stop_requested();
        result.error = result.cancelled ? "Job cancelled during planning"
                                        : std::string("Planning failed: ") + error.what();
        return result;
    } catch (...) {
        JobResult result; result.job_id = job.id;
        result.cancelled = cancellation.stop_requested();
        result.error = result.cancelled ? "Job cancelled during planning"
                                        : "Planning failed with an unknown error";
        return result;
    }
}
JobResult Engine::run(const JobRequest& job, const JobPlan& plan, std::stop_token cancellation) const {
    JobResult result; result.job_id = job.id;
    if (job.id.empty()) { result.error = "Job id cannot be empty"; return result; }
    if (job.goal.empty()) { result.error = "Job goal cannot be empty"; return result; }
    if (!job.inputs.is_object()) { result.error = "Job inputs must be a JSON object"; return result; }
    if (plan.steps.empty()) { result.error = "Job plan must contain at least one step"; return result; }
    if (plan.steps.size() > limits_.max_plan_steps) {
        result.error = "Job plan exceeds the configured step limit";
        return result;
    }
    try {
        if (job.inputs.dump().size() > limits_.max_job_input_bytes) {
            result.error = "Job inputs exceed the configured serialized byte limit";
            return result;
        }
    } catch (const std::exception& error) {
        result.error = std::string("Unable to serialize job inputs: ") + error.what();
        return result;
    }
    std::size_t planned_attempts = 0;
    std::map<std::string, bool> step_ids;
    for (const auto& step : plan.steps) {
        if (step.id.empty() || step.tool.empty()) { result.error = "Every step must have a non-empty id and worker identity"; return result; }
        if (!step_ids.emplace(step.id, true).second) { result.error = "Duplicate step id: " + step.id; return result; }
        if (!tools_.contains(step.tool)) { result.error = "Worker is not registered (name or codename): " + step.tool; return result; }
        if (step.max_attempts == 0) { result.error = "Step max_attempts must be at least one: " + step.id; return result; }
        if (step.max_attempts > limits_.max_attempts_per_step ||
            step.max_attempts > limits_.max_total_attempts - std::min(planned_attempts, limits_.max_total_attempts)) {
            result.error = "Job plan exceeds the configured retry/attempt budget";
            return result;
        }
        planned_attempts += step.max_attempts;
        if (!step.inputs.is_object()) { result.error = "Step inputs must be a JSON object: " + step.id; return result; }
        try {
            if (step.inputs.dump().size() > limits_.max_step_input_bytes) {
                result.error = "Step inputs exceed the configured serialized byte limit: " + step.id;
                return result;
            }
        } catch (const std::exception& error) {
            result.error = "Unable to serialize step inputs for '" + step.id + "': " + error.what();
            return result;
        }
        const auto tool = tools_.find(step.tool);
        std::string schema_error;
        if (!validate_schema(tool->input_schema(), step.inputs,
                             "step '" + step.id + "' inputs", schema_error)) {
            result.error = "Input validation failed: " + schema_error;
            return result;
        }
    }
    std::string previous_step_id;
    std::size_t total_output_bytes = 0;
    for (std::size_t index = 0; index < plan.steps.size(); ++index) {
        const auto& step = plan.steps[index];
        StepReport report; report.step_id = step.id; report.tool = step.tool;
        if (cancellation.stop_requested()) {
            result.cancelled = true; report.status = StepStatus::skipped; report.error = "Job cancelled before step execution";
            result.steps.push_back(std::move(report));
            for (++index; index < plan.steps.size(); ++index) {
                StepReport skipped; skipped.step_id = plan.steps[index].id; skipped.tool = plan.steps[index].tool;
                skipped.status = StepStatus::skipped; skipped.error = "Skipped because the job was cancelled";
                result.steps.push_back(std::move(skipped));
            }
            result.error = "Job cancelled"; return result;
        }
        const auto tool = tools_.find(step.tool);
        report.status = StepStatus::running; emit(job, step, StepStatus::running, 0, "Waiting for memory admission");
        bool completed = false;
        for (std::size_t attempt_index = 0; attempt_index < step.max_attempts; ++attempt_index) {
            const std::size_t attempt = attempt_index + 1;
            if (cancellation.stop_requested()) { result.cancelled = true; report.error = "Job cancelled during worker execution"; break; }
            const auto reservation_id = job.id + ":" + step.id + ":" + std::to_string(attempt);
            const auto admission = admission_controller_->acquire(
                reservation_id, tool->estimated_memory_bytes(step.inputs));
            if (!admission.allowed) {
                report.error = "Resource admission denied: " + admission.reason;
                break;
            }
            PermitGuard permit{admission_controller_, reservation_id};
            report.attempts = attempt;
            emit(job, step, StepStatus::running, attempt, "Memory permit acquired; worker started");
            try {
                const Payload* previous_output = previous_step_id.empty()
                    ? nullptr : &result.outputs.at(previous_step_id);
                const ToolContext context{job, step, result.outputs, cancellation,
                                          previous_output, previous_step_id};
                auto output = tool->execute(context, step.inputs);
                if (output.success) {
                    std::size_t output_bytes = 0;
                    try {
                        output_bytes = output.outputs.dump().size();
                    } catch (const std::exception& error) {
                        report.error = std::string("Worker output is not serializable: ") + error.what();
                        emit(job, step, StepStatus::running, attempt, "Attempt failed: " + report.error);
                        continue;
                    }
                    if (output_bytes > limits_.max_step_output_bytes ||
                        output_bytes > limits_.max_total_output_bytes -
                            std::min(total_output_bytes, limits_.max_total_output_bytes)) {
                        report.error = "Worker output exceeds the configured output byte budget";
                        emit(job, step, StepStatus::running, attempt, "Attempt failed: " + report.error);
                        continue;
                    }
                    total_output_bytes += output_bytes;
                    report.outputs = std::move(output.outputs);
                    result.outputs.emplace(step.id, report.outputs);
                    previous_step_id = step.id;
                    report.status = StepStatus::succeeded; completed = true;
                    emit(job, step, StepStatus::succeeded, attempt, "Worker completed successfully"); break;
                }
                report.error = output.error.empty() ? "Worker failed without an error message" : std::move(output.error);
            } catch (const std::exception& error) { report.error = error.what(); }
            catch (...) { report.error = "Worker threw an unknown exception"; }
            emit(job, step, StepStatus::running, attempt, "Attempt failed: " + report.error);
        }
        if (!completed) {
            report.status = result.cancelled ? StepStatus::skipped : StepStatus::failed;
            emit(job, step, report.status, report.attempts, report.error);
            result.error = result.cancelled ? "Job cancelled" : "Step '" + step.id + "' failed: " + report.error;
            result.steps.push_back(std::move(report));
            for (++index; index < plan.steps.size(); ++index) {
                StepReport skipped; skipped.step_id = plan.steps[index].id; skipped.tool = plan.steps[index].tool;
                skipped.status = StepStatus::skipped; skipped.error = "Skipped because an earlier step failed";
                result.steps.push_back(std::move(skipped));
            }
            result.cancelled = result.cancelled || cancellation.stop_requested(); return result;
        }
        result.steps.push_back(std::move(report));
    }
    result.success = true; return result;
}
} // namespace moli::engine
