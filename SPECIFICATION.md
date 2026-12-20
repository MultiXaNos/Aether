# Aether PLC Runtime Specification

## 1. Purpose and status

This document defines the requirements for Aether's first milestone: a PLC
runtime that relies on Zephyr for scheduling, timekeeping, and peripheral
access. It is the reference for development and reviews. Items marked "to be
decided" are not implemented features.

The first milestone targets testable execution on `native_sim`. A physical
target and its I/O set will be selected later. Aether is not represented as a
functional-safety-certified system.

## 2. Scope

The runtime shall execute PLC programs written in C++, compiled and linked into
the firmware. It shall manage periodic tasks, an explicit I/O cycle, runtime
states, fault detection, and actionable diagnostics. Zephyr provides execution
mechanisms and peripheral interfaces; Aether defines the PLC rules on top of
them.

Out of scope for the first milestone: compilation or interpretation of
IEC 61131-3 languages, dynamic loading, online editing, variable persistence,
industrial protocols, a remote programming interface, redundancy, and
certification. Use of the term PLC does not imply compliance with IEC 61131-3.

## 3. Execution model

- A static configuration declares tasks, their periods and priorities, their
  C++ programs, and required I/O. Invalid configuration shall be rejected
  before entering the running state, with a diagnostic.
- Each task has a periodic activation managed by Zephyr. Its deadline equals
  its period. Application priorities are mapped to Zephyr priorities; the
  configuration shall not prevent deadline monitoring.
- Activations follow a monotonic time grid established at startup: cycle
  execution time shall not be added to the period. No relative ordering is
  guaranteed between tasks at the same priority.
- On each activation, the runtime acquires inputs, executes the program once
  against a consistent input image, and publishes outputs only if the cycle
  succeeds and the runtime is still authorized to do so.
- An activation that has not completed by its deadline is a fault. The runtime
  shall neither start a second instance of the same task nor accumulate
  pending activations for replay. A missed activation is also a fault.
- Programs run in the same firmware and are not isolated from one another by
  hardware. They must complete before their deadlines, must not block
  indefinitely, and must not directly access hardware outputs managed by the
  runtime.

Zephyr scheduling is preemptive according to its configuration and priorities;
the requested period alone is not a real-time guarantee. Interrupts,
non-preemptible sections, and blocking calls must be considered when sizing
the system. The minimum supported period and achievable precision remain to
be measured on each target.

## 4. Inputs, outputs, and data sharing

- For each activation, acquisition produces an input image that remains stable
  while the program executes. This does not promise that all physical inputs
  were sampled simultaneously.
- Computed outputs are staged separately from applied outputs. The runtime
  shall not publish partial results from a program that is still running.
  Physical outputs may still be updated sequentially; this specification does
  not guarantee simultaneous updates.
- A physical output may be owned by only one task. Conflicting ownership is a
  configuration error. Inputs may be read by multiple tasks; their respective
  images are not necessarily acquired at the same time.
- Data shared between tasks requires explicit synchronization. No global
  consistency between images from separate tasks is implied.
- An acquisition or publication error is a fault: it must be reported and
  must not be hidden by a value presented as valid.
- I/O adaptation uses Zephyr interfaces and remains separate from PLC logic.
  For `native_sim`, controllable simulated I/O shall allow the cycle to be
  tested without hardware.

## 5. Runtime states and fault handling

The runtime shall expose at least the following states:

| State | Meaning |
| --- | --- |
| Initializing | Validating configuration and preparing resources and I/O. |
| Ready | Initialization succeeded; outputs are held in their safe state and no PLC tasks are active. |
| Running | Periodic activations are enabled. |
| Faulted | A fault is latched; new activations and normal output publications are prohibited, and a safe-state transition is requested. |
| Stopped | Execution has stopped and outputs are held in their safe state. |

Successful initialization leads to the ready state; an explicit command
authorizes transition to running. A stop request prohibits new activations
and normal publications, requests the safe state, and leads to stopped once
activities have stopped. A fault detected during initialization, execution,
or stopping leads to faulted. Leaving this state requires an explicit action
after the cause has been cleared and it has been verified that previous
activities can no longer publish outputs. Startup and resumption shall not
occur automatically.

Deadline overruns, missed activations, and I/O errors trigger at least a
fault. Diagnostics retain the cause and, when available, the identity of the
task or I/O and the time of detection. The first cause must remain identifiable
even if further faults occur.

The safe state is explicitly defined for each output in the configuration;
it does not necessarily mean zero. On a fault or stop, the runtime prohibits
any subsequent normal publication and requests application of the safe
values. This prohibition must also cover the race between an in-progress
publication and fault detection. Failure to apply the safe state must be
reported; the runtime shall not claim that physical outputs are safe if this
cannot be confirmed.

A blocked C++ task cannot be assumed to be safely cancellable. The runtime
must prevent late results from being published without assuming that the task
has stopped. Deadline monitoring must be able to detect an overrun
independently of the task returning, provided Zephyr and the monitoring
mechanism can still run.

**Safety limitation:** a software fault, a blocked interrupt, power loss, a
failed driver, or a defective physical output may prevent detection or
application of the safe state. A real application must perform a risk analysis
and, where necessary, provide independent protections such as a hardware
watchdog and a safety chain. No functional safety certification or maximum
safe-state transition time is claimed here.

## 6. Diagnostics and observability

The runtime shall make its current state, the first fault cause, and the
information needed to identify the relevant task or I/O available. For each
task, it shall expose at least the activation count, overruns or missed
activations, execution duration, and start lateness. These durations are
measured using a monotonic clock; their resolution and overhead depend on the
target.

Diagnostics shall not block execution indefinitely or hide a fault. Their
transport and format are not prescribed for this milestone.

## 7. First-milestone acceptance criteria

On `native_sim`, with controllable simulated I/O:

1. Valid configuration initializes the runtime to ready. Invalid
   configuration, including an invalid period or two owners for one output,
   cannot enter running and produces a diagnostic.
2. After a start command, multiple periodic tasks each execute their configured
   C++ program. Startup measurements allow verification that there is no
   systematic drift caused by adding cycle execution time to the period, with
   a documented tolerance for the simulation environment.
3. A change to simulated inputs is visible in a subsequent acquisition; the
   program sees a stable image during its activation, and computed outputs are
   published only after the cycle completes successfully.
4. An intentionally overlong program triggers an observable fault without
   reentrancy or activation buildup. Configured safe outputs are requested,
   and a late task return cannot replace them with normal outputs.
5. Acquisition, publication, or safe-state application errors are observable.
   Failure to apply the safe state is not reported as a successful physical
   safe-state transition.
6. Stopping prohibits new normal publications and requests safe outputs. No
   automatic resumption occurs after a fault; explicit resumption is allowed
   only once its preconditions are satisfied.
7. Diagnostics expose the information described in section 6. Measurement
   limitations and commands needed to reproduce the tests are documented
   alongside the implementation.

These functional tests do not prove timing guarantees on a physical board or
the safety of an installation.

## 8. Open decisions

- Zephyr version, toolchain, C++ version, and reproducible build and test
  strategy.
- C++ program API, representation of types and I/O images, configuration
  mechanism, and exact state-command semantics.
- Monitoring mechanism, period granularity, resource limits, priority policy,
  and timing budget on each target.
- Synchronization for inter-task communication and precise start, stop, and
  resumption behavior when a task is blocked.
- First physical board, drivers, I/O mapping, and means of confirming the
  values actually applied.
- Logging policy, diagnostic format, and watchdog strategy appropriate to
  the target's risk analysis.
