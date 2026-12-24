#include "moli/memory/memory_manager.hpp"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <limits>
#include <string>
#include <stdexcept>
#include <utility>

namespace moli::memory {
namespace {
std::uint64_t saturating_add(std::uint64_t a, std::uint64_t b) noexcept {
    return b > std::numeric_limits<std::uint64_t>::max() - a
        ? std::numeric_limits<std::uint64_t>::max() : a + b;
}
std::uint64_t fraction_of(std::uint64_t value, double fraction) noexcept {
    return static_cast<std::uint64_t>(static_cast<long double>(value) * fraction);
}

bool path_is_within(const std::filesystem::path& candidate,
                    const std::filesystem::path& root) {
    const auto relative = candidate.lexically_relative(root);
    return !relative.empty() && !relative.is_absolute() &&
           *relative.begin() != "..";
}

bool read_unsigned_file(const std::filesystem::path& path, std::uint64_t& value) {
    std::ifstream input(path);
    std::string token;
    if (!(input >> token) || token == "max") return false;
    try {
        std::size_t consumed = 0;
        value = std::stoull(token, &consumed);
        return consumed == token.size();
    } catch (...) { return false; }
}

void apply_cgroup_hierarchy(MemorySnapshot& snapshot,
                            const std::filesystem::path& mount,
                            const std::filesystem::path& relative,
                            const char* limit_file, const char* usage_file,
                            std::uint64_t unlimited_floor) {
    if (relative.is_absolute()) return;
    auto directory = (mount / relative).lexically_normal();
    const auto normalized_mount = mount.lexically_normal();
    if (directory != normalized_mount && !path_is_within(directory, normalized_mount)) return;
    for (;;) {
        std::uint64_t limit = 0, usage = 0;
        if (read_unsigned_file(directory / limit_file, limit) &&
            limit < unlimited_floor &&
            read_unsigned_file(directory / usage_file, usage)) {
            snapshot.total_bytes = std::min(snapshot.total_bytes, limit);
            const auto remaining = limit > usage ? limit - usage : 0;
            snapshot.available_bytes = std::min(snapshot.available_bytes, remaining);
        }
        if (directory == normalized_mount) break;
        const auto parent = directory.parent_path();
        if (parent == directory || (parent != normalized_mount &&
            !path_is_within(parent, normalized_mount))) break;
        directory = parent;
    }
}

void apply_cgroup_memory_limits(MemorySnapshot& snapshot) {
    namespace fs = std::filesystem;
    std::ifstream groups("/proc/self/cgroup");
    std::string line;
    fs::path v2_relative;
    fs::path v1_relative;
    bool has_v2 = false;
    bool has_v1_memory = false;
    while (std::getline(groups, line)) {
        const auto first = line.find(':');
        const auto second = first == std::string::npos ? first : line.find(':', first + 1);
        if (first == std::string::npos || second == std::string::npos) continue;
        const auto controllers = line.substr(first + 1, second - first - 1);
        const auto path = line.substr(second + 1);
        if (path.empty() || path.front() != '/') continue;
        if (controllers.empty()) {
            v2_relative = fs::path(path).relative_path();
            has_v2 = true;
        } else if (controllers.find("memory") != std::string::npos) {
            v1_relative = fs::path(path).relative_path();
            has_v1_memory = true;
        }
    }
    if (has_v2) {
        apply_cgroup_hierarchy(snapshot, "/sys/fs/cgroup", v2_relative,
                               "memory.max", "memory.current",
                               std::numeric_limits<std::uint64_t>::max());
    } else if (has_v1_memory) {
        apply_cgroup_hierarchy(snapshot, "/sys/fs/cgroup/memory", v1_relative,
                               "memory.limit_in_bytes", "memory.usage_in_bytes",
                               (std::uint64_t{1} << 60));
    }
}
}

MemoryGovernor::MemoryGovernor(Policy policy) : policy_(policy) {
    // Reject NaN and infinities explicitly: ordered comparisons with NaN are
    // false, so range checks alone do not validate floating-point policy.
    if (!std::isfinite(policy_.reserve_fraction) ||
        !std::isfinite(policy_.critical_threshold) ||
        !std::isfinite(policy_.high_threshold) ||
        !std::isfinite(policy_.moderate_threshold) ||
        policy_.reserve_fraction < 0.0 || policy_.reserve_fraction >= 1.0 ||
        policy_.critical_threshold < 0.0 ||
        policy_.high_threshold < policy_.critical_threshold ||
        policy_.moderate_threshold < policy_.high_threshold ||
        policy_.moderate_threshold > 1.0 ||
        policy_.max_concurrent_jobs == 0) {
        throw std::invalid_argument("Invalid memory policy");
    }
}
Pressure MemoryGovernor::classify(const MemorySnapshot& s) const noexcept {
    if (!s.valid || s.total_bytes == 0) return Pressure::critical;
    const double ratio = static_cast<double>(s.available_bytes) / static_cast<double>(s.total_bytes);
    if (ratio <= policy_.critical_threshold) return Pressure::critical;
    if (ratio <= policy_.high_threshold) return Pressure::high;
    if (ratio <= policy_.moderate_threshold) return Pressure::moderate;
    return Pressure::normal;
}
Admission MemoryGovernor::assess(const MemorySnapshot& s, std::uint64_t requested,
                                 std::uint64_t reserved) const {
    Admission a;
    a.pressure = classify(s);
    if (!s.valid || s.total_bytes == 0) {
        a.reason = "Memory telemetry unavailable; workload admission is fail-closed";
        return a;
    }
    if (a.pressure == Pressure::critical) {
        a.reason = "Critical memory pressure; wait for memory recovery";
        return a;
    }
    const auto safety = std::max(policy_.reserve_bytes, fraction_of(s.total_bytes, policy_.reserve_fraction));
    const auto occupied = saturating_add(reserved, safety);
    a.usable_bytes = s.available_bytes > occupied ? s.available_bytes - occupied : 0;
    if (requested == 0 || requested > a.usable_bytes) {
        a.reason = "Insufficient safe memory budget for this workload";
        return a;
    }
    if (a.pressure == Pressure::high && requested > a.usable_bytes / 2) {
        a.reason = "High memory pressure; defer large workloads";
        return a;
    }
    a.allowed = true;
    a.reason = "Memory budget available";
    return a;
}
std::size_t MemoryGovernor::concurrency_limit(const MemorySnapshot& s) const noexcept {
    return classify(s) == Pressure::normal ? policy_.max_concurrent_jobs : 1;
}

MemoryAdmissionController::MemoryAdmissionController(MemoryGovernor governor, SnapshotProvider probe)
    : governor_(std::move(governor)), probe_(probe ? std::move(probe) : SnapshotProvider{read_system_memory}) {}

Admission MemoryAdmissionController::acquire(const std::string& id, std::uint64_t requested) {
    Admission denied;
    if (id.empty() || requested == 0) {
        denied.reason = "Reservation ID and requested memory must be non-empty";
        return denied;
    }
    MemorySnapshot snapshot;
    try { snapshot = probe_(); } catch (...) { snapshot = {}; }
    std::lock_guard lock(mutex_);
    if (reservations_.contains(id)) {
        denied.reason = "Duplicate active memory reservation: " + id;
        return denied;
    }
    if (reservations_.size() >= governor_.concurrency_limit(snapshot)) {
        denied.pressure = governor_.classify(snapshot);
        denied.reason = "Configured concurrent workload limit has been reached";
        return denied;
    }
    auto admission = governor_.assess(snapshot, requested, reserved_bytes_);
    if (!admission.allowed) return admission;
    reservations_.emplace(id, requested);
    reserved_bytes_ = saturating_add(reserved_bytes_, requested);
    return admission;
}
bool MemoryAdmissionController::release(const std::string& id) noexcept {
    std::lock_guard lock(mutex_);
    const auto it = reservations_.find(id);
    if (it == reservations_.end()) return false;
    reserved_bytes_ -= it->second;
    reservations_.erase(it);
    return true;
}
std::uint64_t MemoryAdmissionController::reserved_bytes() const {
    std::lock_guard lock(mutex_);
    return reserved_bytes_;
}
std::size_t MemoryAdmissionController::active_reservations() const {
    std::lock_guard lock(mutex_);
    return reservations_.size();
}

WorkQueue::WorkQueue(MemoryGovernor governor) : governor_(std::move(governor)) {}
bool WorkQueue::enqueue(WorkItem item) {
    if (item.id.empty() || item.tool.empty() || item.estimated_memory_bytes == 0) return false;
    std::lock_guard lock(mutex_);
    const auto duplicate = [&](const WorkItem& w) { return w.id == item.id; };
    if (std::any_of(pending_.begin(), pending_.end(), duplicate) ||
        std::any_of(active_.begin(), active_.end(), [&](const StartedWork& w) { return w.item.id == item.id; }))
        return false;
    item.sequence = next_sequence_++;
    pending_.push_back(std::move(item));
    return true;
}
std::optional<StartedWork> WorkQueue::try_start_next() {
    return try_start_next(read_system_memory());
}
std::optional<StartedWork> WorkQueue::try_start_next(const MemorySnapshot& snapshot) {
    std::lock_guard lock(mutex_);
    if (active_.size() >= governor_.concurrency_limit(snapshot) || pending_.empty()) return std::nullopt;
    std::stable_sort(pending_.begin(), pending_.end(), [](const WorkItem& a, const WorkItem& b) {
        if (a.priority != b.priority) return a.priority > b.priority;
        return a.sequence < b.sequence;
    });
    std::uint64_t reserved = 0;
    for (const auto& work : active_) reserved = saturating_add(reserved, work.reserved_bytes);
    if (!governor_.assess(snapshot, pending_.front().estimated_memory_bytes, reserved).allowed)
        return std::nullopt;
    StartedWork started{pending_.front(), pending_.front().estimated_memory_bytes};
    pending_.erase(pending_.begin());
    active_.push_back(started);
    return started;
}
bool WorkQueue::complete(const std::string& id) {
    std::lock_guard lock(mutex_);
    const auto it = std::find_if(active_.begin(), active_.end(), [&](const StartedWork& w) { return w.item.id == id; });
    if (it == active_.end()) return false;
    active_.erase(it);
    return true;
}
std::size_t WorkQueue::queued() const { std::lock_guard lock(mutex_); return pending_.size(); }
std::size_t WorkQueue::running() const { std::lock_guard lock(mutex_); return active_.size(); }
std::uint64_t WorkQueue::reserved_bytes() const {
    std::lock_guard lock(mutex_);
    std::uint64_t total = 0;
    for (const auto& work : active_) total = saturating_add(total, work.reserved_bytes);
    return total;
}
MemorySnapshot read_system_memory() noexcept {
    MemorySnapshot s;
#if defined(__linux__)
    std::ifstream input("/proc/meminfo");
    std::string key, unit;
    std::uint64_t value = 0, total_kb = 0, available_kb = 0, free_kb = 0, buffers_kb = 0, cached_kb = 0;
    while (input >> key >> value >> unit) {
        if (key == "MemTotal:") total_kb = value;
        else if (key == "MemAvailable:") available_kb = value;
        else if (key == "MemFree:") free_kb = value;
        else if (key == "Buffers:") buffers_kb = value;
        else if (key == "Cached:") cached_kb = value;
    }
    if (total_kb > 0) {
        s.total_bytes = total_kb * 1024ULL;
        const auto available = available_kb > 0 ? available_kb : free_kb + buffers_kb + cached_kb;
        const std::uint64_t available_bytes = available * std::uint64_t{1024};
        s.available_bytes = std::min<std::uint64_t>(s.total_bytes, available_bytes);
        std::ifstream status("/proc/self/status");
        while (status >> key) {
            if (key == "VmRSS:") { status >> value >> unit; s.process_bytes = value * 1024ULL; break; }
            std::string rest;
            std::getline(status, rest);
        }
        s.valid = true;
        // Host telemetry alone overstates available memory in containers.
        // Apply the tightest finite limit/usage pair from the leaf cgroup and
        // each ancestor so parent quotas are respected as well.
        apply_cgroup_memory_limits(s);
    }
#endif
    return s;
}
} // namespace moli::memory
