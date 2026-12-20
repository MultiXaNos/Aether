#include "aether/aether.hpp"

#include <cassert>
#include <cstdint>
#include <iostream>

namespace {

class SimulatedIo final : public aether::IoAdapter {
public:
    aether::IoStatus prepare() override {
        return {};
    }

    aether::IoStatus acquire(
        std::array<std::uint32_t, aether::kMaxChannels>& inputs) override {
        if (acquisition_error) {
            return {aether::IoStatus::Code::AcquisitionFailed};
        }
        inputs[0] = 42;
        return {};
    }

    aether::IoStatus publish(
        const std::array<std::uint32_t, aether::kMaxChannels>& outputs,
        aether::ChannelMask) override {
        if (publication_error) {
            return {aether::IoStatus::Code::PublicationFailed};
        }
        published_output = outputs[1];
        return {};
    }

    aether::IoStatus apply_safe(const aether::SafeState& safe) override {
        if (safe_error) {
            return {aether::IoStatus::Code::SafeStateFailed};
        }
        safe_applied = true;
        safe_output = safe.values[1];
        return {};
    }

    bool acquisition_error = false;
    bool publication_error = false;
    bool safe_error = false;
    bool safe_applied = false;
    std::uint32_t published_output = 0;
    std::uint32_t safe_output = 0;
};

class ExampleTask final : public aether::Task {
public:
    const char* name() const override {
        return "ExampleTask";
    }

    aether::ActivationResult execute(
        const aether::InputImage& inputs,
        aether::OutputImage& outputs,
        const aether::ActivationContext&) override {
        outputs.write(1, inputs.read(0) + 1);
        return aether::ActivationResult::Success;
    }
};

void test_valid_task_cycle() {
    SimulatedIo io;
    ExampleTask task;
    aether::RuntimeConfig config;
    config.task_count = 1;
    config.tasks[0] = aether::TaskConfig{
        &task,
        1000,
        0,
        1u,
        1u << 1,
    };
    config.safe_state.output_mask = 1u << 1;
    config.safe_state.values[1] = 7;

    aether::Runtime runtime(io, config);
    assert(runtime.initialize());
    assert(runtime.state() == aether::RuntimeState::Ready);
    assert(runtime.start());
    assert(runtime.state() == aether::RuntimeState::Running);
    assert(runtime.request_activation(0, 1000, 1010, 2000));
    assert(runtime.activate(0, 1100, 2000));
    assert(io.published_output == 43);
    assert(runtime.stats(0).activation_count == 1);
    assert(runtime.stats(0).last_execution_us == 90);
}

void test_duplicate_output_owner_is_invalid() {
    SimulatedIo io;
    ExampleTask task;
    aether::RuntimeConfig config;
    config.task_count = 2;
    config.tasks[0] = aether::TaskConfig{&task, 1000, 0, 1u, 1u << 3};
    config.tasks[1] = aether::TaskConfig{&task, 1000, 0, 1u, 1u << 3};

    aether::Runtime runtime(io, config);
    assert(!runtime.initialize());
    assert(runtime.state() == aether::RuntimeState::Faulted);
    assert(runtime.first_fault().type ==
           aether::FaultType::InvalidConfiguration);
}

void test_overrun_and_late_result() {
    SimulatedIo io;
    ExampleTask task;
    aether::RuntimeConfig config;
    config.task_count = 1;
    config.tasks[0] = aether::TaskConfig{
        &task,
        1000,
        0,
        1u,
        1u << 1,
    };
    config.safe_state.output_mask = 1u << 1;
    config.safe_state.values[1] = 9;

    aether::Runtime runtime(io, config);
    assert(runtime.initialize());
    assert(runtime.start());
    assert(runtime.request_activation(0, 1000, 1010, 2000));
    assert(!runtime.activate(0, 2100, 2000));
    assert(runtime.state() == aether::RuntimeState::Faulted);
    assert(runtime.first_fault().type == aether::FaultType::Deadline);
    assert(io.safe_applied);
    assert(io.safe_output == 9);
}

void test_acquisition_and_safe_state_errors() {
    SimulatedIo io;
    io.acquisition_error = true;
    ExampleTask task;
    aether::RuntimeConfig config;
    config.task_count = 1;
    config.tasks[0] = aether::TaskConfig{
        &task,
        1000,
        0,
        1u,
        1u << 1,
    };
    config.safe_state.output_mask = 1u << 1;
    config.safe_state.values[1] = 0;

    aether::Runtime runtime(io, config);
    assert(runtime.initialize());
    assert(runtime.start());
    assert(runtime.request_activation(0, 1000, 1010, 2000));
    assert(!runtime.activate(0, 1100, 2000));
    assert(runtime.first_fault().type == aether::FaultType::Acquisition);
    assert(runtime.stop() == false);
}

void test_stop_requests_safe_state() {
    SimulatedIo io;
    ExampleTask task;
    aether::RuntimeConfig config;
    config.task_count = 1;
    config.tasks[0] = aether::TaskConfig{
        &task,
        1000,
        0,
        1u,
        1u << 1,
    };
    config.safe_state.output_mask = 1u << 1;
    config.safe_state.values[1] = 12;

    aether::Runtime runtime(io, config);
    assert(runtime.initialize());
    assert(runtime.start());
    assert(runtime.stop());
    assert(runtime.state() == aether::RuntimeState::Stopped);
    assert(io.safe_applied);
    assert(io.safe_output == 12);
    assert(!runtime.start());
}

}  // namespace

int main() {
    test_valid_task_cycle();
    test_duplicate_output_owner_is_invalid();
    test_overrun_and_late_result();
    test_acquisition_and_safe_state_errors();
    test_stop_requests_safe_state();
    std::cout << "Aether runtime tests passed\n";
    return 0;
}
