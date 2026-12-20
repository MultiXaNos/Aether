#include <zephyr/kernel.h>

#include "aether/aether.hpp"

#include <array>
#include <cstdint>

namespace {

std::uint64_t uptime_us() {
    return static_cast<std::uint64_t>(
        k_ticks_to_us_floor64(k_uptime_ticks()));
}

class SimulatedIo final : public aether::IoAdapter {
public:
    aether::IoStatus prepare() override {
        inputs[0] = 10;
        return {};
    }

    aether::IoStatus acquire(
        std::array<std::uint32_t, aether::kMaxChannels>& image) override {
        image = inputs;
        return {};
    }

    aether::IoStatus publish(
        const std::array<std::uint32_t, aether::kMaxChannels>& image,
        aether::ChannelMask output_mask) override {
        for (std::size_t channel = 0; channel < aether::kMaxChannels; ++channel) {
            if ((output_mask & (std::uint64_t{1} << channel)) != 0) {
                outputs[channel] = image[channel];
            }
        }
        return {};
    }

    aether::IoStatus apply_safe(const aether::SafeState& safe) override {
        for (std::size_t channel = 0; channel < aether::kMaxChannels; ++channel) {
            if ((safe.output_mask & (std::uint64_t{1} << channel)) != 0) {
                outputs[channel] = safe.values[channel];
            }
        }
        return {};
    }

    std::array<std::uint32_t, aether::kMaxChannels> inputs{};
    std::array<std::uint32_t, aether::kMaxChannels> outputs{};
};

class IncrementTask final : public aether::Task {
public:
    const char* name() const override {
        return "IncrementTask";
    }

    aether::ActivationResult execute(
        const aether::InputImage& inputs,
        aether::OutputImage& outputs,
        const aether::ActivationContext&) override {
        outputs.write(0, inputs.read(0) + 1);
        return aether::ActivationResult::Success;
    }
};

class DoubleTask final : public aether::Task {
public:
    const char* name() const override {
        return "DoubleTask";
    }

    aether::ActivationResult execute(
        const aether::InputImage& inputs,
        aether::OutputImage& outputs,
        const aether::ActivationContext&) override {
        outputs.write(1, inputs.read(0) * 2);
        return aether::ActivationResult::Success;
    }
};

SimulatedIo io;
IncrementTask increment_task;
DoubleTask double_task;
aether::Runtime* runtime = nullptr;

struct TaskWorker {
    k_sem sem;
};

TaskWorker worker0;
TaskWorker worker1;
k_timer timer0;
k_timer timer1;

k_tid_t monitor_tid;

K_THREAD_STACK_DEFINE(worker0_stack, 4096);
K_THREAD_STACK_DEFINE(worker1_stack, 4096);
K_THREAD_STACK_DEFINE(monitor_stack, 2048);
k_thread worker0_thread;
k_thread worker1_thread;
k_thread monitor_thread;

void timer_callback(k_timer* timer) {
    std::size_t task_index = timer == &timer0 ? 0 : 1;
    std::uint32_t period_us =
        task_index == 0 ? 100000 : 200000;
    std::uint64_t now = uptime_us();
    if (runtime->request_activation(task_index, now, now,
                                    now + period_us)) {
        k_sem_give(task_index == 0 ? &worker0.sem : &worker1.sem);
    }
}

void worker0_entry(void*, void*, void*) {
    while (k_sem_take(&worker0.sem, K_FOREVER) == 0) {
        runtime->activate(0, uptime_us(), runtime->deadline(0));
    }
}

void worker1_entry(void*, void*, void*) {
    while (k_sem_take(&worker1.sem, K_FOREVER) == 0) {
        runtime->activate(1, uptime_us(), runtime->deadline(1));
    }
}

void monitor_entry(void*, void*, void*) {
    while (true) {
        k_msleep(10);
        std::uint64_t now = uptime_us();
        if (runtime != nullptr) {
            runtime->check_deadline(0, now);
            runtime->check_deadline(1, now);
        }
    }
}

}  // namespace

int main() {
    k_sem_init(&worker0.sem, 0, 1);
    k_sem_init(&worker1.sem, 0, 1);

    aether::RuntimeConfig config;
    config.task_count = 2;
    config.tasks[0] = aether::TaskConfig{
        &increment_task,
        100000,
        0,
        1u,
        1u << 0,
    };
    config.tasks[1] = aether::TaskConfig{
        &double_task,
        200000,
        1,
        1u,
        1u << 1,
    };
    config.safe_state.output_mask = (1u << 0) | (1u << 1);
    config.safe_state.values[0] = 0;
    config.safe_state.values[1] = 0;

    static aether::Runtime runtime_instance(io, config);
    runtime = &runtime_instance;

    if (!runtime_instance.initialize()) {
        printk("Aether initialization failed: invalid config or I/O\n");
        return 0;
    }
    if (!runtime_instance.start()) {
        printk("Aether start failed\n");
        return 0;
    }

    k_timer_init(&timer0, timer_callback, nullptr);
    k_timer_init(&timer1, timer_callback, nullptr);

    k_thread_create(&worker0_thread, worker0_stack,
                    K_THREAD_STACK_SIZEOF(worker0_stack),
                    worker0_entry, nullptr, nullptr, nullptr,
                    0, 0, K_NO_WAIT);
    k_thread_create(&worker1_thread, worker1_stack,
                    K_THREAD_STACK_SIZEOF(worker1_stack),
                    worker1_entry, nullptr, nullptr, nullptr,
                    1, 0, K_NO_WAIT);
    monitor_tid = k_thread_create(&monitor_thread, monitor_stack,
                                  K_THREAD_STACK_SIZEOF(monitor_stack),
                                  monitor_entry, nullptr, nullptr, nullptr,
                                  -14, 0, K_NO_WAIT);
    k_thread_name_set(&worker0_thread, "aether-task-0");
    k_thread_name_set(&worker1_thread, "aether-task-1");
    k_thread_name_set(&monitor_thread, "aether-monitor");

    k_timer_start(&timer0, K_MSEC(100), K_MSEC(100));
    k_timer_start(&timer1, K_MSEC(200), K_MSEC(200));

    while (true) {
        k_sleep(K_SECONDS(1));
        printk("Aether state=%u first_fault=%u activations=%llu,%llu outputs=%u,%u\n",
               static_cast<unsigned>(runtime_instance.state()),
               static_cast<unsigned>(runtime_instance.first_fault().type),
               static_cast<unsigned long long>(runtime_instance.stats(0).activation_count),
               static_cast<unsigned long long>(runtime_instance.stats(1).activation_count),
               io.outputs[0],
               io.outputs[1]);
    }
}
