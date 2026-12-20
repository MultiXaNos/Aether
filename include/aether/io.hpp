#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

namespace aether {

inline constexpr std::size_t kMaxChannels = 64;
using ChannelMask = std::uint64_t;

struct IoStatus {
    enum class Code : std::uint8_t {
        Success,
        AcquisitionFailed,
        PublicationFailed,
        SafeStateFailed,
        NotInitialized,
    };

    Code code = Code::Success;
};

class InputImage {
public:
    explicit InputImage(const std::array<std::uint32_t, kMaxChannels>& values)
        : values_(values) {}

    std::uint32_t read(std::size_t channel) const {
        return channel < kMaxChannels ? values_[channel] : 0;
    }

private:
    const std::array<std::uint32_t, kMaxChannels>& values_;
};

class OutputImage {
public:
    explicit OutputImage(std::array<std::uint32_t, kMaxChannels>& values)
        : values_(values) {}

    void write(std::size_t channel, std::uint32_t value) {
        if (channel < kMaxChannels) {
            values_[channel] = value;
        }
    }

    std::uint32_t read(std::size_t channel) const {
        return channel < kMaxChannels ? values_[channel] : 0;
    }

private:
    std::array<std::uint32_t, kMaxChannels>& values_;
};

struct SafeState {
    std::array<std::uint32_t, kMaxChannels> values{};
    ChannelMask output_mask{};
};

class IoAdapter {
public:
    virtual ~IoAdapter() = default;
    virtual IoStatus prepare() = 0;
    virtual IoStatus acquire(std::array<std::uint32_t, kMaxChannels>& inputs) = 0;
    virtual IoStatus publish(const std::array<std::uint32_t, kMaxChannels>& outputs,
                             ChannelMask output_mask) = 0;
    virtual IoStatus apply_safe(const SafeState& safe_state) = 0;
};

}  // namespace aether
