#include "moli/memory/memory_manager.hpp"

#include <algorithm>
#include <cmath>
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
    }
#endif
    return s;
}
} // namespace moli::memory
