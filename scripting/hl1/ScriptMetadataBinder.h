#pragma once

#include <cstdint>
#include <string>

#include <angelscript.h>

class CScriptBuilder;

namespace hl::scripting {

class ScriptDispatchRegistry;
class ScriptEntityRegistry;
class ScriptHookRegistry;
class EntityFactoryHook;

class ScriptMetadataBinder {
public:
    static bool BindModule(std::uint64_t moduleId, const std::string& logicalModuleName, asIScriptEngine& engine,
                           asIScriptModule& module, CScriptBuilder& builder, ScriptHookRegistry& hooks,
                           ScriptDispatchRegistry* dispatch, ScriptEntityRegistry* entities, std::string& outError,
                           EntityFactoryHook* entityReplacements = nullptr);
};

} // namespace hl::scripting
