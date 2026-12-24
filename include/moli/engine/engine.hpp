#pragma once
#include <cstddef>
#include <functional>
#include <map>
#include <memory>
#include <nlohmann/json.hpp>
#include "moli/memory/memory_manager.hpp"
#include <stop_token>
#include <stdexcept>
#include <string>
#include <vector>

namespace moli::engine {
using Payload = nlohmann::json;
using StepOutputs = std::map<std::string, Payload>;

struct JobRequest { std::string id; std::string goal; Payload inputs{Payload::object()}; };
struct Step { std::string id; std::string tool; Payload inputs{Payload::object()}; std::size_t max_attempts{1}; };
struct JobPlan { std::vector<Step> steps; };
struct ToolContext {
    const JobRequest& job;
    const Step& step;
    const StepOutputs& prior_outputs;
    std::stop_token cancellation;
    const Payload* previous_output{nullptr};
    std::string previous_step_id;
};
struct ToolResult {
    bool success{false};
    Payload outputs{Payload::object()};
    std::string error;
    static ToolResult ok(Payload outputs = Payload::object());
    static ToolResult fail(std::string error);
};
struct ToolDescriptor {
    std::string name;
    std::string codename;
    std::string description;
    Payload input_schema{Payload::object()};
};

class Tool {
public:
    virtual ~Tool() = default;
    [[nodiscard]] virtual std::string name() const = 0;
    // Short, stable worker identity used by plans and the UI (e.g. VISION).
    [[nodiscard]] virtual std::string codename() const { return name(); }
    [[nodiscard]] virtual std::string description() const { return {}; }
    [[nodiscard]] virtual Payload input_schema() const { return Payload::object(); }
    [[nodiscard]] virtual std::uint64_t estimated_memory_bytes(const Payload&) const noexcept { return 64ULL * 1024ULL * 1024ULL; }
    virtual ToolResult execute(const ToolContext& context, const Payload& inputs) = 0;
};

class ToolRegistry {
public:
    void add(std::shared_ptr<Tool> tool);
    [[nodiscard]] std::shared_ptr<Tool> find(const std::string& name_or_codename) const;
    [[nodiscard]] bool contains(const std::string& name_or_codename) const;
    [[nodiscard]] std::vector<ToolDescriptor> describe() const;
private:
    std::map<std::string, std::shared_ptr<Tool>> tools_;
    std::map<std::string, std::string> codenames_;
};

class JobPlanner {
public:
    virtual ~JobPlanner() = default;
    virtual JobPlan create_plan(const JobRequest& job, const ToolRegistry& tools) = 0;
    // Backward-compatible cancellation-aware entry point for planners. Existing
    // planners inherit the preflight cancellation check; long-running planners
    // should override this overload and pass the token into their backend.
    virtual JobPlan create_plan(const JobRequest& job, const ToolRegistry& tools,
                                std::stop_token cancellation) {
        if (cancellation.stop_requested())
            throw std::runtime_error("Job planning cancelled");
        return create_plan(job, tools);
    }
};
enum class StepStatus { pending, running, succeeded, failed, skipped };
struct StepReport {
    std::string step_id;
    std::string tool;
    StepStatus status{StepStatus::pending};
    std::size_t attempts{0};
    Payload outputs{Payload::object()};
    std::string error;
};
struct EngineEvent { std::string job_id; std::string step_id; StepStatus status{StepStatus::pending}; std::size_t attempt{0}; std::string message; };
using EventHandler = std::function<void(const EngineEvent&)>;
struct JobResult {
    bool success{false};
    bool cancelled{false};
    std::string job_id;
    std::string error;
    StepOutputs outputs;
    std::vector<StepReport> steps;
};

struct EngineLimits {
    std::size_t max_plan_steps{128};
    std::size_t max_attempts_per_step{3};
    std::size_t max_total_attempts{256};
    std::size_t max_job_input_bytes{4U * 1024U * 1024U};
    std::size_t max_step_input_bytes{4U * 1024U * 1024U};
    std::size_t max_step_output_bytes{16U * 1024U * 1024U};
    std::size_t max_total_output_bytes{64U * 1024U * 1024U};
};

struct EngineOptions {
    EngineLimits limits{};
    memory::Policy memory_policy{};
    std::function<memory::MemorySnapshot()> memory_probe{memory::read_system_memory};
    std::shared_ptr<memory::MemoryAdmissionController> admission_controller;
};

class Engine {
public:
    explicit Engine(const ToolRegistry& tools, EventHandler events = {}, EngineOptions options = {});
    [[nodiscard]] JobResult run(const JobRequest& job, const JobPlan& plan, std::stop_token cancellation = {}) const;
    [[nodiscard]] JobResult run(const JobRequest& job, JobPlanner& planner, std::stop_token cancellation = {}) const;
private:
    const ToolRegistry& tools_;
    EventHandler events_;
    std::shared_ptr<memory::MemoryAdmissionController> admission_controller_;
    EngineLimits limits_;
    void emit(const JobRequest&, const Step&, StepStatus, std::size_t, const std::string&) const noexcept;
};
} // namespace moli::engine
