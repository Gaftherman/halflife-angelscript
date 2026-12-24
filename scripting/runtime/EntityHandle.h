#pragma once

#include <cstdint>

namespace hl::scripting {

struct EntityHandle {
    std::int32_t edictIndex = -1;
    std::int32_t serialNumber = 0;
    std::uint32_t slotGeneration = 0;
    std::uint32_t mapEpochLo = 0;
    std::uint32_t mapEpochHi = 0;

    static constexpr EntityHandle Invalid() noexcept {
        return EntityHandle{};
    }

    constexpr std::uint64_t GetMapEpoch() const noexcept {
        return static_cast<std::uint64_t>(mapEpochLo) |
            (static_cast<std::uint64_t>(mapEpochHi) << 32);
    }

    constexpr void SetMapEpoch(std::uint64_t epoch) noexcept {
        mapEpochLo = static_cast<std::uint32_t>(epoch & 0xFFFFFFFFu);
        mapEpochHi = static_cast<std::uint32_t>((epoch >> 32) & 0xFFFFFFFFu);
    }

    bool IsEmpty() const noexcept {
        return edictIndex < 0;
    }

    bool operator==(const EntityHandle& other) const noexcept {
        return edictIndex == other.edictIndex &&
            serialNumber == other.serialNumber &&
            slotGeneration == other.slotGeneration &&
            mapEpochLo == other.mapEpochLo &&
            mapEpochHi == other.mapEpochHi;
    }

    bool operator!=(const EntityHandle& other) const noexcept {
        return !(*this == other);
    }
};

static_assert(alignof(EntityHandle) == 4, "EntityHandle must stay 4-byte aligned for AS VM stack");
static_assert(sizeof(EntityHandle) == 20, "EntityHandle must stay 20 bytes across 32/64-bit targets");

}
