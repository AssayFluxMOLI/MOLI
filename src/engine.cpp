#include "moli/engine/engine.hpp"
#include <exception>
#include <stdexcept>
#include <utility>

namespace moli::engine {
namespace {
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
                memory::MemoryGovernor(options.memory_policy), std::move(options.memory_probe))) {}
void Engine::emit(const JobRequest& job, const Step& step, StepStatus status,
                  std::size_t attempt, const std::string& message) const noexcept {
    if (!events_) return;
    try { events_(EngineEvent{job.id, step.id, status, attempt, message}); } catch (...) {}
}
JobResult Engine::run(const JobRequest& job, JobPlanner& planner, std::stop_token cancellation) const {
    try { return run(job, planner.create_plan(job, tools_), cancellation); }
    catch (const std::exception& error) {
        JobResult result; result.job_id = job.id; result.error = std::string("Planning failed: ") + error.what(); return result;
    } catch (...) {
        JobResult result; result.job_id = job.id; result.error = "Planning failed with an unknown error"; return result;
    }
}
JobResult Engine::run(const JobRequest& job, const JobPlan& plan, std::stop_token cancellation) const {
    JobResult result; result.job_id = job.id;
    if (job.id.empty()) { result.error = "Job id cannot be empty"; return result; }
    if (job.goal.empty()) { result.error = "Job goal cannot be empty"; return result; }
    if (!job.inputs.is_object()) { result.error = "Job inputs must be a JSON object"; return result; }
    if (plan.steps.empty()) { result.error = "Job plan must contain at least one step"; return result; }
    std::map<std::string, bool> step_ids;
    for (const auto& step : plan.steps) {
        if (step.id.empty() || step.tool.empty()) { result.error = "Every step must have a non-empty id and worker identity"; return result; }
        if (!step_ids.emplace(step.id, true).second) { result.error = "Duplicate step id: " + step.id; return result; }
        if (!tools_.contains(step.tool)) { result.error = "Worker is not registered (name or codename): " + step.tool; return result; }
        if (step.max_attempts == 0) { result.error = "Step max_attempts must be at least one: " + step.id; return result; }
        if (!step.inputs.is_object()) { result.error = "Step inputs must be a JSON object: " + step.id; return result; }
    }
    std::string previous_step_id;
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
        for (std::size_t attempt = 1; attempt <= step.max_attempts; ++attempt) {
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
