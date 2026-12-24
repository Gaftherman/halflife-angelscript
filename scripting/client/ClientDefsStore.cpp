#include "scripting/client/ClientDefsStore.h"

#include <sstream>

namespace hl::scripting::client {

void ClientDefsStore::Bucket::Clear() noexcept {
    strings.clear();
    floats.clear();
    ints.clear();
}

std::size_t ClientDefsStore::Bucket::Count() const noexcept {
    return strings.size() + floats.size() + ints.size();
}

void ClientDefsStore::SetString(const std::string& key, const std::string& value, DefScope scope) {
    if (key.empty()) {
        return;
    }
    Bucket& b = (scope == DefScope::Map) ? m_map : m_global;
    b.strings[key] = value;
}

void ClientDefsStore::SetFloat(const std::string& key, float value, DefScope scope) {
    if (key.empty()) {
        return;
    }
    Bucket& b = (scope == DefScope::Map) ? m_map : m_global;
    b.floats[key] = value;
}

void ClientDefsStore::SetInt(const std::string& key, int value, DefScope scope) {
    if (key.empty()) {
        return;
    }
    Bucket& b = (scope == DefScope::Map) ? m_map : m_global;
    b.ints[key] = value;
}

std::string ClientDefsStore::GetString(const std::string& key, const std::string& fallback) const {
    if (auto it = m_map.strings.find(key); it != m_map.strings.end()) {
        return it->second;
    }
    if (auto it = m_global.strings.find(key); it != m_global.strings.end()) {
        return it->second;
    }
    return fallback;
}

float ClientDefsStore::GetFloat(const std::string& key, float fallback) const {
    if (auto it = m_map.floats.find(key); it != m_map.floats.end()) {
        return it->second;
    }
    if (auto it = m_global.floats.find(key); it != m_global.floats.end()) {
        return it->second;
    }
    return fallback;
}

int ClientDefsStore::GetInt(const std::string& key, int fallback) const {
    if (auto it = m_map.ints.find(key); it != m_map.ints.end()) {
        return it->second;
    }
    if (auto it = m_global.ints.find(key); it != m_global.ints.end()) {
        return it->second;
    }
    return fallback;
}

bool ClientDefsStore::Has(const std::string& key) const {
    return m_map.strings.count(key) > 0 || m_map.floats.count(key) > 0 || m_map.ints.count(key) > 0 ||
           m_global.strings.count(key) > 0 || m_global.floats.count(key) > 0 || m_global.ints.count(key) > 0;
}

void ClientDefsStore::ClearMapScoped() noexcept {
    m_map.Clear();
}

void ClientDefsStore::ClearAll() noexcept {
    m_map.Clear();
    m_global.Clear();
}

std::size_t ClientDefsStore::CountMapScoped() const noexcept {
    return m_map.Count();
}

std::size_t ClientDefsStore::CountGlobal() const noexcept {
    return m_global.Count();
}

std::string ClientDefsStore::FormatSummary() const {
    std::ostringstream oss;
    oss << "[cl_as] defs global=" << m_global.Count() << " map=" << m_map.Count();
    for (const auto& [k, v] : m_map.strings) {
        oss << " map." << k << "=\"" << v << "\"";
    }
    for (const auto& [k, v] : m_map.ints) {
        oss << " map." << k << "=" << v;
    }
    for (const auto& [k, v] : m_map.floats) {
        oss << " map." << k << "=" << v;
    }
    return oss.str();
}

} // namespace hl::scripting::client
