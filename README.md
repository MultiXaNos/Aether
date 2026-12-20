# Aether

The [PLC runtime specification](SPECIFICATION.md) describes the scope and
requirements of the first Zephyr-based milestone.

## First implementation

This repository contains a portable C++ runtime core, a static user-task API,
and a Zephyr native-sim application.

### Architecture

```mermaid
flowchart LR
    U["User PLC task"]
    API["Public task API"]
    CFG["Static configuration"]
    RT["Runtime coordinator"]
    MON["Deadline monitor"]
    IO["I/O image manager"]
    ADAPT["I/O adapter"]
    SAFE["Safe-state coordinator"]
    DIAG["Diagnostics"]

    U --> API --> CFG --> RT
    RT --> IO --> ADAPT
    RT --> MON --> RT
    RT --> SAFE --> ADAPT
    RT --> DIAG
```

- The **public API** is in `include/aether/aether.hpp`. Tasks implement
  `aether::Task` and receive immutable inputs and staged outputs through
  `aether::InputImage` and `aether::OutputImage`.
- **Static configuration** is `aether::RuntimeConfig`. It validates periods,
  task pointers, output ownership, and safe-state coverage before Ready.
- The **runtime coordinator** owns state transitions, activation overlap,
  staged publication, and the first-fault latch.
- The **I/O adapter** is the only layer that acquires or publishes physical or
  simulated values. The adapter interface is `aether::IoAdapter`.
- The **native-sim sample** in `samples/native-sim` demonstrates two C++ tasks
  and a controllable simulated I/O adapter.

### Create a PLC task

```cpp
class MyTask final : public aether::Task {
public:
    const char* name() const override {
        return "MyTask";
    }

    aether::ActivationResult execute(
        const aether::InputImage& inputs,
        aether::OutputImage& outputs,
        const aether::ActivationContext&) override {
        outputs.write(0, inputs.read(0) + 1);
        return aether::ActivationResult::Success;
    }
};
```

Register the task statically:

```cpp
aether::RuntimeConfig config;
config.task_count = 1;
config.tasks[0] = aether::TaskConfig{
    &my_task,
    100000, // period in microseconds
    0,      // application/Zephyr priority
    1u,     // input channel mask
    1u,     // output channel mask
};
config.safe_state.output_mask = 1u;
config.safe_state.values[0] = 0;

aether::Runtime runtime(io_adapter, config);
runtime.initialize();
runtime.start();
```

Task code must not publish directly or access hardware. The runtime acquires one
stable input image, invokes the task once, and publishes staged outputs only after
successful execution and positive publication authorization.

## Build and test

The portable runtime tests use CMake:

```sh
cmake -S . -B build -G Ninja
cmake --build build
ctest --test-dir build --output-on-failure
```

The native-sim application uses Zephyr v4.1.0 and a host toolchain:

```sh
export ZEPHYR_BASE=/path/to/zephyr
export ZEPHYR_TOOLCHAIN_VARIANT=host
west build -b native_sim samples/native-sim -d build-native-sim --pristine
west build -d build-native-sim -t run
```

The native-sim sample demonstrates 100 ms and 200 ms periodic tasks. Native-sim
timing is a functional test environment, not a physical real-time guarantee.