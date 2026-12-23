#pragma once

#include <cstdint>

namespace hl::scripting {

struct EntityHandle {
    std::int32_t edictIndex = -1;
    std::int32_t serialNumber = 0;
    std::uint32_t slotGeneration = 0;
    std::uint64_t mapEpoch = 0;

    static constexpr EntityHandle Invalid() noexcept {
        return EntityHandle{};
    }

    bool IsEmpty() const noexcept {
        return edictIndex < 0;
    }

    bool operator==(const EntityHandle& other) const noexcept {
        return edictIndex == other.edictIndex &&
            serialNumber == other.serialNumber &&
            slotGeneration == other.slotGeneration &&
            mapEpoch == other.mapEpoch;
    }

    bool operator!=(const EntityHandle& other) const noexcept {
        return !(*this == other);
    }
};

}
