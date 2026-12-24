#include "moli/memory/memory_manager.hpp"
#include <cassert>
#include <cstdint>
#include <limits>
#include <stdexcept>
using namespace moli::memory;

int main() {
#if defined(__linux__)
    const auto detected_memory = read_system_memory();
    assert(detected_memory.valid);
    assert(detected_memory.total_bytes > 0);
    assert(detected_memory.available_bytes <= detected_memory.total_bytes);
#endif

    Policy policy;
    policy.reserve_bytes = 100;
    policy.reserve_fraction = 0.10;
    policy.max_concurrent_jobs = 1;
    MemoryGovernor governor(policy);

    // NaN bypasses ordinary less-than/greater-than range checks.
    Policy invalid_policy = policy;
    invalid_policy.reserve_fraction = std::numeric_limits<double>::quiet_NaN();
    bool rejected_non_finite = false;
    try { MemoryGovernor invalid(invalid_policy); }
    catch (const std::invalid_argument&) { rejected_non_finite = true; }
    assert(rejected_non_finite);

    MemorySnapshot healthy{10000, 8000, 1000, true};
    assert(governor.classify(healthy) == Pressure::normal);
    assert(governor.assess(healthy, 1000).allowed);

    MemorySnapshot unknown{};
    assert(!governor.assess(unknown, 1).allowed);

    MemorySnapshot critical{10000, 500, 9000, true};
    assert(governor.classify(critical) == Pressure::critical);
    assert(!governor.assess(critical, 10).allowed);

    WorkQueue queue(governor);
    assert(queue.enqueue({"render", "ffmpeg", 1000, 1, 0}));
    assert(queue.enqueue({"infer", "onnx", 500, 5, 0}));
    assert(!queue.enqueue({"infer", "onnx", 500, 5, 0}));
    assert(queue.queued() == 2);

    auto first = queue.try_start_next(healthy);
    assert(first.has_value());
    assert(first->item.id == "infer"); // priority order
    assert(queue.running() == 1);
    assert(!queue.try_start_next(healthy)); // one permit at a time
    assert(queue.reserved_bytes() == 500);
    assert(queue.complete("infer"));
    assert(!queue.complete("infer"));

    auto second = queue.try_start_next(healthy);
    assert(second.has_value() && second->item.id == "render");
    assert(queue.complete("render"));
    assert(queue.queued() == 0 && queue.running() == 0);

    MemoryAdmissionController controller(governor, [&] { return healthy; });
    assert(controller.acquire("job-a:render", 100).allowed);
    const auto concurrency_blocked = controller.acquire("job-b:render", 100);
    assert(!concurrency_blocked.allowed);
    assert(concurrency_blocked.reason.find("concurrent workload limit") != std::string::npos);
    assert(controller.release("job-a:render"));

    assert(controller.acquire("job-a:render", 4000).allowed);
    assert(controller.reserved_bytes() == 4000);
    const auto blocked = controller.acquire("job-b:render", 4000);
    assert(!blocked.allowed);
    assert(controller.active_reservations() == 1);
    assert(controller.release("job-a:render"));
    assert(controller.reserved_bytes() == 0);
    assert(!controller.release("job-a:render"));
    return 0;
}
