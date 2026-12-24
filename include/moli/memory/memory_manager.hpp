#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

namespace moli::memory {

enum class Pressure { normal, moderate, high, critical };

struct MemorySnapshot {
    std::uint64_t total_bytes{0};
    std::uint64_t available_bytes{0};
    std::uint64_t process_bytes{0};
    bool valid{false};
};

struct Policy {
    std::uint64_t reserve_bytes{256ULL * 1024ULL * 1024ULL};
    double reserve_fraction{0.15};
    double moderate_threshold{0.25};
    double high_threshold{0.15};
    double critical_threshold{0.08};
    std::size_t max_concurrent_jobs{1};
};

struct Admission {
    bool allowed{false};
    Pressure pressure{Pressure::critical};
    std::uint64_t usable_bytes{0};
    std::string reason;
};

struct WorkItem {
    std::string id;
    std::string tool;
    std::uint64_t estimated_memory_bytes{0};
    int priority{0};
    std::uint64_t sequence{0};
};

struct StartedWork {
    WorkItem item;
    std::uint64_t reserved_bytes{0};
};

class MemoryGovernor {
public:
    explicit MemoryGovernor(Policy policy = {});
    [[nodiscard]] Pressure classify(const MemorySnapshot& snapshot) const noexcept;
    [[nodiscard]] Admission assess(const MemorySnapshot& snapshot,
                                   std::uint64_t requested_bytes,
                                   std::uint64_t already_reserved_bytes = 0) const;
    [[nodiscard]] std::size_t concurrency_limit(const MemorySnapshot& snapshot) const noexcept;
    [[nodiscard]] const Policy& policy() const noexcept { return policy_; }
private:
    Policy policy_;
};

[[nodiscard]] MemorySnapshot read_system_memory() noexcept;

class MemoryAdmissionController {
public:
    using SnapshotProvider = std::function<MemorySnapshot()>;
    explicit MemoryAdmissionController(MemoryGovernor governor = MemoryGovernor{},
                                       SnapshotProvider probe = read_system_memory);
    [[nodiscard]] Admission acquire(const std::string& reservation_id,
                                    std::uint64_t requested_bytes);
    bool release(const std::string& reservation_id) noexcept;
    [[nodiscard]] std::uint64_t reserved_bytes() const;
    [[nodiscard]] std::size_t active_reservations() const;
private:
    MemoryGovernor governor_;
    SnapshotProvider probe_;
    mutable std::mutex mutex_;
    std::map<std::string, std::uint64_t> reservations_;
    std::uint64_t reserved_bytes_{0};
};

class WorkQueue {
public:
    explicit WorkQueue(MemoryGovernor governor = MemoryGovernor{});
    bool enqueue(WorkItem item);
    // Samples current device memory automatically before granting a work permit.
    [[nodiscard]] std::optional<StartedWork> try_start_next();
    // Deterministic overload for tests and externally supplied telemetry.
    [[nodiscard]] std::optional<StartedWork> try_start_next(const MemorySnapshot& snapshot);
    bool complete(const std::string& id);
    [[nodiscard]] std::size_t queued() const;
    [[nodiscard]] std::size_t running() const;
    [[nodiscard]] std::uint64_t reserved_bytes() const;
private:
    MemoryGovernor governor_;
    mutable std::mutex mutex_;
    std::vector<WorkItem> pending_;
    std::vector<StartedWork> active_;
    std::uint64_t next_sequence_{0};
};

} // namespace moli::memory
