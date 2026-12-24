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
    test_observer_failure_is_isolated();
    return 0;
}
