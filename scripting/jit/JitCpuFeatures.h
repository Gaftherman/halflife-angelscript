#pragma once

#include <string>

#include <asmjit/core/cpu_info.h>

namespace hl::scripting::jit {

struct CpuCapabilities {
    bool hasSse2 = false;
    bool hasSse41 = false;
    bool hasAvx2 = false;
    bool hasFma = false;

    std::string Summary() const {
        if (!hasSse2) {
            return "none";
        }
        std::string out = "sse2";
        if (hasSse41) {
            out += "+sse4.1";
        }
        if (hasAvx2) {
            out += "+avx2";
        }
        if (hasFma) {
            out += "+fma";
        }
        return out;
    }
};

inline CpuCapabilities DetectCpuCapabilities() noexcept {
    CpuCapabilities caps;
    const auto& info = asmjit::CpuInfo::host();
    if (info.arch() != asmjit::Arch::kX86 && info.arch() != asmjit::Arch::kX64) {
        return caps;
    }
    caps.hasSse2 = info.has_feature(asmjit::CpuFeatures::X86::kSSE2);
    caps.hasSse41 = info.has_feature(asmjit::CpuFeatures::X86::kSSE4_1);
    caps.hasAvx2 = info.has_feature(asmjit::CpuFeatures::X86::kAVX2);
    caps.hasFma = info.has_feature(asmjit::CpuFeatures::X86::kFMA);
    return caps;
}

} // namespace hl::scripting::jit
