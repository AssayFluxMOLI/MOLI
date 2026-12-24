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
        if (!context.prior_outputs.empty())
            output["previous_result"] = context.prior_outputs.rbegin()->second.at("result");
        output["result"] = name_ + "-complete";
        return ToolResult::ok(std::move(output));
    }
private:
    std::string name_;
};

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

void test_sequential_handoff() {
    ToolRegistry registry;
    registry.add(std::make_shared<EchoTool>("prepare"));
    registry.add(std::make_shared<EchoTool>("render"));
    Engine engine(registry);
    JobRequest job{"job-1", "prepare then render", Payload{{"asset", "clip.mp4"}}};
    JobPlan plan{{{"prepare-step", "prepare", Payload::object(), 1},
                  {"render-step", "render", Payload{{"quality", "high"}}, 1}}};
    const auto result = engine.run(job, plan);
    assert(result.success && result.steps.size() == 2);
    assert(result.steps[0].status == StepStatus::succeeded);
    assert(result.steps[1].status == StepStatus::succeeded);
    assert(result.outputs.at("render-step").at("previous_result") == "prepare-complete");
    assert(result.outputs.at("render-step").at("quality") == "high");
    assert(result.outputs.at("render-step").at("job_id") == "job-1");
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
    test_sequential_handoff();
    test_retry();
    test_failure_stops_pipeline();
    test_plan_validated_before_execution();
    test_observer_failure_is_isolated();
    return 0;
}
