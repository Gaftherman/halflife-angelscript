#include "scripting/core/ScriptMetadata.h"

#include <cctype>
#include <cerrno>
#include <cmath>
#include <cstdlib>
#include <limits>

namespace hl::scripting {

namespace metadata_detail {

std::string Trim(const std::string& s) {
    std::size_t a = 0;
    while (a < s.size() && std::isspace(static_cast<unsigned char>(s[a]))) {
        ++a;
    }
    std::size_t b = s.size();
    while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1]))) {
        --b;
    }
    return s.substr(a, b - a);
}

bool IsIdentChar(char c) noexcept {
    const unsigned char u = static_cast<unsigned char>(c);
    return std::isalnum(u) || u == '_';
}

bool IsValidIdentifier(const std::string& s) noexcept {
    if (s.empty()) {
        return false;
    }
    const unsigned char first = static_cast<unsigned char>(s[0]);
    if (!std::isalpha(first) && first != '_') {
        return false;
    }
    for (char c : s) {
        if (!IsIdentChar(c)) {
            return false;
        }
    }
    return true;
}

bool ParseQuotedArg(const std::string& inner, std::string& outValue, std::string& outError) {
    const std::string t = Trim(inner);
    if (t.size() < 2 || t.front() != '"' || t.back() != '"') {
        outError = "Expected quoted string argument, got: " + t;
        return false;
    }
    outValue.clear();
    outValue.reserve(t.size() - 2);
    for (std::size_t i = 1; i + 1 < t.size(); ++i) {
        const char ch = t[i];
        if (ch == '\\') {
            if (i + 2 >= t.size()) {
                outError = "Incomplete escape sequence in string metadata";
                return false;
            }
            const char next = t[++i];
            if (next == '"' || next == '\\') {
                outValue.push_back(next);
            } else if (next == 'n') {
                outValue.push_back('\n');
            } else if (next == 't') {
                outValue.push_back('\t');
            } else {
                outError = std::string("Unsupported escape sequence '\\") + next + "' in metadata";
                return false;
            }
        } else if (ch == '"') {
            outError = "Unexpected unescaped quote in metadata string";
            return false;
        } else {
            outValue.push_back(ch);
        }
    }
    return true;
}

bool ParseStrictInt(const std::string& raw, int& outVal) noexcept {
    const std::string t = Trim(raw);
    if (t.empty()) {
        return false;
    }
    errno = 0;
    char* end = nullptr;
    const long v = std::strtol(t.c_str(), &end, 10);
    if (errno == ERANGE || end == t.c_str() || *end != '\0') {
        return false;
    }
    if (v < std::numeric_limits<int>::min() || v > std::numeric_limits<int>::max()) {
        return false;
    }
    outVal = static_cast<int>(v);
    return true;
}

bool ParseStrictDouble(const std::string& raw, double& outVal) noexcept {
    const std::string t = Trim(raw);
    if (t.empty()) {
        return false;
    }
    errno = 0;
    char* end = nullptr;
    const double v = std::strtod(t.c_str(), &end);
    if (errno == ERANGE || end == t.c_str() || *end != '\0' || !std::isfinite(v)) {
        return false;
    }
    outVal = v;
    return true;
}

bool ParseParenArgs(const std::string& tag, const std::string& tagName, std::string& outInner, std::string& outError) {
    const std::string rest = Trim(tag.substr(tagName.size()));
    if (rest.size() < 2 || rest.front() != '(' || rest.back() != ')') {
        outError = "Expected '(' and ')' for metadata tag [" + tagName + "]";
        return false;
    }
    outInner = rest.substr(1, rest.size() - 2);
    return true;
}

bool AssignUniqueString(std::optional<std::string>& slot, const std::string& value, const char* tagName,
                        std::string& outError) {
    if (slot.has_value()) {
        outError = std::string("Duplicate metadata tag [") + tagName + "]";
        return false;
    }
    if (value.empty()) {
        outError = std::string("Metadata tag [") + tagName + "] cannot be empty";
        return false;
    }
    slot = value;
    return true;
}

} // namespace metadata_detail
using namespace metadata_detail;

bool ScriptMetadataParser::ParseOne(const std::string& rawTag, ParsedMetadata& out, std::string& outError) {
    outError.clear();
    std::string tag = Trim(rawTag);
    if (tag.size() >= 2 && tag.front() == '[' && tag.back() == ']') {
        tag = Trim(tag.substr(1, tag.size() - 2));
    }
    if (tag.empty()) {
        outError = "Empty metadata tag";
        return false;
    }

    std::size_t nameEnd = 0;
    while (nameEnd < tag.size() && IsIdentChar(tag[nameEnd])) {
        ++nameEnd;
    }
    if (nameEnd == 0) {
        outError = "Invalid metadata tag syntax: " + tag;
        return false;
    }
    const std::string tagName = tag.substr(0, nameEnd);
    const std::string rest = Trim(tag.substr(nameEnd));

    if (tagName == "ServerOnly") {
        if (!rest.empty()) {
            outError = "[ServerOnly] does not accept arguments";
            return false;
        }
        if (out.clientAllowed) {
            outError = "Conflicting metadata tags [ServerOnly] and [ClientAllowed]";
            return false;
        }
        out.serverOnly = true;
        return true;
    }
    if (tagName == "ClientAllowed") {
        if (!rest.empty()) {
            outError = "[ClientAllowed] does not accept arguments";
            return false;
        }
        if (out.serverOnly) {
            outError = "Conflicting metadata tags [ServerOnly] and [ClientAllowed]";
            return false;
        }
        out.clientAllowed = true;
        return true;
    }
    if (tagName == "Save") {
        if (!rest.empty()) {
            outError = "[Save] does not accept arguments";
            return false;
        }
        out.save = true;
        return true;
    }
    if (tagName == "SaveField") {
        if (!rest.empty()) {
            outError = "[SaveField] does not accept arguments";
            return false;
        }
        out.saveField = true;
        return true;
    }
    if (tagName == "GameRules") {
        if (!rest.empty()) {
            outError = "[GameRules] does not accept arguments";
            return false;
        }
        out.gameRules = true;
        return true;
    }
    if (tagName == "Name") {
        std::string inner, val;
        if (!ParseParenArgs(tag, tagName, inner, outError) || !ParseQuotedArg(inner, val, outError)) {
            return false;
        }
        return AssignUniqueString(out.name, val, "Name", outError);
    }
    if (tagName == "Override") {
        std::string inner, val;
        if (!ParseParenArgs(tag, tagName, inner, outError) || !ParseQuotedArg(inner, val, outError)) {
            return false;
        }
        return AssignUniqueString(out.overrideTarget, val, "Override", outError);
    }
    if (tagName == "Entity") {
        std::string inner, val;
        if (!ParseParenArgs(tag, tagName, inner, outError) || !ParseQuotedArg(inner, val, outError)) {
            return false;
        }
        return AssignUniqueString(out.entityClassname, val, "Entity", outError);
    }
    if (tagName == "ReplaceEntity") {
        std::string inner, val;
        if (!ParseParenArgs(tag, tagName, inner, outError) || !ParseQuotedArg(inner, val, outError)) {
            return false;
        }
        if (val.empty()) {
            outError = "Metadata tag [ReplaceEntity] cannot be empty";
            return false;
        }
        for (const std::string& existing : out.replaceEntityClassnames) {
            if (existing == val) {
                outError = "Duplicate metadata tag [ReplaceEntity(\"" + val + "\")]";
                return false;
            }
        }
        out.replaceEntityClassnames.push_back(val);
        return true;
    }
    if (tagName == "KeyValue") {
        std::string inner, val;
        if (!ParseParenArgs(tag, tagName, inner, outError) || !ParseQuotedArg(inner, val, outError)) {
            return false;
        }
        return AssignUniqueString(out.keyValue, val, "KeyValue", outError);
    }
    if (tagName == "Hook") {
        std::string inner, val;
        if (!ParseParenArgs(tag, tagName, inner, outError) || !ParseQuotedArg(inner, val, outError)) {
            return false;
        }
        return AssignUniqueString(out.hookName, val, "Hook", outError);
    }
    if (tagName == "Command") {
        std::string inner, val;
        if (!ParseParenArgs(tag, tagName, inner, outError) || !ParseQuotedArg(inner, val, outError)) {
            return false;
        }
        return AssignUniqueString(out.commandName, val, "Command", outError);
    }
    if (tagName == "ReplaceHud") {
        std::string inner, val;
        if (!ParseParenArgs(tag, tagName, inner, outError) || !ParseQuotedArg(inner, val, outError)) {
            return false;
        }
        return AssignUniqueString(out.replaceHudElement, val, "ReplaceHud", outError);
    }
    if (tagName == "HookMessage") {
        std::string inner, val;
        if (!ParseParenArgs(tag, tagName, inner, outError) || !ParseQuotedArg(inner, val, outError)) {
            return false;
        }
        return AssignUniqueString(out.hookMessage, val, "HookMessage", outError);
    }
    if (tagName == "HookEvent") {
        std::string inner, val;
        if (!ParseParenArgs(tag, tagName, inner, outError) || !ParseQuotedArg(inner, val, outError)) {
            return false;
        }
        return AssignUniqueString(out.hookEvent, val, "HookEvent", outError);
    }
    if (tagName == "Priority") {
        if (out.priority.has_value()) {
            outError = "Duplicate metadata tag [Priority]";
            return false;
        }
        std::string inner;
        if (!ParseParenArgs(tag, tagName, inner, outError)) {
            return false;
        }
        int prio = 0;
        if (!ParseStrictInt(inner, prio)) {
            outError = "Invalid integer in [Priority]: " + Trim(inner);
            return false;
        }
        out.priority = prio;
        return true;
    }
    if (tagName == "range") {
        if (out.range.has_value()) {
            outError = "Duplicate metadata tag [range]";
            return false;
        }
        if (rest.size() < 2 || rest.front() != '[' || rest.back() != ']') {
            outError = "Expected '[range [min, max]]' syntax, got: " + tag;
            return false;
        }
        const std::string inner = rest.substr(1, rest.size() - 2);
        const std::size_t comma = inner.find(',');
        if (comma == std::string::npos || inner.find(',', comma + 1) != std::string::npos) {
            outError = "Expected exactly two comma-separated values in [range [min, max]]";
            return false;
        }
        double minVal = 0.0;
        double maxVal = 0.0;
        if (!ParseStrictDouble(inner.substr(0, comma), minVal) || !ParseStrictDouble(inner.substr(comma + 1), maxVal)) {
            outError = "Invalid numeric bounds in [range]: " + inner;
            return false;
        }
        if (minVal > maxVal) {
            outError = "Invalid [range] where min > max";
            return false;
        }
        out.range = RangeMeta{minVal, maxVal};
        return true;
    }
    if (tagName == "factory") {
        if (out.factoryFunc.has_value()) {
            outError = "Duplicate metadata tag [factory]";
            return false;
        }
        const std::size_t eq = rest.find('=');
        if (eq == std::string::npos) {
            outError = "Expected '[factory func = FuncName]' syntax";
            return false;
        }
        const std::string key = Trim(rest.substr(0, eq));
        const std::string val = Trim(rest.substr(eq + 1));
        if (key != "func" || !IsValidIdentifier(val)) {
            outError = "Invalid [factory] specification: " + tag;
            return false;
        }
        out.factoryFunc = val;
        return true;
    }

    outError = "Unknown metadata tag [" + tagName + "]";
    return false;
}

bool ScriptMetadataParser::ParseList(const std::vector<std::string>& rawTags, ParsedMetadata& out,
                                     std::string& outError) {
    outError.clear();
    out = ParsedMetadata{};
    for (const std::string& tag : rawTags) {
        if (!ParseOne(tag, out, outError)) {
            return false;
        }
    }
    return true;
}

} // namespace hl::scripting
