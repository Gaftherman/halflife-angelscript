#include "scripting/hl1/ScriptMetadataBinder.h"

#include <vector>

#include <scriptbuilder/scriptbuilder.h>

#include "scripting/core/ScriptMetadata.h"
#include "scripting/hl1/EntityFactoryHook.h"
#include "scripting/hl1/ScriptDispatchRegistry.h"
#include "scripting/hl1/ScriptEntityRegistry.h"
#include "scripting/hl1/ScriptGameRulesRegistry.h"
#include "scripting/hl1/ScriptHookRegistry.h"

namespace hl::scripting {

namespace metadata_binder_detail {

bool DerivesFrom(asITypeInfo* typeInfo, const char* baseName) noexcept {
    if (typeInfo == nullptr || baseName == nullptr) {
        return false;
    }
    for (asITypeInfo* cur = typeInfo->GetBaseType(); cur != nullptr; cur = cur->GetBaseType()) {
        if (std::string(cur->GetName()) == baseName) {
            return true;
        }
    }
    return false;
}

bool IsSameOrDerivesFrom(asITypeInfo* typeInfo, const char* baseName) noexcept {
    if (typeInfo == nullptr || baseName == nullptr) {
        return false;
    }
    if (std::string(typeInfo->GetName()) == baseName) {
        return true;
    }
    return DerivesFrom(typeInfo, baseName);
}

asIScriptFunction* FindZeroArgFactory(asITypeInfo* typeInfo) noexcept {
    if (typeInfo == nullptr) {
        return nullptr;
    }
    const asUINT count = typeInfo->GetFactoryCount();
    for (asUINT i = 0; i < count; ++i) {
        asIScriptFunction* f = typeInfo->GetFactoryByIndex(i);
        if (f != nullptr && f->GetParamCount() == 0) {
            return f;
        }
    }
    return nullptr;
}

bool ParseServerHookName(const std::string& name, HookType& outType) noexcept {
    if (name == "MapPrecache" || name == "WorldPrecache") {
        outType = HookType::MapPrecache;
        return true;
    }
    if (name == "ServerActivate") {
        outType = HookType::ServerActivate;
        return true;
    }
    if (name == "StartFrame") {
        outType = HookType::StartFrame;
        return true;
    }
    if (name == "EntitySpawn") {
        outType = HookType::EntitySpawn;
        return true;
    }
    if (name == "ClientConnect") {
        outType = HookType::ClientConnect;
        return true;
    }
    if (name == "ClientPutInServer") {
        outType = HookType::ClientPutInServer;
        return true;
    }
    if (name == "ClientDisconnect") {
        outType = HookType::ClientDisconnect;
        return true;
    }
    if (name == "ServerDeactivate") {
        outType = HookType::ServerDeactivate;
        return true;
    }
    return false;
}

bool ValidateHookSignature(asIScriptEngine& engine, HookType type, asIScriptFunction* fn, std::string& outError) {
    if (fn->GetReturnTypeId() != asTYPEID_VOID) {
        outError = std::string("Hook function '") + fn->GetName() + "' must return void";
        return false;
    }
    if (type == HookType::MapPrecache || type == HookType::ServerActivate || type == HookType::StartFrame ||
        type == HookType::ServerDeactivate) {
        if (fn->GetParamCount() != 0) {
            outError = std::string("Hook function '") + fn->GetName() + "' must take 0 parameters";
            return false;
        }
        return true;
    }
    if (type == HookType::EntitySpawn) {
        if (fn->GetParamCount() != 1) {
            outError = std::string("Entity hook '") + fn->GetName() + "' must take 1 parameter (EHANDLE)";
            return false;
        }
        int tid = 0;
        asDWORD flags = 0;
        fn->GetParam(0, &tid, &flags);
        const int ehandleId = engine.GetTypeIdByDecl("EHANDLE");
        if (tid != ehandleId) {
            outError = std::string("Entity hook '") + fn->GetName() + "' parameter must be EHANDLE";
            return false;
        }
        return true;
    }
    if (fn->GetParamCount() != 1) {
        outError = std::string("Client hook '") + fn->GetName() + "' must take 1 parameter (int)";
        return false;
    }
    int tid = 0;
    fn->GetParam(0, &tid, nullptr);
    if (tid != asTYPEID_INT32) {
        outError = std::string("Client hook '") + fn->GetName() + "' parameter must be int";
        return false;
    }
    return true;
}

bool ValidateCommandSignature(asIScriptEngine& engine, asIScriptFunction* fn, std::string& outError) {
    if (fn->GetReturnTypeId() != asTYPEID_VOID || fn->GetParamCount() != 2) {
        outError = std::string("Command '") + fn->GetName() + "' must have signature void f(const string &in, int)";
        return false;
    }
    int tid0 = 0;
    asDWORD fl0 = 0;
    int tid1 = 0;
    fn->GetParam(0, &tid0, &fl0);
    fn->GetParam(1, &tid1, nullptr);
    const int strId = engine.GetTypeIdByDecl("string");
    if (tid0 != strId || (fl0 & asTM_INREF) == 0 || tid1 != asTYPEID_INT32) {
        outError = std::string("Command '") + fn->GetName() + "' must have signature void f(const string &in, int)";
        return false;
    }
    return true;
}

bool ValidateTakeDamageSignature(asIScriptEngine& engine, asIScriptFunction* fn, std::string& outError) {
    if (fn->GetReturnTypeId() != asTYPEID_INT32 || fn->GetParamCount() != 4) {
        outError = std::string("Override method '") + fn->GetName() +
                   "' must have signature int TakeDamage(entvars_t@, entvars_t@, float, int)";
        return false;
    }
    const int evHandleId = engine.GetTypeIdByDecl("entvars_t@");
    int t0 = 0, t1 = 0, t2 = 0, t3 = 0;
    asDWORD f0 = 0, f1 = 0;
    fn->GetParam(0, &t0, &f0);
    fn->GetParam(1, &t1, &f1);
    fn->GetParam(2, &t2, nullptr);
    fn->GetParam(3, &t3, nullptr);
    if (t0 != evHandleId || t1 != evHandleId || f0 != asTM_NONE || f1 != asTM_NONE || t2 != asTYPEID_FLOAT ||
        t3 != asTYPEID_INT32) {
        outError = std::string("Override method '") + fn->GetName() +
                   "' must have signature int TakeDamage(entvars_t@, entvars_t@, float, int)";
        return false;
    }
    return true;
}

bool CollectKeyValues(asITypeInfo* typeInfo, CScriptBuilder& builder, std::vector<KeyValuePropertySpec>& outProps,
                      std::string& outError) {
    const int typeId = typeInfo->GetTypeId();
    const asUINT propCount = typeInfo->GetPropertyCount();
    for (asUINT p = 0; p < propCount; ++p) {
        const auto raw = builder.GetMetadataForTypeProperty(typeId, static_cast<int>(p));
        if (raw.empty()) {
            continue;
        }
        ParsedMetadata pm;
        if (!ScriptMetadataParser::ParseList(raw, pm, outError)) {
            outError = std::string("Property metadata error on ") + typeInfo->GetName() + ": " + outError;
            return false;
        }
        if (pm.gameRules) {
            outError =
                std::string("[GameRules] is only allowed on classes, not properties on '") + typeInfo->GetName() + "'";
            return false;
        }
        if (pm.keyValue.has_value()) {
            int propTypeId = 0;
            if (typeInfo->GetProperty(p, nullptr, &propTypeId) < 0) {
                outError = std::string("Failed to inspect property metadata on ") + typeInfo->GetName();
                return false;
            }
            if (pm.keyValue.has_value()) {
                for (const KeyValuePropertySpec& existing : outProps) {
                    if (existing.keyName == *pm.keyValue) {
                        outError =
                            std::string("Duplicate [KeyValue(\"") + *pm.keyValue + "\")] on " + typeInfo->GetName();
                        return false;
                    }
                }
            }
            KeyValuePropertySpec spec;
            spec.keyName = *pm.keyValue;
            spec.propIndex = static_cast<int>(p);
            spec.typeId = propTypeId;
            if (pm.range.has_value()) {
                spec.hasRange = true;
                spec.minVal = pm.range->minVal;
                spec.maxVal = pm.range->maxVal;
            }
            outProps.push_back(std::move(spec));
        } else if (pm.range.has_value()) {
            outError = std::string("[range] requires [KeyValue] on ") + typeInfo->GetName();
            return false;
        }
    }
    return true;
}

bool CollectSaveFields(asIScriptEngine& engine, asITypeInfo* typeInfo, CScriptBuilder& builder,
                       std::vector<SaveFieldSpec>& outFields, std::string& outError) {
    const int typeId = typeInfo->GetTypeId();
    const int strTypeId = engine.GetTypeIdByDecl("string");
    const int vecTypeId = engine.GetTypeIdByDecl("Vector");
    const asUINT propCount = typeInfo->GetPropertyCount();
    for (asUINT p = 0; p < propCount; ++p) {
        const auto raw = builder.GetMetadataForTypeProperty(typeId, static_cast<int>(p));
        if (raw.empty()) {
            continue;
        }
        ParsedMetadata pm;
        if (!ScriptMetadataParser::ParseList(raw, pm, outError)) {
            outError = std::string("Property metadata error on ") + typeInfo->GetName() + ": " + outError;
            return false;
        }
        if (pm.gameRules) {
            outError =
                std::string("[GameRules] is only allowed on classes, not properties on '") + typeInfo->GetName() + "'";
            return false;
        }
        if (!pm.saveField) {
            continue;
        }
        const char* propName = nullptr;
        int propTypeId = 0;
        if (typeInfo->GetProperty(p, &propName, &propTypeId) < 0 || propName == nullptr) {
            outError = std::string("Failed to inspect [SaveField] property on ") + typeInfo->GetName();
            return false;
        }
        const bool supported = propTypeId == asTYPEID_INT32 || propTypeId == asTYPEID_FLOAT ||
                               propTypeId == asTYPEID_BOOL || (strTypeId >= 0 && propTypeId == strTypeId) ||
                               (vecTypeId >= 0 && propTypeId == vecTypeId);
        if (!supported) {
            outError = std::string("[SaveField] on '") + typeInfo->GetName() + "::" + propName +
                       "' only supports int, float, bool, string, or Vector";
            return false;
        }
        outFields.push_back(SaveFieldSpec{propName, static_cast<int>(p), propTypeId});
    }
    return true;
}

} // namespace metadata_binder_detail
using namespace metadata_binder_detail;

bool ScriptMetadataBinder::BindModule(std::uint64_t moduleId, const std::string& logicalModuleName,
                                      asIScriptEngine& engine, asIScriptModule& module, CScriptBuilder& builder,
                                      ScriptHookRegistry& hooks, ScriptDispatchRegistry* dispatch,
                                      ScriptEntityRegistry* entities, std::string& outError,
                                      EntityFactoryHook* entityReplacements, ScriptGameRulesRegistry* gameRules) {
    outError.clear();

    const asUINT funcCount = module.GetFunctionCount();
    for (asUINT i = 0; i < funcCount; ++i) {
        asIScriptFunction* fn = module.GetFunctionByIndex(i);
        if (fn == nullptr) {
            continue;
        }
        const auto raw = builder.GetMetadataForFunc(fn);
        if (raw.empty()) {
            continue;
        }
        ParsedMetadata pm;
        if (!ScriptMetadataParser::ParseList(raw, pm, outError)) {
            outError = std::string("Function '") + fn->GetName() + "': " + outError;
            return false;
        }
        if (pm.overrideTarget.has_value()) {
            outError =
                std::string("[Override] is only allowed on class methods, not free function '") + fn->GetName() + "'";
            return false;
        }
        if (pm.entityClassname.has_value() || pm.factoryFunc.has_value() || pm.keyValue.has_value() ||
            pm.range.has_value() || pm.save || pm.saveField || pm.gameRules || pm.priority.has_value() ||
            pm.replaceHudElement.has_value() || pm.hookMessage.has_value() || pm.hookEvent.has_value()) {
            outError = std::string("Misplaced class/property/client metadata on free function '") + fn->GetName() + "'";
            return false;
        }
        if (pm.hookName.has_value()) {
            HookType hookType = HookType::StartFrame;
            if (!ParseServerHookName(*pm.hookName, hookType)) {
                outError =
                    std::string("Unknown server hook '") + *pm.hookName + "' on function '" + fn->GetName() + "'";
                return false;
            }
            if (!ValidateHookSignature(engine, hookType, fn, outError)) {
                return false;
            }
            if (!hooks.RegisterHook(moduleId, true, hookType, fn)) {
                outError =
                    std::string("Failed to register [Hook(\"") + *pm.hookName + "\")] on '" + fn->GetName() + "'";
                return false;
            }
        }
        if (pm.commandName.has_value()) {
            if (!ValidateCommandSignature(engine, fn, outError)) {
                return false;
            }
            const CommandScope scope = pm.clientAllowed ? CommandScope::ClientAllowed : CommandScope::ServerOnly;
            if (!hooks.RegisterCommand(moduleId, true, *pm.commandName, scope, fn)) {
                outError =
                    std::string("Failed to register [Command(\"") + *pm.commandName + "\")] (duplicate or reserved)";
                return false;
            }
        }
    }

    const asUINT typeCount = module.GetObjectTypeCount();
    for (asUINT i = 0; i < typeCount; ++i) {
        asITypeInfo* ti = module.GetObjectTypeByIndex(i);
        if (ti == nullptr) {
            continue;
        }
        const int typeId = ti->GetTypeId();
        const auto rawType = builder.GetMetadataForType(typeId);
        ParsedMetadata typeMeta;
        if (!rawType.empty() && !ScriptMetadataParser::ParseList(rawType, typeMeta, outError)) {
            outError = std::string("Type '") + ti->GetName() + "': " + outError;
            return false;
        }
        if (typeMeta.saveField) {
            outError =
                std::string("[SaveField] is only allowed on class properties, not class '") + ti->GetName() + "'";
            return false;
        }
        if (typeMeta.replaceHudElement.has_value() || typeMeta.hookMessage.has_value() ||
            typeMeta.hookEvent.has_value()) {
            outError = std::string("Client-only metadata is not allowed on server class '") + ti->GetName() + "'";
            return false;
        }

        if (typeMeta.overrideTarget.has_value()) {
            if (dispatch == nullptr) {
                outError = "Dispatch registry unavailable for [Override]";
                return false;
            }
            const std::string& baseClassName = *typeMeta.overrideTarget;
            if (!DerivesFrom(ti, baseClassName.c_str())) {
                outError = std::string("Class '") + ti->GetName() + "' with [Override(\"" + baseClassName +
                           "\")] must inherit from " + baseClassName;
                return false;
            }
            asIScriptFunction* factory = FindZeroArgFactory(ti);
            if (factory == nullptr) {
                outError = std::string("Override class '") + ti->GetName() + "' requires a zero-argument constructor";
                return false;
            }
            bool foundMethodOverride = false;
            const asUINT methodCount = ti->GetMethodCount();
            for (asUINT m = 0; m < methodCount; ++m) {
                asIScriptFunction* method = ti->GetMethodByIndex(m, false);
                asIScriptFunction* virtMethod = ti->GetMethodByIndex(m, true);
                if (method == nullptr) {
                    continue;
                }
                auto rawMethod = builder.GetMetadataForTypeMethod(typeId, method);
                if (rawMethod.empty() && virtMethod != nullptr && virtMethod != method) {
                    rawMethod = builder.GetMetadataForTypeMethod(typeId, virtMethod);
                }
                if (rawMethod.empty()) {
                    continue;
                }
                ParsedMetadata methodMeta;
                if (!ScriptMetadataParser::ParseList(rawMethod, methodMeta, outError)) {
                    outError = std::string("Method '") + ti->GetName() + "::" + method->GetName() + "': " + outError;
                    return false;
                }
                if (methodMeta.gameRules) {
                    outError = std::string("[GameRules] is only allowed on classes, not method '") + ti->GetName() +
                               "::" + method->GetName() + "'";
                    return false;
                }
                if (!methodMeta.overrideTarget.has_value()) {
                    continue;
                }
                const std::string& target = *methodMeta.overrideTarget;
                if (target != "CZombie::TakeDamage") {
                    outError = std::string("Unsupported override target '") + target + "' on " + ti->GetName() +
                               "::" + method->GetName();
                    return false;
                }
                if (baseClassName != "CZombie") {
                    outError =
                        std::string(
                            "Method override 'CZombie::TakeDamage' requires class [Override(\"CZombie\")] on '") +
                        ti->GetName() + "'";
                    return false;
                }
                if (!ValidateTakeDamageSignature(engine, method, outError)) {
                    return false;
                }
                const std::string entryName =
                    methodMeta.name.has_value() ? *methodMeta.name
                                                : (logicalModuleName + "::" + ti->GetName() + "::" + method->GetName());
                const int priority = methodMeta.priority.value_or(typeMeta.priority.value_or(0));
                if (!dispatch->RegisterClassOverride(moduleId, true, target, entryName, priority, ti, factory, method,
                                                     outError)) {
                    return false;
                }
                foundMethodOverride = true;
            }
            if (!foundMethodOverride) {
                outError = std::string("Class '") + ti->GetName() + "' has [Override(\"" + baseClassName +
                           "\")] but no [Override(\"" + baseClassName + "::...\")] methods";
                return false;
            }
        } else {
            const asUINT methodCount = ti->GetMethodCount();
            for (asUINT m = 0; m < methodCount; ++m) {
                asIScriptFunction* method = ti->GetMethodByIndex(m, false);
                asIScriptFunction* virtMethod = ti->GetMethodByIndex(m, true);
                if (method == nullptr) {
                    continue;
                }
                auto rawMethod = builder.GetMetadataForTypeMethod(typeId, method);
                if (rawMethod.empty() && virtMethod != nullptr && virtMethod != method) {
                    rawMethod = builder.GetMetadataForTypeMethod(typeId, virtMethod);
                }
                if (rawMethod.empty()) {
                    continue;
                }
                ParsedMetadata methodMeta;
                if (!ScriptMetadataParser::ParseList(rawMethod, methodMeta, outError)) {
                    outError = std::string("Method '") + ti->GetName() + "::" + method->GetName() + "': " + outError;
                    return false;
                }
                if (methodMeta.gameRules) {
                    outError = std::string("[GameRules] is only allowed on classes, not method '") + ti->GetName() +
                               "::" + method->GetName() + "'";
                    return false;
                }
                if (methodMeta.overrideTarget.has_value()) {
                    outError = std::string("Class '") + ti->GetName() +
                               "' must declare [Override(\"...\")] to override '" + *methodMeta.overrideTarget + "'";
                    return false;
                }
            }
        }

        if (typeMeta.entityClassname.has_value()) {
            if (entities == nullptr) {
                outError = "Entity registry unavailable for [Entity]";
                return false;
            }
            if (!IsSameOrDerivesFrom(ti, "CBaseEntity")) {
                outError = std::string("Entity class '") + ti->GetName() + "' must inherit from CBaseEntity";
                return false;
            }
            asIScriptFunction* factory = nullptr;
            if (typeMeta.factoryFunc.has_value()) {
                factory = module.GetFunctionByName(typeMeta.factoryFunc->c_str());
                if (factory == nullptr || factory->GetParamCount() != 0) {
                    outError = std::string("Custom [factory func = ") + *typeMeta.factoryFunc +
                               "] must exist with 0 parameters";
                    return false;
                }
                const int retTid = factory->GetReturnTypeId();
                if ((retTid & asTYPEID_OBJHANDLE) == 0 || (retTid & asTYPEID_HANDLETOCONST) != 0) {
                    outError = std::string("Custom [factory func = ") + *typeMeta.factoryFunc +
                               "] must return a mutable object handle";
                    return false;
                }
                asITypeInfo* retTi = engine.GetTypeInfoById(retTid);
                if (retTi == nullptr || (retTi->GetFlags() & asOBJ_SCRIPT_OBJECT) == 0 ||
                    (retTi != ti && !DerivesFrom(retTi, ti->GetName()))) {
                    outError = std::string("Custom [factory func = ") + *typeMeta.factoryFunc +
                               "] must return a script handle compatible with '" + ti->GetName() + "'";
                    return false;
                }
            } else {
                factory = FindZeroArgFactory(ti);
                if (factory == nullptr) {
                    outError = std::string("Entity class '") + ti->GetName() +
                               "' requires a zero-argument constructor or [factory func = ...]";
                    return false;
                }
            }
            std::vector<KeyValuePropertySpec> kvProps;
            if (!CollectKeyValues(ti, builder, kvProps, outError)) {
                return false;
            }
            if (!entities->RegisterEntityClass(moduleId, true, *typeMeta.entityClassname, ti, factory,
                                               std::move(kvProps), outError)) {
                return false;
            }
        }

        if (!typeMeta.replaceEntityClassnames.empty()) {
            if (entityReplacements == nullptr) {
                outError = "EntityFactoryHook unavailable for [ReplaceEntity]";
                return false;
            }
            if (!IsSameOrDerivesFrom(ti, "CBaseEntity")) {
                outError = std::string("Replacement class '") + ti->GetName() + "' must inherit from CBaseEntity";
                return false;
            }
            asIScriptFunction* factory = FindZeroArgFactory(ti);
            if (factory == nullptr) {
                outError =
                    std::string("Replacement class '") + ti->GetName() + "' requires a zero-argument constructor";
                return false;
            }
            asITypeInfo* baseTi = ti->GetBaseType();
            const std::string baseName = baseTi != nullptr ? baseTi->GetName() : "CBaseEntity";
            for (const std::string& mapClass : typeMeta.replaceEntityClassnames) {
                if (!entityReplacements->RegisterReplacement(moduleId, true, mapClass, baseName, ti, factory,
                                                             outError)) {
                    return false;
                }
            }
        }
        if (typeMeta.gameRules) {
            if (gameRules == nullptr) {
                outError = "GameRules registry unavailable for [GameRules]";
                return false;
            }
            if (typeMeta.entityClassname.has_value() || !typeMeta.replaceEntityClassnames.empty()) {
                outError = std::string("[GameRules] class '") + ti->GetName() +
                           "' cannot be combined with [Entity] or [ReplaceEntity]";
                return false;
            }
            asIScriptFunction* factory = nullptr;
            if (typeMeta.factoryFunc.has_value()) {
                factory = module.GetFunctionByName(typeMeta.factoryFunc->c_str());
                if (factory == nullptr || factory->GetParamCount() != 0) {
                    outError = std::string("Custom [factory func = ") + *typeMeta.factoryFunc +
                               "] must exist with 0 parameters";
                    return false;
                }
                const int retTid = factory->GetReturnTypeId();
                if ((retTid & asTYPEID_OBJHANDLE) == 0 || (retTid & asTYPEID_HANDLETOCONST) != 0) {
                    outError = std::string("Custom [factory func = ") + *typeMeta.factoryFunc +
                               "] must return a mutable object handle";
                    return false;
                }
                asITypeInfo* retTi = engine.GetTypeInfoById(retTid);
                if (retTi == nullptr || (retTi->GetFlags() & asOBJ_SCRIPT_OBJECT) == 0 ||
                    (retTi != ti && !DerivesFrom(retTi, ti->GetName()))) {
                    outError = std::string("Custom [factory func = ") + *typeMeta.factoryFunc +
                               "] must return a script handle compatible with '" + ti->GetName() + "'";
                    return false;
                }
            } else {
                factory = FindZeroArgFactory(ti);
                if (factory == nullptr) {
                    outError = std::string("[GameRules] class '") + ti->GetName() +
                               "' requires a zero-argument constructor or [factory func = ...]";
                    return false;
                }
            }
            if (!gameRules->RegisterGameRules(moduleId, true, ti, factory, outError)) {
                return false;
            }
        }
        if (entities != nullptr) {
            std::vector<SaveFieldSpec> saveFields;
            if (!CollectSaveFields(engine, ti, builder, saveFields, outError)) {
                return false;
            }
            if (!saveFields.empty() &&
                !entities->RegisterSaveFields(moduleId, true, ti, std::move(saveFields), outError)) {
                return false;
            }
        }
    }

    return true;
}

} // namespace hl::scripting
