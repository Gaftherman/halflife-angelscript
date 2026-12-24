#pragma once

#include <cstdint>
#include <string>

namespace hl::scripting::client {

class IClientHost {
public:
    virtual ~IClientHost() = default;

    virtual void LogInfo(const std::string& message) noexcept = 0;
    virtual void LogWarning(const std::string& message) noexcept = 0;
    virtual void LogError(const std::string& message) noexcept = 0;

    virtual std::string GetGameDir() const = 0;
    virtual std::string GetMapName() const = 0;
    virtual float GetTime() const noexcept = 0;
    virtual int GetScreenWidth() const noexcept = 0;
    virtual int GetScreenHeight() const noexcept = 0;

    virtual bool IsRuntimeEnabled() const noexcept = 0;
    virtual int GetJitMode() const noexcept {
        return 1;
    }
    virtual int GetBudgetMs() const noexcept = 0;
    virtual std::uint64_t GetBudgetSteps() const noexcept = 0;

    virtual float GetCvarFloat(const std::string& name) const noexcept = 0;
    virtual std::string GetCvarString(const std::string& name) const = 0;
    virtual void ConsolePrint(const std::string& text) noexcept = 0;
    virtual void PlaySound(const std::string& soundPath, float volume) noexcept = 0;
    virtual void DrawString(int x, int y, const std::string& text, int r, int g, int b) noexcept = 0;
    virtual void FillRGBA(int x, int y, int w, int h, int r, int g, int b, int a) noexcept = 0;
};

} // namespace hl::scripting::client
