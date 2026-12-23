#include "scripting/ScriptEngine.h"

#include <cstring>

#include "external/angelscript/sdk/add_on/scriptarray/scriptarray.h"
#include "external/angelscript/sdk/add_on/scriptstdstring/scriptstdstring.h"

namespace hl::scripting {

ScriptEngine::~ScriptEngine() noexcept {
    Shutdown();
}

bool ScriptEngine::Initialize(const ScriptEngineConfig& config, std::string& outError) {
    outError.clear();
    if (m_engine != nullptr) {
        return Fail(outError, "ScriptEngine is already initialized");
    }

    const char* options = asGetLibraryOptions();
    if (options != nullptr && std::strstr(options, "AS_MAX_PORTABILITY") != nullptr) {
        return Fail(outError, "Native AngelScript ABI required; AS_MAX_PORTABILITY is enabled");
    }

    m_messages.clear();
    m_messageSink = config.messageSink;
    m_messageUserData = config.messageUserData;

    m_engine = asCreateScriptEngine(ANGELSCRIPT_VERSION);
    if (m_engine == nullptr) {
        Shutdown();
        return Fail(outError, "asCreateScriptEngine failed");
    }

    const int msgRc = m_engine->SetMessageCallback(
        asFUNCTION(MessageCallbackTrampoline),
        this,
        asCALL_CDECL_OBJLAST);
    if (msgRc < 0) {
        Shutdown();
        return Fail(outError, "SetMessageCallback failed with code " + std::to_string(msgRc));
    }

    RegisterStdString(m_engine);
    RegisterScriptArray(m_engine, config.registerDefaultArray);

    if (HasErrorMessage()) {
        Shutdown();
        return Fail(outError, "AngelScript addon registration emitted an error diagnostic");
    }

    if (!VerifyAddonTypes(config.registerDefaultArray, outError)) {
        Shutdown();
        return false;
    }

    if (config.applicationRegistrar != nullptr) {
        std::string appError;
        int appRc = asERROR;
        try {
            appRc = config.applicationRegistrar(*m_engine, config.applicationUserData, appError);
        } catch (...) {
            appRc = asERROR;
            if (appError.empty()) {
                appError = "Application registrar threw an exception";
            }
        }
        if (appRc < 0) {
            Shutdown();
            if (appError.empty()) {
                appError = "Application registrar failed with code " + std::to_string(appRc);
            }
            return Fail(outError, appError);
        }
        if (HasErrorMessage()) {
            Shutdown();
            return Fail(outError, "Application registrar emitted an error diagnostic");
        }
    }

    return true;
}

int ScriptEngine::Shutdown() noexcept {
    int remainingRefs = 0;
    if (m_engine != nullptr) {
        asIScriptEngine* engine = m_engine;
        m_engine = nullptr;
        remainingRefs = engine->ShutDownAndRelease();
        if (remainingRefs != 0) {
            engine->ClearMessageCallback();
        }
    }
    m_messageSink = nullptr;
    m_messageUserData = nullptr;
    return remainingRefs;
}

bool ScriptEngine::IsValid() const noexcept {
    return m_engine != nullptr;
}

asIScriptEngine* ScriptEngine::Get() const noexcept {
    return m_engine;
}

asIScriptEngine& ScriptEngine::Ref() const noexcept {
    return *m_engine;
}

const std::vector<ScriptMessage>& ScriptEngine::GetMessages() const noexcept {
    return m_messages;
}

void ScriptEngine::ClearMessages() noexcept {
    m_messages.clear();
}

void ScriptEngine::SetMessageSink(MessageSink sink, void* userData) noexcept {
    m_messageSink = sink;
    m_messageUserData = userData;
}

void ScriptEngine::MessageCallbackTrampoline(void* rawMsg, void* rawSelf) {
    if (rawMsg == nullptr || rawSelf == nullptr) {
        return;
    }
    try {
        auto* self = static_cast<ScriptEngine*>(rawSelf);
        const auto* msg = static_cast<const asSMessageInfo*>(rawMsg);
        self->HandleMessage(msg);
    } catch (...) {
    }
}

void ScriptEngine::HandleMessage(const asSMessageInfo* msg) noexcept {
    try {
        ScriptMessage entry;
        entry.section = msg->section != nullptr ? msg->section : "";
        entry.row = msg->row;
        entry.column = msg->col;
        entry.type = msg->type;
        entry.text = msg->message != nullptr ? msg->message : "";
        m_messages.push_back(entry);
        if (m_messageSink != nullptr) {
            m_messageSink(m_messages.back(), m_messageUserData);
        }
    } catch (...) {
    }
}

bool ScriptEngine::VerifyAddonTypes(bool requireDefaultArray, std::string& outError) const {
    const asITypeInfo* stringType = m_engine->GetTypeInfoByName("string");
    if (stringType == nullptr || (stringType->GetFlags() & asOBJ_VALUE) == 0) {
        return Fail(outError, "Addon type verification failed: missing value type 'string'");
    }

    if (m_engine->GetTypeIdByDecl("string") < 0) {
        return Fail(outError, "Addon type verification failed: invalid type decl 'string'");
    }

    asIStringFactory* stringFactory = nullptr;
    if (m_engine->GetStringFactory(nullptr, &stringFactory) < 0 || stringFactory == nullptr) {
        return Fail(outError, "Addon type verification failed: missing string factory");
    }

    const asITypeInfo* arrayType = m_engine->GetTypeInfoByName("array");
    if (arrayType == nullptr || (arrayType->GetFlags() & asOBJ_TEMPLATE) == 0) {
        return Fail(outError, "Addon type verification failed: missing template type 'array'");
    }

    if (m_engine->GetTypeIdByDecl("array<int>") < 0 || m_engine->GetTypeIdByDecl("array<string>") < 0) {
        return Fail(outError, "Addon type verification failed: array instantiation failed");
    }

    if (m_engine->GetTypeInfoByDecl("array<string>") == nullptr) {
        return Fail(outError, "Addon type verification failed: missing 'array<string>' type info");
    }

    if (requireDefaultArray && m_engine->GetDefaultArrayTypeId() < 0) {
        return Fail(outError, "Addon type verification failed: default array type not registered");
    }

    return true;
}

bool ScriptEngine::HasErrorMessage() const noexcept {
    for (const ScriptMessage& msg : m_messages) {
        if (msg.type == asMSGTYPE_ERROR) {
            return true;
        }
    }
    return false;
}

bool ScriptEngine::Fail(std::string& outError, std::string_view reason) {
    outError.assign(reason);
    return false;
}

}
