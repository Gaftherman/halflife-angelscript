#include <algorithm>
#include <array>
#include <cctype>
#include <chrono>
#include <climits>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <limits>
#include <map>
#include <random>
#include <sstream>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include <angelscript.h>
#include <scriptarray/scriptarray.h>
#include <scriptstdstring/scriptstdstring.h>
#include <weakref/weakref.h>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

#include "scripting/core/MathTypes.h"
#include "scripting/core/ScriptContextPool.h"
#include "scripting/core/ScriptJitManager.h"
#include "scripting/core/ScriptMathBindings.h"
#include "scripting/hl1/IGoldSrcHost.h"
#include "scripting/jit/BytecodeAnalysis.h"
#include "scripting/jit/BytecodeHelpers.h"
#include "scripting/jit/JitExecObserver.h"

namespace hl::scripting::tests::stage18_fuzz {

constexpr const char* kGeneratorRevision = "s18.8-v3";
constexpr int kTraceSchemaVersion = 2;
constexpr int kNumFamilies = 8;
constexpr int kSubcasesPerFamily = 2;
constexpr int kMaxRefillAttempts = 64;
constexpr int kMaxPromoWarmupBudget = 80;

void Require(bool cond, const std::string& msg) {
    if (!cond) {
        std::cerr << "[stage18_diff_fuzzer] FAIL: " << msg << "\n";
        std::exit(1);
    }
}

std::string Sha256Hex(const std::string& data) {
    static constexpr std::array<std::uint32_t, 64> kK = {
        0x428a2f98u, 0x71374491u, 0xb5c0fbcfu, 0xe9b5dba5u, 0x3956c25bu, 0x59f111f1u, 0x923f82a4u, 0xab1c5ed5u,
        0xd807aa98u, 0x12835b01u, 0x243185beu, 0x550c7dc3u, 0x72be5d74u, 0x80deb1feu, 0x9bdc06a7u, 0xc19bf174u,
        0xe49b69c1u, 0xefbe4786u, 0x0fc19dc6u, 0x240ca1ccu, 0x2de92c6fu, 0x4a7484aau, 0x5cb0a9dcu, 0x76f988dau,
        0x983e5152u, 0xa831c66du, 0xb00327c8u, 0xbf597fc7u, 0xc6e00bf3u, 0xd5a79147u, 0x06ca6351u, 0x14292967u,
        0x27b70a85u, 0x2e1b2138u, 0x4d2c6dfcu, 0x53380d13u, 0x650a7354u, 0x766a0abbu, 0x81c2c92eu, 0x92722c85u,
        0xa2bfe8a1u, 0xa81a664bu, 0xc24b8b70u, 0xc76c51a3u, 0xd192e819u, 0xd6990624u, 0xf40e3585u, 0x106aa070u,
        0x19a4c116u, 0x1e376c08u, 0x2748774cu, 0x34b0bcb5u, 0x391c0cb3u, 0x4ed8aa4au, 0x5b9cca4fu, 0x682e6ff3u,
        0x748f82eeu, 0x78a5636fu, 0x84c87814u, 0x8cc70208u, 0x90befffau, 0xa4506cebu, 0xbef9a3f7u, 0xc67178f2u};
    auto ror = [](std::uint32_t x, std::uint32_t n) -> std::uint32_t { return (x >> n) | (x << (32u - n)); };
    std::vector<std::uint8_t> msg(data.begin(), data.end());
    const std::uint64_t bitLen = static_cast<std::uint64_t>(msg.size()) * 8ULL;
    msg.push_back(0x80u);
    while ((msg.size() % 64u) != 56u) {
        msg.push_back(0x00u);
    }
    for (int i = 7; i >= 0; --i) {
        msg.push_back(static_cast<std::uint8_t>((bitLen >> (i * 8)) & 0xFFu));
    }
    std::array<std::uint32_t, 8> h = {0x6a09e667u, 0xbb67ae85u, 0x3c6ef372u, 0xa54ff53au,
                                      0x510e527fu, 0x9b05688cu, 0x1f83d9abu, 0x5be0cd19u};
    std::array<std::uint32_t, 64> w{};
    for (std::size_t off = 0; off < msg.size(); off += 64u) {
        for (std::size_t i = 0; i < 16u; ++i) {
            w[i] = (static_cast<std::uint32_t>(msg[off + i * 4u]) << 24) |
                   (static_cast<std::uint32_t>(msg[off + i * 4u + 1u]) << 16) |
                   (static_cast<std::uint32_t>(msg[off + i * 4u + 2u]) << 8) |
                   static_cast<std::uint32_t>(msg[off + i * 4u + 3u]);
        }
        for (std::size_t i = 16u; i < 64u; ++i) {
            const std::uint32_t s0 = ror(w[i - 15u], 7u) ^ ror(w[i - 15u], 18u) ^ (w[i - 15u] >> 3u);
            const std::uint32_t s1 = ror(w[i - 2u], 17u) ^ ror(w[i - 2u], 19u) ^ (w[i - 2u] >> 10u);
            w[i] = w[i - 16u] + s0 + w[i - 7u] + s1;
        }
        std::uint32_t a = h[0], b = h[1], c = h[2], d = h[3], e = h[4], f = h[5], g = h[6], hh = h[7];
        for (std::size_t i = 0; i < 64u; ++i) {
            const std::uint32_t S1 = ror(e, 6u) ^ ror(e, 11u) ^ ror(e, 25u);
            const std::uint32_t ch = (e & f) ^ ((~e) & g);
            const std::uint32_t t1 = hh + S1 + ch + kK[i] + w[i];
            const std::uint32_t S0 = ror(a, 2u) ^ ror(a, 13u) ^ ror(a, 22u);
            const std::uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
            const std::uint32_t t2 = S0 + maj;
            hh = g;
            g = f;
            f = e;
            e = d + t1;
            d = c;
            c = b;
            b = a;
            a = t1 + t2;
        }
        h[0] += a;
        h[1] += b;
        h[2] += c;
        h[3] += d;
        h[4] += e;
        h[5] += f;
        h[6] += g;
        h[7] += hh;
    }
    std::ostringstream os;
    os << std::hex << std::setfill('0');
    for (std::uint32_t v : h) {
        os << std::setw(8) << v;
    }
    return os.str();
}

std::string JsonEscape(const std::string& s) {
    std::ostringstream os;
    for (unsigned char c : s) {
        switch (c) {
        case '\\':
            os << "\\\\";
            break;
        case '"':
            os << "\\\"";
            break;
        case '\n':
            os << "\\n";
            break;
        case '\r':
            os << "\\r";
            break;
        case '\t':
            os << "\\t";
            break;
        default:
            os << static_cast<char>(c);
            break;
        }
    }
    return os.str();
}

bool IsIdentStart(char c) noexcept {
    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '_';
}

bool IsIdentChar(char c) noexcept {
    return IsIdentStart(c) || (c >= '0' && c <= '9');
}

bool IsDigitChar(char c) noexcept {
    return c >= '0' && c <= '9';
}

bool IsHexChar(char c) noexcept {
    return IsDigitChar(c) || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
}

std::vector<std::string> LexSource(const std::string& src) {
    std::vector<std::string> toks;
    const std::size_t n = src.size();
    std::size_t i = 0;
    while (i < n) {
        const char c = src[i];
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
            ++i;
            continue;
        }
        if (c == '/' && i + 1 < n && src[i + 1] == '/') {
            i += 2;
            while (i < n && src[i] != '\n') {
                ++i;
            }
            continue;
        }
        if (c == '/' && i + 1 < n && src[i + 1] == '*') {
            i += 2;
            while (i + 1 < n && !(src[i] == '*' && src[i + 1] == '/')) {
                ++i;
            }
            i = std::min(n, i + 2);
            continue;
        }
        if (IsDigitChar(c)) {
            const std::size_t start = i;
            if (c == '0' && i + 1 < n && (src[i + 1] == 'x' || src[i + 1] == 'X')) {
                i += 2;
                while (i < n && IsHexChar(src[i])) {
                    ++i;
                }
            } else {
                while (i < n && IsDigitChar(src[i])) {
                    ++i;
                }
                if (i + 1 < n && src[i] == '.' && IsDigitChar(src[i + 1])) {
                    ++i;
                    while (i < n && IsDigitChar(src[i])) {
                        ++i;
                    }
                    if (i < n && src[i] == 'f') {
                        ++i;
                    }
                }
            }
            toks.push_back(src.substr(start, i - start));
            continue;
        }
        if (c == '!' && i + 2 < n && src[i + 1] == 'i' && src[i + 2] == 's' &&
            (i + 3 == n || !IsIdentChar(src[i + 3]))) {
            toks.push_back("!is");
            i += 3;
            continue;
        }
        if (i + 1 < n) {
            const std::string two = src.substr(i, 2);
            if (two == "==" || two == "!=" || two == "<=" || two == ">=" || two == "&&" || two == "||" || two == "<<" ||
                two == ">>" || two == "++" || two == "--" || two == "+=" || two == "-=" || two == "*=" || two == "/=" ||
                two == "%=" || two == "^=" || two == "&=" || two == "|=") {
                toks.push_back(two);
                i += 2;
                continue;
            }
        }
        if (IsIdentStart(c)) {
            const std::size_t start = i;
            while (i < n && IsIdentChar(src[i])) {
                ++i;
            }
            toks.push_back(src.substr(start, i - start));
            continue;
        }
        if (std::strchr("{}()[];,.:=+-*/%^&|<>?@~!", c) != nullptr) {
            toks.emplace_back(1, c);
        }
        ++i;
    }
    return toks;
}

std::vector<std::vector<std::string>> SplitTopLevelDecls(const std::vector<std::string>& toks) {
    std::vector<std::vector<std::string>> decls;
    std::size_t i = 0;
    const std::size_t n = toks.size();
    while (i < n) {
        const std::size_t start = i;
        int depth = 0;
        bool sawBrace = false;
        while (i < n) {
            if (toks[i] == "{") {
                ++depth;
                sawBrace = true;
            } else if (toks[i] == "}") {
                --depth;
                if (depth == 0 && sawBrace) {
                    ++i;
                    if (i < n && toks[i] == ";") {
                        ++i;
                    }
                    break;
                }
            } else if (toks[i] == ";" && depth == 0) {
                ++i;
                break;
            }
            ++i;
        }
        decls.emplace_back(toks.begin() + static_cast<std::ptrdiff_t>(start),
                           toks.begin() + static_cast<std::ptrdiff_t>(i));
    }
    return decls;
}

std::string DeclName(const std::vector<std::string>& decl) {
    if (decl.empty()) {
        return "";
    }
    if (decl[0] == "class" && decl.size() >= 2 && IsIdentStart(decl[1][0])) {
        return decl[1];
    }
    for (std::size_t i = 0; i < decl.size(); ++i) {
        if ((decl[i] == "(" || decl[i] == "=" || decl[i] == ";") && i > 0 && IsIdentStart(decl[i - 1][0])) {
            return decl[i - 1];
        }
    }
    return "";
}

std::vector<std::string> StripDeadTopLevelDecls(const std::vector<std::string>& toks) {
    const auto decls = SplitTopLevelDecls(toks);
    if (decls.empty()) {
        return toks;
    }
    std::unordered_map<std::string, std::vector<std::size_t>> byName;
    std::vector<std::size_t> roots;
    for (std::size_t i = 0; i < decls.size(); ++i) {
        const std::string nm = DeclName(decls[i]);
        if (!nm.empty()) {
            byName[nm].push_back(i);
        }
        if (nm == "Entry" || nm == "rm_Entry" || nm == "g_state" || nm == "g_outArr") {
            roots.push_back(i);
        }
    }
    if (roots.empty()) {
        return toks;
    }
    std::unordered_set<std::size_t> live(roots.begin(), roots.end());
    std::vector<std::size_t> stack = roots;
    while (!stack.empty()) {
        const std::size_t cur = stack.back();
        stack.pop_back();
        for (const std::string& t : decls[cur]) {
            auto it = byName.find(t);
            if (it == byName.end()) {
                continue;
            }
            for (const std::size_t nxt : it->second) {
                if (live.insert(nxt).second) {
                    stack.push_back(nxt);
                }
            }
        }
    }
    std::vector<std::string> out;
    for (std::size_t i = 0; i < decls.size(); ++i) {
        if (live.count(i) != 0) {
            out.insert(out.end(), decls[i].begin(), decls[i].end());
        }
    }
    return out;
}

std::string CanonicalizeSource(const std::string& src) {
    static const std::unordered_set<std::string> kKeywords = {
        "int",        "float",   "void",    "bool",  "class",    "override", "for",   "while",  "if",    "else",
        "switch",     "case",    "default", "break", "continue", "try",      "catch", "return", "array", "Vector",
        "TrackedObj", "weakref", "null",    "is",    "auto",     "const",    "true",  "false",
    };
    static const std::unordered_set<std::string> kHost = {
        "FuzzTrace", "FuzzTraceWrite", "FuzzMutateArray", "sqrt",    "clamp",      "fabs",       "DotProduct",
        "Length",    "Length2D",       "Normalize",       "resize",  "insertLast", "removeLast", "length",
        "get",       "logicalId",      "value",           "g_state", "g_outArr",
    };
    const auto toks = StripDeadTopLevelDecls(LexSource(src));
    std::vector<std::unordered_map<std::string, std::string>> scopes(1);
    std::unordered_map<std::string, std::string> memberMap;
    std::unordered_set<std::string> classNames;
    int nextId = 0;
    int nextMemberId = 0;
    int braceDepth = 0;
    int parenDepth = 0;
    int classBraceDepth = -1;
    bool pendingClass = false;
    bool pendingFuncParams = false;
    bool pendingFuncBodyScope = false;
    std::string out;
    for (std::size_t i = 0; i < toks.size(); ++i) {
        if (i > 0) {
            out.push_back(' ');
        }
        const std::string& t = toks[i];
        const std::string prev = (i > 0) ? toks[i - 1] : "";
        if (t == "class") {
            pendingClass = true;
            out += t;
            continue;
        }
        if (t == "(") {
            ++parenDepth;
            if (parenDepth == 1 && !pendingFuncBodyScope && i > 0 && IsIdentStart(prev[0]) &&
                kKeywords.count(prev) == 0 && kHost.count(prev) == 0 &&
                (braceDepth == 0 || (classBraceDepth >= 0 && braceDepth == classBraceDepth + 1))) {
                scopes.emplace_back();
                pendingFuncParams = true;
            }
            out.push_back('(');
            continue;
        }
        if (t == ")") {
            if (parenDepth > 0) {
                --parenDepth;
            }
            if (parenDepth == 0 && pendingFuncParams) {
                pendingFuncParams = false;
                pendingFuncBodyScope = true;
            }
            out.push_back(')');
            continue;
        }
        if (t == "{") {
            if (pendingClass) {
                classBraceDepth = braceDepth;
                pendingClass = false;
            }
            if (pendingFuncBodyScope) {
                pendingFuncBodyScope = false;
            } else {
                scopes.emplace_back();
            }
            ++braceDepth;
            out.push_back('{');
        } else if (t == "}") {
            if (braceDepth > 0) {
                --braceDepth;
            }
            if (classBraceDepth == braceDepth) {
                classBraceDepth = -1;
            }
            if (scopes.size() > 1) {
                scopes.pop_back();
            }
            out.push_back('}');
        } else if (t == ";") {
            if (pendingFuncBodyScope) {
                pendingFuncBodyScope = false;
                if (scopes.size() > 1) {
                    scopes.pop_back();
                }
            }
            out.push_back(';');
        } else if (IsDigitChar(t[0])) {
            out += "<NUM>";
        } else if (IsIdentStart(t[0])) {
            if (t == "Entry" || t == "rm_Entry") {
                out += "<ENTRY>";
            } else if (kKeywords.count(t) != 0 || kHost.count(t) != 0) {
                out += t;
            } else if (prev == ".") {
                auto mit = memberMap.find(t);
                if (mit == memberMap.end()) {
                    const std::string id = "$m" + std::to_string(nextMemberId++);
                    memberMap[t] = id;
                    out += id;
                } else {
                    out += mit->second;
                }
            } else if (prev == "class") {
                classNames.insert(t);
                auto it = scopes[0].find(t);
                if (it == scopes[0].end()) {
                    const std::string id = "$v" + std::to_string(nextId++);
                    scopes[0][t] = id;
                    out += id;
                } else {
                    out += it->second;
                }
            } else if (classBraceDepth >= 0 && braceDepth == classBraceDepth + 1 && parenDepth == 0 &&
                       i + 1 < toks.size() && (toks[i + 1] == "(" || toks[i + 1] == ";" || toks[i + 1] == "=")) {
                if (classNames.count(t) != 0) {
                    out += scopes[0][t];
                } else {
                    auto mit = memberMap.find(t);
                    if (mit == memberMap.end()) {
                        const std::string id = "$m" + std::to_string(nextMemberId++);
                        memberMap[t] = id;
                        out += id;
                    } else {
                        out += mit->second;
                    }
                }
            } else {
                std::string mapped;
                for (std::size_t s = scopes.size(); s > 0; --s) {
                    auto it = scopes[s - 1].find(t);
                    if (it != scopes[s - 1].end()) {
                        mapped = it->second;
                        break;
                    }
                }
                if (mapped.empty()) {
                    mapped = "$v" + std::to_string(nextId++);
                    scopes.back()[t] = mapped;
                }
                out += mapped;
            }
        } else {
            out += t;
        }
    }
    return out;
}

const char* BuildPatchTag() noexcept {
#if defined(HL_AS_JIT_OPT_PATCH) && HL_AS_JIT_OPT_PATCH
    return "ON";
#else
    return "OFF";
#endif
}

enum class FloatRule : int {
    ExactBits = 0,
    SignedZeroExact = 1,
    NanCanonical = 2,
    UlpTolerance = 3,
};

enum class ExcCategory : int {
    None = 0,
    DivideByZero = 1,
    IndexOutOfBounds = 2,
    NullPointerAccess = 3,
    ScriptException = 4,
    Other = 5,
    DivideOverflow = 6,
};

bool IsCfgBranchOp(asEBCInstr op) noexcept {
    switch (op) {
    case asBC_JMP:
    case asBC_JZ:
    case asBC_JNZ:
    case asBC_JS:
    case asBC_JNS:
    case asBC_JP:
    case asBC_JNP:
    case asBC_JLowZ:
    case asBC_JLowNZ:
        return true;
    default:
        return false;
    }
}

const char* ExcCategoryName(ExcCategory c) noexcept {
    switch (c) {
    case ExcCategory::None:
        return "None";
    case ExcCategory::DivideByZero:
        return "DivideByZero";
    case ExcCategory::IndexOutOfBounds:
        return "IndexOutOfBounds";
    case ExcCategory::NullPointerAccess:
        return "NullPointerAccess";
    case ExcCategory::ScriptException:
        return "ScriptException";
    case ExcCategory::DivideOverflow:
        return "DivideOverflow";
    default:
        return "Other";
    }
}

ExcCategory ClassifyDiagnostic(const std::string& diag) {
    if (diag.empty()) {
        return ExcCategory::None;
    }
    if (diag.find("Overflow in integer division") != std::string::npos) {
        return ExcCategory::DivideOverflow;
    }
    if (diag.find("Divide by zero") != std::string::npos) {
        return ExcCategory::DivideByZero;
    }
    if (diag.find("Index out of bounds") != std::string::npos) {
        return ExcCategory::IndexOutOfBounds;
    }
    if (diag.find("Null pointer access") != std::string::npos) {
        return ExcCategory::NullPointerAccess;
    }
    if (diag.find("Exception") != std::string::npos) {
        return ExcCategory::ScriptException;
    }
    return ExcCategory::Other;
}

int ExtractDiagnosticLine(const std::string& diag) {
    const std::size_t pos = diag.find("fuzz:");
    if (pos == std::string::npos) {
        return -1;
    }
    const std::size_t lineStart = pos + 5;
    std::size_t end = lineStart;
    while (end < diag.size() && diag[end] >= '0' && diag[end] <= '9') {
        ++end;
    }
    if (end == lineStart) {
        return -1;
    }
    return std::atoi(diag.substr(lineStart, end - lineStart).c_str());
}

struct TraceRecord {
    int step = 0;
    int objId = 0;
    int tag = 0;
    int val = 0;
    std::uint32_t fbits = 0;
};

struct OwnershipSnapshot {
    int liveTrackedObjs = 0;
    int createdTrackedObjs = 0;
    int destroyedTrackedObjs = 0;
    int shutdownRemainingRefs = -1;
    asUINT gcCurrentSizeBefore = 0;
    asUINT gcCurrentSizeAfter = 0;
    asUINT gcTotalDestroyed = 0;
    asUINT gcTotalDetected = 0;
    std::size_t poolActiveContexts = 0;
    std::uint64_t poolCreated = 0;
    std::uint64_t poolDestroyed = 0;
    bool gcInstrumented = false;
};

struct BailSiteExpectation {
    std::uint32_t siteId = 0;
    std::uint16_t opcode = 0;
    jit::JitFallbackReason reason = jit::JitFallbackReason::None;
    bool requiredOnTakenPath = false;
};

struct ObservedBailEvent {
    std::uint32_t siteId = 0;
    std::uint16_t opcode = 0;
    jit::JitFallbackReason reason = jit::JitFallbackReason::None;
};

struct ObservedSpecEvent {
    std::uint32_t siteId = 0;
    std::uint16_t opcode = 0;
};

enum class FallbackPolicy : int {
    Forbidden = 0,
    Allowed = 1,
    Required = 2,
};

const char* FallbackPolicyName(FallbackPolicy fp) noexcept {
    switch (fp) {
    case FallbackPolicy::Forbidden:
        return "FORBIDDEN";
    case FallbackPolicy::Allowed:
        return "ALLOWED";
    case FallbackPolicy::Required:
        return "REQUIRED";
    default:
        return "UNKNOWN";
    }
}

const char* FallbackReasonName(jit::JitFallbackReason r) noexcept {
    switch (r) {
    case jit::JitFallbackReason::None:
        return "None";
    case jit::JitFallbackReason::RareOpcodeVmBail:
        return "RareOpcodeVmBail";
    case jit::JitFallbackReason::SpeculativeGuardColdBail:
        return "SpeculativeGuardColdBail";
    case jit::JitFallbackReason::AdaptiveDemotion:
        return "AdaptiveDemotion";
    case jit::JitFallbackReason::Tier1CompileFallback:
        return "Tier1CompileFallback";
    case jit::JitFallbackReason::UnexpectedBail:
        return "UnexpectedBail";
    case jit::JitFallbackReason::ThinGuardedBail:
        return "ThinGuardedBail";
    default:
        return "Unknown";
    }
}

enum class PathContractKind : int {
    InterpreterOnly = 0,
    Tier1Required = 1,
    Tier1OrTier2 = 2,
    Tier2Required = 3,
    Tier2SpecHit = 4,
    Tier2SpecMiss = 5,
};

const char* PathContractName(PathContractKind k) noexcept {
    switch (k) {
    case PathContractKind::InterpreterOnly:
        return "M0_INTERP";
    case PathContractKind::Tier1Required:
        return "TIER1_PREPROMO";
    case PathContractKind::Tier1OrTier2:
        return "TIER1_OR_TIER2";
    case PathContractKind::Tier2Required:
        return "TIER2_LIVE_GEN";
    case PathContractKind::Tier2SpecHit:
        return "TIER2_SPEC_HIT";
    case PathContractKind::Tier2SpecMiss:
        return "TIER2_SPEC_MISS";
    default:
        return "UNKNOWN";
    }
}

struct FuzzCase;
PathContractKind ExpectedPathFor(const FuzzCase& fc, JitMode mode) noexcept;

struct ExpectedPathContract {
    bool populated = false;
    PathContractKind kind = PathContractKind::InterpreterOnly;
    FallbackPolicy fallbackPolicy = FallbackPolicy::Forbidden;
    bool allowDemotion = false;
    std::vector<BailSiteExpectation> expectedBailSites;
    std::vector<std::uint32_t> expectedSpecSites;
};

struct ObservedPath {
    bool observed = false;
    int activeTier = 0;
    std::uint32_t liveGeneration = 0;
    std::uint32_t tier1Entries = 0;
    std::uint32_t tier2Entries = 0;
    std::uint32_t tier2LiveGenEntries = 0;
    std::uint32_t tier2StaleGenEntries = 0;
    std::uint32_t thinEntries = 0;
    std::uint32_t specHits = 0;
    std::uint32_t specMisses = 0;
    std::uint32_t fallbackBails = 0;
    std::uint32_t demotions = 0;
    std::uint32_t tier1CompileFallbacks = 0;
    std::uint32_t otherFuncTier2Entries = 0;
    std::uint32_t warmupCallsUsed = 0;
    bool osrFailed = false;
    std::vector<ObservedBailEvent> bailEvents;
    std::vector<ObservedSpecEvent> specHitEvents;
    std::vector<ObservedSpecEvent> specMissEvents;
};

struct RunOutcome {
    ExecutionStatus status = ExecutionStatus::Ok;
    ExcCategory excCategory = ExcCategory::None;
    int excLine = -1;
    std::string excDiagnostic;
    std::int32_t retI32 = 0;
    std::uint32_t retF32Bits = 0;
    std::int32_t globalState = 0;
    std::vector<std::int32_t> arraySnapshot;
    std::vector<int> dtorOrder;
    std::vector<TraceRecord> trace;
    OwnershipSnapshot ownership;
    ObservedPath path;
    ExpectedPathContract expectedContract;
    std::size_t compiledFuncs = 0;
    std::size_t tier2Funcs = 0;
};

enum class BackendVariant : int {
    Legacy = 0,
    Ssa = 1,
    SsaSse2 = 2,
    SsaAvx2 = 3,
    SsaAuto = 4,
};

const char* BackendVariantName(BackendVariant bv) noexcept {
    switch (bv) {
    case BackendVariant::Ssa:
        return "ssa";
    case BackendVariant::SsaSse2:
        return "ssa-sse2";
    case BackendVariant::SsaAvx2:
        return "ssa-avx2";
    case BackendVariant::SsaAuto:
        return "ssa-auto";
    default:
        return "legacy";
    }
}

BackendVariant ParseBackendVariant(const std::string& name) {
    if (name == "legacy") {
        return BackendVariant::Legacy;
    }
    if (name == "ssa") {
        return BackendVariant::Ssa;
    }
    if (name == "ssa-sse2") {
        return BackendVariant::SsaSse2;
    }
    if (name == "ssa-avx2") {
        return BackendVariant::SsaAvx2;
    }
    if (name == "ssa-auto") {
        return BackendVariant::SsaAuto;
    }
    Require(false, "Invalid --backend-variant value: " + name);
    return BackendVariant::Legacy;
}

void ApplyBackendVariant(JitOptions& opts, JitMode mode, BackendVariant bv) noexcept {
    if (mode != JitMode::MaxPerf && mode != JitMode::AdaptiveAuto) {
        return;
    }
    switch (bv) {
    case BackendVariant::Legacy:
        return;
    case BackendVariant::Ssa:
    case BackendVariant::SsaAvx2:
        opts.useSsaTier2 = true;
        opts.ssaAutoProfitable = false;
        opts.allowAvx2 = true;
        return;
    case BackendVariant::SsaSse2:
        opts.useSsaTier2 = true;
        opts.ssaAutoProfitable = false;
        opts.allowAvx2 = false;
        return;
    case BackendVariant::SsaAuto:
        opts.useSsaTier2 = false;
        opts.ssaAutoProfitable = true;
        opts.allowAvx2 = true;
        return;
    }
}

std::vector<TraceRecord> g_activeTrace;
int g_callbackCounter = 0;
int g_nextLogicalObjId = 1;
int g_liveTrackedObjs = 0;
int g_createdTrackedObjs = 0;
int g_destroyedTrackedObjs = 0;
std::vector<int> g_dtorOrder;
std::uint64_t g_independentExecuteCalls = 0;
std::uint64_t g_warmupExecCalls = 0;

void ResetTraceOnly() {
    g_activeTrace.clear();
    g_callbackCounter = 0;
    g_nextLogicalObjId = 1;
    g_dtorOrder.clear();
}

void ResetHostTracking() {
    ResetTraceOnly();
    g_liveTrackedObjs = 0;
    g_createdTrackedObjs = 0;
    g_destroyedTrackedObjs = 0;
}

struct TrackedObj {
    int refCount = 1;
    int logicalId = 0;
    int value = 0;

    explicit TrackedObj(int v) noexcept : logicalId(g_nextLogicalObjId++), value(v) {
        ++g_liveTrackedObjs;
        ++g_createdTrackedObjs;
    }

    ~TrackedObj() noexcept {
        --g_liveTrackedObjs;
        ++g_destroyedTrackedObjs;
        g_dtorOrder.push_back(logicalId);
    }

    void AddRef() noexcept {
        ++refCount;
    }

    void Release() noexcept {
        if (--refCount == 0) {
            delete this;
        }
    }
};

TrackedObj* TrackedObjFactory(int v) {
    return new TrackedObj(v);
}

std::uint32_t FloatBits(float v) noexcept {
    std::uint32_t b = 0;
    std::memcpy(&b, &v, sizeof(b));
    return b;
}

bool FloatClassEq(std::uint32_t a, std::uint32_t b, FloatRule rule) noexcept {
    float fa = 0.0f;
    float fb = 0.0f;
    std::memcpy(&fa, &a, sizeof(fa));
    std::memcpy(&fb, &b, sizeof(fb));
    if (std::isnan(fa) || std::isnan(fb)) {
        return std::isnan(fa) && std::isnan(fb);
    }
    if (rule == FloatRule::ExactBits) {
        return a == b;
    }
    if (rule == FloatRule::SignedZeroExact) {
        if (fa == 0.0f && fb == 0.0f) {
            return (a >> 31) == (b >> 31);
        }
        return fa == fb;
    }
    if (rule == FloatRule::NanCanonical) {
        return fa == fb;
    }
    if (fa == fb) {
        return true;
    }
    const float diff = std::fabs(fa - fb);
    return diff <= 1e-4f * std::max(1.0f, std::max(std::fabs(fa), std::fabs(fb)));
}

void FuzzTrace(int tag, int val, float fv) noexcept {
    ++g_callbackCounter;
    if (g_activeTrace.size() < 512) {
        g_activeTrace.push_back(TraceRecord{g_callbackCounter, 0, tag, val, FloatBits(fv)});
    }
}

void FuzzTraceWrite(int objId, int tag, int val, float fv) noexcept {
    ++g_callbackCounter;
    if (g_activeTrace.size() < 512) {
        g_activeTrace.push_back(TraceRecord{g_callbackCounter, objId, tag, val, FloatBits(fv)});
    }
}

void FuzzMutateArray(CScriptArray* arr, int mode) {
    if (arr == nullptr) {
        return;
    }
    if (mode == 1 && arr->GetSize() > 0) {
        arr->RemoveLast();
    } else if (mode == 2) {
        int extra = 17;
        arr->InsertLast(&extra);
    }
    arr->Release();
}

void RegisterTrackedObjType(asIScriptEngine& engine) {
    Require(engine.RegisterObjectType("TrackedObj", 0, asOBJ_REF) >= 0, "Register TrackedObj failed");
    Require(engine.RegisterObjectBehaviour("TrackedObj", asBEHAVE_FACTORY, "TrackedObj@ f(int)",
                                           asFUNCTION(TrackedObjFactory), asCALL_CDECL) >= 0,
            "TrackedObj factory");
    Require(engine.RegisterObjectBehaviour("TrackedObj", asBEHAVE_ADDREF, "void f()", asMETHOD(TrackedObj, AddRef),
                                           asCALL_THISCALL) >= 0,
            "TrackedObj addref");
    Require(engine.RegisterObjectBehaviour("TrackedObj", asBEHAVE_RELEASE, "void f()", asMETHOD(TrackedObj, Release),
                                           asCALL_THISCALL) >= 0,
            "TrackedObj release");
    Require(engine.RegisterObjectProperty("TrackedObj", "int logicalId", asOFFSET(TrackedObj, logicalId)) >= 0,
            "TrackedObj logicalId");
    Require(engine.RegisterObjectProperty("TrackedObj", "int value", asOFFSET(TrackedObj, value)) >= 0,
            "TrackedObj value");
}

class FuzzHost final : public IGoldSrcHost {
public:
    void LogInfo(const std::string&) noexcept override {}
    void LogWarning(const std::string&) noexcept override {}
    void LogError(const std::string&) noexcept override {}
    std::string GetGameDir() const override {
        return "";
    }
    std::string GetMapName() const override {
        return "fuzz";
    }
    float GetTime() const noexcept override {
        return 1.0f;
    }
    int GetMaxEntities() const noexcept override {
        return 8;
    }
    bool IsRuntimeEnabled() const noexcept override {
        return true;
    }
    int GetBudgetMs() const noexcept override {
        return budgetMs;
    }
    std::uint64_t GetBudgetSteps() const noexcept override {
        return budgetSteps;
    }
    bool IsEdictSlotLive(int) const noexcept override {
        return false;
    }
    int GetEdictSerial(int) const noexcept override {
        return 0;
    }
    std::string GetEntityClassname(int) const override {
        return "fuzz";
    }
    std::string GetEntityTargetname(int) const override {
        return "";
    }
    Vec3Value GetEntityOrigin(int) const noexcept override {
        return {};
    }
    float GetEntityHealth(int) const noexcept override {
        return 0.0f;
    }
    bool SetEntityHealth(int, float) noexcept override {
        return false;
    }
    int CreateNamedEntity(const std::string&) override {
        return -1;
    }
    bool RemoveEntity(int) noexcept override {
        return false;
    }
    int FindEntityByClassname(int, const std::string&) const override {
        return -1;
    }
    void ClientPrint(int, const std::string&) noexcept override {}
    int budgetMs = 500;
    std::uint64_t budgetSteps = 5000000ULL;
};

struct FuzzCase {
    std::uint32_t seed = 0;
    int caseIndex = 0;
    int family = 0;
    int subcase = 0;
    int transform = 0;
    int lineOffset = 0;
    int variantGene = 0;
    int admitAttempt = 0;
    std::string name;
    std::string source;
    std::string canonicalId;
    std::string canonicalText;
    std::string inputDigest;
    std::string eventSeqDigest;
    std::string entryName = "Entry";
    int argN = 0;
    int warmupArgN = -1;
    float argF = 0.0f;
    int warmupCalls = 18;
    bool requireM3Promotion = true;
    bool prePromotionOnly = false;
    FloatRule floatRule = FloatRule::ExactBits;
    ExecutionStatus expectedStatus = ExecutionStatus::Ok;
    ExcCategory expectedExcCategory = ExcCategory::None;
    int expectedExcLine = -1;
    bool expectException = false;
    bool exerciseReload = false;
    bool exerciseFailedReload = false;
    bool isFloatRet = false;
    bool checkGlobalsAndArray = true;
};

PathContractKind ExpectedPathFor(const FuzzCase& fc, JitMode mode) noexcept {
    if (mode == JitMode::Off) {
        return PathContractKind::InterpreterOnly;
    }
    if (mode == JitMode::SafeFast) {
        return PathContractKind::Tier1OrTier2;
    }
    if (mode == JitMode::AdaptiveAuto && fc.prePromotionOnly) {
        return PathContractKind::Tier1Required;
    }
    if (fc.family == 1 && fc.subcase == 0 && !fc.prePromotionOnly && fc.argN > 0) {
        return PathContractKind::Tier2SpecHit;
    }
    if (fc.family == 1 && fc.subcase == 1 && !fc.prePromotionOnly && (fc.variantGene & 1) == 1 && fc.argN >= 5) {
        return PathContractKind::Tier2SpecMiss;
    }
    return PathContractKind::Tier2Required;
}

ExpectedPathContract BuildExpectedPathContract(const FuzzCase& fc, JitMode mode, asIScriptFunction* entryFn) {
    ExpectedPathContract c;
    c.populated = true;
    c.kind = ExpectedPathFor(fc, mode);
    c.allowDemotion = (mode == JitMode::AdaptiveAuto && fc.expectException);
    if (c.kind == PathContractKind::InterpreterOnly || c.kind == PathContractKind::Tier1Required ||
        entryFn == nullptr) {
        c.fallbackPolicy = FallbackPolicy::Forbidden;
        return c;
    }
    jit::JitConfig cfg;
    jit::FunctionAnalysis fa;
    if (!jit::AnalyzeBytecode(entryFn, cfg, fa) || fa.insts.empty()) {
        c.fallbackPolicy = FallbackPolicy::Forbidden;
        return c;
    }
    asUINT bcLen = 0;
    const asDWORD* bc = entryFn->GetByteCode(&bcLen);
    const std::size_t n = fa.insts.size();
    std::vector<std::vector<std::size_t>> succs(n);
    std::vector<std::size_t> retNodes;
    for (std::size_t i = 0; i < n; ++i) {
        const auto& inst = fa.insts[i];
        const asEBCInstr op = inst.opcode;
        if (op == asBC_RET) {
            retNodes.push_back(i);
            continue;
        }
        if (op == asBC_JMPP && bc != nullptr) {
            std::size_t j = i + 1;
            while (j < n && fa.insts[j].opcode == asBC_JMP) {
                const auto& jmp = fa.insts[j];
                const int rel = (jmp.wordOffset + 1 < bcLen)
                                    ? static_cast<int>(static_cast<std::int32_t>(bc[jmp.wordOffset + 1]))
                                    : 0;
                const std::int64_t tgt = static_cast<std::int64_t>(jmp.wordOffset) + jmp.sizeWords + rel;
                if (tgt >= 0) {
                    auto it = fa.wordOffsetToInst.find(static_cast<std::size_t>(tgt));
                    if (it != fa.wordOffsetToInst.end()) {
                        succs[i].push_back(it->second);
                    }
                }
                ++j;
            }
            continue;
        }
        if (IsCfgBranchOp(op) && bc != nullptr) {
            const int rel = (inst.wordOffset + 1 < bcLen)
                                ? static_cast<int>(static_cast<std::int32_t>(bc[inst.wordOffset + 1]))
                                : 0;
            const std::int64_t tgt = static_cast<std::int64_t>(inst.wordOffset) + inst.sizeWords + rel;
            if (tgt >= 0) {
                auto it = fa.wordOffsetToInst.find(static_cast<std::size_t>(tgt));
                if (it != fa.wordOffsetToInst.end()) {
                    succs[i].push_back(it->second);
                }
            }
            if (op != asBC_JMP && i + 1 < n) {
                succs[i].push_back(i + 1);
            }
            continue;
        }
        if (i + 1 < n) {
            succs[i].push_back(i + 1);
        }
    }

    auto reachesRetWithout = [&](std::size_t skipIdx) -> bool {
        if (skipIdx == 0) {
            return false;
        }
        std::vector<std::uint8_t> vis(n, 0);
        std::vector<std::size_t> q;
        q.push_back(0);
        vis[0] = 1;
        while (!q.empty()) {
            const std::size_t cur = q.back();
            q.pop_back();
            if (fa.insts[cur].opcode == asBC_RET) {
                return true;
            }
            for (std::size_t nx : succs[cur]) {
                if (nx == skipIdx || vis[nx] != 0) {
                    continue;
                }
                vis[nx] = 1;
                q.push_back(nx);
            }
        }
        return false;
    };

    std::size_t entryBlockEnd = n;
    for (std::size_t i = 0; i < n; ++i) {
        const asEBCInstr op = fa.insts[i].opcode;
        if (op == asBC_RET || op == asBC_JMPP || IsCfgBranchOp(op)) {
            entryBlockEnd = i;
            break;
        }
    }

    bool anyRequired = false;
    bool anyConditional = false;
    for (std::size_t i = 0; i < n; ++i) {
        const asEBCInstr op = fa.insts[i].opcode;
        if (op == asBC_CALLINTF) {
            c.expectedSpecSites.push_back(static_cast<std::uint32_t>(i));
            const std::size_t winStart = (i >= 10) ? (i - 10) : 0;
            for (std::size_t k = winStart; k < i; ++k) {
                if (fa.insts[k].opcode == asBC_RefCpyV || fa.insts[k].opcode == asBC_REFCPY) {
                    c.expectedBailSites.push_back(BailSiteExpectation{
                        static_cast<std::uint32_t>(k), static_cast<std::uint16_t>(fa.insts[k].opcode),
                        jit::JitFallbackReason::SpeculativeGuardColdBail, false});
                    anyConditional = true;
                }
            }
        }
        if (jit::IsTier2RareVmBailOpcode(op)) {
            const bool inEntryBlock = (i < entryBlockEnd);
            const bool postDomRet = (!fc.expectException && !retNodes.empty() && !reachesRetWithout(i));
            const bool required = (inEntryBlock || postDomRet) && (c.kind != PathContractKind::Tier1OrTier2);
            c.expectedBailSites.push_back(BailSiteExpectation{static_cast<std::uint32_t>(i),
                                                              static_cast<std::uint16_t>(op),
                                                              jit::JitFallbackReason::RareOpcodeVmBail, required});
            if (required) {
                anyRequired = true;
            } else {
                anyConditional = true;
            }
        }
    }

    if (anyRequired) {
        c.fallbackPolicy = FallbackPolicy::Required;
    } else if (anyConditional) {
        c.fallbackPolicy = FallbackPolicy::Allowed;
    } else {
        c.fallbackPolicy = FallbackPolicy::Forbidden;
    }
    return c;
}

bool CheckPathContract(const ExpectedPathContract& exp, const ObservedPath& p, std::string& outErr) {
    if (!p.observed) {
        outErr = "Missing execution observer data";
        return false;
    }
    if (!exp.allowDemotion && p.demotions > 0) {
        outErr = "Unexpected adaptive demotion observed count=" + std::to_string(p.demotions);
        return false;
    }
    switch (exp.kind) {
    case PathContractKind::InterpreterOnly:
        if (p.tier1Entries != 0 || p.tier2Entries != 0 || p.thinEntries != 0) {
            outErr = "Interpreter mode executed JIT entry";
            return false;
        }
        if (!p.bailEvents.empty() || p.tier1CompileFallbacks != 0) {
            outErr = "Interpreter mode emitted unexpected fallback event";
            return false;
        }
        return true;
    case PathContractKind::Tier1Required:
        if (p.tier1Entries == 0 || p.tier2Entries > 0) {
            outErr = "Expected Tier1Entry only on pre-promotion case";
            return false;
        }
        if (!p.bailEvents.empty() || p.tier1CompileFallbacks != 0) {
            outErr = "Pre-promotion Tier 1 case emitted unexpected Tier 2 fallback";
            return false;
        }
        return true;
    case PathContractKind::Tier1OrTier2:
        if (p.tier1Entries == 0 && p.tier2LiveGenEntries == 0) {
            outErr = "Expected target Tier1Entry or live-gen Tier2Entry, got 0";
            return false;
        }
        break;
    case PathContractKind::Tier2Required:
        if (p.tier2StaleGenEntries > 0) {
            outErr = "Observed stale-generation Tier2Entry";
            return false;
        }
        if (p.tier2LiveGenEntries == 0) {
            outErr = (p.otherFuncTier2Entries > 0) ? "Target function bypassed Tier2 while another function ran Tier2"
                                                   : "Expected live-gen Tier2Entry for target function, got 0";
            return false;
        }
        break;
    case PathContractKind::Tier2SpecHit:
        if (p.tier2StaleGenEntries > 0 || p.tier2LiveGenEntries == 0 || p.specHits == 0) {
            outErr = "Expected live-gen Tier2 entry and SpeculativeHit without stale gen";
            return false;
        }
        break;
    case PathContractKind::Tier2SpecMiss:
        if (p.tier2StaleGenEntries > 0 || p.tier2LiveGenEntries == 0 || p.specMisses == 0) {
            outErr = "Expected live-gen Tier2 entry and SpeculativeMiss without stale gen";
            return false;
        }
        break;
    default:
        outErr = "Unknown path contract";
        return false;
    }

    auto findExpectedBail = [&](const ObservedBailEvent& ev) -> const BailSiteExpectation* {
        for (const auto& b : exp.expectedBailSites) {
            if (b.siteId == ev.siteId && b.opcode == ev.opcode && b.reason == ev.reason) {
                return &b;
            }
        }
        return nullptr;
    };

    if (exp.fallbackPolicy == FallbackPolicy::Forbidden) {
        if (!p.bailEvents.empty()) {
            const auto& ev = p.bailEvents[0];
            outErr = "Unexpected FallbackBail under FORBIDDEN policy at siteId=" + std::to_string(ev.siteId) +
                     " opcode=" + std::to_string(ev.opcode) + " reason=" + FallbackReasonName(ev.reason);
            return false;
        }
    } else {
        for (const auto& ev : p.bailEvents) {
            if (findExpectedBail(ev) == nullptr) {
                outErr =
                    "FallbackBail did not match any declared site/opcode/reason: siteId=" + std::to_string(ev.siteId) +
                    " opcode=" + std::to_string(ev.opcode) + " reason=" + FallbackReasonName(ev.reason);
                return false;
            }
        }
        if (exp.fallbackPolicy == FallbackPolicy::Required && exp.kind != PathContractKind::Tier1OrTier2) {
            bool matchedRequired = false;
            for (const auto& ev : p.bailEvents) {
                const auto* b = findExpectedBail(ev);
                if (b != nullptr && b->requiredOnTakenPath) {
                    matchedRequired = true;
                    break;
                }
            }
            if (!matchedRequired) {
                outErr = "Missing required FallbackBail matching declared site/opcode/reason";
                return false;
            }
        }
    }

    if (!exp.expectedSpecSites.empty() || !p.specHitEvents.empty() || !p.specMissEvents.empty()) {
        auto isExpectedSpecSite = [&](const ObservedSpecEvent& ev) -> bool {
            if (ev.opcode != static_cast<std::uint16_t>(asBC_CALLINTF)) {
                return false;
            }
            for (std::uint32_t s : exp.expectedSpecSites) {
                if (s == ev.siteId) {
                    return true;
                }
            }
            return false;
        };
        for (const auto& ev : p.specHitEvents) {
            if (!isExpectedSpecSite(ev)) {
                outErr = "SpeculativeHit from unexpected siteId=" + std::to_string(ev.siteId) +
                         " opcode=" + std::to_string(ev.opcode);
                return false;
            }
        }
        for (const auto& ev : p.specMissEvents) {
            if (!isExpectedSpecSite(ev)) {
                outErr = "SpeculativeMiss from unexpected siteId=" + std::to_string(ev.siteId) +
                         " opcode=" + std::to_string(ev.opcode);
                return false;
            }
        }
    }
    return true;
}

bool CheckPathContract(PathContractKind contract, const ObservedPath& p, std::string& outErr) {
    ExpectedPathContract exp;
    exp.populated = true;
    exp.kind = contract;
    exp.fallbackPolicy = FallbackPolicy::Forbidden;
    exp.allowDemotion = false;
    return CheckPathContract(exp, p, outErr);
}

int CountLines(const std::string& s) noexcept {
    int c = 0;
    for (char ch : s) {
        if (ch == '\n') {
            ++c;
        }
    }
    return c;
}

const char* BinOp(int g) noexcept {
    static constexpr const char* kOps[] = {"+", "-", "^", "|"};
    return kOps[g & 3];
}

const char* ArithOp(int g) noexcept {
    static constexpr const char* kOps[] = {"+", "-", "*"};
    return kOps[g % 3];
}

void EmitGeneStep(std::ostringstream& os, int g, const std::string& lhs, const std::string& rhs, int idx) {
    const int k = g & 7;
    const std::string bl = "(" + lhs + " & 65535)";
    const std::string br = "(" + rhs + " & 16383)";
    switch (k) {
    case 0:
        os << "  " << lhs << " = " << bl << " + " << br << ";\n";
        break;
    case 1:
        os << "  " << lhs << " = " << bl << " - " << br << ";\n";
        break;
    case 2:
        os << "  " << lhs << " = " << bl << " ^ " << br << ";\n";
        break;
    case 3:
        os << "  " << lhs << " = (" << bl << " + " << br << ") ^ " << (idx + 1) << ";\n";
        break;
    case 4:
        os << "  if ((" << br << " & 1) == 0) " << lhs << " = " << bl << " + " << br << "; else " << lhs << " = " << bl
           << " - " << br << ";\n";
        break;
    case 5:
        os << "  " << lhs << " = " << bl << " + ((" << br << " << 1) - (" << br << " >> 1));\n";
        break;
    case 6:
        os << "  " << lhs << " = (" << bl << " | 1) ^ (" << br << " & 15);\n";
        break;
    default:
        os << "  { int tmp" << idx << " = " << br << " * 2; " << lhs << " = " << bl << " + tmp" << idx << "; }\n";
        break;
    }
}

void EmitHelperChain(std::ostringstream& os, const std::string& pfx, int gene, int count, int cA) {
    const int h0 = (gene) & 3;
    const int h1 = (gene >> 2) & 3;
    const int h2 = (gene >> 4) & 3;
    const int h3 = (gene >> 6) & 3;
    const int h4 = (gene >> 8) & 1;
    os << "int " << pfx << "H0(int x) { int y = x & 16383; return y " << BinOp(h0) << " " << cA << "; }\n";
    if (count >= 2) {
        os << "int " << pfx << "H1(int x) { int y = x & 16383; return (" << pfx << "H0(y) & 16383) " << BinOp(h1)
           << " (y & 7); }\n";
    }
    if (count >= 3) {
        if (h4 == 0) {
            os << "int " << pfx << "H2(int x) { int y = x & 16383; return (" << pfx << "H1(y) & 16383) " << ArithOp(h2)
               << " ((y " << BinOp(h3) << " 3) & 16383); }\n";
        } else {
            os << "int " << pfx << "H2(int x) { int y = x & 16383; int r = " << pfx
               << "H1(y) & 16383; if ((y & 1) == 0) return r " << BinOp(h2) << " 5; return r " << BinOp(h3)
               << " 2; }\n";
        }
    }
}

FuzzCase MakeGeneratedCase(std::uint32_t seed, int idx, int transform, int attempt = 0) {
    std::mt19937 rng(seed ^ (static_cast<std::uint32_t>(idx) * 2654435761u) ^
                     (static_cast<std::uint32_t>(attempt) * 2246822519u));
    FuzzCase fc;
    fc.seed = seed;
    fc.caseIndex = idx;
    fc.family = idx % kNumFamilies;
    const int familyPass = idx / kNumFamilies;
    fc.subcase = familyPass % kSubcasesPerFamily;
    const int subPass = familyPass / kSubcasesPerFamily;
    fc.transform = transform;
    fc.variantGene = subPass + attempt * 131;
    fc.admitAttempt = attempt;

    const bool renameIds = (transform == 1 || transform == 2 || transform == 3 || transform == 4);
    const bool addDeadDecls = (transform == 2);
    const bool altBranch = (transform == 3);
    const bool reorderPure = (transform == 4);
    const std::string pfx = renameIds ? "rm_" : "";
    fc.entryName = pfx + "Entry";

    const int g = fc.variantGene;
    const int edgeSizes[] = {0, 1, 2, 7, 16, 63, 64, 65, 499, 500, 501, 999, 1000, 1001};
    const int pickSize = edgeSizes[rng() % (sizeof(edgeSizes) / sizeof(edgeSizes[0]))];
    const int cA = static_cast<int>((rng() % 13) + 1);
    const int cB = static_cast<int>((rng() % 11) - 5);
    const float fA = static_cast<float>((static_cast<int>(rng() % 17) - 8)) * 0.25f;
    fc.argN = (fc.family == 3) ? std::min(pickSize, 256) : std::min(pickSize, 128);
    if (fc.family == 0 || fc.family == 1 || fc.family == 5) {
        if (familyPass == 0) {
            fc.argN = 499;
        } else if (familyPass == 1) {
            fc.argN = 500;
        } else if (familyPass == 2) {
            fc.argN = 501;
        } else if (familyPass == 3) {
            fc.argN = 999;
        } else if (familyPass == 4) {
            fc.argN = 1000;
        } else if (familyPass == 5) {
            fc.argN = 1001;
        }
    }
    fc.argF = fA;
    fc.warmupCalls = 18;
    fc.exerciseReload = ((subPass % 4) == 2);
    fc.exerciseFailedReload = ((subPass % 4) == 3);
    if (fc.family == 6 && fc.subcase == 0 && (subPass % 8) == 0) {
        fc.prePromotionOnly = true;
        fc.requireM3Promotion = false;
        fc.warmupCalls = 6;
        fc.exerciseReload = false;
    } else if (fc.family <= 5 && fc.argN == 0) {
        fc.prePromotionOnly = true;
        fc.requireM3Promotion = false;
        fc.warmupCalls = 6;
        fc.exerciseReload = false;
    }

    std::ostringstream os;
    int prefixLines = 0;
    os << "int g_state = 0;\n";
    os << "array<int> g_outArr;\n";
    prefixLines += 2;
    if (addDeadDecls) {
        os << "int unused_decl_a_" << idx << " = " << cA << ";\n";
        os << "int unused_decl_b_" << idx << "(int z) { return z + " << (cA + 3) << "; }\n";
        prefixLines += 2;
    }
    fc.lineOffset = prefixLines;

    const int dg0 = g & 7;
    const int dg1 = (g >> 3) & 7;
    const int dg2 = (g >> 6) & 7;
    const int dg3 = (g >> 9) & 3;

    if (fc.family == 0) {
        fc.name = "loop_arith_s" + std::to_string(fc.subcase) + "_" + std::to_string(idx);
        EmitHelperChain(os, pfx, g, 3, cA);
        if (fc.subcase == 0) {
            os << "int " << pfx << "Entry(int n, float f) {\n"
               << "  int acc = " << cB << ";\n"
               << "  int p1 = 0;\n"
               << "  int p2 = 0;\n";
            if (reorderPure) {
                os << "  p2 = n + " << cA << ";\n"
                   << "  p1 = n * 2;\n";
            } else {
                os << "  p1 = n * 2;\n"
                   << "  p2 = n + " << cA << ";\n";
            }
            if (altBranch || (dg3 & 1) != 0) {
                os << "  int i = 0;\n"
                   << "  while (i < n) {\n"
                   << "    int t = (i * " << cA << ") " << BinOp(dg0) << " (acc & 31);\n"
                   << "    if ((i & 3) != 0) acc -= (t >> 1);\n"
                   << "    else acc += t;\n";
                EmitGeneStep(os, dg1, "acc", "i", 0);
                os << "    if (i < 4) FuzzTraceWrite(0, 10, acc, f);\n"
                   << "    ++i;\n"
                   << "  }\n";
            } else {
                os << "  for (int i = 0; i < n; ++i) {\n"
                   << "    int t = (i * " << cA << ") " << BinOp(dg0) << " (acc & 31);\n"
                   << "    if ((i & 3) == 0) acc += t;\n"
                   << "    else acc -= (t >> 1);\n";
                EmitGeneStep(os, dg1, "acc", "i", 0);
                os << "    if (i < 4) FuzzTraceWrite(0, 10, acc, f);\n"
                   << "  }\n";
            }
            os << "  acc = " << pfx << "H2(acc);\n";
            EmitGeneStep(os, dg2, "acc", "p1", 1);
            os << "  g_state = acc + p1 - p2;\n"
               << "  g_outArr.resize(2); g_outArr[0] = p1; g_outArr[1] = p2;\n"
               << "  if (n > 0) FuzzTrace(1, acc, f);\n"
               << "  return g_state;\n"
               << "}\n";
        } else {
            os << "int " << pfx << "Entry(int n, float f) {\n"
               << "  int acc = " << cB << ";\n"
               << "  try {\n"
               << "    for (int i = 0; i < n; ++i) {\n"
               << "      acc += (i " << BinOp(dg0) << " " << cA << ");\n";
            EmitGeneStep(os, dg1, "acc", "i", 0);
            os << "    }\n"
               << "    if (n < 0) { array<int> t; acc += t[0]; }\n"
               << "  } catch {\n"
               << "    acc = -1;\n"
               << "  }\n"
               << "  acc = " << pfx << "H2(acc);\n";
            EmitGeneStep(os, dg2, "acc", "n", 1);
            os << "  g_state = acc;\n"
               << "  g_outArr.resize(1); g_outArr[0] = acc;\n"
               << "  FuzzTrace(11, acc, f);\n"
               << "  return acc;\n"
               << "}\n";
        }
    } else if (fc.family == 1) {
        fc.name = "poly_dispatch_s" + std::to_string(fc.subcase) + "_" + std::to_string(idx);
        const int numClasses = (fc.subcase == 0) ? (1 + (g % 3)) : (4 + (g & 1));
        EmitHelperChain(os, pfx, g, 3, cA);
        os << "class " << pfx << "Base { int v; int " << pfx << "Step(int x) { return v + x; } }\n";
        for (int k = 0; k < numClasses; ++k) {
            os << "class " << pfx << "Sub" << k << " : " << pfx << "Base { int " << pfx << "Step(int x) override { "
               << "v = (v & 65535) + ((x & 7) " << BinOp((g + k) & 3) << " " << (k + 1) << "); return (v & 16383) "
               << ArithOp((g >> k) + k) << " " << (k + 2) << "; } }\n";
        }
        const bool useGlobalArrIdiom = (fc.subcase == 0 && (g & 1) == 1);
        const std::string arrName = useGlobalArrIdiom ? (pfx + "Arr") : "arr";
        if (useGlobalArrIdiom) {
            os << "array<" << pfx << "Base@> " << arrName << ";\n";
        }
        os << "int " << pfx << "Entry(int n, float f) {\n";
        if (!useGlobalArrIdiom) {
            os << "  array<" << pfx << "Base@> " << arrName << ";\n";
        }
        os << "  " << arrName << ".resize(" << numClasses << ");\n";
        for (int k = 0; k < numClasses; ++k) {
            os << "  @" << arrName << "[" << k << "] = " << pfx << "Sub" << k << "();\n";
        }
        os << "  int s = 0;\n"
           << "  int limit = (n > 64) ? 64 : n;\n"
           << "  for (int i = 0; i < limit; ++i) {\n"
           << "    int slot = "
           << ((fc.subcase == 0) ? "(i % " + std::to_string(numClasses) + ")"
                                 : "((i * 3) % " + std::to_string(numClasses) + ")")
           << ";\n";
        if (useGlobalArrIdiom) {
            os << "    int r = " << arrName << "[slot]." << pfx << "Step(i);\n";
        } else {
            os << "    " << pfx << "Base@ b = " << arrName << "[slot];\n"
               << "    int r = b." << pfx << "Step(i);\n";
        }
        os << "    s += r;\n";
        EmitGeneStep(os, dg0, "s", "r", 0);
        os << "    if (i < 4) FuzzTraceWrite(slot + 1, 20, r, f);\n"
           << "  }\n";
        if (useGlobalArrIdiom) {
            os << "  " << arrName << ".resize(0);\n";
        }
        os << "  s = " << pfx << "H2(s);\n";
        EmitGeneStep(os, dg1, "s", "limit", 1);
        os << "  g_state = s;\n"
           << "  g_outArr.resize(1); g_outArr[0] = s;\n"
           << "  FuzzTrace(2, s, f);\n"
           << "  return s;\n"
           << "}\n";
    } else if (fc.family == 2) {
        fc.name = "array_mut_s" + std::to_string(fc.subcase) + "_" + std::to_string(idx);
        EmitHelperChain(os, pfx, g, 3, cA);
        if (fc.subcase == 0) {
            const int mutMode = g % 3;
            os << "int " << pfx << "Entry(int n, float f) {\n"
               << "  array<int> a;\n"
               << "  int sz = (n < 16 ? n : 16);\n"
               << "  for (int i = 0; i < sz; ++i) a.insertLast(i * " << cA << ");\n"
               << "  int s = 0;\n"
               << "  for (int i = 0; i < int(a.length()); ++i) {\n"
               << "    s += a[i];\n";
            EmitGeneStep(os, dg0, "s", "a[i]", 0);
            os << "    if (i < 3) FuzzTraceWrite(i + 1, 30, a[i], f);\n"
               << "    if (i == 2) FuzzMutateArray(a, " << mutMode << ");\n"
               << "  }\n"
               << "  s = " << pfx << "H2(s);\n";
            EmitGeneStep(os, dg1, "s", "sz", 1);
            os << "  g_state = s;\n"
               << "  g_outArr = a;\n"
               << "  FuzzTrace(3, s, float(a.length()));\n"
               << "  return s + int(a.length()) * 13;\n"
               << "}\n";
        } else {
            os << "int " << pfx << "Entry(int n, float f) {\n"
               << "  array<int> a;\n"
               << "  int sz = (n == 0) ? 0 : ((n % 5) + 1);\n"
               << "  for (int i = 0; i < sz; ++i) a.insertLast((i + 1) * " << cA << ");\n"
               << "  int first = (sz > 0) ? a[0] : -1;\n"
               << "  int last = (sz > 0) ? a[sz - 1] : -2;\n"
               << "  int acc = first " << BinOp(dg0) << " last;\n";
            EmitGeneStep(os, dg1, "acc", "sz", 0);
            os << "  acc = " << pfx << "H2(acc);\n";
            EmitGeneStep(os, dg2, "acc", "first", 1);
            os << "  g_state = acc;\n"
               << "  g_outArr = a;\n"
               << "  FuzzTrace(31, first, float(last));\n"
               << "  return g_state;\n"
               << "}\n";
        }
    } else if (fc.family == 3) {
        fc.name = "vec_float_s" + std::to_string(fc.subcase) + "_" + std::to_string(idx);
        fc.isFloatRet = true;
        fc.floatRule = FloatRule::UlpTolerance;
        EmitHelperChain(os, pfx, g, 3, cA);
        if (fc.subcase == 0) {
            os << "float " << pfx << "Entry(int n, float f) {\n"
               << "  Vector p(f, float(" << cB << ") * 0.5f, 1.0f);\n"
               << "  Vector v(0.25f, -0.125f, 0.5f);\n"
               << "  float acc = 0.0f;\n"
               << "  for (int i = 0; i < n; ++i) {\n"
               << "    p = p " << ((dg3 & 1) ? "-" : "+") << " v * 0.5f;\n"
               << "    acc += p." << ((dg0 & 1) ? "DotProduct(v)" : "Length2D()") << ";\n"
               << "    if (i < 2) FuzzTraceWrite(1, 40, i, acc);\n"
               << "  }\n"
               << "  int k = " << pfx << "H2(n);\n";
            EmitGeneStep(os, dg1, "k", "n", 0);
            os << "  g_state = int(acc * 16.0f) + k;\n"
               << "  g_outArr.resize(1); g_outArr[0] = g_state;\n"
               << "  FuzzTrace(4, n, acc);\n"
               << "  return acc;\n"
               << "}\n";
        } else {
            os << "float " << pfx << "Entry(int n, float f) {\n"
               << "  Vector p(f + 1.0f, 0.5f, float(" << cA << ") * 0.25f);\n"
               << "  Vector q = p.Normalize();\n"
               << "  float len = p.Length();\n"
               << "  float val = sqrt(fabs(q.DotProduct(p)) + len + 1.0f);\n"
               << "  float cl = clamp(val, -4.0f, 8.0f);\n"
               << "  int k = " << pfx << "H2(n);\n";
            EmitGeneStep(os, dg0, "k", "n", 0);
            EmitGeneStep(os, dg1, "k", "int(cl)", 1);
            os << "  g_state = int(cl * 8.0f) + k;\n"
               << "  g_outArr.resize(1); g_outArr[0] = g_state;\n"
               << "  FuzzTrace(41, g_state, cl);\n"
               << "  return cl;\n"
               << "}\n";
        }
    } else if (fc.family == 4) {
        fc.name = "ref_alias_s" + std::to_string(fc.subcase) + "_" + std::to_string(idx);
        EmitHelperChain(os, pfx, g, 3, cA);
        if (fc.subcase == 0) {
            os << "class " << pfx << "Node { int id; " << pfx << "Node@ next; " << pfx << "Node(int x) { id = x; } }\n"
               << "int " << pfx << "Entry(int n, float f) {\n"
               << "  TrackedObj@ t1 = TrackedObj(" << cA << ");\n"
               << "  TrackedObj@ t2 = TrackedObj(" << (cA + 7) << ");\n"
               << "  " << pfx << "Node@ a = " << pfx << "Node(t1.value);\n"
               << "  " << pfx << "Node@ b = " << pfx << "Node(t2.value);\n"
               << "  @a.next = b;\n"
               << "  @a = a.next;\n"
               << "  int s = a.id;\n"
               << "  for (int i = 0; i < (n < 8 ? n : 8); ++i) {\n"
               << "    s += a.id + i;\n";
            EmitGeneStep(os, dg0, "s", "i", 0);
            os << "    FuzzTraceWrite(t2.logicalId, 50, s, f);\n"
               << "  }\n"
               << "  @a = null; @b = null; @t1 = null; @t2 = null;\n"
               << "  s = " << pfx << "H2(s);\n";
            EmitGeneStep(os, dg1, "s", "n", 1);
            os << "  g_state = s;\n"
               << "  g_outArr.resize(1); g_outArr[0] = s;\n"
               << "  FuzzTrace(5, s, f);\n"
               << "  return s;\n"
               << "}\n";
        } else {
            os << "class " << pfx << "WeakItem { int id; " << pfx << "WeakItem(int x) { id = x; } }\n"
               << "int " << pfx << "Entry(int n, float f) {\n"
               << "  TrackedObj@ t1 = TrackedObj(11);\n"
               << "  TrackedObj@ t2 = TrackedObj(22);\n"
               << "  " << pfx << "WeakItem@ o1 = " << pfx << "WeakItem(t1.value);\n"
               << "  " << pfx << "WeakItem@ o2 = " << pfx << "WeakItem(t2.value);\n"
               << "  weakref<" << pfx << "WeakItem> w1(o1);\n"
               << "  weakref<" << pfx << "WeakItem> w2(o2);\n"
               << "  int before = (w1.get() !is null ? 1 : 0) + (w2.get() !is null ? 2 : 0);\n"
               << "  @o1 = null; @t1 = null;\n"
               << "  int mid = (w1.get() !is null ? 1 : 0) + (w2.get() !is null ? 2 : 0);\n"
               << "  @o2 = null; @t2 = null;\n"
               << "  int after = (w1.get() !is null ? 1 : 0) + (w2.get() !is null ? 2 : 0);\n"
               << "  int s = before * 100 + mid * 10 + after;\n";
            EmitGeneStep(os, dg0, "s", "n", 0);
            os << "  s = " << pfx << "H2(s);\n";
            EmitGeneStep(os, dg1, "s", "before", 1);
            os << "  g_state = s;\n"
               << "  g_outArr.resize(1); g_outArr[0] = g_state;\n"
               << "  FuzzTrace(51, g_state, f);\n"
               << "  return g_state;\n"
               << "}\n";
        }
    } else if (fc.family == 5) {
        fc.name = "thin_method_s" + std::to_string(fc.subcase) + "_" + std::to_string(idx);
        EmitHelperChain(os, pfx, g, 3, cA);
        if (fc.subcase == 0) {
            os << "class " << pfx << "Counter { int v; void " << pfx << "Tick() { v " << BinOp(dg0) << "= " << cA
               << "; } }\n"
               << "int " << pfx << "Entry(int n, float f) {\n"
               << "  " << pfx << "Counter c;\n"
               << "  int lim = (n < 32 ? n : 32);\n"
               << "  for (int i = 0; i < lim; ++i) c." << pfx << "Tick();\n"
               << "  int s = " << pfx << "H2(c.v);\n";
            EmitGeneStep(os, dg1, "s", "lim", 0);
            os << "  g_state = s;\n"
               << "  g_outArr.resize(1); g_outArr[0] = s;\n"
               << "  FuzzTrace(6, s, f);\n"
               << "  return s;\n"
               << "}\n";
        } else {
            os << "class " << pfx << "Acc { int a; int b; void " << pfx << "Tick(int x) { a += x; } int " << pfx
               << "Read() { return a " << BinOp(dg0) << " b; } void " << pfx
               << "Flip() { int t = a; a = b; b = t; } }\n"
               << "int " << pfx << "Entry(int n, float f) {\n"
               << "  " << pfx << "Acc obj;\n"
               << "  int lim = (n < 24 ? n : 24);\n"
               << "  for (int i = 0; i < lim; ++i) {\n"
               << "    obj." << pfx << "Tick(i + " << cA << ");\n"
               << "    if ((i & 1) == 0) obj." << pfx << "Flip();\n"
               << "  }\n"
               << "  int s = " << pfx << "H2(obj." << pfx << "Read());\n";
            EmitGeneStep(os, dg1, "s", "lim", 0);
            os << "  g_state = s;\n"
               << "  g_outArr.resize(1); g_outArr[0] = s;\n"
               << "  FuzzTrace(61, s, f);\n"
               << "  return s;\n"
               << "}\n";
        }
    } else if (fc.family == 6) {
        fc.name = "float_edges_s" + std::to_string(fc.subcase) + "_" + std::to_string(idx);
        fc.isFloatRet = true;
        EmitHelperChain(os, pfx, g, 3, cA);
        if (fc.subcase == 0) {
            fc.floatRule = FloatRule::SignedZeroExact;
            os << "float " << pfx << "Entry(int n, float f) {\n"
               << "  float x = (n == 0) ? -0.0f : ((n & 1) == 0 ? 0.0f : -0.0f);\n"
               << "  int s = " << pfx << "H2(n);\n";
            EmitGeneStep(os, dg0, "s", "n", 0);
            EmitGeneStep(os, dg1, "s", "1", 1);
            os << "  g_state = s & 1;\n"
               << "  g_outArr.resize(1); g_outArr[0] = g_state;\n"
               << "  FuzzTrace(7, n, x);\n"
               << "  return x;\n"
               << "}\n";
        } else {
            fc.floatRule = FloatRule::NanCanonical;
            const int lo = (rng() & 1) ? 2 : -2;
            const int hi = (rng() & 1) ? 1 : 3;
            os << "float " << pfx << "Entry(int n, float f) {\n"
               << "  float x = (n == 0) ? -1.0f : f;\n"
               << "  float y = sqrt(x);\n"
               << "  float z = clamp(x, " << lo << ".0f, " << hi << ".0f);\n"
               << "  int s = " << pfx << "H2(n);\n";
            EmitGeneStep(os, dg0, "s", "int(z)", 0);
            EmitGeneStep(os, dg1, "s", "n", 1);
            os << "  g_state = s;\n"
               << "  g_outArr.resize(1); g_outArr[0] = g_state;\n"
               << "  FuzzTrace(71, n, z);\n"
               << "  return y + z;\n"
               << "}\n";
        }
    } else {
        fc.expectException = true;
        fc.expectedStatus = ExecutionStatus::Exception;
        fc.warmupCalls = 24;
        fc.warmupArgN = 1;
        fc.exerciseReload = false;
        fc.exerciseFailedReload = false;
        fc.argN = 0;
        EmitHelperChain(os, pfx, g, 3, cA);
        if (fc.subcase == 0) {
            fc.name = "exc_oob_s0_" + std::to_string(idx);
            fc.expectedExcCategory = ExcCategory::IndexOutOfBounds;
            const int shape = g & 3;
            os << "int " << pfx << "Entry(int n, float f) {\n";
            if (shape == 0) {
                os << "  array<int> a;\n"
                   << "  int k = " << pfx << "H2(n);\n";
                EmitGeneStep(os, dg0, "k", "n", 0);
                os << "  if (n != 0) { a.resize(2); return a[1] + k; }\n"
                   << "  FuzzTrace(8, 1, f);\n";
                fc.expectedExcLine = CountLines(os.str()) + 1;
                os << "  return a[n];\n"
                   << "}\n";
            } else if (shape == 1) {
                os << "  array<int> a = {1, 2, 3};\n"
                   << "  int k = " << pfx << "H2(n);\n";
                EmitGeneStep(os, dg0, "k", "n", 0);
                os << "  if (n != 0) return a[0] + k;\n"
                   << "  FuzzMutateArray(a, 1);\n"
                   << "  int idx = int(a.length());\n"
                   << "  FuzzTrace(8, 3, float(idx));\n";
                fc.expectedExcLine = CountLines(os.str()) + 1;
                os << "  return a[idx];\n"
                   << "}\n";
            } else if (shape == 2) {
                os << "  array<int> a; a.resize(2);\n"
                   << "  int k = " << pfx << "H2(n);\n";
                EmitGeneStep(os, dg0, "k", "n", 0);
                os << "  if (n != 0) return a[0] + k;\n"
                   << "  int neg = -1;\n"
                   << "  FuzzTrace(8, 4, f);\n";
                fc.expectedExcLine = CountLines(os.str()) + 1;
                os << "  return a[neg];\n"
                   << "}\n";
            } else {
                os << "  array<int> a; a.resize(1);\n"
                   << "  int k = " << pfx << "H2(n);\n";
                EmitGeneStep(os, dg0, "k", "n", 0);
                os << "  if (n != 0) return a[0] + k;\n"
                   << "  int pos = 0; while (pos < 2) ++pos;\n"
                   << "  FuzzTrace(8, 5, float(pos));\n";
                fc.expectedExcLine = CountLines(os.str()) + 1;
                os << "  return a[pos];\n"
                   << "}\n";
            }
        } else {
            fc.name = "exc_div0_s1_" + std::to_string(idx);
            fc.expectedExcCategory = ExcCategory::DivideByZero;
            const int shape = g & 3;
            os << "int " << pfx << "Entry(int n, float f) {\n"
               << "  int k = " << pfx << "H2(n);\n";
            EmitGeneStep(os, dg0, "k", "n", 0);
            if (shape == 0) {
                os << "  if (n != 0) return (100 / n) + k;\n"
                   << "  FuzzTrace(8, 2, f);\n";
                fc.expectedExcLine = CountLines(os.str()) + 1;
                os << "  return 100 / n;\n"
                   << "}\n";
            } else if (shape == 1) {
                os << "  if (n != 0) return (100 % n) + k;\n"
                   << "  FuzzTrace(8, 6, f);\n";
                fc.expectedExcLine = CountLines(os.str()) + 1;
                os << "  return 100 % n;\n"
                   << "}\n";
            } else if (shape == 2) {
                os << "  int d = n;\n"
                   << "  if (d != 0) return (55 / d) + k;\n"
                   << "  FuzzTrace(8, 7, f);\n";
                fc.expectedExcLine = CountLines(os.str()) + 1;
                os << "  return 55 / (d - d);\n"
                   << "}\n";
            } else {
                os << "  array<int> zv; zv.resize(2); zv[0] = 0; zv[1] = 3;\n"
                   << "  if (n != 0) return (77 / zv[1]) + k;\n"
                   << "  FuzzTrace(8, 8, f);\n";
                fc.expectedExcLine = CountLines(os.str()) + 1;
                os << "  return 77 / zv[0];\n"
                   << "}\n";
            }
        }
    }

    fc.source = os.str();
    fc.canonicalText = CanonicalizeSource(fc.source);
    fc.canonicalId = Sha256Hex(fc.canonicalText);
    std::ostringstream inp;
    inp << fc.argN << ":" << FloatBits(fc.argF) << ":" << fc.warmupArgN;
    fc.inputDigest = Sha256Hex(inp.str());
    std::ostringstream evs;
    evs << fc.warmupCalls << ":" << (fc.exerciseReload ? 1 : 0) << ":" << (fc.exerciseFailedReload ? 1 : 0) << ":"
        << (fc.prePromotionOnly ? 1 : 0);
    fc.eventSeqDigest = Sha256Hex(evs.str());
    return fc;
}

std::string ComputeCorpusDigest(const std::vector<FuzzCase>& corpus) {
    std::ostringstream os;
    for (const auto& fc : corpus) {
        os << fc.caseIndex << ":" << fc.canonicalId << ":" << fc.inputDigest << ":" << fc.eventSeqDigest << "\n";
    }
    return Sha256Hex(os.str());
}

std::vector<FuzzCase> GenerateUniqueCorpus(std::uint32_t seed, int count, int& outDedupRejected,
                                           int& outRefillAttempts) {
    std::vector<FuzzCase> corpus;
    corpus.reserve(static_cast<std::size_t>(count));
    std::unordered_map<std::string, std::string> seen;
    seen.reserve(static_cast<std::size_t>(count) * 2u);
    outDedupRejected = 0;
    outRefillAttempts = 0;

    for (int i = 0; i < count; ++i) {
        bool admitted = false;
        for (int attempt = 0; attempt <= kMaxRefillAttempts; ++attempt) {
            if (attempt > 0) {
                ++outRefillAttempts;
            }
            FuzzCase fc = MakeGeneratedCase(seed, i, 0, attempt);
            auto it = seen.find(fc.canonicalId);
            if (it != seen.end()) {
                if (it->second == fc.canonicalText) {
                    ++outDedupRejected;
                    continue;
                }
                Require(false, "SHA-256 canonical hash collision detected");
            }
            seen.emplace(fc.canonicalId, fc.canonicalText);
            corpus.push_back(std::move(fc));
            admitted = true;
            break;
        }
        Require(admitted, "Exhausted refill attempts admitting unique structure at index=" + std::to_string(i) +
                              " admitted=" + std::to_string(corpus.size()) + " requested=" + std::to_string(count));
    }
    return corpus;
}

RunOutcome ExecuteCase(const FuzzCase& fc, JitMode mode, BackendVariant bv = BackendVariant::Legacy) {
    ++g_independentExecuteCalls;
    RunOutcome out;
    ResetHostTracking();
    FuzzHost host;
    asIScriptEngine* engine = asCreateScriptEngine(ANGELSCRIPT_VERSION);
    Require(engine != nullptr, "asCreateScriptEngine failed");
    Require(engine->RegisterGlobalFunction("void FuzzTrace(int, int, float)", asFUNCTION(FuzzTrace), asCALL_CDECL) >= 0,
            "FuzzTrace");
    Require(engine->RegisterGlobalFunction("void FuzzTraceWrite(int, int, int, float)", asFUNCTION(FuzzTraceWrite),
                                           asCALL_CDECL) >= 0,
            "FuzzTraceWrite");
    RegisterStdString(engine);
    RegisterScriptArray(engine, true);
    RegisterScriptWeakRef(engine);
    RegisterTrackedObjType(*engine);
    Require(engine->RegisterGlobalFunction("void FuzzMutateArray(array<int>@, int)", asFUNCTION(FuzzMutateArray),
                                           asCALL_CDECL) >= 0,
            "FuzzMutateArray");
    std::string err;
    Require(RegisterVectorAndMath(*engine, err) >= 0, "RegisterVectorAndMath failed");

    ScriptContextPool pool;
    Require(pool.Attach(*engine, host, BudgetConfig{500, 5000000ULL, 16, 16}, err), "pool.Attach");
    ScriptJitManager jit;
    JitIntrinsicDescriptors desc;
    FillVec3JitDescriptors(desc.vec3, desc.podCtors);
    FillMathJitDescriptors(desc.mathIntrinsics);
    desc.directNativeNoThrow = true;
    JitOptions opts = ScriptJitManager::MakePreset(mode);
    ApplyBackendVariant(opts, mode, bv);
    Require(jit.Attach(*engine, opts, err, &desc), "jit.Attach");
    pool.SetFastJitPolicy(jit.IsAttached() && mode != JitMode::Off,
                          mode == JitMode::SafeFast || mode == JitMode::AdaptiveAuto);
    if (mode == JitMode::AdaptiveAuto) {
        pool.SetAdaptiveFaultCallback(&jit, &ScriptJitManager::AdaptiveFaultTrampoline);
    }

    auto captureGlobals = [&](asIScriptModule* mod) {
        if (!fc.checkGlobalsAndArray || mod == nullptr) {
            return;
        }
        const int gsIdx = mod->GetGlobalVarIndexByName("g_state");
        if (gsIdx >= 0) {
            const void* ptr = mod->GetAddressOfGlobalVar(gsIdx);
            if (ptr != nullptr) {
                std::memcpy(&out.globalState, ptr, sizeof(out.globalState));
            }
        }
        const int arrIdx = mod->GetGlobalVarIndexByName("g_outArr");
        if (arrIdx >= 0) {
            const auto* arr = static_cast<const CScriptArray*>(mod->GetAddressOfGlobalVar(arrIdx));
            if (arr != nullptr) {
                out.arraySnapshot.clear();
                for (asUINT i = 0; i < arr->GetSize(); ++i) {
                    const void* elem = arr->At(i);
                    if (elem != nullptr) {
                        std::int32_t v = 0;
                        std::memcpy(&v, elem, sizeof(v));
                        out.arraySnapshot.push_back(v);
                    }
                }
            }
        }
    };

    auto runOnce = [&](asIScriptModule* mod, bool captureTrace) -> ExecutionResult {
        asIScriptFunction* fn = mod->GetFunctionByName(fc.entryName.c_str());
        Require(fn != nullptr, "Missing entry " + fc.entryName + " in " + fc.name);
        if (captureTrace) {
            ResetTraceOnly();
        } else {
            ++g_warmupExecCalls;
        }
        const int useArgN = (!captureTrace && fc.warmupArgN >= 0) ? fc.warmupArgN : fc.argN;
        return pool.ExecuteFunction(
            *fn, 1, false,
            [&](asIScriptContext& c) {
                c.SetArgDWord(0, static_cast<asDWORD>(useArgN));
                c.SetArgFloat(1, fc.argF);
            },
            [&](asIScriptContext& c) {
                if (captureTrace) {
                    if (fc.isFloatRet) {
                        out.retF32Bits = FloatBits(c.GetReturnFloat());
                    } else {
                        out.retI32 = static_cast<std::int32_t>(c.GetReturnDWord());
                    }
                }
            });
    };

    asIScriptModule* mod = engine->GetModule("fuzz_mod", asGM_ALWAYS_CREATE);
    Require(mod != nullptr && mod->AddScriptSection("fuzz", fc.source.c_str()) >= 0 && mod->Build() >= 0,
            "Build failed for " + fc.name + ":\n" + fc.source);
    Require(pool.ResetGlobalVars(*mod, 1, false).status == ExecutionStatus::Ok, "ResetGlobalVars failed");

    asIScriptFunction* entryFn = mod->GetFunctionByName(fc.entryName.c_str());
    Require(entryFn != nullptr, "Missing entryFn");

    std::uint32_t warmupUsed = 0;
    const int baseWarmup = fc.prePromotionOnly ? fc.warmupCalls : fc.warmupCalls;
    for (int w = 0; w < baseWarmup; ++w) {
        (void)runOnce(mod, false);
        ++warmupUsed;
        jit.NotifyFrameBoundary();
#if defined(HL_JIT_TEST_OBSERVER) && HL_JIT_TEST_OBSERVER
        if (mode == JitMode::AdaptiveAuto && fc.requireM3Promotion &&
            jit.QueryFunctionJitState(entryFn).activeTier == 2) {
            break;
        }
#endif
    }
#if defined(HL_JIT_TEST_OBSERVER) && HL_JIT_TEST_OBSERVER
    if (mode == JitMode::AdaptiveAuto && fc.requireM3Promotion && jit.QueryFunctionJitState(entryFn).activeTier != 2) {
        for (int extra = warmupUsed; extra < kMaxPromoWarmupBudget; ++extra) {
            (void)runOnce(mod, false);
            ++warmupUsed;
            jit.NotifyFrameBoundary();
            if (jit.QueryFunctionJitState(entryFn).activeTier == 2) {
                break;
            }
        }
    }
#endif

    if (fc.exerciseFailedReload) {
        asIScriptModule* badMod = engine->GetModule("fuzz_stage_bad", asGM_ALWAYS_CREATE);
        badMod->AddScriptSection("bad", "int broken( @@@ !!!");
        const int badRc = badMod->Build();
        Require(badRc < 0, "Failed reload probe unexpectedly compiled");
        engine->DiscardModule("fuzz_stage_bad");
    }
    if (fc.exerciseReload) {
        pool.DiscardModuleBounded("fuzz_mod");
        pool.RunBoundedGC(4);
        Require(g_liveTrackedObjs == 0, "Warmup/reload leaked TrackedObj before rebuild in " + fc.name);
        mod = engine->GetModule("fuzz_mod", asGM_ALWAYS_CREATE);
        Require(mod != nullptr && mod->AddScriptSection("fuzz", fc.source.c_str()) >= 0 && mod->Build() >= 0,
                "Reload build failed for " + fc.name);
        Require(pool.ResetGlobalVars(*mod, 1, false).status == ExecutionStatus::Ok, "Reload ResetGlobalVars failed");
        entryFn = mod->GetFunctionByName(fc.entryName.c_str());
        for (int w = 0; w < 6; ++w) {
            (void)runOnce(mod, false);
            ++warmupUsed;
            jit.NotifyFrameBoundary();
#if defined(HL_JIT_TEST_OBSERVER) && HL_JIT_TEST_OBSERVER
            if (mode == JitMode::AdaptiveAuto && fc.requireM3Promotion &&
                jit.QueryFunctionJitState(entryFn).activeTier == 2) {
                break;
            }
#endif
        }
#if defined(HL_JIT_TEST_OBSERVER) && HL_JIT_TEST_OBSERVER
        if (mode == JitMode::AdaptiveAuto && fc.requireM3Promotion &&
            jit.QueryFunctionJitState(entryFn).activeTier != 2) {
            for (int extra = 0; extra < kMaxPromoWarmupBudget; ++extra) {
                (void)runOnce(mod, false);
                ++warmupUsed;
                jit.NotifyFrameBoundary();
                if (jit.QueryFunctionJitState(entryFn).activeTier == 2) {
                    break;
                }
            }
        }
#endif
    }

    ExecutionResult res;
    out.expectedContract = BuildExpectedPathContract(fc, mode, entryFn);
#if defined(HL_JIT_TEST_OBSERVER) && HL_JIT_TEST_OBSERVER
    const jit::FunctionJitStateSnapshot statePre = jit.QueryFunctionJitState(entryFn);
    {
        jit::ScopedExecObserver obs;
        res = runOnce(mod, true);
        out.path.observed = true;
        out.path.activeTier = statePre.activeTier;
        out.path.liveGeneration = statePre.codeGeneration;
        out.path.osrFailed = statePre.osrFailed;
        out.path.warmupCallsUsed = warmupUsed;
        for (const auto& ev : obs.Events()) {
            if (ev.kind == jit::JitExecEventKind::Tier1Entry && ev.func == entryFn) {
                ++out.path.tier1Entries;
            } else if (ev.kind == jit::JitExecEventKind::Tier2Entry) {
                if (ev.func == entryFn) {
                    ++out.path.tier2Entries;
                    if (ev.generation == statePre.codeGeneration) {
                        ++out.path.tier2LiveGenEntries;
                    } else {
                        ++out.path.tier2StaleGenEntries;
                    }
                } else {
                    ++out.path.otherFuncTier2Entries;
                }
            } else if (ev.kind == jit::JitExecEventKind::ThinEntry && ev.func == entryFn) {
                ++out.path.thinEntries;
            } else if (ev.kind == jit::JitExecEventKind::SpeculativeHit && ev.func == entryFn &&
                       ev.generation == statePre.codeGeneration) {
                ++out.path.specHits;
                out.path.specHitEvents.push_back(ObservedSpecEvent{ev.siteId, ev.opcode});
            } else if (ev.kind == jit::JitExecEventKind::SpeculativeMiss && ev.func == entryFn &&
                       ev.generation == statePre.codeGeneration) {
                ++out.path.specMisses;
                out.path.specMissEvents.push_back(ObservedSpecEvent{ev.siteId, ev.opcode});
            } else if (ev.kind == jit::JitExecEventKind::FallbackBail && ev.func == entryFn) {
                if (ev.reason == jit::JitFallbackReason::Tier1CompileFallback) {
                    ++out.path.tier1CompileFallbacks;
                } else if (ev.generation == statePre.codeGeneration) {
                    ++out.path.fallbackBails;
                    out.path.bailEvents.push_back(ObservedBailEvent{ev.siteId, ev.opcode, ev.reason});
                }
            } else if (ev.kind == jit::JitExecEventKind::Demotion && ev.func == entryFn) {
                ++out.path.demotions;
            }
        }
    }
#else
    res = runOnce(mod, true);
    out.path.warmupCallsUsed = warmupUsed;
#endif

    const JitStats stAfter = jit.GetStats();
    out.status = res.status;
    out.excDiagnostic = res.diagnostic;
    if (res.status == ExecutionStatus::Exception) {
        out.excCategory = ClassifyDiagnostic(res.diagnostic);
        out.excLine = ExtractDiagnosticLine(res.diagnostic);
    }
    captureGlobals(mod);
    out.trace = g_activeTrace;
    out.dtorOrder = g_dtorOrder;
    out.compiledFuncs = stAfter.compiledFunctions;
    out.tier2Funcs = stAfter.tier2Functions;

    out.ownership.gcInstrumented = true;
    engine->GetGCStatistics(&out.ownership.gcCurrentSizeBefore, &out.ownership.gcTotalDestroyed,
                            &out.ownership.gcTotalDetected);
    pool.DiscardModuleBounded("fuzz_mod");
    pool.RunBoundedGC(4);
    engine->GetGCStatistics(&out.ownership.gcCurrentSizeAfter, &out.ownership.gcTotalDestroyed,
                            &out.ownership.gcTotalDetected);
    out.ownership.liveTrackedObjs = g_liveTrackedObjs;
    out.ownership.createdTrackedObjs = g_createdTrackedObjs;
    out.ownership.destroyedTrackedObjs = g_destroyedTrackedObjs;

    jit.DetachBeforeEngineShutdown();
    pool.EnterShutdownMode();
    pool.DrainAndRelease();
    const PoolStats psAfterDrain = pool.GetStats();
    out.ownership.poolActiveContexts = psAfterDrain.activeContexts;
    out.ownership.poolCreated = psAfterDrain.totalCreated;
    out.ownership.poolDestroyed = psAfterDrain.totalDestroyed;
    out.ownership.shutdownRemainingRefs = engine->ShutDownAndRelease();
    jit.ResetAfterEngineShutdown();
    pool.ResetAfterEngineShutdown();
    return out;
}

bool CheckOwnership(const OwnershipSnapshot& ow, std::string& outErr) {
    if (!ow.gcInstrumented) {
        outErr = "GC instrumentation unavailable";
        return false;
    }
    if (ow.shutdownRemainingRefs != 0) {
        outErr = "ShutDownAndRelease returned remaining_refs=" + std::to_string(ow.shutdownRemainingRefs);
        return false;
    }
    if (ow.liveTrackedObjs != 0) {
        outErr = "Leaked TrackedObj count=" + std::to_string(ow.liveTrackedObjs);
        return false;
    }
    if (ow.gcCurrentSizeAfter != 0) {
        outErr = "Uncollected GC objects after bounded GC=" + std::to_string(ow.gcCurrentSizeAfter);
        return false;
    }
    if (ow.poolActiveContexts != 0 || ow.poolCreated != ow.poolDestroyed) {
        outErr = "Pool context leak active=" + std::to_string(ow.poolActiveContexts);
        return false;
    }
    return true;
}

bool CheckParityInternal(const FuzzCase& fc, const RunOutcome& ref, const RunOutcome& got, std::string& outReason,
                         bool checkLineMapping) {
    std::string owErr;
    if (!CheckOwnership(ref.ownership, owErr)) {
        outReason = "ref ownership failed: " + owErr;
        return false;
    }
    if (!CheckOwnership(got.ownership, owErr)) {
        outReason = "got ownership failed: " + owErr;
        return false;
    }
    if (fc.expectException) {
        if (ref.status != fc.expectedStatus || ref.excCategory != fc.expectedExcCategory) {
            outReason = std::string("interpreter oracle mismatch expected=") + ExcCategoryName(fc.expectedExcCategory) +
                        " got=" + ExcCategoryName(ref.excCategory);
            return false;
        }
        if (checkLineMapping && fc.expectedExcLine > 0 && ref.excLine != fc.expectedExcLine) {
            outReason = "interpreter exc line mismatch expected=" + std::to_string(fc.expectedExcLine) +
                        " got=" + std::to_string(ref.excLine);
            return false;
        }
    } else if (ref.status != ExecutionStatus::Ok) {
        outReason = "unexpected interpreter failure status=" + std::to_string(static_cast<int>(ref.status)) +
                    " diag=" + ref.excDiagnostic;
        return false;
    }
    if (ref.status != got.status) {
        outReason = "status mismatch ref=" + std::to_string(static_cast<int>(ref.status)) +
                    " got=" + std::to_string(static_cast<int>(got.status));
        return false;
    }
    if (ref.status == ExecutionStatus::Exception) {
        if (ref.excCategory != got.excCategory) {
            outReason = std::string("exc category mismatch ref=") + ExcCategoryName(ref.excCategory) +
                        " got=" + ExcCategoryName(got.excCategory);
            return false;
        }
        if (checkLineMapping && fc.expectedExcLine > 0 && got.excLine != fc.expectedExcLine) {
            outReason = "exc line mismatch expected=" + std::to_string(fc.expectedExcLine) +
                        " got=" + std::to_string(got.excLine);
            return false;
        }
    }
    if (ref.trace.size() != got.trace.size()) {
        outReason =
            "trace len mismatch ref=" + std::to_string(ref.trace.size()) + " got=" + std::to_string(got.trace.size());
        return false;
    }
    for (std::size_t i = 0; i < ref.trace.size(); ++i) {
        if (ref.trace[i].step != got.trace[i].step || ref.trace[i].objId != got.trace[i].objId ||
            ref.trace[i].tag != got.trace[i].tag || ref.trace[i].val != got.trace[i].val ||
            !FloatClassEq(ref.trace[i].fbits, got.trace[i].fbits, fc.floatRule)) {
            outReason = "trace divergence at step " + std::to_string(i);
            return false;
        }
    }
    if (ref.status == ExecutionStatus::Ok) {
        if (fc.isFloatRet) {
            if (!FloatClassEq(ref.retF32Bits, got.retF32Bits, fc.floatRule)) {
                outReason = "float return mismatch ref_bits=" + std::to_string(ref.retF32Bits) +
                            " got_bits=" + std::to_string(got.retF32Bits);
                return false;
            }
        } else if (ref.retI32 != got.retI32) {
            outReason = "int return mismatch ref=" + std::to_string(ref.retI32) + " got=" + std::to_string(got.retI32);
            return false;
        }
        if (fc.checkGlobalsAndArray) {
            if (ref.globalState != got.globalState) {
                outReason = "global g_state mismatch ref=" + std::to_string(ref.globalState) +
                            " got=" + std::to_string(got.globalState);
                return false;
            }
            if (ref.arraySnapshot != got.arraySnapshot) {
                outReason = "array g_outArr mismatch";
                return false;
            }
        }
        if (ref.dtorOrder != got.dtorOrder) {
            outReason = "destructor logical-id order mismatch";
            return false;
        }
    }
    return true;
}

std::string MakeTraceHeader(std::uint32_t seed, int count, const std::string& modeFilter,
                            const std::string& corpusDigest, const char* buildTag) {
    std::ostringstream os;
    os << "#HL_FUZZ_TRACE|schema=" << kTraceSchemaVersion << "|rev=" << kGeneratorRevision << "|seed=" << seed
       << "|count=" << count << "|mode=" << modeFilter << "|scope=base|corpus=" << corpusDigest
       << "|build=" << buildTag;
    return os.str();
}

std::string SerializeTraceLine(const FuzzCase& fc, JitMode mode, const RunOutcome& r) {
    std::ostringstream os;
    os << kGeneratorRevision << "|" << fc.seed << "|" << fc.caseIndex << "|" << fc.family << "|" << fc.subcase << "|"
       << fc.transform << "|m" << static_cast<int>(mode) << "|st=" << static_cast<int>(r.status)
       << "|ec=" << static_cast<int>(r.excCategory) << "|el=" << (r.excLine - fc.lineOffset) << "|ri=" << r.retI32
       << "|rf=" << r.retF32Bits << "|gs=" << r.globalState << "|tr=";
    for (std::size_t i = 0; i < r.trace.size(); ++i) {
        if (i > 0) {
            os << ",";
        }
        os << r.trace[i].step << ":" << r.trace[i].objId << ":" << r.trace[i].tag << ":" << r.trace[i].val << ":"
           << r.trace[i].fbits;
    }
    os << "|arr=";
    for (std::size_t i = 0; i < r.arraySnapshot.size(); ++i) {
        if (i > 0) {
            os << ",";
        }
        os << r.arraySnapshot[i];
    }
    os << "|dtor=";
    for (std::size_t i = 0; i < r.dtorOrder.size(); ++i) {
        if (i > 0) {
            os << ",";
        }
        os << r.dtorOrder[i];
    }
    return os.str();
}

std::map<std::string, std::string> ParseHeaderKv(const std::string& headerLine) {
    std::map<std::string, std::string> kv;
    if (headerLine.rfind("#HL_FUZZ_TRACE|", 0) != 0) {
        return kv;
    }
    std::size_t pos = 15;
    while (pos < headerLine.size()) {
        const std::size_t next = headerLine.find('|', pos);
        const std::string part =
            (next == std::string::npos) ? headerLine.substr(pos) : headerLine.substr(pos, next - pos);
        const std::size_t eq = part.find('=');
        if (eq != std::string::npos) {
            kv[part.substr(0, eq)] = part.substr(eq + 1);
        }
        if (next == std::string::npos) {
            break;
        }
        pos = next + 1;
    }
    return kv;
}

bool ValidateAndLoadTraceFile(const std::string& path, const std::string& expectedHeader,
                              std::vector<std::string>& outLines, std::string& outErr) {
    outLines.clear();
    std::ifstream in(path);
    if (!in.is_open()) {
        outErr = "Cannot open --compare-traces file: " + path;
        return false;
    }
    std::vector<std::string> raw;
    std::string line;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        raw.push_back(std::move(line));
    }
    if (in.bad()) {
        outErr = "I/O read error on trace file: " + path;
        return false;
    }
    if (raw.empty()) {
        outErr = "Trace file is empty: " + path;
        return false;
    }
    if (raw[0].find_first_not_of(" \t\r\n") == std::string::npos) {
        outErr = "Trace file is whitespace-only: " + path;
        return false;
    }
    const auto expKv = ParseHeaderKv(expectedHeader);
    const auto gotKv = ParseHeaderKv(raw[0]);
    if (gotKv.empty()) {
        outErr = "Missing or malformed #HL_FUZZ_TRACE header";
        return false;
    }
    for (const char* key : {"schema", "rev", "seed", "count", "mode", "scope", "corpus"}) {
        auto ei = expKv.find(key);
        auto gi = gotKv.find(key);
        if (ei == expKv.end() || gi == gotKv.end() || ei->second != gi->second) {
            outErr = std::string("Trace header mismatch on key=") + key +
                     " expected=" + (ei != expKv.end() ? ei->second : "<missing>") +
                     " got=" + (gi != gotKv.end() ? gi->second : "<missing>");
            return false;
        }
    }
    std::unordered_set<std::string> seenKeys;
    for (std::size_t i = 1; i < raw.size(); ++i) {
        const std::string& ln = raw[i];
        if (ln.empty() || ln.find_first_not_of(" \t") == std::string::npos) {
            outErr = "Blank or whitespace-only record at line " + std::to_string(i + 1);
            return false;
        }
        const std::string prefix = std::string(kGeneratorRevision) + "|";
        if (ln.rfind(prefix, 0) != 0) {
            outErr = "Malformed trace record prefix at line " + std::to_string(i + 1);
            return false;
        }
        std::vector<std::string> parts;
        std::size_t pos = 0;
        while (parts.size() < 8) {
            const std::size_t pipe = ln.find('|', pos);
            if (pipe == std::string::npos) {
                break;
            }
            parts.push_back(ln.substr(pos, pipe - pos));
            pos = pipe + 1;
        }
        if (parts.size() < 7) {
            outErr = "Truncated/malformed trace record columns at line " + std::to_string(i + 1);
            return false;
        }
        const std::string recKey = parts[2] + ":" + parts[6];
        if (!seenKeys.insert(recKey).second) {
            outErr = "Duplicate trace record key=" + recKey + " at line " + std::to_string(i + 1);
            return false;
        }
        outLines.push_back(ln);
    }
    if (outLines.empty()) {
        outErr = "Trace file contains header only and zero records";
        return false;
    }
    return true;
}

bool CompareSerializedTraces(const std::vector<std::string>& refLines, const std::vector<std::string>& gotLines,
                             std::string& outErr) {
    const std::size_t n = std::min(refLines.size(), gotLines.size());
    for (std::size_t i = 0; i < n; ++i) {
        if (refLines[i] != gotLines[i]) {
            outErr =
                "Trace mismatch at record " + std::to_string(i) + "\n  ref=" + refLines[i] + "\n  got=" + gotLines[i];
            return false;
        }
    }
    if (refLines.size() != gotLines.size()) {
        outErr =
            "Trace count mismatch ref=" + std::to_string(refLines.size()) + " got=" + std::to_string(gotLines.size());
        return false;
    }
    return true;
}

struct ExecLedger {
    std::size_t uniqueProgramsAdmitted = 0;
    int dedupRejected = 0;
    int refillAttempts = 0;
    std::size_t expectedRuntimeExceptions = 0;
    std::array<std::size_t, 4> baseExecutions{};
    std::size_t metamorphicM0Executions = 0;
    std::size_t metamorphicJitExecutions = 0;
    std::size_t totalMeasuredExecutions = 0;
    std::size_t parityComparisons = 0;
    std::size_t traceRecordsSerialized = 0;
    std::size_t traceRecordsCompared = 0;
};

enum class ExecKind { Base, MetaM0, MetaJit };

RunOutcome RunMeasuredCase(ExecLedger& ledger, const FuzzCase& fc, JitMode mode, ExecKind kind,
                           BackendVariant bv = BackendVariant::Legacy) {
    const RunOutcome r = ExecuteCase(fc, mode, bv);
    ++ledger.totalMeasuredExecutions;
    if (kind == ExecKind::Base) {
        ++ledger.baseExecutions[static_cast<int>(mode)];
        if (fc.expectException && r.status == ExecutionStatus::Exception) {
            ++ledger.expectedRuntimeExceptions;
        }
    } else if (kind == ExecKind::MetaM0) {
        ++ledger.metamorphicM0Executions;
    } else {
        ++ledger.metamorphicJitExecutions;
    }
    return r;
}

void DumpFailure(const std::string& dumpDir, const FuzzCase& fc, JitMode mode, const RunOutcome& ref,
                 const RunOutcome& got, const std::string& reason) {
    if (dumpDir.empty()) {
        return;
    }
    std::filesystem::create_directories(dumpDir);
    std::ofstream out(std::filesystem::path(dumpDir) / (fc.name + "_t" + std::to_string(fc.transform) + "_m" +
                                                        std::to_string(static_cast<int>(mode)) + ".txt"));
    out << "rev=" << kGeneratorRevision << "\ncase=" << fc.name << "\nfamily=" << fc.family
        << "\nsubcase=" << fc.subcase << "\ntransform=" << fc.transform << "\nseed=" << fc.seed
        << "\nmode=" << static_cast<int>(mode) << "\nreason=" << reason
        << "\nref_line=" << SerializeTraceLine(fc, JitMode::Off, ref)
        << "\ngot_line=" << SerializeTraceLine(fc, mode, got) << "\n---SOURCE---\n"
        << fc.source;
}

void VerifyParity(ExecLedger& ledger, const FuzzCase& fc, JitMode mode, const RunOutcome& ref, const RunOutcome& got,
                  const std::string& dumpDir, bool checkLineMapping = true) {
    ++ledger.parityComparisons;
    std::string reason;
    if (!CheckParityInternal(fc, ref, got, reason, checkLineMapping)) {
        DumpFailure(dumpDir, fc, mode, ref, got, reason);
        Require(false, fc.name + " transform=" + std::to_string(fc.transform) +
                           " mode=" + std::to_string(static_cast<int>(mode)) + ": " + reason);
    }
}

std::string SerializeContractJson(const ExpectedPathContract& c) {
    std::ostringstream os;
    os << "{\"pathContract\":\"" << PathContractName(c.kind) << "\",\"fallbackPolicy\":\""
       << FallbackPolicyName(c.fallbackPolicy) << "\",\"allowDemotion\":" << (c.allowDemotion ? "true" : "false")
       << ",\"expectedBailSites\":[";
    for (std::size_t i = 0; i < c.expectedBailSites.size(); ++i) {
        if (i > 0) {
            os << ",";
        }
        const auto& b = c.expectedBailSites[i];
        os << "{\"siteId\":" << b.siteId << ",\"opcode\":" << b.opcode << ",\"reason\":\""
           << FallbackReasonName(b.reason) << "\",\"required\":" << (b.requiredOnTakenPath ? "true" : "false") << "}";
    }
    os << "],\"expectedSpecSites\":[";
    for (std::size_t i = 0; i < c.expectedSpecSites.size(); ++i) {
        if (i > 0) {
            os << ",";
        }
        os << c.expectedSpecSites[i];
    }
    os << "]}";
    return os.str();
}

std::string SerializePathEvidenceLine(const FuzzCase& fc, JitMode mode, const RunOutcome& r) {
    std::ostringstream os;
    os << "{\"caseIndex\":" << fc.caseIndex << ",\"family\":" << fc.family << ",\"subcase\":" << fc.subcase
       << ",\"transform\":" << fc.transform << ",\"mode\":\"m" << static_cast<int>(mode)
       << "\",\"liveGeneration\":" << r.path.liveGeneration << ",\"activeTier\":" << r.path.activeTier
       << ",\"expected\":" << SerializeContractJson(r.expectedContract)
       << ",\"observed\":{\"t1\":" << r.path.tier1Entries << ",\"t2live\":" << r.path.tier2LiveGenEntries
       << ",\"t2stale\":" << r.path.tier2StaleGenEntries << ",\"demotions\":" << r.path.demotions << ",\"bails\":[";
    for (std::size_t i = 0; i < r.path.bailEvents.size(); ++i) {
        if (i > 0) {
            os << ",";
        }
        const auto& ev = r.path.bailEvents[i];
        os << "{\"siteId\":" << ev.siteId << ",\"opcode\":" << ev.opcode << ",\"reason\":\""
           << FallbackReasonName(ev.reason) << "\"}";
    }
    os << "],\"specHits\":[";
    for (std::size_t i = 0; i < r.path.specHitEvents.size(); ++i) {
        if (i > 0) {
            os << ",";
        }
        os << "{\"siteId\":" << r.path.specHitEvents[i].siteId << ",\"opcode\":" << r.path.specHitEvents[i].opcode
           << "}";
    }
    os << "],\"specMisses\":[";
    for (std::size_t i = 0; i < r.path.specMissEvents.size(); ++i) {
        if (i > 0) {
            os << ",";
        }
        os << "{\"siteId\":" << r.path.specMissEvents[i].siteId << ",\"opcode\":" << r.path.specMissEvents[i].opcode
           << "}";
    }
    os << "]}}";
    return os.str();
}

void WriteManifest(const std::string& path, std::uint32_t seed, const std::vector<FuzzCase>& corpus,
                   const std::string& corpusDigest, const std::vector<std::array<ExpectedPathContract, 4>>& contracts) {
    std::ofstream out(path, std::ios::trunc);
    Require(out.is_open(), "Cannot open --export-manifest: " + path);
    out << "{\"type\":\"header\",\"schema\":\"s18.8-manifest-v2\",\"rev\":\"" << kGeneratorRevision
        << "\",\"seed\":" << seed << ",\"count\":" << corpus.size() << ",\"corpusDigest\":\"" << corpusDigest
        << "\"}\n";
    for (std::size_t idx = 0; idx < corpus.size(); ++idx) {
        const auto& fc = corpus[idx];
        out << "{\"type\":\"case\",\"caseIndex\":" << fc.caseIndex << ",\"family\":" << fc.family
            << ",\"subcase\":" << fc.subcase << ",\"canonicalId\":\"" << fc.canonicalId << "\",\"inputDigest\":\""
            << fc.inputDigest << "\",\"eventSeqDigest\":\"" << fc.eventSeqDigest
            << "\",\"eventSeq\":{\"warmupCalls\":" << fc.warmupCalls
            << ",\"exerciseReload\":" << (fc.exerciseReload ? "true" : "false")
            << ",\"exerciseFailedReload\":" << (fc.exerciseFailedReload ? "true" : "false")
            << ",\"prePromotionOnly\":" << (fc.prePromotionOnly ? "true" : "false") << "},\"expectedContracts\":{";
        bool firstC = true;
        for (int mi = 0; mi < 4; ++mi) {
            if (!contracts[idx][mi].populated) {
                continue;
            }
            if (!firstC) {
                out << ",";
            }
            firstC = false;
            out << "\"m" << mi << "\":" << SerializeContractJson(contracts[idx][mi]);
        }
        out << "},\"argN\":" << fc.argN << ",\"argF\":" << fc.argF << ",\"argFBits\":" << FloatBits(fc.argF)
            << ",\"warmupArgN\":" << fc.warmupArgN << ",\"expectException\":" << (fc.expectException ? "true" : "false")
            << ",\"expectedExcCategory\":\"" << ExcCategoryName(fc.expectedExcCategory)
            << "\",\"expectedExcLine\":" << fc.expectedExcLine
            << ",\"prePromotionOnly\":" << (fc.prePromotionOnly ? "true" : "false") << ",\"source\":\""
            << JsonEscape(fc.source) << "\"}\n";
    }
    out.flush();
    Require(out.good(), "Failed flushing manifest: " + path);
}

void RunSelfTest() {
    {
        ResetHostTracking();
        asIScriptEngine* eng = asCreateScriptEngine(ANGELSCRIPT_VERSION);
        RegisterTrackedObjType(*eng);
        TrackedObj* leakedProbe = TrackedObjFactory(99);
        OwnershipSnapshot badOw;
        badOw.gcInstrumented = true;
        badOw.liveTrackedObjs = g_liveTrackedObjs;
        badOw.shutdownRemainingRefs = 0;
        std::string owErr;
        Require(!CheckOwnership(badOw, owErr), "Self-test retained handle probe must fail ownership detector");
        leakedProbe->Release();
        Require(eng->ShutDownAndRelease() == 0 && g_liveTrackedObjs == 0, "Self-test cleanup failed");
    }
    {
        FuzzCase fc;
        fc.expectException = true;
        fc.expectedStatus = ExecutionStatus::Exception;
        fc.expectedExcCategory = ExcCategory::IndexOutOfBounds;
        fc.expectedExcLine = 5;
        RunOutcome ref;
        ref.status = ExecutionStatus::Exception;
        ref.excCategory = ExcCategory::DivideByZero;
        ref.excLine = 5;
        ref.ownership.gcInstrumented = true;
        ref.ownership.shutdownRemainingRefs = 0;
        std::string reason;
        Require(!CheckParityInternal(fc, ref, ref, reason, true), "Self-test wrong exc category must fail");
        ref.excCategory = ExcCategory::IndexOutOfBounds;
        ref.excLine = 99;
        Require(!CheckParityInternal(fc, ref, ref, reason, true), "Self-test wrong exc line must fail");
    }
    {
        FuzzCase fc;
        RunOutcome ref;
        ref.retI32 = 42;
        ref.globalState = 42;
        ref.trace.push_back(TraceRecord{1, 1, 10, 20, 0});
        ref.ownership.gcInstrumented = true;
        ref.ownership.shutdownRemainingRefs = 0;
        RunOutcome mut = ref;
        mut.trace[0].val = 19;
        std::string reason;
        Require(!CheckParityInternal(fc, ref, mut, reason, true), "Self-test missing write must fail");
    }
    // F1 structural canonicalization negative & positive controls
    {
        const std::string base =
            "int g_state = 0; int Entry(int n, float f) { int x = n + 1; int y = x * 2; return x + y; }";
        const std::string renamed =
            "int g_state = 0; int rm_Entry(int a, float b) { int p = a + 1; int q = p * 2; return p + q; }";
        const std::string dead = "int g_state = 0; int unused_z = 99; int deadFn(int k) { return k + 7; }\n"
                                 "int Entry(int n, float f) { int x = n + 1; int y = x * 2; return x + y; }";
        const std::string lit =
            "int g_state = 0; int Entry(int n, float f) { int x = n + 42; int y = x * 9; return x + y; }";
        const std::string opDiff =
            "int g_state = 0; int Entry(int n, float f) { int x = n - 1; int y = x * 2; return x + y; }";
        const std::string aliasXY = "int Entry(int n, float f) { int x = n; int y = n; return x + y; }";
        const std::string aliasXX = "int Entry(int n, float f) { int x = n; int y = n; return x + x; }";
        const std::string typeDiff = "float Entry(int n, float f) { float x = n + 1; float y = x * 2; return x + y; }";
        const std::string hBase = Sha256Hex(CanonicalizeSource(base));
        Require(hBase == Sha256Hex(CanonicalizeSource(renamed)), "F1 renamed copy must deduplicate");
        Require(hBase == Sha256Hex(CanonicalizeSource(dead)), "F1 dead declaration must deduplicate");
        Require(hBase == Sha256Hex(CanonicalizeSource(lit)), "F1 literal sweep must deduplicate");
        Require(hBase != Sha256Hex(CanonicalizeSource(opDiff)), "F1 operator difference must stay distinct");
        Require(Sha256Hex(CanonicalizeSource(aliasXY)) != Sha256Hex(CanonicalizeSource(aliasXX)),
                "F1 variable identity x+y vs x+x must stay distinct");
        Require(hBase != Sha256Hex(CanonicalizeSource(typeDiff)), "F1 type difference must stay distinct");
        const std::string bangA = "int Entry(int n, float f) { bool b = n > 0; return (!b) ? 1 : 2; }";
        const std::string bangB = "int Entry(int n, float f) { bool b = n > 0; return (b) ? 1 : 2; }";
        Require(Sha256Hex(CanonicalizeSource(bangA)) != Sha256Hex(CanonicalizeSource(bangB)),
                "F1 unary ! must stay distinct");
        const std::string hScopeA = "int H0(int x) { return x + 1; } int Entry(int n, float f) { return H0(n); }";
        const std::string hScopeB = "int H0(int n) { return n + 1; } int Entry(int n, float f) { return H0(n); }";
        Require(Sha256Hex(CanonicalizeSource(hScopeA)) == Sha256Hex(CanonicalizeSource(hScopeB)),
                "F1 helper parameter rename must deduplicate");
        const std::string memA = "class Obj { int A() { return 1; } int B() { return 2; } }\n"
                                 "int Entry(int n, float f) { Obj c; return c.A(); }";
        const std::string memB = "class Obj { int A() { return 1; } int B() { return 2; } }\n"
                                 "int Entry(int n, float f) { Obj c; return c.B(); }";
        Require(Sha256Hex(CanonicalizeSource(memA)) != Sha256Hex(CanonicalizeSource(memB)),
                "F1 distinct member calls c.A() vs c.B() must stay distinct");
    }
    // F2 execution observer negative controls (bypassed target, stale gen, warmup-only)
    {
        std::string err;
        ObservedPath bypassed;
        bypassed.observed = true;
        bypassed.activeTier = 2;
        bypassed.liveGeneration = 1;
        bypassed.otherFuncTier2Entries = 1;
        Require(!CheckPathContract(PathContractKind::Tier2Required, bypassed, err),
                "F2 bypassed target control must fail");
        ObservedPath stale;
        stale.observed = true;
        stale.activeTier = 2;
        stale.liveGeneration = 2;
        stale.tier2Entries = 1;
        stale.tier2StaleGenEntries = 1;
        Require(!CheckPathContract(PathContractKind::Tier2Required, stale, err),
                "F2 stale generation control must fail");
        ObservedPath warmupOnly;
        warmupOnly.observed = true;
        warmupOnly.activeTier = 2;
        warmupOnly.liveGeneration = 1;
        Require(!CheckPathContract(PathContractKind::Tier2Required, warmupOnly, err),
                "F2 warmup-only control must fail");
        // Missing required fallback
        ExpectedPathContract reqBail;
        reqBail.populated = true;
        reqBail.kind = PathContractKind::Tier2Required;
        reqBail.fallbackPolicy = FallbackPolicy::Required;
        reqBail.expectedBailSites.push_back(BailSiteExpectation{12u, static_cast<std::uint16_t>(asBC_uTOf),
                                                                jit::JitFallbackReason::RareOpcodeVmBail, true});
        ObservedPath noBail;
        noBail.observed = true;
        noBail.activeTier = 2;
        noBail.liveGeneration = 1;
        noBail.tier2Entries = 1;
        noBail.tier2LiveGenEntries = 1;
        Require(!CheckPathContract(reqBail, noBail, err), "F2 missing required fallback must fail");
        // Unexpected fallback under FORBIDDEN
        ExpectedPathContract forbidBail;
        forbidBail.populated = true;
        forbidBail.kind = PathContractKind::Tier2Required;
        forbidBail.fallbackPolicy = FallbackPolicy::Forbidden;
        ObservedPath hasBail = noBail;
        hasBail.fallbackBails = 1;
        hasBail.bailEvents.push_back(
            ObservedBailEvent{12u, static_cast<std::uint16_t>(asBC_uTOf), jit::JitFallbackReason::RareOpcodeVmBail});
        Require(!CheckPathContract(forbidBail, hasBail, err), "F2 unexpected fallback under FORBIDDEN must fail");
        // Wrong siteId fallback
        ObservedPath wrongSiteBail = noBail;
        wrongSiteBail.fallbackBails = 1;
        wrongSiteBail.bailEvents.push_back(
            ObservedBailEvent{99u, static_cast<std::uint16_t>(asBC_uTOf), jit::JitFallbackReason::RareOpcodeVmBail});
        Require(!CheckPathContract(reqBail, wrongSiteBail, err), "F2 wrong siteId fallback must fail");
        // Wrong opcode or reason fallback
        ObservedPath wrongOpBail = noBail;
        wrongOpBail.fallbackBails = 1;
        wrongOpBail.bailEvents.push_back(
            ObservedBailEvent{12u, static_cast<std::uint16_t>(asBC_ALLOC), jit::JitFallbackReason::RareOpcodeVmBail});
        Require(!CheckPathContract(reqBail, wrongOpBail, err), "F2 wrong opcode fallback must fail");
        ObservedPath wrongReasonBail = noBail;
        wrongReasonBail.fallbackBails = 1;
        wrongReasonBail.bailEvents.push_back(ObservedBailEvent{12u, static_cast<std::uint16_t>(asBC_uTOf),
                                                               jit::JitFallbackReason::SpeculativeGuardColdBail});
        Require(!CheckPathContract(reqBail, wrongReasonBail, err), "F2 wrong reason fallback must fail");
        // Valid required fallback passes
        Require(CheckPathContract(reqBail, hasBail, err), "F2 exact matching required fallback must pass");
        // Wrong siteId SpeculativeHit
        ExpectedPathContract specExp;
        specExp.populated = true;
        specExp.kind = PathContractKind::Tier2SpecHit;
        specExp.fallbackPolicy = FallbackPolicy::Forbidden;
        specExp.expectedSpecSites.push_back(24u);
        ObservedPath wrongSpec = noBail;
        wrongSpec.specHits = 1;
        wrongSpec.specHitEvents.push_back(ObservedSpecEvent{77u, static_cast<std::uint16_t>(asBC_CALLINTF)});
        Require(!CheckPathContract(specExp, wrongSpec, err), "F2 SpeculativeHit from wrong siteId must fail");
        // Unexpected adaptive demotion on stable case
        ObservedPath demoted = noBail;
        demoted.demotions = 1;
        Require(!CheckPathContract(forbidBail, demoted, err), "F2 unexpected adaptive demotion must fail");
    }
    // F4 strict trace comparison negative controls + valid OFF/ON match
    {
        const auto tmp = std::filesystem::temp_directory_path() / "hl_s188_trace_selftest";
        std::filesystem::create_directories(tmp);
        const std::string expHdr = MakeTraceHeader(123u, 2, "all", "abcd1234", "OFF");
        const std::string okOnHdr = MakeTraceHeader(123u, 2, "all", "abcd1234", "ON");
        const std::string badCorpusHdr = MakeTraceHeader(123u, 2, "all", "deadbeef", "OFF");
        const std::string badSchemaHdr =
            "#HL_FUZZ_TRACE|schema=1|rev=s18.8-v3|seed=123|count=2|mode=all|scope=base|corpus=abcd1234|build=OFF";
        const std::string badModeHdr = MakeTraceHeader(123u, 2, "m0", "abcd1234", "OFF");
        const std::string r0 = "s18.8-v3|123|0|0|0|0|m0|st=0|ec=0|el=-1|ri=1|rf=0|gs=1|tr=|arr=|dtor=";
        const std::string r1 = "s18.8-v3|123|1|1|0|0|m0|st=0|ec=0|el=-1|ri=2|rf=0|gs=2|tr=|arr=|dtor=";
        auto writeFile = [&](const std::string& nm, const std::string& body) -> std::string {
            const auto p = tmp / nm;
            std::ofstream f(p, std::ios::binary | std::ios::trunc);
            f << body;
            return p.string();
        };
        std::vector<std::string> loaded;
        std::string err;
        Require(!ValidateAndLoadTraceFile((tmp / "missing.txt").string(), expHdr, loaded, err),
                "F4 missing trace must fail");
        Require(!ValidateAndLoadTraceFile(writeFile("empty.txt", ""), expHdr, loaded, err), "F4 empty trace must fail");
        Require(!ValidateAndLoadTraceFile(writeFile("ws.txt", "   \n\t\n"), expHdr, loaded, err),
                "F4 whitespace trace must fail");
        Require(!ValidateAndLoadTraceFile(writeFile("badhdr.txt", "GARBAGE\n" + r0 + "\n"), expHdr, loaded, err),
                "F4 bad header must fail");
        Require(
            !ValidateAndLoadTraceFile(writeFile("badschema.txt", badSchemaHdr + "\n" + r0 + "\n"), expHdr, loaded, err),
            "F4 wrong schema must fail");
        Require(
            !ValidateAndLoadTraceFile(writeFile("badcorpus.txt", badCorpusHdr + "\n" + r0 + "\n"), expHdr, loaded, err),
            "F4 wrong corpus digest must fail");
        Require(!ValidateAndLoadTraceFile(writeFile("badmode.txt", badModeHdr + "\n" + r0 + "\n"), expHdr, loaded, err),
                "F4 wrong mode must fail");
        Require(!ValidateAndLoadTraceFile(writeFile("malformed.txt", expHdr + "\nbad_line\n"), expHdr, loaded, err),
                "F4 malformed line must fail");
        Require(
            !ValidateAndLoadTraceFile(writeFile("dup.txt", expHdr + "\n" + r0 + "\n" + r0 + "\n"), expHdr, loaded, err),
            "F4 duplicate record must fail");
        Require(ValidateAndLoadTraceFile(writeFile("ok_on.txt", okOnHdr + "\n" + r0 + "\n" + r1 + "\n"), expHdr, loaded,
                                         err),
                "F4 valid OFF/ON matching header must pass");
        const std::vector<std::string> expSeq = {r0, r1};
        Require(CompareSerializedTraces(expSeq, loaded, err), "F4 valid trace pair must match");
        Require(!CompareSerializedTraces({r1, r0}, loaded, err), "F4 reordered trace must fail");
        Require(!CompareSerializedTraces({r0}, loaded, err), "F4 extra trailing record must fail");
        Require(!CompareSerializedTraces({r0, r1, r0}, loaded, err), "F4 truncated trace must fail");
        std::filesystem::remove_all(tmp);
    }
    // Stage 19A self-tests: ThinGuardedBail, signed-zero/subnormal, DivideOverflow, and manifest digest.
    {
        Require(std::string(FallbackReasonName(jit::JitFallbackReason::ThinGuardedBail)) == "ThinGuardedBail",
                "s19a ThinGuardedBail name mismatch");
        std::string err;
        ObservedPath baseObs;
        baseObs.observed = true;
        baseObs.activeTier = 2;
        baseObs.liveGeneration = 1;
        baseObs.tier2Entries = 1;
        baseObs.tier2LiveGenEntries = 1;
        ExpectedPathContract forbidThin;
        forbidThin.populated = true;
        forbidThin.kind = PathContractKind::Tier2Required;
        forbidThin.fallbackPolicy = FallbackPolicy::Forbidden;
        ObservedPath withThinBail = baseObs;
        withThinBail.fallbackBails = 1;
        withThinBail.bailEvents.push_back(
            ObservedBailEvent{3u, static_cast<std::uint16_t>(asBC_RET), jit::JitFallbackReason::ThinGuardedBail});
        Require(!CheckPathContract(forbidThin, withThinBail, err),
                "s19a unexpected ThinGuardedBail under FORBIDDEN must fail");
        ExpectedPathContract reqThin = forbidThin;
        reqThin.fallbackPolicy = FallbackPolicy::Required;
        reqThin.expectedBailSites.push_back(BailSiteExpectation{3u, static_cast<std::uint16_t>(asBC_RET),
                                                                jit::JitFallbackReason::ThinGuardedBail, true});
        Require(!CheckPathContract(reqThin, baseObs, err), "s19a missing required ThinGuardedBail must fail");
        Require(CheckPathContract(reqThin, withThinBail, err), "s19a matching required ThinGuardedBail must pass");
    }
    {
        const std::uint32_t posZero = FloatBits(0.0f);
        const std::uint32_t negZero = FloatBits(-0.0f);
        const std::uint32_t subnorm = 1u;
        const std::uint32_t qnan = FloatBits(std::numeric_limits<float>::quiet_NaN());
        Require(!FloatClassEq(posZero, negZero, FloatRule::SignedZeroExact), "s19a -0.0f vs +0.0f must fail");
        Require(!FloatClassEq(subnorm, posZero, FloatRule::ExactBits), "s19a subnormal vs 0.0f must fail");
        Require(FloatClassEq(qnan, qnan, FloatRule::NanCanonical), "s19a NaN vs NaN must pass");
    }
    {
        const ExcCategory cOvf = ClassifyDiagnostic("Overflow in integer division");
        const ExcCategory cDiv0 = ClassifyDiagnostic("Divide by zero");
        const ExcCategory cOob = ClassifyDiagnostic("Index out of bounds");
        Require(cOvf == ExcCategory::DivideOverflow, "s19a DivideOverflow category mismatch");
        Require(cOvf != cDiv0 && cOvf != cOob, "s19a DivideOverflow must stay distinct from Div0/OOB");
    }
    {
        const std::string d1 = Sha256Hex("L0|seed=1|m2|ssa|ok\n");
        const std::string d2 = Sha256Hex("L0|seed=2|m2|ssa|ok\n");
        Require(d1 != d2 && !d1.empty(), "s19a lane digest must depend on inputs");
    }
    std::cout << "[stage18_diff_fuzzer] SELF_TEST PASS (retained_handle, wrong_exc, missing_write, f1_canon, f2_obs, "
                 "f4_trace, s19a_thin_bail, s19a_signed_zero_subnormal, s19a_div_overflow_cat, s19a_ssa_route)\n";
}

void RunWatchdogTimeoutChild(int modeInt) {
    const JitMode mode = (modeInt == 3) ? JitMode::AdaptiveAuto : JitMode::SafeFast;
    FuzzHost host;
    host.budgetMs = 5000;
    host.budgetSteps = 100000ULL;
    asIScriptEngine* engine = asCreateScriptEngine(ANGELSCRIPT_VERSION);
    RegisterStdString(engine);
    ScriptContextPool pool;
    std::string err;
    Require(pool.Attach(*engine, host, BudgetConfig{5000, 100000ULL, 8, 8}, err), "wd pool.Attach");
    ScriptJitManager jit;
    JitOptions opts = ScriptJitManager::MakePreset(mode);
    Require(jit.Attach(*engine, opts, err, nullptr), "wd jit.Attach");
    pool.SetFastJitPolicy(true, true);
    if (mode == JitMode::AdaptiveAuto) {
        pool.SetAdaptiveFaultCallback(&jit, &ScriptJitManager::AdaptiveFaultTrampoline);
    }
    const char* kLoop = "int Spin(int n) { int s = 0; for (int i = 0; i < n; ++i) { s += 1; } return s; }";
    asIScriptModule* mod = engine->GetModule("wd_mod", asGM_ALWAYS_CREATE);
    Require(mod != nullptr && mod->AddScriptSection("wd", kLoop) >= 0 && mod->Build() >= 0, "wd Build failed");
    asIScriptFunction* fn = mod->GetFunctionByName("Spin");
    for (int w = 0; w < 6; ++w) {
        Require(pool.ExecuteFunction(*fn, 1, false, [](asIScriptContext& c) { c.SetArgDWord(0, 64); }).status ==
                    ExecutionStatus::Ok,
                "wd warmup failed");
        jit.NotifyFrameBoundary();
    }
    const ExecutionResult r =
        pool.ExecuteFunction(*fn, 1, false, [](asIScriptContext& c) { c.SetArgDWord(0, 2000000000); });
    Require(r.status == ExecutionStatus::Timeout, "Protected mode failed deterministic step budget timeout");
    pool.DiscardModuleBounded("wd_mod");
    jit.DetachBeforeEngineShutdown();
    pool.EnterShutdownMode();
    pool.DrainAndRelease();
    const int rem = engine->ShutDownAndRelease();
    jit.ResetAfterEngineShutdown();
    pool.ResetAfterEngineShutdown();
    Require(rem == 0, "wd shutdown leaked refs");
}

void RunTimeoutLane(const char* argv0) {
    for (int modeInt : {1, 3}) {
        const std::string flag = "--timeout-child-m" + std::to_string(modeInt);
#ifdef _WIN32
        std::string cmd = std::string("\"") + argv0 + "\" " + flag;
        STARTUPINFOA si{};
        si.cb = sizeof(si);
        PROCESS_INFORMATION pi{};
        std::vector<char> mutableCmd(cmd.begin(), cmd.end());
        mutableCmd.push_back('\0');
        Require(CreateProcessA(nullptr, mutableCmd.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi) != 0,
                "timeout lane CreateProcessA failed");
        const DWORD waitRc = WaitForSingleObject(pi.hProcess, 5000);
        if (waitRc != WAIT_OBJECT_0) {
            TerminateProcess(pi.hProcess, 99);
            CloseHandle(pi.hThread);
            CloseHandle(pi.hProcess);
            Require(false, "External watchdog killed hung protected mode " + std::to_string(modeInt));
        }
        DWORD exitCode = 1;
        GetExitCodeProcess(pi.hProcess, &exitCode);
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
        Require(exitCode == 0, "Timeout child exited nonzero for mode " + std::to_string(modeInt));
#else
        pid_t pid = fork();
        Require(pid >= 0, "timeout lane fork failed");
        if (pid == 0) {
            execl(argv0, argv0, flag.c_str(), static_cast<char*>(nullptr));
            _exit(127);
        }
        int status = 0;
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
        while (true) {
            const pid_t w = waitpid(pid, &status, WNOHANG);
            if (w == pid) {
                break;
            }
            if (std::chrono::steady_clock::now() >= deadline) {
                kill(pid, 9);
                waitpid(pid, &status, 0);
                Require(false, "External watchdog killed hung protected mode " + std::to_string(modeInt));
            }
            usleep(5000);
        }
        Require(WIFEXITED(status) && WEXITSTATUS(status) == 0,
                "Timeout child exited nonzero for mode " + std::to_string(modeInt));
#endif
    }
    std::cout << "[stage18_diff_fuzzer] TIMEOUT_LANE PASS (m1, m3)\n";
}

struct BucketStats {
    int executed = 0;
    int tier1Obs = 0;
    int tier2LiveObs = 0;
    int specHits = 0;
    int specMisses = 0;
    int fallbackBails = 0;
    int demotions = 0;
    int rejected = 0;
};

struct S19aVars {
    float health = 100.0f;
    Vec3Value origin{};
};

struct S19aVarsWrap {
    int refCount = 1;
    S19aVars* rawPtr = nullptr;
    const std::uint64_t* liveEpochPtr = nullptr;
    std::uint64_t cachedEpoch = 1;
    const int* liveFreePtr = nullptr;
    const int* liveSerialPtr = nullptr;
    int cachedSerial = 1;
    const std::uint8_t* isLoadingPtr = nullptr;

    void AddRef() noexcept {
        ++refCount;
    }
    void Release() noexcept {
        if (--refCount == 0) {
            delete this;
        }
    }
    bool IsStale() const noexcept {
        return rawPtr == nullptr || (liveEpochPtr != nullptr && *liveEpochPtr != cachedEpoch) ||
               (liveFreePtr != nullptr && *liveFreePtr != 0) ||
               (liveSerialPtr != nullptr && *liveSerialPtr != cachedSerial) ||
               (isLoadingPtr != nullptr && *isLoadingPtr != 0);
    }
    float GetHealth() const noexcept {
        if (IsStale()) {
            if (asIScriptContext* ctx = asGetActiveContext()) {
                ctx->SetException("stale entvars");
            }
            return 0.0f;
        }
        return rawPtr->health;
    }
    void SetHealth(float v) noexcept {
        if (IsStale()) {
            if (asIScriptContext* ctx = asGetActiveContext()) {
                ctx->SetException("stale entvars");
            }
            return;
        }
        rawPtr->health = v;
    }
    Vec3Value GetOrigin() const noexcept {
        if (IsStale()) {
            if (asIScriptContext* ctx = asGetActiveContext()) {
                ctx->SetException("stale entvars");
            }
            return Vec3Value{};
        }
        return rawPtr->origin;
    }
    void SetOrigin(const Vec3Value& v) noexcept {
        if (IsStale()) {
            if (asIScriptContext* ctx = asGetActiveContext()) {
                ctx->SetException("stale entvars");
            }
            return;
        }
        rawPtr->origin = v;
    }
};

struct S19aReenterState {
    ScriptContextPool* pool = nullptr;
    asIScriptFunction* target = nullptr;
    std::uint64_t* epochPtr = nullptr;
    int depth = 0;
};

S19aReenterState g_s19aReenter{};

float S19aPureNoDestroy(float x) noexcept {
    return x * 0.5f + 1.0f;
}

void S19aThrowScript(int tag) {
    FuzzTrace(900, tag, 0.0f);
    if (asIScriptContext* ctx = asGetActiveContext()) {
        ctx->SetException("Exception: s19a scripted throw");
    }
}

void S19aRecvIF(int a, float b) noexcept {
    FuzzTrace(201, a, b);
}

void S19aRecvFI(float a, int b) noexcept {
    FuzzTrace(202, b, a);
}

int S19aReenter(int n, int flipEpoch) {
    if (g_s19aReenter.pool == nullptr || g_s19aReenter.target == nullptr || g_s19aReenter.depth >= 2) {
        return n + 1;
    }
    if (flipEpoch != 0 && g_s19aReenter.epochPtr != nullptr) {
        ++(*g_s19aReenter.epochPtr);
    }
    ++g_s19aReenter.depth;
    int ret = 0;
    const ExecutionResult rr = g_s19aReenter.pool->ExecuteFunction(
        *g_s19aReenter.target, 1, false, [&](asIScriptContext& c) { c.SetArgDWord(0, static_cast<asDWORD>(n)); },
        [&](asIScriptContext& c) { ret = static_cast<int>(c.GetReturnDWord()); });
    --g_s19aReenter.depth;
    return rr.status == ExecutionStatus::Ok ? ret : -999;
}

struct S19aLaneMode {
    const char* label = "";
    JitMode mode = JitMode::Off;
    BackendVariant bv = BackendVariant::Legacy;
};

struct S19aLaneRecord {
    std::string lane;
    std::string scope = "common";
    std::string modeLabel;
    std::string digest;
    int checks = 0;
    bool hasThinGuarded = false;
    bool usedSsaTier2 = false;
    std::uint32_t thinGuardedBails = 0;
    std::uint32_t specHits = 0;
    std::uint32_t specMisses = 0;
    std::uint32_t demotions = 0;
};

void AttachS19aEnv(asIScriptEngine*& engine, FuzzHost& host, ScriptContextPool& pool, ScriptJitManager& jit,
                   const S19aLaneMode& lm, bool withEntVars, std::uint64_t budgetSteps = 5000000ULL) {
    engine = asCreateScriptEngine(ANGELSCRIPT_VERSION);
    Require(engine != nullptr, "s19a engine create failed");
    Require(engine->RegisterGlobalFunction("void FuzzTrace(int, int, float)", asFUNCTION(FuzzTrace), asCALL_CDECL) >= 0,
            "s19a FuzzTrace");
    Require(engine->RegisterGlobalFunction("void FuzzTraceWrite(int, int, int, float)", asFUNCTION(FuzzTraceWrite),
                                           asCALL_CDECL) >= 0,
            "s19a FuzzTraceWrite");
    Require(engine->RegisterGlobalFunction("float S19aPure(float)", asFUNCTION(S19aPureNoDestroy), asCALL_CDECL) >= 0,
            "s19a S19aPure");
    Require(engine->RegisterGlobalFunction("void S19aThrow(int)", asFUNCTION(S19aThrowScript), asCALL_CDECL) >= 0,
            "s19a S19aThrow");
    Require(engine->RegisterGlobalFunction("void S19aRecvIF(int, float)", asFUNCTION(S19aRecvIF), asCALL_CDECL) >= 0,
            "s19a S19aRecvIF");
    Require(engine->RegisterGlobalFunction("void S19aRecvFI(float, int)", asFUNCTION(S19aRecvFI), asCALL_CDECL) >= 0,
            "s19a S19aRecvFI");
    Require(engine->RegisterGlobalFunction("int S19aReenter(int, int)", asFUNCTION(S19aReenter), asCALL_CDECL) >= 0,
            "s19a S19aReenter");
    RegisterStdString(engine);
    RegisterScriptArray(engine, true);
    RegisterScriptWeakRef(engine);
    RegisterTrackedObjType(*engine);
    Require(engine->RegisterGlobalFunction("void FuzzMutateArray(array<int>@, int)", asFUNCTION(FuzzMutateArray),
                                           asCALL_CDECL) >= 0,
            "s19a FuzzMutateArray");
    std::string err;
    Require(RegisterVectorAndMath(*engine, err) >= 0, "s19a RegisterVectorAndMath");
    if (withEntVars) {
        Require(engine->RegisterObjectType("S19aVars", 0, asOBJ_REF) >= 0, "s19a S19aVars");
        Require(engine->RegisterObjectBehaviour("S19aVars", asBEHAVE_ADDREF, "void f()", asMETHOD(S19aVarsWrap, AddRef),
                                                asCALL_THISCALL) >= 0,
                "s19a addref");
        Require(engine->RegisterObjectBehaviour("S19aVars", asBEHAVE_RELEASE, "void f()",
                                                asMETHOD(S19aVarsWrap, Release), asCALL_THISCALL) >= 0,
                "s19a release");
        Require(engine->RegisterObjectMethod("S19aVars", "float get_health() const property",
                                             asMETHOD(S19aVarsWrap, GetHealth), asCALL_THISCALL) >= 0,
                "s19a gh");
        Require(engine->RegisterObjectMethod("S19aVars", "void set_health(float) property",
                                             asMETHOD(S19aVarsWrap, SetHealth), asCALL_THISCALL) >= 0,
                "s19a sh");
        Require(engine->RegisterObjectMethod("S19aVars", "Vector get_origin() const property",
                                             asMETHOD(S19aVarsWrap, GetOrigin), asCALL_THISCALL) >= 0,
                "s19a go");
        Require(engine->RegisterObjectMethod("S19aVars", "void set_origin(const Vector &in) property",
                                             asMETHOD(S19aVarsWrap, SetOrigin), asCALL_THISCALL) >= 0,
                "s19a so");
    }

    host.budgetMs = 500;
    host.budgetSteps = budgetSteps;
    Require(pool.Attach(*engine, host, BudgetConfig{500, budgetSteps, 16, 16}, err), "s19a pool.Attach");

    JitIntrinsicDescriptors desc;
    FillVec3JitDescriptors(desc.vec3, desc.podCtors);
    FillMathJitDescriptors(desc.mathIntrinsics);
    desc.directNativeNoThrow = false;
    desc.nativeEffectDecls.push_back({"float S19aPure(float)", jit::NativeEffectFlags::kThinCallSafe |
                                                                   jit::NativeEffectFlags::kNoMemoryWrites |
                                                                   jit::NativeEffectFlags::kNoEntityDestroy});
    desc.nativeEffectDecls.push_back({"void S19aRecvIF(int, float)", jit::NativeEffectFlags::kThinCallSafe |
                                                                         jit::NativeEffectFlags::kNoEntityDestroy});
    desc.nativeEffectDecls.push_back({"void S19aRecvFI(float, int)", jit::NativeEffectFlags::kThinCallSafe |
                                                                         jit::NativeEffectFlags::kNoEntityDestroy});
    if (withEntVars) {
        desc.entVars.typeName = "S19aVars";
        desc.entVars.unchecked = false;
        desc.entVars.inlineRefcount = true;
        desc.entVars.rawPtrOffset = offsetof(S19aVarsWrap, rawPtr);
        desc.entVars.liveEpochPtrOffset = offsetof(S19aVarsWrap, liveEpochPtr);
        desc.entVars.cachedEpochOffset = offsetof(S19aVarsWrap, cachedEpoch);
        desc.entVars.liveFreePtrOffset = offsetof(S19aVarsWrap, liveFreePtr);
        desc.entVars.liveSerialPtrOffset = offsetof(S19aVarsWrap, liveSerialPtr);
        desc.entVars.cachedSerialOffset = offsetof(S19aVarsWrap, cachedSerial);
        desc.entVars.isLoadingPtrOffset = offsetof(S19aVarsWrap, isLoadingPtr);
        desc.entVars.refCountOffset = offsetof(S19aVarsWrap, refCount);
        desc.entVars.fields = {
            {"get_health", jit::EntVarsFieldKind::FloatGet, offsetof(S19aVars, health)},
            {"set_health", jit::EntVarsFieldKind::FloatSet, offsetof(S19aVars, health)},
            {"get_origin", jit::EntVarsFieldKind::VecGet, offsetof(S19aVars, origin)},
            {"set_origin", jit::EntVarsFieldKind::VecSet, offsetof(S19aVars, origin)},
        };
    }

    JitOptions opts = ScriptJitManager::MakePreset(lm.mode);
    opts.entVarsUnchecked = false;
    opts.ignoreSuspend = false;
    opts.backedgeSuspendPoll = true;
    if (withEntVars && (lm.mode == JitMode::MaxPerf || lm.mode == JitMode::AdaptiveAuto)) {
        opts.enableThinEntry = true;
    }
    ApplyBackendVariant(opts, lm.mode, lm.bv);
    Require(jit.Attach(*engine, opts, err, &desc), "s19a jit.Attach");
    pool.SetFastJitPolicy(jit.IsAttached() && lm.mode != JitMode::Off,
                          lm.mode == JitMode::SafeFast || lm.mode == JitMode::AdaptiveAuto);
    if (lm.mode == JitMode::AdaptiveAuto) {
        pool.SetAdaptiveFaultCallback(&jit, &ScriptJitManager::AdaptiveFaultTrampoline);
    }
}

void ShutdownS19aEnv(asIScriptEngine* engine, ScriptContextPool& pool, ScriptJitManager& jit, const char* modName) {
    g_s19aReenter = S19aReenterState{};
    if (modName != nullptr) {
        pool.DiscardModuleBounded(modName);
        pool.RunBoundedGC(4);
    }
    Require(g_liveTrackedObjs == 0, "s19a leaked TrackedObj");
    jit.DetachBeforeEngineShutdown();
    pool.EnterShutdownMode();
    pool.DrainAndRelease();
    const PoolStats ps = pool.GetStats();
    Require(ps.activeContexts == 0 && ps.totalCreated == ps.totalDestroyed, "s19a pool context leak");
    const int rem = engine->ShutDownAndRelease();
    jit.ResetAfterEngineShutdown();
    pool.ResetAfterEngineShutdown();
    Require(rem == 0, "s19a engine ShutDownAndRelease leaked refs");
}

void RecordS19aObs(const std::vector<jit::JitExecEvent>& events, const jit::FunctionJitStateSnapshot& snap,
                   S19aLaneRecord& rec) {
    rec.hasThinGuarded = rec.hasThinGuarded || snap.hasThinGuarded;
    rec.usedSsaTier2 = rec.usedSsaTier2 || snap.usedSsaTier2;
    for (const auto& ev : events) {
        if (ev.kind == jit::JitExecEventKind::FallbackBail && ev.reason == jit::JitFallbackReason::ThinGuardedBail) {
            ++rec.thinGuardedBails;
        } else if (ev.kind == jit::JitExecEventKind::SpeculativeHit) {
            ++rec.specHits;
        } else if (ev.kind == jit::JitExecEventKind::SpeculativeMiss) {
            ++rec.specMisses;
        } else if (ev.kind == jit::JitExecEventKind::Demotion) {
            ++rec.demotions;
        }
    }
}

std::string RunS19aTraceDigest(const std::string& lane, const std::string& body) {
    return Sha256Hex(lane + "|" + body);
}

std::string AppendTraceDigest(std::ostringstream& os, const std::string& tag, ExecutionStatus st, std::int32_t ri,
                              std::uint32_t rf) {
    os << tag << ":" << static_cast<int>(st) << ":" << ri << ":" << rf << ":" << g_activeTrace.size() << ";";
    for (const auto& tr : g_activeTrace) {
        os << tr.tag << "," << tr.val << "," << tr.fbits << ".";
    }
    return os.str();
}

void CheckS19aLaneDigest(const std::string& lane, const std::string& ref, const std::string& got,
                         const std::string& modeLabel) {
    if (ref != got) {
        Require(false, "s19a lane " + lane + " mismatch in mode " + modeLabel + "\n  ref=" + ref.substr(0, 200) +
                           "\n  got=" + got.substr(0, 200));
    }
}

std::string EvalS19aL0(const S19aLaneMode& lm, std::uint32_t seed, S19aLaneRecord& rec) {
    static const char* kSrc = R"as(
class L0Ent {
    S19aVars@ pev;
    float accum;
    int ammo;
    L0Ent(S19aVars@ p, int a) { @pev = p; accum = 0.0f; ammo = a; }
    void Think() {
        if (pev is null) return;
        Vector o = pev.origin;
        Vector v = o * 0.5f + Vector(1.0f, 2.0f, 3.0f);
        pev.origin = v;
        pev.health = S19aPure(pev.health) + 1.0f;
        if (ammo > 0) accum += v.Length() * 0.01f;
    }
    void ThinkNoCall() {
        if (pev is null) return;
        Vector o = pev.origin;
        pev.origin = o * 0.5f + Vector(1.0f, 2.0f, 3.0f);
        pev.health = S19aPure(pev.health) + 1.0f;
    }
    void ParamSlotReuse(int flag) {
        bool isNull = (pev is null);
        if (flag != 0) flag = flag + 1;
        if (flag == 0) return;
        if (isNull && flag < 0) return;
        pev.health = 2.0f;
    }
    void BranchOverwrite(int cond) {
        if (cond != 0) { if (pev is null) return; }
        pev.health = 3.0f;
    }
    void MutateBeforeDeref() {
        accum += 1.0f;
        pev.health = 4.0f;
    }
}
)as";
    (void)seed;
    ResetHostTracking();
    FuzzHost host;
    asIScriptEngine* engine = nullptr;
    ScriptContextPool pool;
    ScriptJitManager jit;
    AttachS19aEnv(engine, host, pool, jit, lm, true);
    asIScriptModule* mod = engine->GetModule("l0", asGM_ALWAYS_CREATE);
    Require(mod->AddScriptSection("l0.as", kSrc) >= 0 && mod->Build() >= 0, "l0 build");
    asITypeInfo* ti = mod->GetTypeInfoByName("L0Ent");
    auto* fac = ti->GetFactoryByDecl("L0Ent@ L0Ent(S19aVars@, int)");
    auto* fnThink = ti->GetMethodByDecl("void Think()", false);
    auto* fnThinkNc = ti->GetMethodByDecl("void ThinkNoCall()", false);
    auto* fnParam = ti->GetMethodByDecl("void ParamSlotReuse(int)", false);
    auto* fnBranch = ti->GetMethodByDecl("void BranchOverwrite(int)", false);
    auto* fnMut = ti->GetMethodByDecl("void MutateBeforeDeref()", false);
    Require(fac && fnThink && fnThinkNc && fnParam && fnBranch && fnMut, "l0 decls");

    auto spawn = [&](S19aVarsWrap* w, int ammo) -> asIScriptObject* {
        asIScriptObject* obj = nullptr;
        const auto rr = pool.ExecuteFunction(
            *fac, 1, false,
            [&](asIScriptContext& c) {
                c.SetArgObject(0, w);
                c.SetArgDWord(1, static_cast<asDWORD>(ammo));
            },
            [&](asIScriptContext& c) {
                auto* o = static_cast<asIScriptObject*>(c.GetReturnObject());
                if (o != nullptr) {
                    o->AddRef();
                }
                obj = o;
            });
        Require(rr.status == ExecutionStatus::Ok && obj != nullptr, "l0 spawn");
        return obj;
    };

    std::uint64_t liveEpoch = 1;
    int liveFree = 0;
    int liveSerial = 1;
    std::uint8_t isLoading = 0;
    S19aVars vars{50.0f, Vec3Value{2.0f, 4.0f, 6.0f}};
    auto* wrap = new S19aVarsWrap();
    wrap->rawPtr = &vars;
    wrap->liveEpochPtr = &liveEpoch;
    wrap->cachedEpoch = 1;
    wrap->liveFreePtr = &liveFree;
    wrap->liveSerialPtr = &liveSerial;
    wrap->cachedSerial = 1;
    wrap->isLoadingPtr = &isLoading;

    asIScriptObject* entLive = spawn(wrap, 3);
    asIScriptObject* entNull = spawn(nullptr, 3);
    for (int w = 0; w < 24; ++w) {
        jit.NotifyFrameBoundary();
        (void)pool.ExecuteVoidNoArgFast(*fnThink, entLive, 1);
        (void)pool.ExecuteVoidNoArgFast(*fnThinkNc, entLive, 1);
        const jit::FastJitArg oneArg[1] = {jit::FastJitArg::MakeI32(1)};
        (void)pool.ExecuteFastCall(*fnParam, entLive, 1, oneArg, 1, nullptr,
                                   [&](asIScriptContext& c) { c.SetArgDWord(0, 1); });
        (void)pool.ExecuteFastCall(*fnBranch, entLive, 1, oneArg, 1, nullptr,
                                   [&](asIScriptContext& c) { c.SetArgDWord(0, 1); });
        (void)pool.ExecuteVoidNoArgFast(*fnMut, entLive, 1);
    }

    std::ostringstream out;
    auto runProbe = [&](const char* tag, asIScriptFunction* fn, asIScriptObject* obj, int arg, bool hasArg) {
        ResetTraceOnly();
        ExecutionStatus st = ExecutionStatus::EngineError;
        auto invoke = [&]() {
            if (!hasArg) {
                st = pool.ExecuteVoidNoArgFast(*fn, obj, 1);
            } else {
                const jit::FastJitArg fa[1] = {jit::FastJitArg::MakeI32(arg)};
                st = pool.ExecuteFastCall(*fn, obj, 1, fa, 1, nullptr,
                                          [&](asIScriptContext& c) { c.SetArgDWord(0, static_cast<asDWORD>(arg)); });
            }
        };
#if defined(HL_JIT_TEST_OBSERVER) && HL_JIT_TEST_OBSERVER
        jit::ScopedExecObserver obs;
        const auto snapPre = jit.QueryFunctionJitState(fn);
        invoke();
        const auto snapPost = jit.QueryFunctionJitState(fn);
        RecordS19aObs(obs.Events(), snapPre.hasThinGuarded ? snapPre : snapPost, rec);
#else
        invoke();
#endif
        AppendTraceDigest(out, tag, st, static_cast<int>(st == ExecutionStatus::Exception), FloatBits(vars.health));
        out << FloatBits(vars.origin.x) << "," << FloatBits(vars.origin.y) << "," << FloatBits(vars.origin.z) << ";";
        ++rec.checks;
    };

    vars = {50.0f, Vec3Value{2.0f, 4.0f, 6.0f}};
    runProbe("live", fnThink, entLive, 0, false);
    runProbe("live_nc", fnThinkNc, entLive, 0, false);
    runProbe("null", fnThinkNc, entNull, 0, false);
    liveEpoch = 2;
    runProbe("epoch", fnThinkNc, entLive, 0, false);
    liveEpoch = 1;
    liveFree = 1;
    runProbe("free", fnThinkNc, entLive, 0, false);
    liveFree = 0;
    liveSerial = 2;
    runProbe("serial", fnThinkNc, entLive, 0, false);
    liveSerial = 1;
    isLoading = 1;
    runProbe("load", fnThinkNc, entLive, 0, false);
    isLoading = 0;
    runProbe("param_null", fnParam, entNull, -1, true);
    runProbe("param_zero", fnParam, entLive, 0, true);
    runProbe("branch_null", fnBranch, entNull, 0, true);
    runProbe("mut_null", fnMut, entNull, 0, false);
    liveEpoch = 9;
    runProbe("mut_epoch", fnMut, entLive, 0, false);

    const int remLive = entLive->Release();
    const int remNull = entNull->Release();
    const int remWrap = wrap->refCount;
    wrap->Release();
    Require(remLive == 0 && remNull == 0 && remWrap == 1,
            "l0 ref leak mode=" + std::string(lm.label) + " remLive=" + std::to_string(remLive) +
                " remNull=" + std::to_string(remNull) + " remWrap=" + std::to_string(remWrap));
    ShutdownS19aEnv(engine, pool, jit, "l0");
    return out.str();
}

std::string EvalS19aL1(const S19aLaneMode& lm, std::uint32_t seed, S19aLaneRecord& rec) {
    const int k = static_cast<int>((seed % 11u) + 3u);
    std::ostringstream src;
    src << "int Free1(int a) { return a * " << k << " + 7; }\n"
        << "int Free2(int a, int b) { return (a ^ 0x55) + b * 3; }\n"
        << "int Free3(float f, int p0, float g) { return int(f * 4.0f) + p0 - int(g * 2.0f); }\n"
        << "int Caller(int n) {\n"
        << "  int s = Free1(n);\n"
        << "  s = s + Free2(n - 3, n + 5);\n"
        << "  s = s + Free3(1.5f, n * 2 + 11, -0.5f);\n"
        << "  FuzzTrace(101, s, float(n & 255));\n"
        << "  return s;\n"
        << "}\n"
        << "int rm_Caller(int n) {\n"
        << "  int s = Free1(n);\n"
        << "  s = s + Free2(n - 3, n + 5);\n"
        << "  s = s + Free3(1.5f, n * 2 + 11, -0.5f);\n"
        << "  FuzzTrace(101, s, float(n & 255));\n"
        << "  return s;\n"
        << "}\n";
    ResetHostTracking();
    FuzzHost host;
    asIScriptEngine* engine = nullptr;
    ScriptContextPool pool;
    ScriptJitManager jit;
    AttachS19aEnv(engine, host, pool, jit, lm, false);
    asIScriptModule* mod = engine->GetModule("l1", asGM_ALWAYS_CREATE);
    Require(mod->AddScriptSection("l1.as", src.str().c_str()) >= 0 && mod->Build() >= 0, "l1 build");
    auto* fn = mod->GetFunctionByName("Caller");
    auto* fnRm = mod->GetFunctionByName("rm_Caller");
    for (int w = 0; w < 24; ++w) {
        jit.NotifyFrameBoundary();
        (void)pool.ExecuteFunction(*fn, 1, false, [](asIScriptContext& c) { c.SetArgDWord(0, 5); });
        (void)pool.ExecuteFunction(*fnRm, 1, false, [](asIScriptContext& c) { c.SetArgDWord(0, 5); });
    }
    const int vals[] = {0, 1, -1, 42, -99, 10000, -10000};
    std::ostringstream out;
    for (int v : vals) {
        for (int which = 0; which < 2; ++which) {
            ResetTraceOnly();
            std::int32_t ri = 0;
            asIScriptFunction* cur = (which == 0) ? fn : fnRm;
            const auto res = pool.ExecuteFunction(
                *cur, 1, false, [&](asIScriptContext& c) { c.SetArgDWord(0, static_cast<asDWORD>(v)); },
                [&](asIScriptContext& c) { ri = static_cast<std::int32_t>(c.GetReturnDWord()); });
            AppendTraceDigest(out, which == 0 ? "c" : "rm", res.status, ri, 0u);
            ++rec.checks;
        }
    }
    ShutdownS19aEnv(engine, pool, jit, "l1");
    return out.str();
}

std::string EvalS19aL2(const S19aLaneMode& lm, std::uint32_t seed, S19aLaneRecord& rec) {
    (void)seed;
    static const char* kSrc = R"as(
class L2Thin {
    S19aVars@ pev;
    int bias;
    L2Thin(S19aVars@ p, int b) { @pev = p; bias = b; }
    void VoidCall(int a, float f) {
        S19aRecvIF(a + bias, f + 0.25f);
        S19aRecvFI(f - 0.5f, a * 2);
    }
    int TypedCall(int a, float f) {
        S19aRecvIF(a + 3, f * 2.0f);
        S19aRecvFI(f + 1.5f, a - 1);
        return a + int(f * 4.0f) + bias;
    }
    int GuardedCall(int a, float f) {
        if (pev is null) return -1;
        S19aRecvIF(a + bias, pev.health + f);
        S19aRecvFI(f + 0.75f, a + int(pev.health));
        return a + int(pev.health);
    }
}
)as";
    ResetHostTracking();
    FuzzHost host;
    asIScriptEngine* engine = nullptr;
    ScriptContextPool pool;
    ScriptJitManager jit;
    AttachS19aEnv(engine, host, pool, jit, lm, true);
    asIScriptModule* mod = engine->GetModule("l2", asGM_ALWAYS_CREATE);
    Require(mod->AddScriptSection("l2.as", kSrc) >= 0 && mod->Build() >= 0, "l2 build");
    asITypeInfo* ti = mod->GetTypeInfoByName("L2Thin");
    auto* fac = ti->GetFactoryByDecl("L2Thin@ L2Thin(S19aVars@, int)");
    auto* fnV = ti->GetMethodByDecl("void VoidCall(int, float)", false);
    auto* fnT = ti->GetMethodByDecl("int TypedCall(int, float)", false);
    auto* fnG = ti->GetMethodByDecl("int GuardedCall(int, float)", false);
    std::uint64_t epoch = 1;
    S19aVars vars{32.0f, Vec3Value{}};
    auto* wrap = new S19aVarsWrap();
    wrap->rawPtr = &vars;
    wrap->liveEpochPtr = &epoch;
    wrap->cachedEpoch = 1;
    asIScriptObject* obj = nullptr;
    Require(pool.ExecuteFunction(
                    *fac, 1, false,
                    [&](asIScriptContext& c) {
                        c.SetArgObject(0, wrap);
                        c.SetArgDWord(1, 7);
                    },
                    [&](asIScriptContext& c) {
                        auto* o = static_cast<asIScriptObject*>(c.GetReturnObject());
                        if (o != nullptr) {
                            o->AddRef();
                        }
                        obj = o;
                    })
                    .status == ExecutionStatus::Ok,
            "l2 spawn");
    for (int w = 0; w < 24; ++w) {
        jit.NotifyFrameBoundary();
        (void)pool.ExecuteFunction(*fnV, 1, false, [&](asIScriptContext& c) {
            c.SetObject(obj);
            c.SetArgDWord(0, 3);
            c.SetArgFloat(1, 1.25f);
        });
        (void)pool.ExecuteFunction(*fnT, 1, false, [&](asIScriptContext& c) {
            c.SetObject(obj);
            c.SetArgDWord(0, 3);
            c.SetArgFloat(1, 1.25f);
        });
        (void)pool.ExecuteFunction(*fnG, 1, false, [&](asIScriptContext& c) {
            c.SetObject(obj);
            c.SetArgDWord(0, 3);
            c.SetArgFloat(1, 1.25f);
        });
    }
    std::ostringstream out;
    const std::pair<int, float> args[] = {{11, 2.5f}, {-5, -1.75f}, {0, 0.0f}};
    for (const auto& [ai, af] : args) {
        ResetTraceOnly();
        const auto rv = pool.ExecuteFunction(*fnV, 1, false, [&](asIScriptContext& c) {
            c.SetObject(obj);
            c.SetArgDWord(0, static_cast<asDWORD>(ai));
            c.SetArgFloat(1, af);
        });
        AppendTraceDigest(out, "v", rv.status, 0, 0u);
        ResetTraceOnly();
        std::int32_t ri = 0;
        const auto rt = pool.ExecuteFunction(
            *fnT, 1, false,
            [&](asIScriptContext& c) {
                c.SetObject(obj);
                c.SetArgDWord(0, static_cast<asDWORD>(ai));
                c.SetArgFloat(1, af);
            },
            [&](asIScriptContext& c) { ri = static_cast<std::int32_t>(c.GetReturnDWord()); });
        AppendTraceDigest(out, "t", rt.status, ri, 0u);
        ResetTraceOnly();
        std::int32_t rg = 0;
        const auto rge = pool.ExecuteFunction(
            *fnG, 1, false,
            [&](asIScriptContext& c) {
                c.SetObject(obj);
                c.SetArgDWord(0, static_cast<asDWORD>(ai));
                c.SetArgFloat(1, af);
            },
            [&](asIScriptContext& c) { rg = static_cast<std::int32_t>(c.GetReturnDWord()); });
        AppendTraceDigest(out, "g", rge.status, rg, 0u);
        rec.checks += 3;
    }
    obj->Release();
    wrap->Release();
    ShutdownS19aEnv(engine, pool, jit, "l2");
    return out.str();
}

std::string EvalS19aL3(const S19aLaneMode& lm, std::uint32_t seed, S19aLaneRecord& rec) {
    (void)seed;
    static const char* kSrc = R"as(
void OutOverwrite(int &out x) { x = 5; }
int Callee(int d, int x, int cond) {
    int q = x / d + x % d;
    if (cond != 0) d = 9;
    int r = (x + 17) / d;
    int l = d;
    OutOverwrite(l);
    int c = l;
    for (int i = 0; i < 3; ++i) { c = c + i; }
    return q + r + (x / l) + c;
}
int Run(int dynD, int x, int cond) {
    int a = Callee(3, x, cond);
    int b = Callee(7, x + 1, cond);
    int c = Callee(-1, x + 2, 0);
    int e = Callee(13, x + 3, cond);
    int f = Callee(dynD, x + 4, cond);
    return a + b + c + e + f;
}
)as";
    ResetHostTracking();
    FuzzHost host;
    asIScriptEngine* engine = nullptr;
    ScriptContextPool pool;
    ScriptJitManager jit;
    AttachS19aEnv(engine, host, pool, jit, lm, false);
    asIScriptModule* mod = engine->GetModule("l3", asGM_ALWAYS_CREATE);
    Require(mod->AddScriptSection("l3.as", kSrc) >= 0 && mod->Build() >= 0, "l3 build");
    auto* fn = mod->GetFunctionByName("Run");
    for (int w = 0; w < 24; ++w) {
        jit.NotifyFrameBoundary();
        (void)pool.ExecuteFunction(*fn, 1, false, [](asIScriptContext& c) {
            c.SetArgDWord(0, 4);
            c.SetArgDWord(1, 29);
            c.SetArgDWord(2, 1);
        });
    }
    std::ostringstream out;
    const int ds[] = {2, 5, -3, 11};
    for (int d : ds) {
        for (int cond = 0; cond < 2; ++cond) {
            ResetTraceOnly();
            std::int32_t ri = 0;
            const auto res = pool.ExecuteFunction(
                *fn, 1, false,
                [&](asIScriptContext& c) {
                    c.SetArgDWord(0, static_cast<asDWORD>(d));
                    c.SetArgDWord(1, 101 + d);
                    c.SetArgDWord(2, static_cast<asDWORD>(cond));
                },
                [&](asIScriptContext& c) { ri = static_cast<std::int32_t>(c.GetReturnDWord()); });
            AppendTraceDigest(out, "ipcp", res.status, ri, 0u);
            ++rec.checks;
        }
    }
    ShutdownS19aEnv(engine, pool, jit, "l3");
    return out.str();
}

std::string EvalS19aL4(const S19aLaneMode& lm, std::uint32_t seed, S19aLaneRecord& rec) {
    (void)seed;
    static const char* kSrc = R"as(
class Base { int Step(int x) { return x; } }
class S0 : Base { int Step(int x) override { return x + 3; } }
class S1 : Base { int Step(int x) override { return x * 2 + 5; } }
class S2 : Base { int Step(int x) override { return (x ^ 11) + 7; } }
class S3 : Base { int Step(int x) override { return x - 13; } }
class S4 : Base { int Step(int x) override { return (x * 3) ^ 17; } }
int Dispatch(array<Base@>@ arr, int pick, int iters) {
    int acc = 0;
    for (int i = 0; i < iters; ++i) {
        int slot = (i % 10 == 0) ? ((i + pick) % int(arr.length())) : pick;
        acc += arr[slot].Step(i + acc & 255);
    }
    return acc;
}
)as";
    ResetHostTracking();
    FuzzHost host;
    asIScriptEngine* engine = nullptr;
    ScriptContextPool pool;
    ScriptJitManager jit;
    AttachS19aEnv(engine, host, pool, jit, lm, false);
    asIScriptModule* mod = engine->GetModule("l4", asGM_ALWAYS_CREATE);
    Require(mod->AddScriptSection("l4.as", kSrc) >= 0 && mod->Build() >= 0, "l4 build");
    auto* fn = mod->GetFunctionByName("Dispatch");
    asITypeInfo* arrTi = mod->GetTypeInfoByDecl("array<Base@>");
    CScriptArray* arr = CScriptArray::Create(arrTi);
    const char* clsNames[] = {"S0", "S1", "S2", "S3"};
    for (const char* cn : clsNames) {
        asITypeInfo* cti = mod->GetTypeInfoByName(cn);
        asIScriptObject* o = reinterpret_cast<asIScriptObject*>(engine->CreateScriptObject(cti));
        arr->InsertLast(&o);
        o->Release();
    }
    for (int w = 0; w < 24; ++w) {
        jit.NotifyFrameBoundary();
        (void)pool.ExecuteFunction(*fn, 1, false, [&](asIScriptContext& c) {
            c.SetArgObject(0, arr);
            c.SetArgDWord(1, 1);
            c.SetArgDWord(2, 40);
        });
    }
    std::ostringstream out;
    auto runPick = [&](const char* tag, int pick, int iters) {
        ResetTraceOnly();
        std::int32_t ri = 0;
#if defined(HL_JIT_TEST_OBSERVER) && HL_JIT_TEST_OBSERVER
        jit::ScopedExecObserver obs;
        const auto res = pool.ExecuteFunction(
            *fn, 1, false,
            [&](asIScriptContext& c) {
                c.SetArgObject(0, arr);
                c.SetArgDWord(1, static_cast<asDWORD>(pick));
                c.SetArgDWord(2, static_cast<asDWORD>(iters));
            },
            [&](asIScriptContext& c) { ri = static_cast<std::int32_t>(c.GetReturnDWord()); });
        RecordS19aObs(obs.Events(), jit.QueryFunctionJitState(fn), rec);
#else
        const auto res = pool.ExecuteFunction(
            *fn, 1, false,
            [&](asIScriptContext& c) {
                c.SetArgObject(0, arr);
                c.SetArgDWord(1, static_cast<asDWORD>(pick));
                c.SetArgDWord(2, static_cast<asDWORD>(iters));
            },
            [&](asIScriptContext& c) { ri = static_cast<std::int32_t>(c.GetReturnDWord()); });
#endif
        AppendTraceDigest(out, tag, res.status, ri, 0u);
        ++rec.checks;
    };
    runPick("skew_b", 1, 80);
    runPick("shift_c", 2, 80);
    asITypeInfo* s4ti = mod->GetTypeInfoByName("S4");
    asIScriptObject* o4 = reinterpret_cast<asIScriptObject*>(engine->CreateScriptObject(s4ti));
    arr->InsertLast(&o4);
    o4->Release();
    for (int w = 0; w < 24; ++w) {
        jit.NotifyFrameBoundary();
        runPick("mega", w % 5, 30);
    }
    arr->Release();
    ShutdownS19aEnv(engine, pool, jit, "l4");
    return out.str();
}

std::string EvalS19aL5(const S19aLaneMode& lm, std::uint32_t seed, S19aLaneRecord& rec) {
    (void)seed;
    static const char* kSrc = R"as(
int SumInt(array<int>@ a) { int acc = 0; uint n = a.length(); for (uint i = 0; i < n; ++i) acc += a[i]; return acc; }
int XorInt(array<int>@ a) { int acc = 0; uint n = a.length(); for (uint i = 0; i < n; ++i) acc ^= a[i]; return acc; }
int OrInt(array<int>@ a) { int acc = 0; uint n = a.length(); for (uint i = 0; i < n; ++i) acc |= a[i]; return acc; }
int AndInt(array<int>@ a) { int acc = -1; uint n = a.length(); for (uint i = 0; i < n; ++i) acc &= a[i]; return acc; }
float SumFloat(array<float>@ a) { float acc = 0.0f; uint n = a.length(); for (uint i = 0; i < n; ++i) acc += a[i]; return acc; }
int ScalarLoop(int n) { int s = 0; for (int i = 0; i < n; ++i) s += (i * 3) ^ (i + 5); return s; }
int DivModSigned(int n) { int acc = 0; for (int i = 0; i < n; ++i) acc += (i / 7) + (i % 13) - (i / -3); return acc; }
uint DivModUnsigned(uint n) { uint acc = 0; for (uint i = 0; i < n; ++i) acc += (i / 7) + (i % 13) + (i / 8) + (i % 8); return acc; }
int BadLoopOob(array<int>@ a) { int acc = 0; uint n = a.length(); for (uint i = 0; i <= n; ++i) acc += a[i]; return acc; }
int NegStartOob(array<int>@ a) { int acc = 0; int n = int(a.length()); for (int i = -1; i < n; ++i) acc += a[i]; return acc; }
)as";
    ResetHostTracking();
    FuzzHost host;
    asIScriptEngine* engine = nullptr;
    ScriptContextPool pool;
    ScriptJitManager jit;
    AttachS19aEnv(engine, host, pool, jit, lm, false, 60000ULL);
    asIScriptModule* mod = engine->GetModule("l5", asGM_ALWAYS_CREATE);
    Require(mod->AddScriptSection("l5.as", kSrc) >= 0 && mod->Build() >= 0, "l5 build");
    auto* fSumI = mod->GetFunctionByName("SumInt");
    auto* fXorI = mod->GetFunctionByName("XorInt");
    auto* fOrI = mod->GetFunctionByName("OrInt");
    auto* fAndI = mod->GetFunctionByName("AndInt");
    auto* fSumF = mod->GetFunctionByName("SumFloat");
    auto* fSc = mod->GetFunctionByName("ScalarLoop");
    auto* fDs = mod->GetFunctionByName("DivModSigned");
    auto* fDu = mod->GetFunctionByName("DivModUnsigned");
    auto* fBad = mod->GetFunctionByName("BadLoopOob");
    auto* fNeg = mod->GetFunctionByName("NegStartOob");
    asITypeInfo* aiTi = mod->GetTypeInfoByDecl("array<int>");
    asITypeInfo* afTi = mod->GetTypeInfoByDecl("array<float>");

    CScriptArray* warmI = CScriptArray::Create(aiTi);
    CScriptArray* warmF = CScriptArray::Create(afTi);
    for (int i = 0; i < 64; ++i) {
        int iv = (i * 37) - 100;
        float fv = static_cast<float>(i) * 0.125f - 1.5f;
        warmI->InsertLast(&iv);
        warmF->InsertLast(&fv);
    }
    for (int w = 0; w < 20; ++w) {
        jit.NotifyFrameBoundary();
        (void)pool.ExecuteFunction(*fSumI, 1, false, [&](asIScriptContext& c) { c.SetArgObject(0, warmI); });
        (void)pool.ExecuteFunction(*fXorI, 1, false, [&](asIScriptContext& c) { c.SetArgObject(0, warmI); });
        (void)pool.ExecuteFunction(*fOrI, 1, false, [&](asIScriptContext& c) { c.SetArgObject(0, warmI); });
        (void)pool.ExecuteFunction(*fAndI, 1, false, [&](asIScriptContext& c) { c.SetArgObject(0, warmI); });
        (void)pool.ExecuteFunction(*fSumF, 1, false, [&](asIScriptContext& c) { c.SetArgObject(0, warmF); });
        (void)pool.ExecuteFunction(*fSc, 1, false, [](asIScriptContext& c) { c.SetArgDWord(0, 64); });
        (void)pool.ExecuteFunction(*fDs, 1, false, [](asIScriptContext& c) { c.SetArgDWord(0, 64); });
        (void)pool.ExecuteFunction(*fDu, 1, false, [](asIScriptContext& c) { c.SetArgDWord(0, 64); });
    }
    warmI->Release();
    warmF->Release();

    std::ostringstream out;
    const int lens[] = {0, 1, 2, 3, 4, 5, 7, 8, 9, 15, 16, 17, 31, 32, 33, 63, 64, 1024};
    for (int len : lens) {
        CScriptArray* ai = CScriptArray::Create(aiTi);
        CScriptArray* af = CScriptArray::Create(afTi);
        for (int i = 0; i < len; ++i) {
            int iv = ((i * 1103515245u + 12345u) >> 8) & 0x7FFF;
            float fv = static_cast<float>((i % 19) - 9) * 0.25f;
            ai->InsertLast(&iv);
            af->InsertLast(&fv);
        }
        auto runArrI = [&](const char* tag, asIScriptFunction* fn) {
            std::int32_t ri = 0;
#if defined(HL_JIT_TEST_OBSERVER) && HL_JIT_TEST_OBSERVER
            jit::ScopedExecObserver obs;
            const auto res = pool.ExecuteFunction(
                *fn, 1, false, [&](asIScriptContext& c) { c.SetArgObject(0, ai); },
                [&](asIScriptContext& c) { ri = static_cast<std::int32_t>(c.GetReturnDWord()); });
            RecordS19aObs(obs.Events(), jit.QueryFunctionJitState(fn), rec);
#else
            const auto res = pool.ExecuteFunction(
                *fn, 1, false, [&](asIScriptContext& c) { c.SetArgObject(0, ai); },
                [&](asIScriptContext& c) { ri = static_cast<std::int32_t>(c.GetReturnDWord()); });
#endif
            out << tag << len << ":" << static_cast<int>(res.status) << ":" << ri << ";";
            ++rec.checks;
        };
        runArrI("si", fSumI);
        runArrI("xi", fXorI);
        runArrI("oi", fOrI);
        runArrI("ai", fAndI);
        std::uint32_t rf = 0;
        const auto resF = pool.ExecuteFunction(
            *fSumF, 1, false, [&](asIScriptContext& c) { c.SetArgObject(0, af); },
            [&](asIScriptContext& c) { rf = FloatBits(c.GetReturnFloat()); });
        out << "sf" << len << ":" << static_cast<int>(resF.status) << ":" << rf << ";";
        ++rec.checks;
        ai->Release();
        af->Release();
    }

    const int scLens[] = {-5, -1, 0, 1, 2, 3, 4, 5, 7, 8, 15, 16, 31, 32, 33, 512};
    for (int len : scLens) {
        std::int32_t rs = 0;
        std::int32_t rd = 0;
        std::uint32_t ru = 0;
        const auto r1 = pool.ExecuteFunction(
            *fSc, 1, false, [&](asIScriptContext& c) { c.SetArgDWord(0, static_cast<asDWORD>(len)); },
            [&](asIScriptContext& c) { rs = static_cast<std::int32_t>(c.GetReturnDWord()); });
        const auto r2 = pool.ExecuteFunction(
            *fDs, 1, false, [&](asIScriptContext& c) { c.SetArgDWord(0, static_cast<asDWORD>(len)); },
            [&](asIScriptContext& c) { rd = static_cast<std::int32_t>(c.GetReturnDWord()); });
        const auto r3 = pool.ExecuteFunction(
            *fDu, 1, false, [&](asIScriptContext& c) { c.SetArgDWord(0, static_cast<asDWORD>(len < 0 ? 0 : len)); },
            [&](asIScriptContext& c) { ru = c.GetReturnDWord(); });
        out << "sc" << len << ":" << static_cast<int>(r1.status) << ":" << rs << ":" << static_cast<int>(r2.status)
            << ":" << rd << ":" << static_cast<int>(r3.status) << ":" << ru << ";";
        rec.checks += 3;
    }

    CScriptArray* tiny = CScriptArray::Create(aiTi);
    for (int i = 0; i < 4; ++i) {
        int v = i + 1;
        tiny->InsertLast(&v);
    }
    const auto rb = pool.ExecuteFunction(*fBad, 1, false, [&](asIScriptContext& c) { c.SetArgObject(0, tiny); });
    const auto rn = pool.ExecuteFunction(*fNeg, 1, false, [&](asIScriptContext& c) { c.SetArgObject(0, tiny); });
    Require(rb.status == ExecutionStatus::Exception, "l5 BadLoopOob must throw");
    Require(rn.status == ExecutionStatus::Exception, "l5 NegStartOob must throw");
    out << "bad:" << static_cast<int>(rb.status) << ";neg:" << static_cast<int>(rn.status) << ";";
    tiny->Release();

    // 100k reduction loop must respect step budget timeout.
    CScriptArray* big = CScriptArray::Create(aiTi);
    for (int i = 0; i < 100000; ++i) {
        int v = i + 1;
        big->InsertLast(&v);
    }
    const auto rt = pool.ExecuteFunction(*fSumI, 1, false, [&](asIScriptContext& c) { c.SetArgObject(0, big); });
    big->Release();
    Require(rt.status == ExecutionStatus::Timeout, "l5 100k SumInt must timeout under budgetSteps=60000");
    out << "timeout:" << static_cast<int>(rt.status) << ";";
    rec.checks += 3;

    ShutdownS19aEnv(engine, pool, jit, "l5");
    return out.str();
}

std::string EvalS19aL6(const S19aLaneMode& lm, std::uint32_t seed, S19aLaneRecord& rec) {
    (void)seed;
    static const char* kSrc = R"as(
int LeafB(int x) { return x * 3 + 1; }
int MidA(int x) {
    int s = 0;
    for (int i = 0; i < x; ++i) s += LeafB(i & 31);
    return s;
}
int Outer(int n) {
    int s = 0;
    for (int i = 0; i < n; ++i) s += MidA((i & 7) + 4);
    return s;
}
)as";
    ResetHostTracking();
    FuzzHost host;
    asIScriptEngine* engine = nullptr;
    ScriptContextPool pool;
    ScriptJitManager jit;
    AttachS19aEnv(engine, host, pool, jit, lm, false);
    asIScriptModule* mod = engine->GetModule("l6", asGM_ALWAYS_CREATE);
    Require(mod->AddScriptSection("l6.as", kSrc) >= 0 && mod->Build() >= 0, "l6 build");
    auto* fnOuter = mod->GetFunctionByName("Outer");
    std::ostringstream out;
    for (int pass = 0; pass < 2; ++pass) {
        for (int w = 0; w < 24; ++w) {
            jit.NotifyFrameBoundary();
            (void)pool.ExecuteFunction(*fnOuter, 1, false, [](asIScriptContext& c) { c.SetArgDWord(0, 12); });
        }
        std::int32_t ri = 0;
        const auto res = pool.ExecuteFunction(
            *fnOuter, 1, false, [](asIScriptContext& c) { c.SetArgDWord(0, 20); },
            [&](asIScriptContext& c) { ri = static_cast<std::int32_t>(c.GetReturnDWord()); });
        out << "p" << pass << ":" << static_cast<int>(res.status) << ":" << ri << ";";
        ++rec.checks;
        if (pass == 0) {
            pool.DiscardModuleBounded("l6");
            pool.RunBoundedGC(4);
            mod = engine->GetModule("l6", asGM_ALWAYS_CREATE);
            Require(mod->AddScriptSection("l6.as", kSrc) >= 0 && mod->Build() >= 0, "l6 rebuild");
            fnOuter = mod->GetFunctionByName("Outer");
        }
    }
    ShutdownS19aEnv(engine, pool, jit, "l6");
    return out.str();
}

std::string EvalS19aL7(const S19aLaneMode& lm, std::uint32_t seed, S19aLaneRecord& rec) {
    (void)seed;
    static const char* kSrc = R"as(
int g_re = 0;
int EntryRe(int n) {
    g_re += n;
    if (n <= 1) {
        FuzzTrace(701, g_re, float(n));
        return g_re;
    }
    int inner = S19aReenter(n - 1, (n == 2) ? 1 : 0);
    g_re += inner & 15;
    FuzzTrace(702, g_re, float(inner));
    return g_re + inner;
}
)as";
    ResetHostTracking();
    FuzzHost host;
    asIScriptEngine* engine = nullptr;
    ScriptContextPool pool;
    ScriptJitManager jit;
    AttachS19aEnv(engine, host, pool, jit, lm, false);
    asIScriptModule* mod = engine->GetModule("l7", asGM_ALWAYS_CREATE);
    Require(mod->AddScriptSection("l7.as", kSrc) >= 0 && mod->Build() >= 0, "l7 build");
    auto* fn = mod->GetFunctionByName("EntryRe");
    std::uint64_t dummyEpoch = 1;
    g_s19aReenter = S19aReenterState{&pool, fn, &dummyEpoch, 0};
    for (int w = 0; w < 18; ++w) {
        jit.NotifyFrameBoundary();
        Require(pool.ResetGlobalVars(*mod, 1, false).status == ExecutionStatus::Ok, "l7 reset");
        (void)pool.ExecuteFunction(*fn, 1, false, [](asIScriptContext& c) { c.SetArgDWord(0, 3); });
    }
    ResetTraceOnly();
    Require(pool.ResetGlobalVars(*mod, 1, false).status == ExecutionStatus::Ok, "l7 reset final");
    std::int32_t ri = 0;
    const auto res = pool.ExecuteFunction(
        *fn, 1, false, [](asIScriptContext& c) { c.SetArgDWord(0, 4); },
        [&](asIScriptContext& c) { ri = static_cast<std::int32_t>(c.GetReturnDWord()); });
    std::ostringstream out;
    AppendTraceDigest(out, "re", res.status, ri, static_cast<std::uint32_t>(dummyEpoch));
    ++rec.checks;
    ShutdownS19aEnv(engine, pool, jit, "l7");
    return out.str();
}

std::string EvalS19aL8(const S19aLaneMode& lm, std::uint32_t seed, S19aLaneRecord& rec) {
    (void)seed;
    static const char* kSrc = R"as(
int ThrowOob(int n) {
    TrackedObj@ t = TrackedObj(11);
    array<int> a = {1, 2, 3};
    FuzzTraceWrite(t.logicalId, 801, n, 0.0f);
    if (n != 0) return a[0] + t.value;
    FuzzMutateArray(a, 1);
    return a[int(a.length())];
}
int ThrowDiv0(int d) {
    TrackedObj@ t = TrackedObj(22);
    FuzzTraceWrite(t.logicalId, 802, d, 0.0f);
    return 100 / d;
}
int ThrowDivOvf(int a, int b) {
    TrackedObj@ t = TrackedObj(33);
    FuzzTraceWrite(t.logicalId, 803, b, 0.0f);
    return a / b;
}
int ThrowModOvf(int a, int b) {
    TrackedObj@ t = TrackedObj(44);
    FuzzTraceWrite(t.logicalId, 804, b, 0.0f);
    return a % b;
}
int CatchNative(int doThrow) {
    int r = 5;
    try {
        FuzzTrace(805, doThrow, 0.0f);
        if (doThrow != 0) S19aThrow(doThrow);
        r = 9;
    } catch {
        r = 42;
    }
    return r;
}
int UncaughtNative(int doThrow) {
    FuzzTrace(806, doThrow, 0.0f);
    if (doThrow != 0) S19aThrow(doThrow);
    return 7;
}
)as";
    ResetHostTracking();
    FuzzHost host;
    asIScriptEngine* engine = nullptr;
    ScriptContextPool pool;
    ScriptJitManager jit;
    AttachS19aEnv(engine, host, pool, jit, lm, false);
    asIScriptModule* mod = engine->GetModule("l8", asGM_ALWAYS_CREATE);
    Require(mod->AddScriptSection("l8.as", kSrc) >= 0 && mod->Build() >= 0, "l8 build");
    auto* fOob = mod->GetFunctionByName("ThrowOob");
    auto* fD0 = mod->GetFunctionByName("ThrowDiv0");
    auto* fOvf = mod->GetFunctionByName("ThrowDivOvf");
    auto* fMovf = mod->GetFunctionByName("ThrowModOvf");
    auto* fCatch = mod->GetFunctionByName("CatchNative");
    auto* fUnc = mod->GetFunctionByName("UncaughtNative");
    for (int w = 0; w < 24; ++w) {
        jit.NotifyFrameBoundary();
        (void)pool.ExecuteFunction(*fOob, 1, false, [](asIScriptContext& c) { c.SetArgDWord(0, 1); });
        (void)pool.ExecuteFunction(*fD0, 1, false, [](asIScriptContext& c) { c.SetArgDWord(0, 2); });
        (void)pool.ExecuteFunction(*fOvf, 1, false, [](asIScriptContext& c) {
            c.SetArgDWord(0, 10);
            c.SetArgDWord(1, 2);
        });
        (void)pool.ExecuteFunction(*fMovf, 1, false, [](asIScriptContext& c) {
            c.SetArgDWord(0, 10);
            c.SetArgDWord(1, 3);
        });
        (void)pool.ExecuteFunction(*fCatch, 1, false, [](asIScriptContext& c) { c.SetArgDWord(0, 0); });
        (void)pool.ExecuteFunction(*fUnc, 1, false, [](asIScriptContext& c) { c.SetArgDWord(0, 0); });
    }
    std::ostringstream out;
    auto probe = [&](const char* tag, asIScriptFunction* fn, auto&& prep, ExcCategory expCat, ExecutionStatus expSt) {
        ResetTraceOnly();
        std::int32_t ri = 0;
        const auto res = pool.ExecuteFunction(
            *fn, 1, false, prep, [&](asIScriptContext& c) { ri = static_cast<std::int32_t>(c.GetReturnDWord()); });
        const ExcCategory gotCat =
            (res.status == ExecutionStatus::Exception) ? ClassifyDiagnostic(res.diagnostic) : ExcCategory::None;
        Require(res.status == expSt && gotCat == expCat, std::string("l8 ") + tag + " status/cat mismatch got=" +
                                                             ExcCategoryName(gotCat) + " diag=" + res.diagnostic);
        AppendTraceDigest(out, tag, res.status, ri, static_cast<std::uint32_t>(gotCat));
        out << "dtor=" << g_dtorOrder.size() << ";";
        ++rec.checks;
    };
    probe(
        "oob", fOob, [](asIScriptContext& c) { c.SetArgDWord(0, 0); }, ExcCategory::IndexOutOfBounds,
        ExecutionStatus::Exception);
    probe(
        "div0", fD0, [](asIScriptContext& c) { c.SetArgDWord(0, 0); }, ExcCategory::DivideByZero,
        ExecutionStatus::Exception);
    probe(
        "divovf", fOvf,
        [](asIScriptContext& c) {
            c.SetArgDWord(0, static_cast<asDWORD>(INT_MIN));
            c.SetArgDWord(1, static_cast<asDWORD>(-1));
        },
        ExcCategory::DivideOverflow, ExecutionStatus::Exception);
    probe(
        "modovf", fMovf,
        [](asIScriptContext& c) {
            c.SetArgDWord(0, static_cast<asDWORD>(INT_MIN));
            c.SetArgDWord(1, static_cast<asDWORD>(-1));
        },
        ExcCategory::DivideOverflow, ExecutionStatus::Exception);
    probe("catch", fCatch, [](asIScriptContext& c) { c.SetArgDWord(0, 1); }, ExcCategory::None, ExecutionStatus::Ok);
    probe(
        "uncaught", fUnc, [](asIScriptContext& c) { c.SetArgDWord(0, 1); }, ExcCategory::ScriptException,
        ExecutionStatus::Exception);
    ShutdownS19aEnv(engine, pool, jit, "l8");
    return out.str();
}

std::string EvalS19aL9(const S19aLaneMode& lm, std::uint32_t seed, S19aLaneRecord& rec) {
    (void)seed;
    static const char* kSrc = R"as(
float SignedZero(int neg) { return (neg != 0) ? -0.0f : 0.0f; }
float SubnormalAdd(float a, float b) { return a + b; }
int NanCmp(float a, float b) {
    if (a < b) return -1;
    if (a == b) return 0;
    return 1;
}
float UintToFloat(uint u) { return float(u); }
uint FloatToUint(float f) { return uint(f); }
uint UintMix(uint a, uint b) { return (a / uint(3)) ^ (a % uint(7)) ^ (b - a); }
)as";
    ResetHostTracking();
    FuzzHost host;
    asIScriptEngine* engine = nullptr;
    ScriptContextPool pool;
    ScriptJitManager jit;
    AttachS19aEnv(engine, host, pool, jit, lm, false);
    asIScriptModule* mod = engine->GetModule("l9", asGM_ALWAYS_CREATE);
    Require(mod->AddScriptSection("l9.as", kSrc) >= 0 && mod->Build() >= 0, "l9 build");
    auto* fSz = mod->GetFunctionByName("SignedZero");
    auto* fSub = mod->GetFunctionByName("SubnormalAdd");
    auto* fNan = mod->GetFunctionByName("NanCmp");
    auto* fU2f = mod->GetFunctionByName("UintToFloat");
    auto* fF2u = mod->GetFunctionByName("FloatToUint");
    auto* fUm = mod->GetFunctionByName("UintMix");
    for (int w = 0; w < 24; ++w) {
        jit.NotifyFrameBoundary();
        (void)pool.ExecuteFunction(*fSz, 1, false, [](asIScriptContext& c) { c.SetArgDWord(0, 1); });
        (void)pool.ExecuteFunction(*fSub, 1, false, [](asIScriptContext& c) {
            c.SetArgFloat(0, 1.0f);
            c.SetArgFloat(1, 2.0f);
        });
        (void)pool.ExecuteFunction(*fNan, 1, false, [](asIScriptContext& c) {
            c.SetArgFloat(0, 1.0f);
            c.SetArgFloat(1, 2.0f);
        });
        (void)pool.ExecuteFunction(*fU2f, 1, false, [](asIScriptContext& c) { c.SetArgDWord(0, 42u); });
        (void)pool.ExecuteFunction(*fF2u, 1, false, [](asIScriptContext& c) { c.SetArgFloat(0, 42.0f); });
        (void)pool.ExecuteFunction(*fUm, 1, false, [](asIScriptContext& c) {
            c.SetArgDWord(0, 100u);
            c.SetArgDWord(1, 200u);
        });
    }
    std::ostringstream out;
    float fRet = 0.0f;
    std::int32_t iRet = 0;
    std::uint32_t uRet = 0;

    for (int neg : {0, 1}) {
        const auto r = pool.ExecuteFunction(
            *fSz, 1, false, [&](asIScriptContext& c) { c.SetArgDWord(0, static_cast<asDWORD>(neg)); },
            [&](asIScriptContext& c) { fRet = c.GetReturnFloat(); });
        out << "sz" << neg << ":" << static_cast<int>(r.status) << ":" << FloatBits(fRet) << ";";
        ++rec.checks;
    }
    const float subMin = std::numeric_limits<float>::denorm_min();
    const float qnan = std::numeric_limits<float>::quiet_NaN();
    const float pinf = std::numeric_limits<float>::infinity();
    const std::pair<float, float> fpPairs[] = {{subMin, subMin}, {subMin, 0.0f}, {1e-40f, -0.0f}, {pinf, -pinf}};
    for (std::size_t idx = 0; idx < 4; ++idx) {
        const auto r = pool.ExecuteFunction(
            *fSub, 1, false,
            [&](asIScriptContext& c) {
                c.SetArgFloat(0, fpPairs[idx].first);
                c.SetArgFloat(1, fpPairs[idx].second);
            },
            [&](asIScriptContext& c) { fRet = c.GetReturnFloat(); });
        const std::uint32_t bits = std::isnan(fRet) ? 0x7FC00000u : FloatBits(fRet);
        out << "sub" << idx << ":" << static_cast<int>(r.status) << ":" << bits << ";";
        ++rec.checks;
    }
    for (const auto& [a, b] :
         std::vector<std::pair<float, float>>{{qnan, 1.0f}, {1.0f, qnan}, {qnan, qnan}, {-0.0f, 0.0f}}) {
        const auto r = pool.ExecuteFunction(
            *fNan, 1, false,
            [&](asIScriptContext& c) {
                c.SetArgFloat(0, a);
                c.SetArgFloat(1, b);
            },
            [&](asIScriptContext& c) { iRet = static_cast<std::int32_t>(c.GetReturnDWord()); });
        out << "nc:" << static_cast<int>(r.status) << ":" << iRet << ";";
        ++rec.checks;
    }
    for (std::uint32_t u : {0u, 1u, 0x7FFFFFFFu, 0x80000000u, UINT_MAX}) {
        const auto r1 = pool.ExecuteFunction(
            *fU2f, 1, false, [&](asIScriptContext& c) { c.SetArgDWord(0, u); },
            [&](asIScriptContext& c) { fRet = c.GetReturnFloat(); });
        const auto r2 = pool.ExecuteFunction(
            *fUm, 1, false,
            [&](asIScriptContext& c) {
                c.SetArgDWord(0, u);
                c.SetArgDWord(1, UINT_MAX);
            },
            [&](asIScriptContext& c) { uRet = c.GetReturnDWord(); });
        out << "u" << u << ":" << static_cast<int>(r1.status) << ":" << FloatBits(fRet) << ":"
            << static_cast<int>(r2.status) << ":" << uRet << ";";
        rec.checks += 2;
    }
    for (float f : {0.0f, 1.5f, 2147483648.0f, 4294967040.0f}) {
        const auto r = pool.ExecuteFunction(
            *fF2u, 1, false, [&](asIScriptContext& c) { c.SetArgFloat(0, f); },
            [&](asIScriptContext& c) { uRet = c.GetReturnDWord(); });
        out << "f2u:" << static_cast<int>(r.status) << ":" << uRet << ";";
        ++rec.checks;
    }
    ShutdownS19aEnv(engine, pool, jit, "l9");
    return out.str();
}

std::string EvalS19aL9X64(const S19aLaneMode& lm, std::uint32_t seed, S19aLaneRecord& rec) {
    (void)seed;
    if constexpr (sizeof(void*) != 8) {
        (void)lm;
        (void)rec;
        return "";
    } else {
        static const char* kI64Src = R"as(
int64 I64Mix(int64 a, int64 b) { return (a / 7) + (a % 13) + (b - a); }
uint64 U64Mix(uint64 a, uint64 b) { return (a / 7) + (a % 13) + (b ^ a); }
)as";
        ResetHostTracking();
        FuzzHost host;
        asIScriptEngine* engine = nullptr;
        ScriptContextPool pool;
        ScriptJitManager jit;
        AttachS19aEnv(engine, host, pool, jit, lm, false);
        asIScriptModule* m64 = engine->GetModule("l9_64", asGM_ALWAYS_CREATE);
        Require(m64->AddScriptSection("l9_64.as", kI64Src) >= 0 && m64->Build() >= 0, "l9_64 build");
        auto* fI64 = m64->GetFunctionByName("I64Mix");
        auto* fU64 = m64->GetFunctionByName("U64Mix");
        for (int w = 0; w < 20; ++w) {
            jit.NotifyFrameBoundary();
            (void)pool.ExecuteFunction(*fI64, 1, false, [](asIScriptContext& c) {
                c.SetArgQWord(0, 100000000000LL);
                c.SetArgQWord(1, 200000000000LL);
            });
            (void)pool.ExecuteFunction(*fU64, 1, false, [](asIScriptContext& c) {
                c.SetArgQWord(0, 100000000000ULL);
                c.SetArgQWord(1, 200000000000ULL);
            });
        }
        std::int64_t rI64 = 0;
        std::uint64_t rU64 = 0;
        const auto ri = pool.ExecuteFunction(
            *fI64, 1, false,
            [](asIScriptContext& c) {
                c.SetArgQWord(0, static_cast<asQWORD>(1234567890123LL));
                c.SetArgQWord(1, static_cast<asQWORD>(9876543210987LL));
            },
            [&](asIScriptContext& c) { rI64 = static_cast<std::int64_t>(c.GetReturnQWord()); });
        const auto ru = pool.ExecuteFunction(
            *fU64, 1, false,
            [](asIScriptContext& c) {
                c.SetArgQWord(0, 0xFFFFFFFF00000011ULL);
                c.SetArgQWord(1, 0xFFFFFFFFFFFFFFFFULL);
            },
            [&](asIScriptContext& c) { rU64 = static_cast<std::uint64_t>(c.GetReturnQWord()); });
        std::ostringstream out;
        out << "i64:" << static_cast<int>(ri.status) << ":" << rI64 << ":u64:" << static_cast<int>(ru.status) << ":"
            << rU64 << ";";
        rec.checks += 2;
        ShutdownS19aEnv(engine, pool, jit, "l9_64");
        return out.str();
    }
}

void RunS19aLanes(std::uint32_t s19aSeed, const std::string& exportJsonlPath, const std::string& covReportPath) {
    using LaneFn = std::string (*)(const S19aLaneMode&, std::uint32_t, S19aLaneRecord&);
    struct LaneDef {
        const char* id;
        const char* desc;
        const char* scope;
        LaneFn fn;
    };
    std::vector<LaneDef> lanes = {
        {"L0", "thin_guarded_null_epoch_slot_mut", "common", &EvalS19aL0},
        {"L1", "bug13_free_param0_inline", "common", &EvalS19aL1},
        {"L2", "bug14_thin_arg_materialization", "common", &EvalS19aL2},
        {"L3", "ipcp_const_arg_invalidation", "common", &EvalS19aL3},
        {"L4", "pic_pgo_skew_megamorphic", "common", &EvalS19aL4},
        {"L5", "ssa_avx2_sse2_unroll_bce_poll", "common", &EvalS19aL5},
        {"L6", "osr_deopt_discard_reload", "common", &EvalS19aL6},
        {"L7", "reentrancy_host_mutation", "common", &EvalS19aL7},
        {"L8", "exceptions_throw_after_mutation", "common", &EvalS19aL8},
        {"L9", "numeric_extremes", "common", &EvalS19aL9},
    };
    if constexpr (sizeof(void*) == 8) {
        lanes.push_back({"L9_x64", "numeric_extremes_x64", "x64", &EvalS19aL9X64});
    }
    const std::array<S19aLaneMode, 7> kModes = {{
        {"m0", JitMode::Off, BackendVariant::Legacy},
        {"m1", JitMode::SafeFast, BackendVariant::Legacy},
        {"m2_legacy", JitMode::MaxPerf, BackendVariant::Legacy},
        {"m2_ssa", JitMode::MaxPerf, BackendVariant::SsaAvx2},
        {"m2_ssa_sse2", JitMode::MaxPerf, BackendVariant::SsaSse2},
        {"m3_legacy", JitMode::AdaptiveAuto, BackendVariant::Legacy},
        {"m3_ssa_auto", JitMode::AdaptiveAuto, BackendVariant::SsaAuto},
    }};

    const char* archLabel = (sizeof(void*) == 8) ? "x64" : "x86";
    std::vector<S19aLaneRecord> records;
    std::ostringstream digestAcc;
    std::ostringstream commonDigestAcc;
    std::ostringstream x64DigestAcc;
    std::ostringstream cov;
    cov << "# Stage 19A Targeted Lanes Coverage (schema=s19a-lanes-v2 arch=" << archLabel << " seed=" << s19aSeed
        << ")\n"
        << "| Lane | Scope | Description | Modes | Checks | ThinGuarded | SsaTier2 | TgBails | SpecHits | SpecMisses | "
           "Demotions |\n"
        << "| --- | --- | --- | ---: | ---: | --- | --- | ---: | ---: | ---: | ---: |\n";

    int commonLanes = 0;
    int x64Lanes = 0;
    int commonChecks = 0;
    int x64Checks = 0;
    int totalChecks = 0;
    for (const auto& ld : lanes) {
        const bool isX64 = (std::string(ld.scope) == "x64");
        if (isX64) {
            ++x64Lanes;
        } else {
            ++commonLanes;
        }
        S19aLaneRecord refRec;
        refRec.lane = ld.id;
        refRec.scope = ld.scope;
        refRec.modeLabel = kModes[0].label;
        const std::string refBody = ld.fn(kModes[0], s19aSeed, refRec);
        refRec.digest = RunS19aTraceDigest(ld.id, refBody);
        records.push_back(refRec);
        const std::string lineDigest = std::string(ld.id) + ":m0:" + refRec.digest + "\n";
        digestAcc << lineDigest;
        if (isX64) {
            x64DigestAcc << lineDigest;
            x64Checks += refRec.checks;
        } else {
            commonDigestAcc << lineDigest;
            commonChecks += refRec.checks;
        }
        totalChecks += refRec.checks;

        bool anyTg = false;
        bool anySsa = false;
        std::uint32_t sumTgBails = 0;
        std::uint32_t sumSpecHits = 0;
        std::uint32_t sumSpecMiss = 0;
        std::uint32_t sumDemotes = 0;
        int laneChecks = refRec.checks;

        for (std::size_t mi = 1; mi < kModes.size(); ++mi) {
            S19aLaneRecord mRec;
            mRec.lane = ld.id;
            mRec.scope = ld.scope;
            mRec.modeLabel = kModes[mi].label;
            const std::string gotBody = ld.fn(kModes[mi], s19aSeed, mRec);
            CheckS19aLaneDigest(ld.id, refBody, gotBody, kModes[mi].label);
            mRec.digest = RunS19aTraceDigest(ld.id, gotBody);
            records.push_back(mRec);
            const std::string mDigest = std::string(ld.id) + ":" + mRec.modeLabel + ":" + mRec.digest + "\n";
            digestAcc << mDigest;
            if (isX64) {
                x64DigestAcc << mDigest;
                x64Checks += mRec.checks;
            } else {
                commonDigestAcc << mDigest;
                commonChecks += mRec.checks;
            }
            anyTg = anyTg || mRec.hasThinGuarded;
            anySsa = anySsa || mRec.usedSsaTier2;
            sumTgBails += mRec.thinGuardedBails;
            sumSpecHits += mRec.specHits;
            sumSpecMiss += mRec.specMisses;
            sumDemotes += mRec.demotions;
            laneChecks += mRec.checks;
            totalChecks += mRec.checks;
        }
        cov << "| " << ld.id << " | " << ld.scope << " | " << ld.desc << " | " << kModes.size() << " | " << laneChecks
            << " | " << (anyTg ? "yes" : "no") << " | " << (anySsa ? "yes" : "no") << " | " << sumTgBails << " | "
            << sumSpecHits << " | " << sumSpecMiss << " | " << sumDemotes << " |\n";
#if defined(HL_JIT_TEST_OBSERVER) && HL_JIT_TEST_OBSERVER
        if (std::string(ld.id) == "L0") {
            Require(anyTg && sumTgBails >= 1u,
                    "L0 must exercise thin_guarded and record ThinGuardedBail (anyTg=" + std::to_string(anyTg ? 1 : 0) +
                        " bails=" + std::to_string(sumTgBails) + ")");
        }
#endif
    }

    const std::string commonDigest = Sha256Hex(commonDigestAcc.str());
    const std::string x64Digest = (x64Lanes > 0) ? Sha256Hex(x64DigestAcc.str()) : "";
    const std::string s19aDigest = Sha256Hex(digestAcc.str());
    Require(!commonDigest.empty() && !s19aDigest.empty(), "s19a digest empty");

    if (!exportJsonlPath.empty()) {
        std::ofstream jf(exportJsonlPath, std::ios::trunc);
        Require(jf.is_open(), "Cannot open --s19a-export-jsonl: " + exportJsonlPath);
        jf << "{\"type\":\"header\",\"schema\":\"s19a-lanes-v2\",\"arch\":\"" << archLabel << "\",\"seed\":" << s19aSeed
           << ",\"lanes\":" << lanes.size() << ",\"commonLanes\":" << commonLanes << ",\"x64Lanes\":" << x64Lanes
           << ",\"modes\":" << kModes.size() << ",\"commonChecks\":" << commonChecks << ",\"x64Checks\":" << x64Checks
           << ",\"commonDigest\":\"" << commonDigest << "\",\"x64Digest\":\"" << x64Digest << "\",\"s19aDigest\":\""
           << s19aDigest << "\"}\n";
        for (const auto& r : records) {
            jf << "{\"type\":\"lane\",\"lane\":\"" << r.lane << "\",\"scope\":\"" << r.scope << "\",\"mode\":\""
               << r.modeLabel << "\",\"checks\":" << r.checks << ",\"digest\":\"" << r.digest
               << "\",\"hasThinGuarded\":" << (r.hasThinGuarded ? "true" : "false")
               << ",\"usedSsaTier2\":" << (r.usedSsaTier2 ? "true" : "false")
               << ",\"thinGuardedBails\":" << r.thinGuardedBails << ",\"specHits\":" << r.specHits
               << ",\"specMisses\":" << r.specMisses << ",\"demotions\":" << r.demotions << "}\n";
        }
        jf.flush();
        Require(jf.good(), "Failed flushing --s19a-export-jsonl");
    }
    if (!covReportPath.empty()) {
        std::ofstream cf(covReportPath, std::ios::trunc);
        Require(cf.is_open(), "Cannot open --s19a-coverage-report: " + covReportPath);
        cf << cov.str();
        cf.flush();
        Require(cf.good(), "Failed flushing --s19a-coverage-report");
    }
    std::cout << "[stage18_diff_fuzzer] S19A_LANES PASS schema=s19a-lanes-v2 arch=" << archLabel << " seed=" << s19aSeed
              << " lanes=" << lanes.size() << " commonLanes=" << commonLanes << " x64Lanes=" << x64Lanes
              << " modes=" << kModes.size() << " checks=" << totalChecks << " commonChecks=" << commonChecks
              << " x64Checks=" << x64Checks << " commonDigest=" << commonDigest.substr(0, 16)
              << " x64Digest=" << (x64Digest.empty() ? "none" : x64Digest.substr(0, 16))
              << " s19aDigest=" << s19aDigest.substr(0, 16) << "\n";
}

} // namespace hl::scripting::tests::stage18_fuzz

int main(int argc, char** argv) {
    using namespace hl::scripting;
    using namespace hl::scripting::tests::stage18_fuzz;

    int count = 64;
    std::uint32_t seed = 0x518F0021u;
    std::string dumpDir;
    std::string exportTracesPath;
    std::string compareTracesPath;
    std::string exportManifestPath;
    std::string pathEvidencePath;
    std::string coverageReportPath;
    std::string modeFilter = "all";
    BackendVariant backendVariant = BackendVariant::Legacy;
    bool runSelfTest = false;
    bool runTimeoutLane = false;
    bool runS19aLanes = false;
    bool runS19aOnly = false;
    std::uint32_t s19aSeed = 0x519AF00Du;
    std::string s19aExportJsonlPath;
    std::string s19aCoverageReportPath;
    bool checkFastPath = true;
    bool checkCoverage = true;

    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "--timeout-child-m1") {
            RunWatchdogTimeoutChild(1);
            return 0;
        }
        if (arg == "--timeout-child-m3") {
            RunWatchdogTimeoutChild(3);
            return 0;
        }
        if (arg == "--count" && i + 1 < argc) {
            count = std::max(1, std::atoi(argv[++i]));
        } else if (arg == "--seed" && i + 1 < argc) {
            seed = static_cast<std::uint32_t>(std::strtoul(argv[++i], nullptr, 0));
        } else if (arg == "--dump-failure" && i + 1 < argc) {
            dumpDir = argv[++i];
        } else if (arg == "--export-traces") {
            Require(i + 1 < argc && argv[i + 1][0] != '\0', "Missing value for --export-traces");
            exportTracesPath = argv[++i];
        } else if (arg == "--compare-traces") {
            Require(i + 1 < argc && argv[i + 1][0] != '\0', "Missing value for --compare-traces");
            compareTracesPath = argv[++i];
        } else if (arg == "--export-manifest") {
            Require(i + 1 < argc && argv[i + 1][0] != '\0', "Missing value for --export-manifest");
            exportManifestPath = argv[++i];
        } else if (arg == "--path-evidence") {
            Require(i + 1 < argc && argv[i + 1][0] != '\0', "Missing value for --path-evidence");
            pathEvidencePath = argv[++i];
        } else if (arg == "--coverage-report" && i + 1 < argc) {
            coverageReportPath = argv[++i];
        } else if (arg == "--mode" && i + 1 < argc) {
            modeFilter = argv[++i];
        } else if (arg == "--backend-variant" && i + 1 < argc) {
            backendVariant = ParseBackendVariant(argv[++i]);
        } else if (arg == "--s19a-lanes") {
            runS19aLanes = true;
        } else if (arg == "--s19a-only") {
            runS19aLanes = true;
            runS19aOnly = true;
        } else if (arg == "--s19a-seed" && i + 1 < argc) {
            s19aSeed = static_cast<std::uint32_t>(std::strtoul(argv[++i], nullptr, 0));
        } else if (arg == "--s19a-export-jsonl") {
            Require(i + 1 < argc && argv[i + 1][0] != '\0', "Missing value for --s19a-export-jsonl");
            s19aExportJsonlPath = argv[++i];
        } else if (arg == "--s19a-coverage-report" && i + 1 < argc) {
            s19aCoverageReportPath = argv[++i];
        } else if (arg == "--self-test") {
            runSelfTest = true;
        } else if (arg == "--timeout-lane") {
            runTimeoutLane = true;
        } else if (arg == "--no-fast-path-check") {
            checkFastPath = false;
        } else if (arg == "--no-coverage-check") {
            checkCoverage = false;
        }
    }

    if (runSelfTest) {
        RunSelfTest();
    }
    if (runTimeoutLane) {
        RunTimeoutLane(argv[0]);
    }
    if (runS19aLanes) {
        RunS19aLanes(s19aSeed, s19aExportJsonlPath, s19aCoverageReportPath);
        if (runS19aOnly) {
            return 0;
        }
    }

    ExecLedger ledger;
    g_independentExecuteCalls = 0;
    g_warmupExecCalls = 0;

    const std::vector<FuzzCase> corpus = GenerateUniqueCorpus(seed, count, ledger.dedupRejected, ledger.refillAttempts);
    ledger.uniqueProgramsAdmitted = corpus.size();
    const std::string corpusDigest = ComputeCorpusDigest(corpus);
    const std::string expectedTraceHdr = MakeTraceHeader(seed, count, modeFilter, corpusDigest, BuildPatchTag());

    std::vector<std::array<ExpectedPathContract, 4>> caseContracts(corpus.size());
    std::ofstream pathEvOut;
    if (!pathEvidencePath.empty()) {
        pathEvOut.open(pathEvidencePath, std::ios::trunc);
        Require(pathEvOut.is_open(), "Cannot open --path-evidence file: " + pathEvidencePath);
    }

    std::ofstream exportOut;
    if (!exportTracesPath.empty()) {
        exportOut.open(exportTracesPath, std::ios::trunc);
        Require(exportOut.is_open(), "Cannot open --export-traces file: " + exportTracesPath);
        exportOut << expectedTraceHdr << "\n";
    }

    const bool compareRequested = !compareTracesPath.empty();
    std::vector<std::string> refCompareLines;
    std::vector<std::string> gotCompareLines;
    if (compareRequested) {
        std::string loadErr;
        Require(ValidateAndLoadTraceFile(compareTracesPath, expectedTraceHdr, refCompareLines, loadErr), loadErr);
    }

    std::array<std::array<std::array<BucketStats, 4>, kSubcasesPerFamily>, kNumFamilies> cov{};
    std::uint64_t totalTier2LiveM2 = 0;
    std::uint64_t totalTier2LiveM3 = 0;
    const bool runAll = (modeFilter == "all");
    const bool runM0Only = (modeFilter == "m0");

    auto recordPathAndCheck = [&](const FuzzCase& fc, JitMode mode, const RunOutcome& r) {
        const int mi = static_cast<int>(mode);
        auto& b = cov[fc.family][fc.subcase][mi];
        ++b.executed;
        if (r.status == ExecutionStatus::Exception && fc.expectException) {
            ++b.rejected;
        }
#if defined(HL_JIT_TEST_OBSERVER) && HL_JIT_TEST_OBSERVER
        b.tier1Obs += static_cast<int>(r.path.tier1Entries > 0 ? 1 : 0);
        b.tier2LiveObs += static_cast<int>(r.path.tier2LiveGenEntries > 0 ? 1 : 0);
        b.specHits += static_cast<int>(r.path.specHits > 0 ? 1 : 0);
        b.specMisses += static_cast<int>(r.path.specMisses > 0 ? 1 : 0);
        b.fallbackBails += static_cast<int>(r.path.fallbackBails > 0 ? 1 : 0);
        b.demotions += static_cast<int>(r.path.demotions > 0 ? 1 : 0);
        if (mode == JitMode::MaxPerf) {
            totalTier2LiveM2 += r.path.tier2LiveGenEntries;
        } else if (mode == JitMode::AdaptiveAuto) {
            totalTier2LiveM3 += r.path.tier2LiveGenEntries;
        }
        if (pathEvOut.is_open()) {
            pathEvOut << SerializePathEvidenceLine(fc, mode, r) << "\n";
        }
        if (checkFastPath) {
            std::string pathErr;
            if (!CheckPathContract(r.expectedContract, r.path, pathErr)) {
                Require(false, fc.name + " transform=" + std::to_string(fc.transform) + " mode=" + std::to_string(mi) +
                                   " contract=" + PathContractName(r.expectedContract.kind) +
                                   " fallbackPolicy=" + FallbackPolicyName(r.expectedContract.fallbackPolicy) +
                                   " activeTier=" + std::to_string(r.path.activeTier) + " t1=" +
                                   std::to_string(r.path.tier1Entries) + " t2=" + std::to_string(r.path.tier2Entries) +
                                   " t2live=" + std::to_string(r.path.tier2LiveGenEntries) +
                                   " t2stale=" + std::to_string(r.path.tier2StaleGenEntries) +
                                   " bails=" + std::to_string(r.path.fallbackBails) +
                                   " demotions=" + std::to_string(r.path.demotions) +
                                   " osrFailed=" + std::to_string(r.path.osrFailed ? 1 : 0) +
                                   " warmup=" + std::to_string(r.path.warmupCallsUsed) + ": " + pathErr);
            }
        }
#else
        (void)checkFastPath;
#endif
    };

    for (const FuzzCase& fc : corpus) {
        const RunOutcome ref = RunMeasuredCase(ledger, fc, JitMode::Off, ExecKind::Base);
        caseContracts[fc.caseIndex][0] = ref.expectedContract;
        recordPathAndCheck(fc, JitMode::Off, ref);
        VerifyParity(ledger, fc, JitMode::Off, ref, ref, dumpDir);
        const std::string lineM0 = SerializeTraceLine(fc, JitMode::Off, ref);
        if (exportOut.is_open()) {
            exportOut << lineM0 << "\n";
            ++ledger.traceRecordsSerialized;
        }
        if (compareRequested) {
            gotCompareLines.push_back(lineM0);
        }

        if (!runM0Only) {
            for (JitMode m : {JitMode::SafeFast, JitMode::MaxPerf, JitMode::AdaptiveAuto}) {
                const int mi = static_cast<int>(m);
                if (!runAll && modeFilter != ("m" + std::to_string(mi))) {
                    continue;
                }
                const RunOutcome r = RunMeasuredCase(ledger, fc, m, ExecKind::Base, backendVariant);
                caseContracts[fc.caseIndex][mi] = r.expectedContract;
                recordPathAndCheck(fc, m, r);
                VerifyParity(ledger, fc, m, ref, r, dumpDir);
                const std::string lineM = SerializeTraceLine(fc, m, r);
                if (exportOut.is_open()) {
                    exportOut << lineM << "\n";
                    ++ledger.traceRecordsSerialized;
                }
                if (compareRequested) {
                    gotCompareLines.push_back(lineM);
                }
            }

            if (runAll && (fc.caseIndex / kNumFamilies) < 4) {
                const int xform = 1 + ((fc.caseIndex + (fc.caseIndex / kNumFamilies)) % 4);
                FuzzCase alignedMeta = MakeGeneratedCase(seed, fc.caseIndex, xform, fc.admitAttempt);
                const RunOutcome mRef = RunMeasuredCase(ledger, alignedMeta, JitMode::Off, ExecKind::MetaM0);
                VerifyParity(ledger, alignedMeta, JitMode::Off, ref, mRef, dumpDir, false);
                if (alignedMeta.expectException && alignedMeta.expectedExcLine > 0) {
                    Require(mRef.excLine == alignedMeta.expectedExcLine,
                            "Metamorphic line-offset mapping mismatch on " + alignedMeta.name);
                }
                for (JitMode m : {JitMode::SafeFast, JitMode::MaxPerf, JitMode::AdaptiveAuto}) {
                    const RunOutcome mr = RunMeasuredCase(ledger, alignedMeta, m, ExecKind::MetaJit, backendVariant);
                    VerifyParity(ledger, alignedMeta, m, mRef, mr, dumpDir, true);
#if defined(HL_JIT_TEST_OBSERVER) && HL_JIT_TEST_OBSERVER
                    if (checkFastPath) {
                        std::string pathErr;
                        if (!CheckPathContract(mr.expectedContract, mr.path, pathErr)) {
                            Require(false, "Metamorphic path check failed on " + alignedMeta.name +
                                               " mode=" + std::to_string(static_cast<int>(m)) + ": " + pathErr);
                        }
                    }
#endif
                }
            }
        }
    }

    if (!exportManifestPath.empty()) {
        WriteManifest(exportManifestPath, seed, corpus, corpusDigest, caseContracts);
    }
    if (pathEvOut.is_open()) {
        pathEvOut.flush();
        Require(pathEvOut.good(), "Failed flushing --path-evidence stream: " + pathEvidencePath);
    }

    if (exportOut.is_open()) {
        exportOut.flush();
        Require(exportOut.good(), "Failed flushing --export-traces stream: " + exportTracesPath);
    }

    if (compareRequested) {
        std::string cmpErr;
        Require(CompareSerializedTraces(refCompareLines, gotCompareLines, cmpErr), cmpErr);
        ledger.traceRecordsCompared = gotCompareLines.size();
    }

    const std::size_t sumBase =
        ledger.baseExecutions[0] + ledger.baseExecutions[1] + ledger.baseExecutions[2] + ledger.baseExecutions[3];
    Require(ledger.totalMeasuredExecutions ==
                sumBase + ledger.metamorphicM0Executions + ledger.metamorphicJitExecutions,
            "ExecLedger internal sum mismatch");
    Require(ledger.totalMeasuredExecutions == g_independentExecuteCalls,
            "ExecLedger vs independent execute call counter mismatch");
    if (exportOut.is_open()) {
        Require(ledger.traceRecordsSerialized == sumBase, "Serialized base trace count mismatch");
    }

    std::ostringstream tbl;
    tbl << "# Stage 18.8-v3 Observed Execution Coverage (rev=" << kGeneratorRevision << " seed=" << seed
        << " corpus=" << corpusDigest.substr(0, 16) << ")\n"
        << "| Family | Subcase | M0 exec | M1 exec/t1/t2 | M2 exec/t2live/hit/miss/bail | M3 "
           "exec/t1/t2live/hit/miss/bail/demote |\n"
        << "| --- | --- | ---: | ---: | ---: | ---: |\n";
    for (int f = 0; f < kNumFamilies; ++f) {
        for (int s = 0; s < kSubcasesPerFamily; ++s) {
            const auto& b0 = cov[f][s][0];
            const auto& b1 = cov[f][s][1];
            const auto& b2 = cov[f][s][2];
            const auto& b3 = cov[f][s][3];
            tbl << "| F" << f << " | S" << s << " | " << b0.executed << " | " << b1.executed << "/" << b1.tier1Obs
                << "/" << b1.tier2LiveObs << " | " << b2.executed << "/" << b2.tier2LiveObs << "/" << b2.specHits << "/"
                << b2.specMisses << "/" << b2.fallbackBails << " | " << b3.executed << "/" << b3.tier1Obs << "/"
                << b3.tier2LiveObs << "/" << b3.specHits << "/" << b3.specMisses << "/" << b3.fallbackBails << "/"
                << b3.demotions << " |\n";
            if (checkCoverage && count >= kNumFamilies * kSubcasesPerFamily) {
                Require(b0.executed > 0, "Missing M0 bucket F" + std::to_string(f) + "S" + std::to_string(s));
                if (runAll) {
                    Require(b1.executed > 0 && b2.executed > 0 && b3.executed > 0,
                            "Missing JIT bucket F" + std::to_string(f) + "S" + std::to_string(s));
                }
            }
        }
    }
    if (!coverageReportPath.empty()) {
        std::ofstream covOut(coverageReportPath, std::ios::trunc);
        Require(covOut.is_open(), "Cannot open --coverage-report: " + coverageReportPath);
        covOut << tbl.str();
        covOut.flush();
        Require(covOut.good(), "Failed flushing --coverage-report");
    }

    std::cout << "[stage18_diff_fuzzer] PASS rev=" << kGeneratorRevision << " seed=" << seed
              << " corpus=" << corpusDigest.substr(0, 16) << " unique_structures=" << ledger.uniqueProgramsAdmitted
              << " dedup_rejected=" << ledger.dedupRejected << " refills=" << ledger.refillAttempts
              << " base_exec=" << sumBase << " meta_m0=" << ledger.metamorphicM0Executions
              << " meta_jit=" << ledger.metamorphicJitExecutions << " total_measured=" << ledger.totalMeasuredExecutions
              << " warmup_exec=" << g_warmupExecCalls << " parity_cmp=" << ledger.parityComparisons
              << " trace_serialized=" << ledger.traceRecordsSerialized
              << " trace_compared=" << ledger.traceRecordsCompared
              << " exc_expected=" << ledger.expectedRuntimeExceptions << " t2_live_m2=" << totalTier2LiveM2
              << " t2_live_m3=" << totalTier2LiveM3 << "\n";
    return 0;
}
