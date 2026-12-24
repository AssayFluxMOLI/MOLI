#include "moli/engine/engine.hpp"
#include <exception>
#include <stdexcept>
#include <utility>

namespace moli::engine {
ToolResult ToolResult::ok(Payload outputs) {
    return ToolResult{true, std::move(outputs), {}};
}
ToolResult ToolResult::fail(std::string error) {
    return ToolResult{false, Payload::object(), std::move(error)};
}

void ToolRegistry::add(std::shared_ptr<Tool> tool) {
    if (!tool) throw std::invalid_argument("Cannot register a null tool");
    const auto tool_name = tool->name();
    if (tool_name.empty()) throw std::invalid_argument("Tool name cannot be empty");
    const auto [it, inserted] = tools_.emplace(tool_name, std::move(tool));
    if (!inserted) throw std::invalid_argument("Tool already registered: " + it->first);
}
std::shared_ptr<Tool> ToolRegistry::find(const std::string& name) const {
    const auto it = tools_.find(name);
    return it == tools_.end() ? nullptr : it->second;
}
bool ToolRegistry::contains(const std::string& name) const {
    return static_cast<bool>(find(name));
}

std::vector<ToolDescriptor> ToolRegistry::describe() const {
    std::vector<ToolDescriptor> descriptors;
    descriptors.reserve(tools_.size());
    for (const auto& [name, tool] : tools_) {
        descriptors.push_back(ToolDescriptor{name, tool->description(), tool->input_schema()});
    }
    return descriptors;
}

Engine::Engine(const ToolRegistry& tools, EventHandler events)
    : tools_(tools), events_(std::move(events)) {}

void Engine::emit(const JobRequest& job, const Step& step, StepStatus status,
                  std::size_t attempt, const std::string& message) const noexcept {
    if (!events_) return;
    try {
        events_(EngineEvent{job.id, step.id, status, attempt, message});
    } catch (...) {
        // Observability callbacks must never interrupt media processing.
    }
}

JobResult Engine::run(const JobRequest& job, JobPlanner& planner,
                      std::stop_token cancellation) const {
    try {
        return run(job, planner.create_plan(job, tools_), cancellation);
    } catch (const std::exception& error) {
        JobResult result;
        result.job_id = job.id;
        result.error = std::string("Planning failed: ") + error.what();
        return result;
    } catch (...) {
        JobResult result;
        result.job_id = job.id;
        result.error = "Planning failed with an unknown error";
        return result;
    }
}

JobResult Engine::run(const JobRequest& job, const JobPlan& plan,
                      std::stop_token cancellation) const {
    JobResult result;
    result.job_id = job.id;
    if (job.id.empty()) { result.error = "Job id cannot be empty"; return result; }
    if (job.goal.empty()) { result.error = "Job goal cannot be empty"; return result; }
    if (!job.inputs.is_object()) { result.error = "Job inputs must be a JSON object"; return result; }
    if (plan.steps.empty()) { result.error = "Job plan must contain at least one step"; return result; }

    // Validate the entire plan before the first tool is allowed to run.
    std::map<std::string, bool> step_ids;
    for (const auto& step : plan.steps) {
        if (step.id.empty() || step.tool.empty()) {
            result.error = "Every step must have a non-empty id and tool name";
            return result;
        }
        if (!step_ids.emplace(step.id, true).second) {
            result.error = "Duplicate step id: " + step.id;
            return result;
        }
        if (!tools_.contains(step.tool)) {
            result.error = "Tool is not registered: " + step.tool;
            return result;
        }
        if (step.max_attempts == 0) {
            result.error = "Step max_attempts must be at least one: " + step.id;
            return result;
        }
        if (!step.inputs.is_object()) {
            result.error = "Step inputs must be a JSON object: " + step.id;
            return result;
        }
    }

    for (std::size_t index = 0; index < plan.steps.size(); ++index) {
        const auto& step = plan.steps[index];
        StepReport report;
        report.step_id = step.id;
        report.tool = step.tool;

        if (cancellation.stop_requested()) {
            result.cancelled = true;
            report.status = StepStatus::skipped;
            report.error = "Job cancelled before step execution";
            result.steps.push_back(std::move(report));
            for (++index; index < plan.steps.size(); ++index) {
                StepReport skipped;
                skipped.step_id = plan.steps[index].id;
                skipped.tool = plan.steps[index].tool;
                skipped.status = StepStatus::skipped;
                skipped.error = "Skipped because the job was cancelled";
                result.steps.push_back(std::move(skipped));
            }
            result.error = "Job cancelled";
            return result;
        }

        const auto tool = tools_.find(step.tool);
        report.status = StepStatus::running;
        emit(job, step, StepStatus::running, 0, "Step started");
        bool completed = false;

        for (std::size_t attempt = 1; attempt <= step.max_attempts; ++attempt) {
            if (cancellation.stop_requested()) {
                result.cancelled = true;
                report.error = "Job cancelled during step execution";
                break;
            }
            report.attempts = attempt;
            try {
                const ToolContext context{job, step, result.outputs, cancellation};
                auto tool_result = tool->execute(context, step.inputs);
                if (tool_result.success) {
                    report.outputs = std::move(tool_result.outputs);
                    result.outputs.emplace(step.id, report.outputs);
                    report.status = StepStatus::succeeded;
                    completed = true;
                    emit(job, step, StepStatus::succeeded, attempt,
                         "Step completed successfully");
                    break;
                }
                report.error = tool_result.error.empty()
                    ? "Tool reported failure without an error message"
                    : std::move(tool_result.error);
            } catch (const std::exception& error) {
                report.error = error.what();
            } catch (...) {
                report.error = "Tool threw an unknown exception";
            }
            emit(job, step, StepStatus::running, attempt,
                 "Attempt failed: " + report.error);
        }

        if (!completed) {
            report.status = result.cancelled ? StepStatus::skipped : StepStatus::failed;
            emit(job, step, report.status, report.attempts, report.error);
            result.error = result.cancelled ? "Job cancelled"
                : "Step '" + step.id + "' failed: " + report.error;
            result.steps.push_back(std::move(report));
            for (++index; index < plan.steps.size(); ++index) {
                StepReport skipped;
                skipped.step_id = plan.steps[index].id;
                skipped.tool = plan.steps[index].tool;
                skipped.status = StepStatus::skipped;
                skipped.error = "Skipped because an earlier step failed";
                result.steps.push_back(std::move(skipped));
            }
            result.cancelled = result.cancelled || cancellation.stop_requested();
            return result;
        }
        result.steps.push_back(std::move(report));
    }

    result.success = true;
    return result;
}
} // namespace moli::engine
