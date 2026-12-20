#pragma once

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>

#include "aether/io.hpp"
#include "aether/task.hpp"

namespace aether {

inline constexpr std::size_t kMaxTasks = 16;

struct TaskConfig {
    Task* task;
    std::uint32_t period_us;
    std::int16_t zephyr_priority;
    ChannelMask input_mask;
    ChannelMask output_mask;
};

struct RuntimeConfig {
    std::array<TaskConfig, kMaxTasks> tasks{};
    std::size_t task_count = 0;
    SafeState safe_state{};
};

enum class RuntimeState : std::uint8_t {
    Initializing,
    Ready,
    Running,
    Faulted,
    Stopped,
};

enum class FaultType : std::uint8_t {
    None,
    InvalidConfiguration,
    Acquisition,
    Publication,
    SafeState,
    Deadline,
    MissedActivation,
    TaskFailure,
};

struct Fault {
    FaultType type = FaultType::None;
    std::size_t task_index = kMaxTasks;
    std::size_t io_channel = kMaxChannels;
    std::uint64_t time_us = 0;
};

struct TaskStats {
    std::uint64_t activation_count = 0;
    std::uint64_t missed_activation_count = 0;
    std::uint64_t overrun_count = 0;
    std::uint64_t last_execution_us = 0;
    std::uint64_t start_lateness_us = 0;
};

class Runtime {
public:
    Runtime(IoAdapter& io, const RuntimeConfig& config);

    bool initialize();
    bool start();
    bool stop();
    bool clear_fault();

    bool request_activation(std::size_t task_index,
                            std::uint64_t scheduled_time_us,
                            std::uint64_t actual_start_us,
                            std::uint64_t deadline_us);
    bool activate(std::size_t task_index,
                  std::uint64_t now_us,
                  std::uint64_t deadline_us);
    bool check_deadline(std::size_t task_index, std::uint64_t now_us);

    RuntimeState state() const { return state_.load(std::memory_order_acquire); }
    const Fault& first_fault() const { return first_fault_; }
    const TaskStats& stats(std::size_t task_index) const;

    bool in_progress(std::size_t task_index) const;
    bool publication_authorized() const;
    std::uint64_t deadline(std::size_t task_index) const;

private:
    bool validate_config() const;
    void latch_fault(Fault fault);
    void enter_faulted(Fault fault);
    bool apply_safe_state();
    bool lock_publication();
    void unlock_publication();

    IoAdapter& io_;
    RuntimeConfig config_;
    std::array<std::uint32_t, kMaxChannels> inputs_{};
    std::array<std::uint32_t, kMaxChannels> staged_outputs_{};
    std::array<TaskStats, kMaxTasks> stats_{};
    std::array<std::atomic_bool, kMaxTasks> in_progress_{};
    std::array<std::uint64_t, kMaxTasks> deadlines_{};
    std::array<std::uint64_t, kMaxTasks> activation_starts_{};

    std::atomic<RuntimeState> state_{RuntimeState::Initializing};
    std::atomic_bool publication_authorized_{false};
    std::atomic_bool faulted_{false};
    std::atomic_bool publication_lock_{false};
    Fault first_fault_{};
};

}  // namespace aether
