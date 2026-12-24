#pragma once

#include <string>
#include <string_view>
#include <vector>

#include <angelscript.h>

namespace hl::scripting {

struct ScriptMessage {
    std::string section;
    int row = 0;
    int column = 0;
    asEMsgType type = asMSGTYPE_INFORMATION;
    std::string text;
};

using MessageSink = void (*)(const ScriptMessage& message, void* userData) noexcept;
using ApplicationRegistrar = int (*)(asIScriptEngine& engine, void* userData, std::string& error) noexcept;

struct ScriptEngineConfig {
    MessageSink messageSink = nullptr;
    void* messageUserData = nullptr;
    ApplicationRegistrar applicationRegistrar = nullptr;
    void* applicationUserData = nullptr;
    bool registerDefaultArray = true;
};

class ScriptEngine {
public:
    ScriptEngine() noexcept = default;
    ~ScriptEngine() noexcept;

    ScriptEngine(const ScriptEngine&) = delete;
    ScriptEngine& operator=(const ScriptEngine&) = delete;
    ScriptEngine(ScriptEngine&&) = delete;
    ScriptEngine& operator=(ScriptEngine&&) = delete;

    bool Initialize(const ScriptEngineConfig& config, std::string& outError);
    int Shutdown() noexcept;

    bool IsValid() const noexcept;
    asIScriptEngine* Get() const noexcept;
    asIScriptEngine& Ref() const noexcept;

    const std::vector<ScriptMessage>& GetMessages() const noexcept;
    void ClearMessages() noexcept;

    void SetMessageSink(MessageSink sink, void* userData) noexcept;

private:
    static void MessageCallbackTrampoline(void* rawMsg, void* rawSelf);
    void HandleMessage(const asSMessageInfo* msg) noexcept;
    bool VerifyAddonTypes(bool requireDefaultArray, std::string& outError) const;
    bool HasErrorMessage() const noexcept;
    static bool Fail(std::string& outError, std::string_view reason);

    asIScriptEngine* m_engine = nullptr;
    MessageSink m_messageSink = nullptr;
    void* m_messageUserData = nullptr;
    std::vector<ScriptMessage> m_messages;
};

} // namespace hl::scripting
