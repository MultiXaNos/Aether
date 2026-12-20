#pragma once

#include <cstddef>
#include <cstdint>

#include "aether/io.hpp"

namespace aether {

struct ActivationContext {
    std::uint64_t activation;
    std::uint64_t scheduled_time_us;
    std::uint64_t deadline_us;
};

enum class ActivationResult : std::uint8_t {
    Success,
    Failure,
};

class Task {
public:
    virtual ~Task() = default;
    virtual const char* name() const = 0;
    virtual ActivationResult execute(const InputImage& inputs,
                                     OutputImage& outputs,
                                     const ActivationContext& context) = 0;
};

}  // namespace aether
