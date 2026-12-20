#include "aether/runtime.hpp"

#include <new>

namespace aether {

Runtime::Runtime(IoAdapter& io, const RuntimeConfig& config)
    : io_(io), config_(config) {
    for (auto& active : in_progress_) {
        active.store(false, std::memory_order_relaxed);
    }
    deadlines_.fill(0);
    activation_starts_.fill(0);
}

bool Runtime::validate_config() const {
    if (config_.task_count == 0 || config_.task_count > kMaxTasks) {
        return false;
    }

    std::uint64_t outputs_owned = 0;
    for (std::size_t i = 0; i < config_.task_count; ++i) {
        const TaskConfig& task = config_.tasks[i];
        if (task.task == nullptr || task.period_us == 0 ||
            task.zephyr_priority < -16 || task.zephyr_priority > 15) {
            return false;
        }
        if (task.output_mask & outputs_owned) {
            return false;
        }
        outputs_owned |= task.output_mask;

        if ((task.output_mask & ~config_.safe_state.output_mask) != 0) {
            return false;
        }
    }

    if ((config_.safe_state.output_mask & ~outputs_owned) != 0) {
        return false;
    }
    return true;
}

bool Runtime::initialize() {
    state_.store(RuntimeState::Initializing, std::memory_order_release);
    first_fault_ = Fault{};
    faulted_.store(false, std::memory_order_release);
    publication_authorized_.store(false, std::memory_order_release);

    if (!validate_config()) {
        latch_fault(Fault{
            FaultType::InvalidConfiguration,
            kMaxTasks,
            kMaxChannels,
            0,
        });
        enter_faulted(first_fault_);
        return false;
    }

    if (io_.prepare().code != IoStatus::Code::Success) {
        latch_fault(Fault{
            FaultType::Acquisition,
            kMaxTasks,
            kMaxChannels,
            0,
        });
        enter_faulted(first_fault_);
        return false;
    }

    state_.store(RuntimeState::Ready, std::memory_order_release);
    return true;
}

bool Runtime::start() {
    if (state_.load(std::memory_order_acquire) != RuntimeState::Ready) {
        return false;
    }
    publication_authorized_.store(true, std::memory_order_release);
    state_.store(RuntimeState::Running, std::memory_order_release);
    return true;
}

bool Runtime::stop() {
    if (state_.load(std::memory_order_acquire) == RuntimeState::Faulted) {
        return false;
    }
    if (!lock_publication()) {
        return false;
    }
    publication_authorized_.store(false, std::memory_order_release);
    state_.store(RuntimeState::Stopped, std::memory_order_release);
    const bool applied = apply_safe_state();
    if (!applied) {
        faulted_.store(true, std::memory_order_release);
        state_.store(RuntimeState::Faulted, std::memory_order_release);
    }
    unlock_publication();
    return applied;
}

bool Runtime::clear_fault() {
    if (state_.load(std::memory_order_acquire) != RuntimeState::Faulted) {
        return false;
    }
    for (std::size_t i = 0; i < config_.task_count; ++i) {
        if (in_progress(i)) {
            return false;
        }
    }
    publication_authorized_.store(false, std::memory_order_release);
    faulted_.store(false, std::memory_order_release);
    first_fault_ = Fault{};
    state_.store(RuntimeState::Ready, std::memory_order_release);
    return true;
}

bool Runtime::request_activation(std::size_t task_index,
                                 std::uint64_t scheduled_time_us,
                                 std::uint64_t actual_start_us,
                                 std::uint64_t deadline_us) {
    if (task_index >= config_.task_count ||
        state_.load(std::memory_order_acquire) != RuntimeState::Running) {
        return false;
    }

    bool expected = false;
    if (!in_progress_[task_index].compare_exchange_strong(
            expected, true, std::memory_order_acq_rel,
            std::memory_order_acquire)) {
        latch_fault(Fault{
            FaultType::MissedActivation,
            task_index,
            kMaxChannels,
            scheduled_time_us,
        });
        enter_faulted(first_fault_);
        return false;
    }

    deadlines_[task_index] = deadline_us;
    stats_[task_index].activation_count++;
    activation_starts_[task_index] = actual_start_us;
    if (actual_start_us > scheduled_time_us) {
        stats_[task_index].start_lateness_us =
            actual_start_us - scheduled_time_us;
    }
    return true;
}

bool Runtime::activate(std::size_t task_index,
                       std::uint64_t now_us,
                       std::uint64_t deadline_us) {
    if (task_index >= config_.task_count ||
        state_.load(std::memory_order_acquire) != RuntimeState::Running ||
        !in_progress_[task_index].load(std::memory_order_acquire)) {
        return false;
    }

    IoStatus acquisition = io_.acquire(inputs_);
    if (acquisition.code != IoStatus::Code::Success) {
        in_progress_[task_index].store(false, std::memory_order_release);
        latch_fault(Fault{
            FaultType::Acquisition,
            task_index,
            kMaxChannels,
            now_us,
        });
        enter_faulted(first_fault_);
        return false;
    }

    staged_outputs_.fill(0);
    const InputImage input(inputs_);
    OutputImage output(staged_outputs_);
    ActivationContext context{
        stats_[task_index].activation_count,
        now_us,
        deadline_us,
    };

    ActivationResult result =
        config_.tasks[task_index].task->execute(input, output, context);
    const std::uint64_t started_us = activation_starts_[task_index];
    stats_[task_index].last_execution_us =
        now_us >= started_us ? now_us - started_us : 0;

    if (now_us > deadline_us) {
        in_progress_[task_index].store(false, std::memory_order_release);
        stats_[task_index].overrun_count++;
        latch_fault(Fault{
            FaultType::Deadline,
            task_index,
            kMaxChannels,
            now_us,
        });
        enter_faulted(first_fault_);
        return false;
    }

    if (result != ActivationResult::Success) {
        in_progress_[task_index].store(false, std::memory_order_release);
        latch_fault(Fault{
            FaultType::TaskFailure,
            task_index,
            kMaxChannels,
            now_us,
        });
        enter_faulted(first_fault_);
        return false;
    }

    if (!lock_publication()) {
        in_progress_[task_index].store(false, std::memory_order_release);
        return false;
    }

    if (!publication_authorized_.load(std::memory_order_acquire) ||
        state_.load(std::memory_order_acquire) != RuntimeState::Running) {
        unlock_publication();
        in_progress_[task_index].store(false, std::memory_order_release);
        return false;
    }

    IoStatus publication = io_.publish(staged_outputs_,
                                       config_.tasks[task_index].output_mask);
    unlock_publication();
    if (publication.code != IoStatus::Code::Success) {
        in_progress_[task_index].store(false, std::memory_order_release);
        latch_fault(Fault{
            FaultType::Publication,
            task_index,
            kMaxChannels,
            now_us,
        });
        enter_faulted(first_fault_);
        return false;
    }

    in_progress_[task_index].store(false, std::memory_order_release);
    return true;
}

bool Runtime::check_deadline(std::size_t task_index, std::uint64_t now_us) {
    if (task_index >= config_.task_count ||
        state_.load(std::memory_order_acquire) != RuntimeState::Running ||
        !in_progress_[task_index].load(std::memory_order_acquire)) {
        return true;
    }
    if (now_us > deadlines_[task_index]) {
        stats_[task_index].overrun_count++;
        latch_fault(Fault{
            FaultType::Deadline,
            task_index,
            kMaxChannels,
            now_us,
        });
        enter_faulted(first_fault_);
        return false;
    }
    return true;
}

void Runtime::latch_fault(Fault fault) {
    if (first_fault_.type == FaultType::None) {
        first_fault_ = fault;
    }
}

void Runtime::enter_faulted(Fault fault) {
    latch_fault(fault);
    lock_publication();
    publication_authorized_.store(false, std::memory_order_release);
    faulted_.store(true, std::memory_order_release);
    state_.store(RuntimeState::Faulted, std::memory_order_release);
    apply_safe_state();
    unlock_publication();
}

bool Runtime::apply_safe_state() {
    IoStatus result = io_.apply_safe(config_.safe_state);
    if (result.code != IoStatus::Code::Success) {
        latch_fault(Fault{
            FaultType::SafeState,
            kMaxTasks,
            kMaxChannels,
            0,
        });
        return false;
    }
    return true;
}

bool Runtime::lock_publication() {
    bool expected = false;
    while (!publication_lock_.compare_exchange_weak(
        expected, true, std::memory_order_acquire,
        std::memory_order_relaxed)) {
        expected = false;
    }
    return true;
}

void Runtime::unlock_publication() {
    publication_lock_.store(false, std::memory_order_release);
}

bool Runtime::in_progress(std::size_t task_index) const {
    return task_index < kMaxTasks &&
           in_progress_[task_index].load(std::memory_order_acquire);
}

bool Runtime::publication_authorized() const {
    return publication_authorized_.load(std::memory_order_acquire);
}

std::uint64_t Runtime::deadline(std::size_t task_index) const {
    return task_index < kMaxTasks ? deadlines_[task_index] : 0;
}

const TaskStats& Runtime::stats(std::size_t task_index) const {
    if (task_index >= kMaxTasks) {
        static const TaskStats empty{};
        return empty;
    }
    return stats_[task_index];
}

}  // namespace aether
