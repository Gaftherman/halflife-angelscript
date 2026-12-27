#include "scripting/hl1/ScriptRuntime.h"

#ifdef HL_ENABLE_JIT
#include "scripting/jit/FastCallBridge.h"
#endif

#include <chrono>
#include <sstream>

#include "scripting/core/ScriptMathBindings.h"
#include "scripting/hl1/EntityHandle.h"
#include "scripting/hl1/IGoldSrcHost.h"
#include "scripting/hl1/ScriptAiBindings.h"
#include "scripting/hl1/ScriptBindings.h"

namespace hl::scripting {

ScriptRuntime::~ScriptRuntime() noexcept {
    Shutdown();
}

bool ScriptRuntime::AttachHost(IGoldSrcHost& host) {
    m_host = &host;
    m_fastEntVarsOps = host.GetFastEntVarsOps();
    m_globalVars.Attach(this);
    return true;
}

bool ScriptRuntime::EnsureInitialized(std::string& outError) {
    outError.clear();
    if (m_initialized) {
        SyncBudgetFromHost();
        return true;
    }
    if (m_host == nullptr) {
        outError = "ScriptRuntime host is not attached";
        return false;
    }
    if (!m_host->IsRuntimeEnabled()) {
        return true;
    }

    m_globalVars.Attach(this);
    ScriptEngineConfig cfg;
    cfg.messageSink = EngineMessageSink;
    cfg.messageUserData = this;
    cfg.applicationRegistrar = RegistrarCallback;
    cfg.applicationUserData = this;
    cfg.registerDefaultArray = true;

    if (!m_engine.Initialize(cfg, outError)) {
        m_host->LogError("[hl_as] ScriptEngine initialization failed: " + outError);
        return false;
    }

    BudgetConfig budget;
    budget.budgetMs = m_host->GetBudgetMs();
    budget.budgetSteps = m_host->GetBudgetSteps();
    m_pool.AttachUserRuntime(this);
    if (!m_pool.Attach(m_engine.Ref(), *m_host, budget, outError)) {
        m_host->LogError("[hl_as] ScriptContextPool attach failed: " + outError);
        m_pool.DetachCallbacks();
        m_pool.DrainAndRelease();
        m_lastRemainingRefs = m_engine.Shutdown();
        return false;
    }

    const int rawJitMode = m_host->GetJitMode();
    const JitMode jitMode =
        (rawJitMode <= 0)
            ? JitMode::Off
            : (rawJitMode == 1 ? JitMode::SafeFast : (rawJitMode == 3 ? JitMode::AdaptiveAuto : JitMode::MaxPerf));
    JitIntrinsicDescriptors jitDescs;
    FillVec3JitDescriptors(jitDescs.vec3, jitDescs.podCtors);
    FillMathJitDescriptors(jitDescs.mathIntrinsics);
    jitDescs.podCtors.push_back(
        {"EHANDLE", jit::PodCtorKind::FirstWordAndZero, static_cast<std::uint32_t>(sizeof(EntityHandle)), -1});
    jitDescs.podCtors.push_back({"Task", jit::PodCtorKind::ZeroInit, static_cast<std::uint32_t>(sizeof(TaskValue)), 0});
    jitDescs.podCtors.push_back({"Task", jit::PodCtorKind::IntFloat, static_cast<std::uint32_t>(sizeof(TaskValue)), 0});
    jitDescs.directNativeNoThrow = true;
    jitDescs.pureNoEntityDestroyDecls = {
        "void UTIL_TraceLine(const Vector &in, const Vector &in, int, const EHANDLE &in, TraceResult &out)",
        "void UTIL_TraceHull(const Vector &in, const Vector &in, int, int, const EHANDLE &in, TraceResult &out)",
    };
    if (const EntVarsLayoutDesc* evLayout = m_host->GetEntVarsLayoutDesc(); evLayout != nullptr && evLayout->valid) {
        using FK = jit::EntVarsFieldKind;
        auto& ev = jitDescs.entVars;
        ev.typeName = evLayout->typeName != nullptr ? evLayout->typeName : "entvars_t";
        ev.rawPtrOffset = evLayout->rawPtrOffset;
        ev.liveEpochPtrOffset = evLayout->liveEpochPtrOffset;
        ev.cachedEpochOffset = evLayout->cachedEpochOffset;
        ev.liveFreePtrOffset = evLayout->liveFreePtrOffset;
        ev.liveSerialPtrOffset = evLayout->liveSerialPtrOffset;
        ev.cachedSerialOffset = evLayout->cachedSerialOffset;
        ev.isLoadingPtrOffset = evLayout->isLoadingPtrOffset;
        ev.refCountOffset = evLayout->refCountOffset;
        ev.fields.reserve(evLayout->fields.size() * 2);
        for (const auto& f : evLayout->fields) {
            if (f.name == nullptr) {
                continue;
            }
            const std::string base(f.name);
            switch (f.kind) {
            case EntVarsIntrinsicKind::Float:
                ev.fields.push_back({"get_" + base, FK::FloatGet, f.rawOffset});
                ev.fields.push_back({"set_" + base, FK::FloatSet, f.rawOffset});
                break;
            case EntVarsIntrinsicKind::Int:
                ev.fields.push_back({"get_" + base, FK::IntGet, f.rawOffset});
                ev.fields.push_back({"set_" + base, FK::IntSet, f.rawOffset});
                break;
            case EntVarsIntrinsicKind::Vec:
                ev.fields.push_back({"get_" + base, FK::VecGet, f.rawOffset});
                ev.fields.push_back({"set_" + base, FK::VecSet, f.rawOffset});
                break;
            }
        }
    }
    std::string jitErr;
    if (!m_jit.Attach(m_engine.Ref(), ScriptJitManager::MakePreset(jitMode), jitErr, &jitDescs)) {
        m_host->LogError("[hl_as][jit] Attach failed (continuing with interpreter): " + jitErr);
    } else if (!jitErr.empty()) {
        m_host->LogWarning("[hl_as][jit] " + jitErr);
    }

    m_pool.SetFastJitPolicy(m_jit.IsAttached() && jitMode != JitMode::Off,
                            jitMode == JitMode::SafeFast || jitMode == JitMode::AdaptiveAuto);
    if (jitMode == JitMode::AdaptiveAuto) {
        m_pool.SetAdaptiveFaultCallback(&m_jit, &ScriptJitManager::AdaptiveFaultTrampoline);
    } else {
        m_pool.SetAdaptiveFaultCallback(nullptr, nullptr);
    }
    m_modules.Attach(m_engine.Ref(), *m_host, m_pool, m_hooks, &m_dispatch, &m_entities, &m_jit, &m_entityReplacements,
                     &m_schedules, &m_gameRules);
    if (!m_modules.LoadBaseModule(outError)) {
        m_host->LogError("[hl_as] Failed to load __hl_base: " + outError);
        m_pool.DetachCallbacks();
        m_pool.DrainAndRelease();
        m_lastRemainingRefs = m_engine.Shutdown();
        if (m_lastRemainingRefs != 0) {
            m_jit.DetachBeforeEngineShutdown();
        }
        m_jit.ResetAfterEngineShutdown();
        return false;
    }
    m_initialized = true;
    m_pluginsLoaded = false;
    SyncUserMsgIds(*this);

    EnsureSlotGenerationsSized(m_host->GetMaxEntities());
    LoadPluginsFromManifest();
    return true;
}

int ScriptRuntime::Shutdown() noexcept {
    if (!m_initialized && !m_engine.IsValid()) {
        return m_lastRemainingRefs;
    }

    try {
        m_gameRules.ClearAll();
        m_entityReplacements.ClearAll();
        m_schedules.ClearAll();
        m_entities.ClearAll();
        m_dispatch.ClearAll();
        m_modules.UnloadAll();
        m_modules.UnloadBaseModule();
        m_hooks.ClearAll();
        if (m_engine.IsValid()) {
            m_lastGcObjects = m_pool.RunBoundedGC(4);
            const asUINT modCount = m_engine.Ref().GetModuleCount();
            if (modCount != 0 && m_host != nullptr) {
                m_host->LogError("[hl_as] Shutdown found remaining modules before release: " +
                                 std::to_string(modCount));
            }
        }
    } catch (...) {
    }

    m_jit.SetSuppressPromotion(true);
    m_pool.EnterShutdownMode();
    m_pool.DrainAndRelease();
    m_lastRemainingRefs = m_engine.Shutdown();
    if (m_lastRemainingRefs != 0) {
        m_jit.DetachBeforeEngineShutdown();
    }
    m_jit.ResetAfterEngineShutdown();
    m_pool.ResetAfterEngineShutdown();
    m_initialized = false;
    m_pluginsLoaded = false;
    m_mapSessionOpen = false;
    m_mapActivated = false;
    return m_lastRemainingRefs;
}

bool ScriptRuntime::IsInitialized() const noexcept {
    return m_initialized;
}

bool ScriptRuntime::IsMapSessionOpen() const noexcept {
    return m_mapSessionOpen;
}

bool ScriptRuntime::IsMapActivated() const noexcept {
    return m_mapActivated;
}

std::uint64_t ScriptRuntime::GetMapEpoch() const noexcept {
    return m_mapEpoch;
}

int ScriptRuntime::GetLastRemainingRefs() const noexcept {
    return m_lastRemainingRefs;
}

std::uint32_t ScriptRuntime::GetLastGcObjects() const noexcept {
    return m_lastGcObjects;
}

void ScriptRuntime::OnWorldSpawnBegin() {
    CleanupMapSessionIfOpen("WorldSpawnBeforeDeactivate");
    ++m_mapEpoch;
    m_mapSessionOpen = true;
    m_mapActivated = false;

    if (m_host != nullptr) {
        EnsureSlotGenerationsSized(m_host->GetMaxEntities());
        for (std::uint32_t& gen : m_slotGenerations) {
            ++gen;
        }
    }

    std::string err;
    if (!EnsureInitialized(err) && m_host != nullptr) {
        m_host->LogError("[hl_as] Lazy initialization failed on WorldSpawnBegin: " + err);
    }
}

void ScriptRuntime::OnWorldPrecache(bool fromSpawn) {
    if (!fromSpawn || !m_initialized || m_host == nullptr) {
        return;
    }
    SyncBudgetFromHost();
    SyncUserMsgIds(*this);

    std::string err;
    m_jit.SetSuppressPromotion(true);
    if (!m_modules.LoadMapModule(m_host->GetMapName(), err)) {
        m_host->LogError("[hl_as] Map module load failed: " + err);
    }
    m_jit.SetSuppressPromotion(false);
    DispatchSimpleHooks(HookType::MapPrecache);
}

void ScriptRuntime::OnWorldSpawnEnd() {}

void ScriptRuntime::OnEntitySpawn(int edictIndex) {
    if (!m_initialized || edictIndex < 0) {
        return;
    }
    DispatchEntityHooks(HookType::EntitySpawn, edictIndex);
}

void ScriptRuntime::OnEntityFreed(int edictIndex) {
    if (edictIndex < 0) {
        return;
    }
    m_entities.InvalidateEdict(edictIndex);
    if (static_cast<std::size_t>(edictIndex) >= m_slotGenerations.size()) {
        EnsureSlotGenerationsSized(edictIndex + 1);
    }
    ++m_slotGenerations[static_cast<std::size_t>(edictIndex)];
}

void ScriptRuntime::OnEntitySave(int edictIndex) {
    (void)edictIndex;
}

void ScriptRuntime::OnEntityRestoreBegin(int edictIndex) {
    if (edictIndex < 0) {
        return;
    }
    m_entities.InvalidateEdict(edictIndex);
    if (static_cast<std::size_t>(edictIndex) >= m_slotGenerations.size()) {
        EnsureSlotGenerationsSized(edictIndex + 1);
    }
    ++m_slotGenerations[static_cast<std::size_t>(edictIndex)];
}

void ScriptRuntime::OnEntityRestoreComplete(int edictIndex) {
    (void)edictIndex;
}

void ScriptRuntime::OnServerActivate(int edictCount, int clientMax) {
    (void)clientMax;
    m_mapActivated = true;
    EnsureSlotGenerationsSized(edictCount);

    std::string err;
    if (!EnsureInitialized(err) && m_host != nullptr) {
        m_host->LogError("[hl_as] Lazy initialization failed on ServerActivate: " + err);
        return;
    }
    if (!m_initialized) {
        return;
    }
    SyncUserMsgIds(*this);
    DispatchSimpleHooks(HookType::ServerActivate);
}

void ScriptRuntime::OnStartFrame() {
    if (!m_initialized) {
        return;
    }
    SyncBudgetFromHost();
    m_jit.NotifyFrameBoundary();

    const auto start = std::chrono::steady_clock::now();
    DispatchSimpleHooks(HookType::StartFrame);
    m_modules.FlushPendingUnloads();
    const auto elapsedNs = static_cast<std::uint64_t>(
        std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - start).count());
    m_pool.RecordFrameDispatchNs(elapsedNs);
    m_pool.RecordFrameDispatch(elapsedNs / 1000u);
}

bool ScriptRuntime::OnClientConnect(int clientIndex, const char* name, const char* address) {
    (void)name;
    (void)address;
    if (!m_initialized) {
        return true;
    }
    DispatchClientHooks(HookType::ClientConnect, clientIndex);
    return true;
}

void ScriptRuntime::OnClientPutInServer(int clientIndex) {
    if (!m_initialized) {
        return;
    }
    DispatchClientHooks(HookType::ClientPutInServer, clientIndex);
}

bool ScriptRuntime::OnClientCommand(int clientIndex, const std::string& commandName) {
    if (!m_initialized) {
        return false;
    }
    std::string err;
    return ExecuteCommand(commandName, CommandScope::ClientAllowed, clientIndex, err);
}

void ScriptRuntime::OnClientDisconnect(int clientIndex) {
    if (!m_initialized) {
        return;
    }
    DispatchClientHooks(HookType::ClientDisconnect, clientIndex);
}

void ScriptRuntime::OnServerDeactivate() {
    if (m_initialized && m_mapActivated) {
        DispatchSimpleHooks(HookType::ServerDeactivate);
    }
    CleanupMapSessionIfOpen("ServerDeactivate");
}

bool ScriptRuntime::LoadPlugin(const std::string& relativePath, std::string& outError) {
    if (!EnsureInitialized(outError)) {
        return false;
    }
    if (!m_initialized) {
        outError = "AngelScript runtime is disabled";
        return false;
    }
    m_jit.SetSuppressPromotion(true);
    const bool ok = m_modules.LoadPlugin(relativePath, outError);
    m_jit.SetSuppressPromotion(false);
    return ok;
}

bool ScriptRuntime::ReloadPlugin(const std::string& nameOrPath, std::string& outError) {
    if (!m_initialized) {
        outError = "AngelScript runtime is not initialized";
        return false;
    }
    SyncBudgetFromHost();
    m_jit.SetSuppressPromotion(true);
    const bool ok = m_modules.ReloadPlugin(nameOrPath, outError);
    m_jit.SetSuppressPromotion(false);
    return ok;
}

bool ScriptRuntime::UnloadPlugin(const std::string& nameOrPath, std::string& outError) {
    if (!m_initialized) {
        outError = "AngelScript runtime is not initialized";
        return false;
    }
    SyncBudgetFromHost();
    return m_modules.UnloadPlugin(nameOrPath, outError);
}

bool ScriptRuntime::ReloadMapModule(std::string& outError) {
    if (!m_initialized) {
        outError = "AngelScript runtime is not initialized";
        return false;
    }
    SyncBudgetFromHost();
    return m_modules.ReloadMapModule(outError);
}

bool ScriptRuntime::UnloadMapModule() {
    if (!m_initialized) {
        return false;
    }
    SyncBudgetFromHost();
    return m_modules.UnloadMapModule();
}

bool ScriptRuntime::ExecuteCommand(const std::string& commandName, CommandScope callerScope, int clientIndex,
                                   std::string& outError) {
    outError.clear();
    if (!m_initialized) {
        outError = "AngelScript runtime is not initialized";
        return false;
    }
    SyncBudgetFromHost();

    CommandEntry entry;
    if (!m_hooks.FindCommand(commandName, callerScope, entry)) {
        outError = "Command not found or not permitted: " + commandName;
        return false;
    }
    if (!m_modules.IsModuleCallable(entry.moduleId)) {
        outError = "Command module is not active";
        return false;
    }

    m_hooks.EnterDispatch();
    m_modules.EnterModuleInvocation(entry.moduleId);
    const std::string cmdCopy = commandName;
    ExecutionResult res =
        m_pool.ExecuteFunction(*entry.func, entry.moduleId, false, [&cmdCopy, clientIndex](asIScriptContext& ctx) {
            ctx.SetArgObject(0, const_cast<std::string*>(&cmdCopy));
            ctx.SetArgDWord(1, static_cast<asDWORD>(clientIndex));
        });
    m_modules.ExitModuleInvocation(entry.moduleId);
    m_hooks.ExitDispatch();
    m_modules.FlushPendingUnloads();

    if (res.status != ExecutionStatus::Ok) {
        outError = res.diagnostic;
        if (m_host != nullptr) {
            m_host->LogError("[hl_as][cmd:" + commandName + "] " + res.diagnostic);
        }
        return false;
    }
    return true;
}

std::uint32_t ScriptRuntime::RunGC(std::uint32_t maxPasses) {
    if (!m_initialized) {
        return 0;
    }
    SyncBudgetFromHost();
    m_lastGcObjects = m_pool.RunBoundedGC(maxPasses);
    return m_lastGcObjects;
}

bool ScriptRuntime::RegisterScriptHook(HookType type, asIScriptFunction* func) {
    const std::uint64_t moduleId = m_pool.GetCurrentModuleId();
    const bool isLoading = m_pool.IsCurrentModuleLoading();
    return m_hooks.RegisterHook(moduleId, isLoading, type, func);
}

bool ScriptRuntime::UnregisterScriptHook(HookType type, asIScriptFunction* func) {
    const std::uint64_t moduleId = m_pool.GetCurrentModuleId();
    const bool isLoading = m_pool.IsCurrentModuleLoading();
    return m_hooks.UnregisterHook(moduleId, isLoading, type, func);
}

bool ScriptRuntime::RegisterScriptCommand(const std::string& name, CommandScope scope, asIScriptFunction* func) {
    const std::uint64_t moduleId = m_pool.GetCurrentModuleId();
    const bool isLoading = m_pool.IsCurrentModuleLoading();
    return m_hooks.RegisterCommand(moduleId, isLoading, name, scope, func);
}

bool ScriptRuntime::UnregisterScriptCommand(const std::string& name) {
    const std::uint64_t moduleId = m_pool.GetCurrentModuleId();
    const bool isLoading = m_pool.IsCurrentModuleLoading();
    return m_hooks.UnregisterCommand(moduleId, isLoading, name);
}

int ScriptRuntime::CallBaseTakeDamage(int edictIndex, BaseClassId baseClass, int inflictorIndex, int attackerIndex,
                                      float damage, int bitsDamageType) {
    if (m_host == nullptr) {
        return 0;
    }
    const int rc =
        m_host->CallBaseTakeDamage(edictIndex, baseClass, inflictorIndex, attackerIndex, damage, bitsDamageType);
    m_dispatch.MarkOriginalCompletedIfActive(edictIndex, rc);
    return rc;
}

int ScriptRuntime::DispatchZombieTakeDamage(int edictIndex, int inflictorIndex, int attackerIndex, float damage,
                                            int bitsDamageType, ZombieTakeDamageOrigFn origFn, void* selfPtr,
                                            void* inflictorPtr, void* attackerPtr) {
    if (!m_initialized) {
        return origFn != nullptr ? origFn(selfPtr, inflictorPtr, attackerPtr, damage, bitsDamageType) : 0;
    }
    SyncBudgetFromHost();
    const EntityHandle selfHandle = MakeEntityHandle(edictIndex);
    const EntityHandle infHandle = inflictorIndex >= 0 ? MakeEntityHandle(inflictorIndex) : EntityHandle::Invalid();
    const EntityHandle atkHandle = attackerIndex >= 0 ? MakeEntityHandle(attackerIndex) : EntityHandle::Invalid();
    return m_dispatch.DispatchZombieTakeDamage(*this, edictIndex, selfHandle, infHandle, atkHandle, damage,
                                               bitsDamageType, origFn, selfPtr, inflictorPtr, attackerPtr);
}

asIScriptObject* ScriptRuntime::CreateEntityInstance(const std::string& classname, EntityHandle handle) {
    if (!m_initialized) {
        return nullptr;
    }
    SyncBudgetFromHost();
    return m_entities.CreateEntityInstance(*this, classname, handle);
}

asIScriptObject* ScriptRuntime::CreateReplacedEntityInstance(const std::string& mapClassname, EntityHandle handle) {
    if (!m_initialized || !m_entityReplacements.HasReplacements()) {
        return nullptr;
    }
    const EntityReplacementEntry* entry = m_entityReplacements.Find(mapClassname);
    if (entry == nullptr || entry->scriptType == nullptr || entry->factory == nullptr) {
        return nullptr;
    }
    SyncBudgetFromHost();
    return m_entities.FindOrCreateOverrideReceiver(*this, entry->moduleId, entry->scriptType, entry->factory, handle);
}

asIScriptObject* ScriptRuntime::GetEntityProxy(EntityHandle handle, bool wantPlayer) {
    if (!m_initialized) {
        return nullptr;
    }
    return m_entities.GetOrCreateEntityProxy(*this, handle, wantPlayer);
}

bool ScriptRuntime::ApplyEntityKeyValue(EntityHandle handle, const std::string& key, const std::string& value,
                                        std::string& outError) {
    if (!m_initialized) {
        outError = "AngelScript runtime is not initialized";
        return false;
    }
    return m_entities.ApplyKeyValue(*this, handle, key, value, outError);
}

bool ScriptRuntime::ReleaseEntityInstance(EntityHandle handle) noexcept {
    return m_entities.ReleaseInstanceByHandle(handle);
}

ScriptGlobalVars* ScriptRuntime::GetGlobalVars() noexcept {
    return &m_globalVars;
}

EntityHandle ScriptRuntime::MakeEntityHandle(int edictIndex) const noexcept {
    if (m_host == nullptr || m_mapEpoch == 0 || edictIndex < 0 || edictIndex >= m_host->GetMaxEntities()) {
        return EntityHandle::Invalid();
    }
    if (!m_host->IsEdictSlotLive(edictIndex)) {
        return EntityHandle::Invalid();
    }
    EntityHandle h;
    h.edictIndex = static_cast<std::int32_t>(edictIndex);
    h.serialNumber = static_cast<std::int32_t>(m_host->GetEdictSerial(edictIndex));
    h.slotGeneration = GetSlotGeneration(edictIndex);
    h.SetMapEpoch(m_mapEpoch);
    return h;
}

int ScriptRuntime::ResolveEntityHandle(const EntityHandle& handle) const noexcept {
    if (m_host == nullptr || handle.IsEmpty() || m_mapEpoch == 0) {
        return -1;
    }
    if (handle.edictIndex >= m_host->GetMaxEntities()) {
        return -1;
    }
    if (handle.GetMapEpoch() != m_mapEpoch) {
        return -1;
    }
    if (handle.slotGeneration != GetSlotGeneration(handle.edictIndex)) {
        return -1;
    }
    if (!m_host->IsEdictSlotLive(handle.edictIndex)) {
        return -1;
    }
    if (handle.serialNumber != m_host->GetEdictSerial(handle.edictIndex)) {
        return -1;
    }
    return handle.edictIndex;
}

bool ScriptRuntime::IsHandleValid(const EntityHandle& handle) const noexcept {
    return ResolveEntityHandle(handle) >= 0;
}

std::string ScriptRuntime::FormatStatus() const {
    std::ostringstream oss;
    const RegistryCounts rc = m_hooks.GetCounts();
    const PoolStats& ps = m_pool.GetStats();
    const int enabled = (m_host != nullptr && m_host->IsRuntimeEnabled()) ? 1 : 0;
    const std::string mapName = m_host != nullptr ? m_host->GetMapName() : "";
    const std::string mapMod = m_modules.GetActiveMapModuleName();
    asUINT gcCur = 0;
    asUINT modCount = 0;
    if (m_initialized && m_engine.IsValid()) {
        m_engine.Ref().GetGCStatistics(&gcCur);
        modCount = m_engine.Ref().GetModuleCount();
    }
    const std::uint64_t avgFrameUs = ps.frameCount > 0 ? (ps.totalFrameDispatchUs / ps.frameCount) : 0;

    std::size_t reloadEntities = 0;
    std::size_t reloadFields = 0;
    m_entities.GetReloadStats(reloadEntities, reloadFields);
    oss << "[hl_as] status mode=runtime"
        << " enabled=" << enabled << " vm=" << (m_initialized ? "ready" : "none") << " map=" << mapName
        << " map_mod=" << (mapMod.empty() ? "none" : mapMod) << " map_epoch=" << m_mapEpoch
        << " map_open=" << (m_mapSessionOpen ? 1 : 0) << " map_active=" << (m_mapActivated ? 1 : 0)
        << " plugins=" << m_modules.GetPluginCount() << " modules=" << modCount << " hooks=" << rc.hooks
        << " commands=" << rc.commands << " gamerules=" << (m_gameRules.HasActive() ? 1 : 0)
        << " reload_migrated=" << reloadEntities << " ctx_active=" << ps.activeContexts
        << " ctx_pooled=" << ps.pooledContexts << " ctx_peak=" << ps.peakActiveContexts
        << " ctx_created=" << ps.totalCreated << " ctx_destroyed=" << ps.totalDestroyed
        << " exceptions=" << ps.exceptionCount << " timeouts=" << ps.timeoutCount << " gc_cur=" << gcCur
        << " gc_last=" << m_lastGcObjects << " frame_last_us=" << ps.lastFrameDispatchUs
        << " frame_avg_us=" << avgFrameUs << " frame_max_us=" << ps.maxFrameDispatchUs
        << " inv_max_us=" << ps.maxInvocationUs << " remaining_refs=" << m_lastRemainingRefs;
    return oss.str();
}

std::string ScriptRuntime::FormatDispatchStatus() const {
    return m_dispatch.FormatStatus() + " classes=" + std::to_string(m_entities.GetClassCount()) +
           " instances=" + std::to_string(m_entities.GetInstanceCount());
}

std::string ScriptRuntime::FormatJitStatus() const {
    return m_jit.FormatStatus();
}

std::string ScriptRuntime::FormatProfileReport() const {
    return m_pool.FormatProfileReport("[hl_as]");
}

void ScriptRuntime::ResetProfileSamples() noexcept {
    m_pool.ResetProfileSamples();
}

IGoldSrcHost& ScriptRuntime::GetHost() noexcept {
    return *m_host;
}
const IGoldSrcHost& ScriptRuntime::GetHost() const noexcept {
    return *m_host;
}
ScriptEngine& ScriptRuntime::GetEngine() noexcept {
    return m_engine;
}
ScriptContextPool& ScriptRuntime::GetContextPool() noexcept {
    return m_pool;
}
ScriptHookRegistry& ScriptRuntime::GetHookRegistry() noexcept {
    return m_hooks;
}
ScriptModuleManager& ScriptRuntime::GetModuleManager() noexcept {
    return m_modules;
}
ScriptDispatchRegistry& ScriptRuntime::GetDispatchRegistry() noexcept {
    return m_dispatch;
}
ScriptEntityRegistry& ScriptRuntime::GetEntityRegistry() noexcept {
    return m_entities;
}
EntityFactoryHook& ScriptRuntime::GetEntityReplacements() noexcept {
    return m_entityReplacements;
}

ScriptScheduleRegistry& ScriptRuntime::GetScheduleRegistry() noexcept {
    return m_schedules;
}
ScriptGameRulesRegistry& ScriptRuntime::GetGameRulesRegistry() noexcept {
    return m_gameRules;
}
ScriptJitManager& ScriptRuntime::GetJitManager() noexcept {
    return m_jit;
}
const ScriptContextPool& ScriptRuntime::GetContextPool() const noexcept {
    return m_pool;
}
const ScriptHookRegistry& ScriptRuntime::GetHookRegistry() const noexcept {
    return m_hooks;
}
const ScriptModuleManager& ScriptRuntime::GetModuleManager() const noexcept {
    return m_modules;
}
const ScriptDispatchRegistry& ScriptRuntime::GetDispatchRegistry() const noexcept {
    return m_dispatch;
}
const ScriptEntityRegistry& ScriptRuntime::GetEntityRegistry() const noexcept {
    return m_entities;
}
const EntityFactoryHook& ScriptRuntime::GetEntityReplacements() const noexcept {
    return m_entityReplacements;
}

const ScriptScheduleRegistry& ScriptRuntime::GetScheduleRegistry() const noexcept {
    return m_schedules;
}
const ScriptGameRulesRegistry& ScriptRuntime::GetGameRulesRegistry() const noexcept {
    return m_gameRules;
}
const ScriptJitManager& ScriptRuntime::GetJitManager() const noexcept {
    return m_jit;
}

void ScriptRuntime::EngineMessageSink(const ScriptMessage& msg, void* userData) noexcept {
    auto* self = static_cast<ScriptRuntime*>(userData);
    if (self == nullptr || self->m_host == nullptr) {
        return;
    }
    try {
        const char* sev = "INFO";
        if (msg.type == asMSGTYPE_WARNING) {
            sev = "WARN";
        } else if (msg.type == asMSGTYPE_ERROR) {
            sev = "ERR";
        }
        std::ostringstream oss;
        oss << "[hl_as][" << sev << "] " << msg.section << ":" << msg.row << ":" << msg.column << " " << msg.text;
        if (msg.type == asMSGTYPE_ERROR) {
            self->m_host->LogError(oss.str());
        } else if (msg.type == asMSGTYPE_WARNING) {
            self->m_host->LogWarning(oss.str());
        } else {
            self->m_host->LogInfo(oss.str());
        }
    } catch (...) {
    }
}

int ScriptRuntime::RegistrarCallback(asIScriptEngine& engine, void* userData, std::string& outError) noexcept {
    auto* self = static_cast<ScriptRuntime*>(userData);
    if (self == nullptr) {
        outError = "Null ScriptRuntime in RegistrarCallback";
        return asERROR;
    }
    try {
        return RegisterRuntimeBindings(engine, *self, outError);
    } catch (...) {
        outError = "Exception in RegisterRuntimeBindings";
        return asERROR;
    }
}

void ScriptRuntime::LoadPluginsFromManifest() {
    if (m_pluginsLoaded || m_host == nullptr || !m_initialized) {
        return;
    }
    m_pluginsLoaded = true;
    const std::vector<std::string> entries = m_modules.ReadPluginManifest(m_host->GetGameDir());
    m_jit.SetSuppressPromotion(true);
    for (const std::string& relPath : entries) {
        std::string err;
        if (!m_modules.LoadPlugin(relPath, err)) {
            m_host->LogError("[hl_as] Failed to load plugin from manifest '" + relPath + "': " + err);
        }
    }
    m_jit.SetSuppressPromotion(false);
}

void ScriptRuntime::CleanupMapSessionIfOpen(const char* reason) {
    (void)reason;
    if (!m_mapSessionOpen) {
        return;
    }
    m_mapSessionOpen = false;
    m_mapActivated = false;
    if (m_initialized) {
        m_entities.ClearInstances();
        m_modules.UnloadMapModule();
        m_modules.FlushPendingUnloads();
        m_lastGcObjects = m_pool.RunBoundedGC(4);
    }
}

void ScriptRuntime::EnsureSlotGenerationsSized(int minCount) {
    if (minCount <= 0) {
        return;
    }
    const std::size_t needed = static_cast<std::size_t>(minCount);
    if (m_slotGenerations.size() < needed) {
        m_slotGenerations.resize(needed, 1u);
    }
}

std::uint32_t ScriptRuntime::GetSlotGeneration(int edictIndex) const noexcept {
    if (edictIndex < 0) {
        return 0;
    }
    const std::size_t idx = static_cast<std::size_t>(edictIndex);
    return idx < m_slotGenerations.size() ? m_slotGenerations[idx] : 1u;
}

void ScriptRuntime::DispatchSimpleHooks(HookType type) {
    const std::vector<HookEntry> snapshot = m_hooks.SnapshotHooks(type);
    if (snapshot.empty()) {
        return;
    }
    m_hooks.EnterDispatch();
    for (const HookEntry& entry : snapshot) {
        if (!m_modules.IsModuleCallable(entry.moduleId)) {
            continue;
        }
        m_modules.EnterModuleInvocation(entry.moduleId);
        ExecutionResult res = m_pool.ExecuteFunction(*entry.func, entry.moduleId, false);
        m_modules.ExitModuleInvocation(entry.moduleId);
        if (res.status != ExecutionStatus::Ok && m_host != nullptr) {
            m_host->LogError("[hl_as][hook] " + res.diagnostic);
        }
    }
    m_hooks.ExitDispatch();
    m_modules.FlushPendingUnloads();
}

void ScriptRuntime::DispatchEntityHooks(HookType type, int edictIndex) {
    const std::vector<HookEntry> snapshot = m_hooks.SnapshotHooks(type);
    if (snapshot.empty()) {
        return;
    }
    EntityHandle handle = MakeEntityHandle(edictIndex);
    m_hooks.EnterDispatch();
    for (const HookEntry& entry : snapshot) {
        if (!m_modules.IsModuleCallable(entry.moduleId)) {
            continue;
        }
        m_modules.EnterModuleInvocation(entry.moduleId);
        ExecutionResult res = m_pool.ExecuteFunction(
            *entry.func, entry.moduleId, false, [&handle](asIScriptContext& ctx) { ctx.SetArgObject(0, &handle); });
        m_modules.ExitModuleInvocation(entry.moduleId);
        if (res.status != ExecutionStatus::Ok && m_host != nullptr) {
            m_host->LogError("[hl_as][entity-hook] " + res.diagnostic);
        }
    }
    m_hooks.ExitDispatch();
    m_modules.FlushPendingUnloads();
}

void ScriptRuntime::DispatchClientHooks(HookType type, int clientIndex) {
    const std::vector<HookEntry> snapshot = m_hooks.SnapshotHooks(type);
    if (snapshot.empty()) {
        return;
    }
    m_hooks.EnterDispatch();
    for (const HookEntry& entry : snapshot) {
        if (!m_modules.IsModuleCallable(entry.moduleId)) {
            continue;
        }
        m_modules.EnterModuleInvocation(entry.moduleId);
#ifdef HL_ENABLE_JIT
        const jit::FastJitArg fargs[1] = {jit::FastJitArg::MakeI32(clientIndex)};
        const ExecutionStatus st = m_pool.ExecuteFastCall(
            *entry.func, nullptr, entry.moduleId, fargs, 1, nullptr,
            [clientIndex](asIScriptContext& ctx) { ctx.SetArgDWord(0, static_cast<asDWORD>(clientIndex)); });
        m_modules.ExitModuleInvocation(entry.moduleId);
        if (st != ExecutionStatus::Ok && m_host != nullptr) {
            m_host->LogError("[hl_as][client-hook] status=" + std::to_string(static_cast<int>(st)));
        }
#else
        ExecutionResult res =
            m_pool.ExecuteFunction(*entry.func, entry.moduleId, false, [clientIndex](asIScriptContext& ctx) {
                ctx.SetArgDWord(0, static_cast<asDWORD>(clientIndex));
            });
        m_modules.ExitModuleInvocation(entry.moduleId);
        if (res.status != ExecutionStatus::Ok && m_host != nullptr) {
            m_host->LogError("[hl_as][client-hook] " + res.diagnostic);
        }
#endif
    }
    m_hooks.ExitDispatch();
    m_modules.FlushPendingUnloads();
}

void ScriptRuntime::SyncBudgetFromHost() noexcept {
    if (m_host != nullptr) {
        m_pool.UpdateBudget(m_host->GetBudgetMs(), m_host->GetBudgetSteps());
    }
}

} // namespace hl::scripting
