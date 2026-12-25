#pragma once

#include <optional>
#include <string>
#include <vector>

namespace hl::scripting {

struct RangeMeta {
    double minVal = 0.0;
    double maxVal = 0.0;
};

struct ParsedMetadata {
    std::optional<std::string> name;
    std::optional<std::string> overrideTarget;
    std::optional<int> priority;
    std::optional<std::string> entityClassname;
    std::vector<std::string> replaceEntityClassnames;
    std::optional<std::string> factoryFunc;
    std::optional<std::string> keyValue;
    std::optional<RangeMeta> range;
    std::optional<std::string> hookName;
    std::optional<std::string> commandName;
    std::optional<std::string> replaceHudElement;
    std::optional<std::string> hookMessage;
    std::optional<std::string> hookEvent;
    bool serverOnly = false;
    bool clientAllowed = false;
    bool save = false;
    bool saveField = false;
    bool gameRules = false;

    bool Empty() const noexcept {
        return !name && !overrideTarget && !priority && !entityClassname && replaceEntityClassnames.empty() &&
               !factoryFunc && !keyValue && !range && !hookName && !commandName && !replaceHudElement && !hookMessage &&
               !hookEvent && !serverOnly && !clientAllowed && !save && !saveField && !gameRules;
    }
};

class ScriptMetadataParser {
public:
    static bool ParseOne(const std::string& rawTag, ParsedMetadata& out, std::string& outError);
    static bool ParseList(const std::vector<std::string>& rawTags, ParsedMetadata& out, std::string& outError);
};

} // namespace hl::scripting
