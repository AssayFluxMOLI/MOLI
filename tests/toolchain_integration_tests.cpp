#include "moli/engine/engine.hpp"

#include <cassert>
#include <memory>
#include <string>
#include <utility>
#include <vector>

using namespace moli::engine;

namespace {
class StageTool final : public Tool {
public:
    StageTool(std::string name, std::string expected_input)
        : name_(std::move(name)), expected_input_(std::move(expected_input)) {}

    std::string name() const override { return name_; }
    std::string description() const override { return "Integration-test stage: " + name_; }

    ToolResult execute(const ToolContext& context, const Payload& inputs) override {
        if (context.cancellation.stop_requested())
            return ToolResult::fail("cancelled");
        if (!expected_input_.empty()) {
            const auto it = context.prior_outputs.find(expected_input_);
            if (it == context.prior_outputs.end())
                return ToolResult::fail("required predecessor output is missing: " + expected_input_);
            if (!it->second.contains("status") || it->second["status"] != "passed")
                return ToolResult::fail("predecessor did not pass: " + expected_input_);
        }
        Payload output{
            {"stage", name_},
            {"status", "passed"},
            {"job_id", context.job.id},
            {"received_prior_outputs", context.prior_outputs.size()},
            {"input", inputs}
        };
        if (!context.prior_outputs.empty())
            output["previous_stage"] = context.prior_outputs.rbegin()->first;
        return ToolResult::ok(std::move(output));
    }

private:
    std::string name_;
    std::string expected_input_;
};

class PipelinePlanner final : public JobPlanner {
public:
    JobPlan create_plan(const JobRequest&, const ToolRegistry&) override {
        return JobPlan{{
            {"inspect", "inspect", Payload{{"scope", "all-upstream-projects"}}, 1},
            {"quality", "quality", Payload{{"policy", "static-quality-gates"}}, 1},
            {"test", "test", Payload{{"suite", "integration"}}, 1},
            {"deliver", "deliver", Payload{{"format", "structured-result"}}, 1}
        }};
    }
};

void verify_pipeline(const JobResult& result) {
    assert(result.success);
    assert(!result.cancelled);
    assert(result.error.empty());
    assert(result.steps.size() == 4);
    assert(result.steps[0].status == StepStatus::succeeded);
    assert(result.steps[1].status == StepStatus::succeeded);
    assert(result.steps[2].status == StepStatus::succeeded);
    assert(result.steps[3].status == StepStatus::succeeded);
    assert(result.outputs.size() == 4);
    assert(result.outputs.at("inspect").at("status") == "passed");
    assert(result.outputs.at("quality").at("received_prior_outputs") == 1);
    assert(result.outputs.at("test").at("received_prior_outputs") == 2);
    assert(result.outputs.at("deliver").at("received_prior_outputs") == 3);
    assert(result.outputs.at("deliver").at("job_id") == "integration-job");
    assert(result.outputs.at("deliver").at("input").at("format") == "structured-result");
}
}

int main() {
    ToolRegistry tools;
    tools.add(std::make_shared<StageTool>("inspect", ""));
    tools.add(std::make_shared<StageTool>("quality", "inspect"));
    tools.add(std::make_shared<StageTool>("test", "quality"));
    tools.add(std::make_shared<StageTool>("deliver", "test"));

    std::vector<EngineEvent> events;
    Engine engine(tools, [&events](const EngineEvent& event) { events.push_back(event); });
    JobRequest request{"integration-job", "audit, validate, test and deliver", Payload{{"repository", "MOLI"}}};
    PipelinePlanner planner;
    const auto result = engine.run(request, planner);

    verify_pipeline(result);
    assert(events.size() >= 8);
    assert(events.front().step_id == "inspect");
    assert(events.back().step_id == "deliver");
    assert(events.back().status == StepStatus::succeeded);
    return 0;
}
