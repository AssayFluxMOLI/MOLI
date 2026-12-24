#include "moli/engine/engine.hpp"
#include <cassert>
#include <memory>
#include <stdexcept>
#include <string>

using namespace moli::engine;

namespace {
class Worker final : public Tool {
public:
    std::string name() const override { return "ffmpeg.media.probe"; }
    std::string codename() const override { return "LENS"; }
    std::string description() const override { return "Probe media metadata"; }
    ToolResult execute(const ToolContext&, const Payload& input) override {
        return ToolResult::ok(Payload{{"worker", "LENS"}, {"asset", input.at("asset")}});
    }
};
}
int main() {
    ToolRegistry registry;
    registry.add(std::make_shared<Worker>());
    assert(registry.contains("LENS"));
    assert(registry.contains("ffmpeg.media.probe"));
    assert(registry.find("LENS") == registry.find("ffmpeg.media.probe"));
    const auto descriptors = registry.describe();
    assert(descriptors.size() == 1);
    assert(descriptors.front().codename == "LENS");
    Engine engine(registry);
    JobRequest job{"worker-job", "probe video", Payload::object()};
    JobPlan plan{{{"probe", "LENS", Payload{{"asset", "sample.mp4"}}, 1}}};
    const auto result = engine.run(job, plan);
    assert(result.success);
    assert(result.outputs.at("probe").at("worker") == "LENS");
    assert(result.outputs.at("probe").at("asset") == "sample.mp4");
    bool rejected = false;
    try { registry.add(std::make_shared<Worker>()); }
    catch (const std::invalid_argument&) { rejected = true; }
    assert(rejected);
    return 0;
}
