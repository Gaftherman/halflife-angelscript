#include <cstddef>
#include <cstdint>

namespace hl::scripting::tests::stage19_hardening {

std::int32_t CppAvx2SumInt(const std::int32_t* data, std::size_t n) noexcept {
    std::int32_t acc = 0;
    for (std::size_t i = 0; i < n; ++i) {
        acc = static_cast<std::int32_t>(static_cast<std::uint32_t>(acc) + static_cast<std::uint32_t>(data[i]));
    }
    return acc;
}

float CppAvx2SumFloat(const float* data, std::size_t n) noexcept {
    float acc = 0.0f;
    for (std::size_t i = 0; i < n; ++i) {
        acc += data[i];
    }
    return acc;
}

std::int32_t CppAvx2XorInt(const std::int32_t* data, std::size_t n) noexcept {
    std::int32_t acc = 0;
    for (std::size_t i = 0; i < n; ++i) {
        acc ^= data[i];
    }
    return acc;
}

std::int32_t CppAvx2ScalarLoop(std::int32_t n) noexcept {
    std::uint32_t acc = 0;
    for (std::int32_t i = 0; i < n; ++i) {
        acc += static_cast<std::uint32_t>((i * 3) ^ (i + 5));
    }
    return static_cast<std::int32_t>(acc);
}

std::int32_t CppAvx2MagicDivMod(std::int32_t n) noexcept {
    std::uint32_t acc = 0;
    for (std::int32_t i = 0; i < n; ++i) {
        acc += static_cast<std::uint32_t>((i / 7) + (i % 13));
    }
    return static_cast<std::int32_t>(acc);
}

} // namespace hl::scripting::tests::stage19_hardening
