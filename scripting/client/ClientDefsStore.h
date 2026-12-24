#pragma once

#include <cstddef>
#include <string>
#include <unordered_map>

namespace hl::scripting::client {

enum class DefScope { Global = 0, Map = 1 };

class ClientDefsStore {
public:
    void SetString(const std::string& key, const std::string& value, DefScope scope = DefScope::Map);
    void SetFloat(const std::string& key, float value, DefScope scope = DefScope::Map);
    void SetInt(const std::string& key, int value, DefScope scope = DefScope::Map);

    std::string GetString(const std::string& key, const std::string& fallback = "") const;
    float GetFloat(const std::string& key, float fallback = 0.0f) const;
    int GetInt(const std::string& key, int fallback = 0) const;

    bool Has(const std::string& key) const;
    void ClearMapScoped() noexcept;
    void ClearAll() noexcept;

    std::size_t CountMapScoped() const noexcept;
    std::size_t CountGlobal() const noexcept;
    std::string FormatSummary() const;

private:
    struct Bucket {
        std::unordered_map<std::string, std::string> strings;
        std::unordered_map<std::string, float> floats;
        std::unordered_map<std::string, int> ints;

        void Clear() noexcept;
        std::size_t Count() const noexcept;
    };

    Bucket m_global;
    Bucket m_map;
};

} // namespace hl::scripting::client
