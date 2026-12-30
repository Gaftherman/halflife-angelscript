#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include <angelscript.h>
#include <asmjit/x86.h>

#include "scripting/jit/BytecodeAnalysis.h"
#include "scripting/jit/JitConfig.h"
#include "scripting/jit/JitCpuFeatures.h"

namespace hl::scripting::jit::ir {

using ValueId = std::uint32_t;
using BlockId = std::uint32_t;

inline constexpr ValueId kInvalidValue = 0u;
inline constexpr BlockId kInvalidBlock = 0xFFFFFFFFu;

enum class IrType : std::uint8_t { Void = 0, I32, F32, Ptr, Vec3 };

enum class IrCmpPred : std::uint8_t {
    Eq = 0,
    Ne,
    Slt,
    Sle,
    Sgt,
    Sge,
    Ult,
    Ule,
    Ugt,
    Uge,
    Feq,
    Fne,
    Flt,
    Fle,
    Fgt,
    Fge
};

enum class IrOp : std::uint8_t {
    ConstI32 = 0,
    ConstF32,
    ConstPtr,
    LoadSlot32,
    LoadSlotPtr,
    Phi,

    AddI32,
    SubI32,
    MulI32,
    DivI32,
    ModI32,
    DivU32,
    ModU32,
    AndI32,
    OrI32,
    XorI32,
    ShlI32,
    ShrI32,
    SarI32,
    NegI32,
    NotI32,

    AddF32,
    SubF32,
    MulF32,
    DivF32,
    NegF32,

    I32ToF32,
    F32ToI32,
    U32ToF32,
    F32ToU32,
    BitcastI32ToF32,
    BitcastF32ToI32,
    Sext8,
    Sext16,
    Zext8,
    Zext16,

    Cmp,
    Cmp3WayI32,
    Cmp3WayU32,
    Cmp3WayF32,

    StoreSlot32,
    StoreSlotPtr,
    LoadField32,
    StoreField32,
    NullCheck,
    FreeSlot,

    ArrayDataLoad,
    ArrayLenLoad,
    BoundsCheck,
    LoadElem32,
    StoreElem32,

    VecMake,
    VecLane,
    VecAdd,
    VecSub,
    VecMulScalar,
    VecDot,

    SuspendPoll,
    OsrDispatch,
    Jump,
    BranchCond,
    Return,
    DeoptBail
};

struct FrameState {
    const asDWORD* bcIp = nullptr;
    std::vector<std::pair<short, ValueId>> liveSlots;
};

struct IrInst {
    ValueId id = kInvalidValue;
    IrOp op = IrOp::ConstI32;
    IrType type = IrType::Void;
    IrCmpPred pred = IrCmpPred::Eq;
    std::vector<ValueId> args;
    std::int64_t imm = 0;
    asPWORD ptrImm = 0;
    std::uint32_t aux = 0;
    std::vector<std::pair<BlockId, ValueId>> phiIn;
    std::vector<std::pair<asPWORD, BlockId>> osrTargets;
    FrameState frameState;
    bool hasFrameState = false;
    bool isDead = false;
};

struct IrBlock {
    BlockId id = kInvalidBlock;
    std::vector<BlockId> preds;
    std::vector<BlockId> succs;
    std::vector<IrInst> insts;
    asPWORD osrJitArg = 0;
    std::size_t bcStartIdx = 0;
};

struct SsaReductionLoop {
    BlockId preheader = kInvalidBlock;
    BlockId header = kInvalidBlock;
    BlockId body = kInvalidBlock;
    ValueId dataPtr = kInvalidValue;
    ValueId lenVal = kInvalidValue;
    ValueId ivPhi = kInvalidValue;
    ValueId accPhi = kInvalidValue;
    IrOp reduceOp = IrOp::AddI32;
    bool hasSuspendPoll = false;
    FrameState pollFrameState;
    short ivSlot = 0;
    short accSlot = 0;
};

struct SsaScalarUnrollLoop {
    BlockId preheader = kInvalidBlock;
    BlockId header = kInvalidBlock;
    BlockId body = kInvalidBlock;
    ValueId ivPhi = kInvalidValue;
    ValueId limitVal = kInvalidValue;
    ValueId ivNext = kInvalidValue;
    ValueId accPhi = kInvalidValue;
    ValueId accNext = kInvalidValue;
    IrOp accOp = IrOp::AddI32;
    bool isUnsignedPred = false;
    bool hasSuspendPoll = false;
    FrameState pollFrameState;
    std::vector<std::pair<ValueId, ValueId>> carriedPhiNext;
    std::vector<std::size_t> bodyOpIndices;
};

struct IrFunction {
    asIScriptFunction* func = nullptr;
    const asDWORD* bc = nullptr;
    std::vector<IrBlock> blocks;
    std::vector<BlockId> idom;
    std::vector<short> trackedSlots;
    std::unordered_map<short, IrType> slotTypes;
    std::vector<SsaReductionLoop> reductionLoops;
    std::vector<SsaScalarUnrollLoop> unrolledScalarLoops;
    std::uint32_t nextValueId = 1;
    bool hasCalls = false;
    bool isVoidReturn = false;

    ValueId AllocValue() noexcept {
        return nextValueId++;
    }
};

struct SsaOptStats {
    std::size_t constantsFolded = 0;
    std::size_t algebraicSimplifications = 0;
    std::size_t gvnReplacements = 0;
    std::size_t licmHoisted = 0;
    std::size_t boundsChecksEliminated = 0;
    std::size_t unrolledLoops = 0;
    std::size_t scalarUnrolledLoops = 0;
    std::size_t avx2ReductionLoops = 0;
    std::size_t sse2ReductionLoops = 0;
    std::size_t reductionLoopsTotal = 0;
    std::size_t deadInstsRemoved = 0;
    bool profitableDecision = false;
};

inline bool IsTerminator(IrOp op) noexcept {
    return op == IrOp::OsrDispatch || op == IrOp::Jump || op == IrOp::BranchCond || op == IrOp::Return ||
           op == IrOp::DeoptBail;
}

inline bool IsTrappingOp(IrOp op) noexcept {
    return op == IrOp::DivI32 || op == IrOp::ModI32 || op == IrOp::DivU32 || op == IrOp::ModU32 ||
           op == IrOp::NullCheck || op == IrOp::FreeSlot || op == IrOp::BoundsCheck || op == IrOp::SuspendPoll ||
           op == IrOp::DeoptBail;
}

void ComputeDominators(IrFunction& fn);
bool Dominates(const IrFunction& fn, BlockId a, BlockId b) noexcept;
bool VerifySsaFunction(IrFunction& fn, std::string& outError);

bool BuildSsaFromBytecode(asIScriptFunction* func, const asDWORD* bc, const FunctionAnalysis& analysis,
                          const JitConfig& config, IrFunction& outFn);
void RunSsaOptPasses(IrFunction& fn, const JitConfig& config, SsaOptStats* outStats = nullptr);
bool IsSsaProfitable(const IrFunction& fn, const SsaOptStats& stats, const FunctionAnalysis& analysis) noexcept;
bool LowerSsaToAsmJit(asmjit::x86::Compiler& cc, const IrFunction& fn, const FunctionAnalysis& analysis,
                      const JitConfig& config, const CpuCapabilities& caps, JitCompilerStats& stats,
                      std::uint32_t codeGeneration = 0u, SsaOptStats* outOptStats = nullptr);
bool EmitTier2SsaFunction(asmjit::x86::Compiler& cc, asIScriptFunction* func, const asDWORD* bc,
                          const FunctionAnalysis& analysis, const JitConfig& config, const CpuCapabilities& caps,
                          JitCompilerStats& stats, SsaOptStats* outOptStats = nullptr,
                          std::uint32_t codeGeneration = 0u, bool requireProfitable = false);
bool EmitThinArraySsaFunction(asmjit::x86::Compiler& cc, asIScriptFunction* func, const asDWORD* bc,
                              const FunctionAnalysis& analysis, const JitConfig& config, const CpuCapabilities& caps,
                              SsaOptStats* outOptStats = nullptr);

} // namespace hl::scripting::jit::ir
