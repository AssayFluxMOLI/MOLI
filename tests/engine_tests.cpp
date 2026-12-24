#include "moli/engine/engine.hpp"
#include <cassert>
#include <memory>
#include <stdexcept>
#include <string>
#include <utility>
using namespace moli::engine;

namespace {
class EchoTool final : public Tool {
public:
    explicit EchoTool(std::string name) : name_(std::move(name)) {}
    std::string name() const override { return name_; }
    ToolResult execute(const ToolContext& context, const Payload& inputs) override {
        Payload output = inputs;
        output["job_id"] = context.job.id;
        output["prior_step_count"] = context.prior_outputs.size();
        if (context.previous_output && context.previous_output->contains("result")) {
            output["previous_result"] = context.previous_output->at("result");
            output["previous_step_id"] = context.previous_step_id;
        }
        output["result"] = name_ + "-complete";
        return ToolResult::ok(std::move(output));
    }
private:
    std::string name_;
};

class SchemaTool final : public Tool {
public:
    explicit SchemaTool(int& calls) : calls_(calls) {}
    std::string name() const override { return "schema"; }
    Payload input_schema() const override {
        return Payload{
            {"type", "object"},
            {"required", {"caption"}},
            {"properties", {{"caption", {{"type", "string"}, {"minLength", 2}}}}}
        };
    }
    ToolResult execute(const ToolContext&, const Payload&) override {
        ++calls_;
        return ToolResult::ok(Payload{{"ran", true}});
    }
private:
    int& calls_;
};

void test_worker_input_schema_validation() {
    ToolRegistry registry;
    int calls = 0;
    registry.add(std::make_shared<SchemaTool>(calls));
    Engine engine(registry);
    JobPlan invalid{{{"schema-step", "schema", Payload{{"caption", "x"}}, 1}}};
    const auto rejected = engine.run(JobRequest{"schema-invalid", "validate schema", Payload::object()}, invalid);
    assert(!rejected.success && calls == 0);
    assert(rejected.error.find("Input validation failed") != std::string::npos);

    JobPlan valid{{{"schema-step", "schema", Payload{{"caption", "okay"}}, 1}}};
    const auto accepted = engine.run(JobRequest{"schema-valid", "validate schema", Payload::object()}, valid);
    assert(accepted.success && calls == 1);
}

class RetryTool final : public Tool {
public:
    std::string name() const override { return "retry"; }
    ToolResult execute(const ToolContext&, const Payload&) override {
        if (++calls_ == 1) return ToolResult::fail("transient");
        return ToolResult::ok(Payload{{"result", "retried"}});
    }
    int calls_{0};
};

class FailingTool final : public Tool {
public:
    std::string name() const override { return "fail"; }
    ToolResult execute(const ToolContext&, const Payload&) override {
        return ToolResult::fail("intentional test failure");
    }
};

class MemoryEstimateTool final : public Tool {
public:
    explicit MemoryEstimateTool(int& calls) : calls_(calls) {}
    std::string name() const override { return "memory-estimate"; }
    std::uint64_t estimated_memory_bytes(const Payload&) const noexcept override {
        return 128ULL * 1024ULL * 1024ULL;
    }
    ToolResult execute(const ToolContext&, const Payload&) override {
        ++calls_;
        return ToolResult::ok(Payload{{"ran", true}});
    }
private:
    int& calls_;
};

void test_memory_admission_gate() {
    ToolRegistry registry;
    int calls = 0;
    registry.add(std::make_shared<MemoryEstimateTool>(calls));
    EngineOptions options;
    options.memory_policy.reserve_bytes = 64ULL * 1024ULL * 1024ULL;
    options.memory_policy.reserve_fraction = 0.10;
    options.memory_probe = [] {
        return moli::memory::MemorySnapshot{2ULL * 1024ULL * 1024ULL * 1024ULL,
            1024ULL * 1024ULL * 1024ULL, 16ULL * 1024ULL * 1024ULL, true};
    };
    Engine allowed(registry, {}, options);
    JobRequest job{"memory-ok", "admitted workload", Payload::object()};
    JobPlan plan{{{"work", "memory-estimate", Payload::object(), 1}}};
    const auto accepted = allowed.run(job, plan);
    assert(accepted.success && calls == 1);

    options.memory_probe = [] {
        return moli::memory::MemorySnapshot{1024ULL * 1024ULL * 1024ULL,
            100ULL * 1024ULL * 1024ULL, 16ULL * 1024ULL * 1024ULL, true};
    };
    Engine denied(registry, {}, options);
    const auto rejected = denied.run(JobRequest{"memory-low", "must wait", Payload::object()}, plan);
    assert(!rejected.success && calls == 1);
    assert(rejected.error.find("Resource admission denied") != std::string::npos);

    options.memory_probe = [] { return moli::memory::MemorySnapshot{}; };
    Engine fail_closed(registry, {}, options);
    const auto unavailable = fail_closed.run(JobRequest{"memory-unknown", "must fail closed", Payload::object()}, plan);
    assert(!unavailable.success && calls == 1);
    assert(unavailable.error.find("telemetry unavailable") != std::string::npos);
}

void test_sequential_handoff() {
    ToolRegistry registry;
    registry.add(std::make_shared<EchoTool>("prepare"));
    registry.add(std::make_shared<EchoTool>("render"));
    registry.add(std::make_shared<EchoTool>("finish"));
    Engine engine(registry);
    JobRequest job{"job-1", "prepare then render", Payload{{"asset", "clip.mp4"}}};
    JobPlan plan{{{"z-prepare", "prepare", Payload::object(), 1},
                  {"m-render", "render", Payload{{"quality", "high"}}, 1},
                  {"a-finish", "finish", Payload::object(), 1}}};
    const auto result = engine.run(job, plan);
    assert(result.success && result.steps.size() == 3);
    assert(result.steps[0].status == StepStatus::succeeded);
    assert(result.steps[1].status == StepStatus::succeeded);
    assert(result.outputs.at("m-render").at("previous_result") == "prepare-complete");
    assert(result.outputs.at("m-render").at("quality") == "high");
    assert(result.outputs.at("m-render").at("job_id") == "job-1");
    assert(result.outputs.at("a-finish").at("previous_result") == "render-complete");
    assert(result.outputs.at("a-finish").at("previous_step_id") == "m-render");
}

void test_retry() {
    ToolRegistry registry;
    registry.add(std::make_shared<RetryTool>());
    Engine engine(registry);
    JobRequest job{"job-retry", "retry once", Payload::object()};
    JobPlan plan{{{"retry-step", "retry", Payload::object(), 2}}};
    const auto result = engine.run(job, plan);
    assert(result.success);
    assert(result.steps.front().attempts == 2);
    assert(result.outputs.at("retry-step").at("result") == "retried");
}

void test_failure_stops_pipeline() {
    ToolRegistry registry;
    registry.add(std::make_shared<FailingTool>());
    registry.add(std::make_shared<EchoTool>("must-not-run"));
    Engine engine(registry);
    JobRequest job{"job-2", "failure handling", Payload::object()};
    JobPlan plan{{{"bad", "fail", Payload::object(), 1},
                  {"later", "must-not-run", Payload::object(), 1}}};
    const auto result = engine.run(job, plan);
    assert(!result.success && result.steps.size() == 2);
    assert(result.steps[0].status == StepStatus::failed);
    assert(result.steps[1].status == StepStatus::skipped);
    assert(result.outputs.empty());
}

void test_plan_validated_before_execution() {
    ToolRegistry registry;
    registry.add(std::make_shared<EchoTool>("known"));
    Engine engine(registry);
    JobRequest job{"job-3", "validation", Payload::object()};
    JobPlan plan{{{"first", "known", Payload::object(), 1},
                  {"second", "missing", Payload::object(), 1}}};
    const auto result = engine.run(job, plan);
    assert(!result.success && result.steps.empty());
    assert(result.error.find("missing") != std::string::npos);
}

void test_engine_resource_budgets() {
    ToolRegistry registry;
    int calls = 0;
    registry.add(std::make_shared<SchemaTool>(calls));

    EngineOptions plan_limits;
    plan_limits.limits.max_plan_steps = 1;
    Engine one_step_engine(registry, {}, plan_limits);
    JobPlan two_steps{{{"one", "schema", Payload{{"caption", "okay"}}, 1},
                       {"two", "schema", Payload{{"caption", "okay"}}, 1}}};
    const auto too_many_steps = one_step_engine.run(
        JobRequest{"budget-steps", "reject excessive plan", Payload::object()}, two_steps);
    assert(!too_many_steps.success && calls == 0);
    assert(too_many_steps.error.find("step limit") != std::string::npos);

    EngineOptions retry_limits;
    retry_limits.limits.max_attempts_per_step = 1;
    retry_limits.limits.max_total_attempts = 1;
    Engine one_attempt_engine(registry, {}, retry_limits);
    JobPlan retries{{{"retry", "schema", Payload{{"caption", "okay"}}, 2}}};
    const auto too_many_retries = one_attempt_engine.run(
        JobRequest{"budget-retries", "reject excessive retries", Payload::object()}, retries);
    assert(!too_many_retries.success && calls == 0);
    assert(too_many_retries.error.find("attempt budget") != std::string::npos);

    EngineOptions input_limits;
    input_limits.limits.max_job_input_bytes = 8;
    Engine small_input_engine(registry, {}, input_limits);
    const auto oversized_job = small_input_engine.run(
        JobRequest{"budget-input", "reject oversized input", Payload{{"payload", "too large"}}},
        JobPlan{{{"step", "schema", Payload{{"caption", "okay"}}, 1}}});
    assert(!oversized_job.success && calls == 0);
    assert(oversized_job.error.find("job inputs") != std::string::npos);

    EngineOptions output_limits;
    output_limits.limits.max_step_output_bytes = 8;
    ToolRegistry output_registry;
    output_registry.add(std::make_shared<EchoTool>("large-output"));
    Engine bounded_output_engine(output_registry, {}, output_limits);
    const auto oversized_output = bounded_output_engine.run(
        JobRequest{"budget-output", "reject oversized output", Payload::object()},
        JobPlan{{{"step", "large-output", Payload::object(), 1}}});
    assert(!oversized_output.success);
    assert(oversized_output.error.find("output byte budget") != std::string::npos);
}


class CountingPlanner final : public JobPlanner {
public:
    explicit CountingPlanner(int& calls) : calls_(calls) {}
    JobPlan create_plan(const JobRequest&, const ToolRegistry&) override {
        ++calls_;
        return JobPlan{{{"step", "known", Payload::object(), 1}}};
    }
private:
    int& calls_;
};

void test_planning_cancellation() {
    ToolRegistry registry;
    registry.add(std::make_shared<EchoTool>("known"));
    Engine engine(registry);
    int calls = 0;
    CountingPlanner planner(calls);
    std::stop_source cancellation;
    cancellation.request_stop();
    const auto result = engine.run(
        JobRequest{"cancel-planning", "cancel before planning", Payload::object()},
        planner, cancellation.get_token());
    assert(!result.success && result.cancelled);
    assert(result.error == "Job cancelled before planning");
    assert(calls == 0);
}

void test_observer_failure_is_isolated() {
    ToolRegistry registry;
    registry.add(std::make_shared<EchoTool>("safe"));
    Engine engine(registry, [](const EngineEvent&) { throw std::runtime_error("observer failure"); });
    JobRequest job{"job-events", "observer isolation", Payload::object()};
    JobPlan plan{{{"safe-step", "safe", Payload::object(), 1}}};
    assert(engine.run(job, plan).success);
}
}

int main() {
    test_memory_admission_gate();
    test_worker_input_schema_validation();
    test_sequential_handoff();
    test_retry();
    test_failure_stops_pipeline();
    test_plan_validated_before_execution();
    test_engine_resource_budgets();
    test_observer_failure_is_isolated();
    test_planning_cancellation();
    return 0;
}
