#pragma once
#include <cstddef>
#include <cstdint>

namespace HostBuild {
inline constexpr uint32_t Timestamp = 0x6B1EE92F;
inline constexpr uint32_t ImageSize = 0xEF9A000;
inline constexpr uintptr_t RecorderRva = 0x3BF881C;
inline constexpr uintptr_t ArrayDataRva = 0x6BD49C;
inline constexpr size_t RecorderOffset = 0x180;
inline constexpr size_t ChannelsOffset = 0x1F0;
inline constexpr size_t BufferOffset = 0x90;
}
