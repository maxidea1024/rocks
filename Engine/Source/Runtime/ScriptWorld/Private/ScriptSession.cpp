// 소유 계층 Sparks 묶음(Docs/Design/ScriptRuntime/11-EI3-Plan.ko.md 14절 EI3b1c).
#include "ScriptSessionCVars.h"
#include "ScriptSessionSpawn.h"
#include "ScriptSessionTime.h"
#include "ScriptWorldLog.h"
#include "ScriptWorldRegeneration.h"

#include <Base/Compiler.h>
#include <Core/ScopeExit.h>
#include <Platform/Fatal.h>
#include <ScriptWorld/ScriptSession.h>
#include <World/Actor.generated.h>
#include <World/Physics/HitResult.generated.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/World.h>

ROCKS_DEFINE_NATIVE_TYPE_KEY(rocks::ScriptSession)

namespace rocks {

ScriptSession::ScriptSession(Allocator& allocator, ScriptTypeShare* share) noexcept
    : allocator_(&allocator), share_(share), modules_(allocator), groupEnds_(allocator),
      pendingReload_(allocator), reloadReason_(allocator), reloadPairs_(allocator),
      reloadEnded_(allocator), reloadRevised_(allocator)
#if ROCKS_WITH_EDITOR_DATA
      ,
      editPairs_(allocator), editEnded_(allocator), editRevised_(allocator)
#endif
{
}

ScriptSession::~ScriptSession() noexcept {
    if (world_ != nullptr) {
        Log::Error(LogScriptWorld,
                   "Script session destroyed while bound to a World; call EndWorld after "
                   "World::Shutdown first");
        platform::Fatal("Script session destroyed while bound to a World");
    }

    if (registry_ != nullptr) {
        Log::Error(LogScriptWorld, "Script session destroyed while bound to a temporary registry; "
                                   "call ReleaseRegistry after the registry shut down first");
        platform::Fatal("Script session destroyed while bound to a temporary registry");
    }

    // travel 뒤 남은 runtime은 여기서 닫는다(g1-D4). 닫지 못하면 등록이 runtime을 가리킨 채 남는다.
    if (runtime_ && !Close()) {
        platform::Fatal("Script session could not close its script runtime");
    }
}

usize ScriptSession::CVarChangedBindingCount() const noexcept {
    return cvars_ ? cvars_->ChangedBindingCount() : 0;
}

Result<void> ScriptSession::MirrorCVarFields(ObjectHandle service, TypeId type) noexcept {
    return cvars_ ? cvars_->MirrorService(service, type) : Result<void>::Success();
}

Result<void> ScriptSession::RegisterGroup(Span<const sparks::BytecodeModule* const> group,
                                          StringBuilderBase& reason) noexcept {
    // `@cvar` 변수는 링크 전에 등록한다(21-EI5d 25.9절 d4-D3 — 링크하지 못하면 거울 항목을 뺀다,
    // Config 변수는 남는다).
    usize declared = 0;
    const auto undeclare = [&]() noexcept {
        for (usize at = 0; at < declared; ++at) {
            cvars_->DropModule(*group[at]);
        }
    };
    for (const sparks::BytecodeModule* module : group) {
        if (auto registeredCVars = cvars_->RegisterModule(*module, reason); !registeredCVars) {
            undeclare();
            return registeredCVars;
        }

        ++declared;
    }

    Array<const sparks::VmLinkedModule*> linked(*allocator_);
    if (auto added = runtime_->AddModules(group, linked, reason); !added) {
        undeclare();
        return added;
    }

    auto registered = runtime_->RegisterClasses(linked.View(), reason);
    if (!registered) {
        // 등록은 되돌려졌다: 링크도 빼서 고친 묶음을 같은 runtime에 다시 더할 수 있게 한다(34장
        // 32.92절 e-D8 리뷰 S1 — 그 사이 더한 것이 없다).
        runtime_->RemoveAddedModules(linked.View());
        undeclare();
        Log::Warning(LogScriptWorld,
                     "Sparks module classes could not be registered ({Error}); the modules were "
                     "removed from the runtime: {Reason}",
                     ErrorCodeName(registered.Error()), reason.View());
    }

    return registered;
}

Result<void> ScriptSession::AddModule(const sparks::BytecodeModule& module,
                                      StringBuilderBase& reason) noexcept {
    const sparks::BytecodeModule* const group[] = {&module};
    return AddModules(group, reason);
}

Result<void> ScriptSession::AddModules(Span<const sparks::BytecodeModule* const> modules,
                                       StringBuilderBase& reason) noexcept {
    if (modules.IsEmpty()) {
        reason.Append("no Sparks modules were given to add");
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (const sparks::BytecodeModule* module : modules) {
        if (module == nullptr) {
            reason.Append("a Sparks module in the group is null");
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    if (runtime_ && runtime_->InEntry()) {
        reason.Append("modules cannot be added inside a script lifecycle entry");
        return Result<void>::Failure(ErrorCode::WrongContext);
    }

    // 자리를 먼저 잡는다(등록한 뒤 목록에 넣지 못하는 일이 없게).
    if (!modules_.TryReserve(modules_.Size() + modules.Size()) ||
        !groupEnds_.TryReserve(groupEnds_.Size() + 1)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    // 묶인 runtime에만 바로 등록한다(g1-D5 — 묶이지 않았으면 다음 BindWorld가 등록한다).
    const bool now = runtime_ && world_ != nullptr && registered_ == modules_.Size();
    if (now) {
        if (auto registered = RegisterGroup(modules, reason); !registered) {
            return registered;
        }
    }

    for (const sparks::BytecodeModule* module : modules) {
        static_cast<void>(modules_.TryPushBack(module)); // 자리를 잡았다
    }

    static_cast<void>(groupEnds_.TryPushBack(modules_.Size())); // 자리를 잡았다
    registered_ += now ? modules.Size() : 0;
    return Result<void>::Success();
}

void ScriptSession::RemoveGroup(usize begin, usize end) noexcept {
    const usize removed = end - begin;
    for (usize at = 0; at < removed; ++at) {
        static_cast<void>(modules_.TryRemoveAt(begin));
    }

    for (usize at = 0; at < groupEnds_.Size(); ++at) {
        if (groupEnds_[at] == end) {
            static_cast<void>(groupEnds_.TryRemoveAt(at));
            break;
        }
    }

    for (usize& groupEnd : groupEnds_) {
        if (groupEnd > begin) {
            groupEnd -= removed;
        }
    }
}

void ScriptSession::ResetGroupEnds() noexcept {
    // 자리는 reload가 목록 크기 + 1만큼 잡았다(등록한 앞부분마다 하나와 꼬리 하나).
    if (groupEnds_.Capacity() < registered_ + 1 || registered_ > modules_.Size()) {
        platform::Fatal("Script session group ends were not reserved for the module list");
    }

    groupEnds_.Clear();
    for (usize at = 1; at <= registered_; ++at) {
        static_cast<void>(groupEnds_.TryPushBack(at));
    }

    if (modules_.Size() > registered_) {
        static_cast<void>(groupEnds_.TryPushBack(modules_.Size()));
    }
}

bool ScriptSession::HoldsReplacedBytecode() const noexcept {
    const ScriptRuntime* runtime = runtime_.Get();
    return runtime != nullptr &&
           (runtime->RetiredModules() != 0 || runtime->RetiredClassRecords() != 0 ||
            runtime->RetiredValueRecords() != 0 || runtime->PendingReplacements() != 0);
}

Result<void> ScriptSession::BindWorld(World& world, StringBuilderBase& reason) noexcept {
    if (world_ != nullptr) {
        // 묶인 World의 Shutdown이 불렸지만 끝나지 못했다(미룬 파괴 — 34장 e-D7 S1: 외부 보유로
        // TearingDown에서 멈춤, 바깥 생성 허가·tick·hook 중이라 EndPlay 뒤 상태 그대로). 파괴가
        // 끝나 소유 계층이 풀기 전에는 새 World를 묶지 않는다(새 World 생성을 기다리게 하지
        // 않는다).
        if (world_->ShutdownRequested()) {
            Log::Error(LogScriptWorld,
                       "Script session could not bind World {World}: it is still bound to World "
                       "{Bound}, whose destruction is deferred (an outside hold, or a tick or "
                       "hook still running)",
                       world.Name(), world_->Name());
            reason.AppendFormat("the script session is still bound to World {}, whose "
                                "destruction is deferred (an outside hold, or a tick or hook "
                                "still running); let that destruction finish before opening "
                                "another World",
                                world_->Name());
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        Log::Error(LogScriptWorld,
                   "Script session is already bound to World {Bound}; it cannot also bind World "
                   "{World} (a session serves one World at a time; end the bound World with "
                   "EndWorld first)",
                   world_->Name(), world.Name());
        reason.Append("the script session is already bound to a World; end that World first");
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 링크가 CVar 리터럴을 확인하는 동안 설정 World다(21-EI5d 25절 d-D3).
    binding_ = &world;
    ROCKS_ON_SCOPE_EXIT {
        binding_ = nullptr;
    };

    // travel 뒤 남은 runtime은 다시 묶는다(g1-D4). 기다리는 reload는 묶은 뒤에 적용한다: 더하는
    // 모듈을 이 World에 바로 등록하므로, 등록할 수 없는 모듈은 프레임 끝의 reload처럼 거부되고
    // 이전 프로그램으로 World를 연다(Docs/Design/SparksRelease.ko.md 7.4절). 실패는
    // LastReload·로그다.
    if (runtime_) {
        auto rebound = Rebind(world, reason);
        if (rebound) {
            static_cast<void>(ApplyPendingReload());
            NotifyBound(world);
        }

        return rebound;
    }

    // 첫 묶기 전에는 목록만 바꾼다(28장 32.4절 a-D6). 바꾼 목록 전체를 아래에서 등록한다.
    static_cast<void>(ApplyPendingReload());

    // CVar 변경 관찰은 묶지 못하고 끝나면 푼다(MakeRuntime이 걸었다).
    ROCKS_ON_SCOPE_EXIT {
        if (world_ != &world && cvars_) {
            cvars_->Unwatch();
        }
    };

    StringBuilder<128> target(*allocator_);
    target.AppendFormat("World {}", world.Name());
    bool stuck = false;
    if (auto made = MakeRuntime(world.Objects(), world.Access(), world.Kind() == WorldKind::Editor,
                                world.Tags(), &world, target.View(), stuck, reason);
        !made) {
        // 등록을 되돌리지 못한 runtime은 소멸할 수 없어 묶음으로 남긴다(EndWorld가 다시 해제한다).
        if (stuck) {
            world_ = &world;
        }

        return made;
    }

    registered_ = modules_.Size();
    SetWorldCallbacks(&world);
    world_ = &world;
    NotifyBound(world);
    return Result<void>::Success();
}

void ScriptSession::SetModuleStandingSource(const ScriptModuleStandingSource& source) noexcept {
    standing_ = source;
    if (runtime_) {
        runtime_->SetModuleStandingSource(source);
    }
}

void ScriptSession::NotifyBound(World& world) noexcept {
    for (usize index = 0; index < extensionCount_; ++index) {
        const ScriptSessionExtension& extension = extensions_[index];
        if (extension.bound != nullptr) {
            extension.bound(extension.context, *this, world);
        }
    }
}

Result<void> ScriptSession::MakeRuntime(ObjectRegistry& registry, const ObjectAccessContext& access,
                                        bool editMode, const tags::TagDictionary* tags,
                                        World* watch, StringView target, bool& stuck,
                                        StringBuilderBase& reason) noexcept {
    stuck = false;
    // 공유 객체(16장 20.3절 g2-D1·D2): 같은 TypeRegistry여야 하고 Registry 하나에 runtime 하나다.
    if (share_ != nullptr) {
        const char* why =
            &share_->Types() != &registry.Types()
                ? (watch != nullptr ? "the World uses another type registry than the shared one"
                                    : "the registry uses another type registry than the shared one")
            : share_->RuntimeFor(&registry) != nullptr
                ? (watch != nullptr ? "another script session is bound to the World's registry"
                                    : "another script session is bound to the registry")
                : nullptr;
        if (why != nullptr) {
            Log::Error(LogScriptWorld, "Script session could not bind {Target}: {Reason}", target,
                       why);
            reason.Append(why);
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    auto created =
        UniquePtr<ScriptRuntime>::TryMake(*allocator_, *allocator_, registry, access, share_);
    if (!created) {
        return Result<void>::Failure(created.Error());
    }

    runtime_ = Move(created.Value());
    // 레벨 편집 World·임시 Registry면 편집 모드다(35장 32.106절·32.129절 b2-D1 — 묶기가 어디서
    // 실패해 묶인 채 남아도 모드가 맞다).
    runtime_->SetEditMode(!editMode          ? ScriptEditMode::None
                          : watch != nullptr ? ScriptEditMode::World
                                             : ScriptEditMode::Detached);
    runtime_->SetModuleStandingSource(standing_);
    // 태그 사전(18-EI5a 22절 a-D6)도 링크가 본다 — 모듈 등록 전이라 실패하지 않는다.
    if (auto tagged = runtime_->SetTagDictionary(tags); !tagged) {
        runtime_.Reset();
        reason.AppendFormat("the tag dictionary of {} could not be set", target);
        return tagged;
    }

    // 내장 CVar 지원(21-EI5d 25절 d-D3)도 링크가 보는 공급자다 — 모듈 등록 전이다.
    if (!cvars_) {
        auto made = UniquePtr<detail::ScriptCVarSupport>::TryMake(*allocator_, *this, *allocator_);
        if (!made) {
            runtime_.Reset();
            return Result<void>::Failure(made.Error());
        }

        cvars_ = Move(made.Value());
    }

    if (auto installed = cvars_->Install(*runtime_); !installed) {
        Log::Error(LogScriptWorld,
                   "Script session could not install the built-in CVar support for {Target} "
                   "({Error})",
                   target, ErrorCodeName(installed.Error()));
        runtime_.Reset();
        reason.Append("the built-in CVar support could not be installed");
        return installed;
    }

    // 내장 시간 지원(22-EI5e 26.2절 e-D3)도 링크가 보는 언어 함수다 — 모듈 등록 전이다.
    if (auto timed = detail::InstallTimeSupport(*runtime_, *this); !timed) {
        Log::Error(LogScriptWorld,
                   "Script session could not install the built-in time support for {Target} "
                   "({Error})",
                   target, ErrorCodeName(timed.Error()));
        runtime_.Reset();
        reason.Append("the built-in time support could not be installed");
        return timed;
    }

    // 내장 Actor 생성(25장 29.23절 b4-D2)도 링크가 보는 host 정의 함수다 — 모듈 등록 전이다.
    if (auto spawning = detail::InstallSpawnSupport(*runtime_, *this); !spawning) {
        Log::Error(LogScriptWorld,
                   "Script session could not install the built-in spawn support for {Target} "
                   "({Error})",
                   target, ErrorCodeName(spawning.Error()));
        runtime_.Reset();
        reason.Append("the built-in spawn support could not be installed");
        return spawning;
    }

    // `on CVars.Changed()`의 Sync 관찰(25.6절 d3-D4)이다. 임시 Registry는 걸지 않는다(b2-D1).
    if (watch != nullptr) {
        if (auto watched = cvars_->Watch(*watch); !watched) {
            runtime_.Reset();
            reason.Append("the CVar change observation could not be started");
            return watched;
        }
    }

    // Actor 물리 이벤트는 링크가 보므로 모듈 등록보다 먼저 정의한다(15-EI3f 19.14절 f3e-D5).
    if (auto defined = DefineActorEvents(); !defined) {
        runtime_.Reset();
        reason.Append("the Actor physics events could not be defined");
        return defined;
    }

    // 확장(20-EI5c 24.5절 c2-D3)도 링크가 보는 공급자를 넣으므로 모듈 등록보다 먼저다.
    for (usize index = 0; index < extensionCount_; ++index) {
        const ScriptSessionExtension& extension = extensions_[index];
        StringBuilder<256> why(*allocator_);
        if (auto installed = extension.install(extension.context, *this, *runtime_, why);
            !installed) {
            Log::Error(LogScriptWorld,
                       "Script session could not install the script extension '{Extension}' "
                       "for {Target}: {Reason}",
                       extension.name, target, why.View());
            reason.AppendFormat("the script extension '{}' could not be installed: {}",
                                extension.name, why.View());
            runtime_.Reset();
            return installed;
        }
    }

    // 새 runtime은 목록 전체를 한 묶음으로 등록한다(32.92절 e-D8 — 하나라도 실패하면 묶기 전체가
    // 실패하므로 경계가 필요 없다).
    if (auto registered =
            modules_.IsEmpty() ? Result<void>::Success() : RegisterGroup(modules_.View(), reason);
        !registered) {
        // 아직 객체가 없으므로 해제는 성공해야 한다. 실패하면 runtime을 소멸할 수 없어 묶음으로
        // 남긴다(EndWorld·ReleaseRegistry가 다시 해제한다).
        if (auto unregistered = runtime_->UnregisterClasses(); !unregistered) {
            Log::Error(LogScriptWorld,
                       "Script session could not roll back the classes of a failed bind ({Error}); "
                       "it stays bound to {Target} until it is ended",
                       ErrorCodeName(unregistered.Error()), target);
            stuck = true;
            return registered;
        }

        runtime_.Reset();
        return registered;
    }

    return Result<void>::Success();
}

Result<void> ScriptSession::BindRegistry(ObjectRegistry& registry,
                                         const ObjectAccessContext& access,
                                         const ScriptRegistryContext& context,
                                         StringBuilderBase& reason) noexcept {
    const char* why =
        world_ != nullptr      ? "the script session is bound to a World"
        : registry_ != nullptr ? "the script session is bound to another registry"
        : runtime_             ? "the script session keeps a runtime after a travel"
        : context.world != nullptr && (context.tags != nullptr || context.settings != nullptr)
            ? "the registry context gives both a World and its own tags or settings"
            : nullptr;
    if (why != nullptr) {
        Log::Error(LogScriptWorld, "Script session could not bind a temporary registry: {Reason}",
                   why);
        reason.Append(why);
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 링크가 CVar·태그 리터럴을 확인하는 동안에도 context가 보이도록 먼저 둔다(SettingsWorld·
    // LinkSettings). 실패하면 지운다.
    registry_ = &registry;
    registryContext_ = context;
    // 묶기 전에 기다리는 reload를 적용한다(BindWorld와 같다 — 실패는 LastReload·로그).
    static_cast<void>(ApplyPendingReload());
    const tags::TagDictionary* tags =
        context.world != nullptr ? context.world->Tags() : context.tags;
    bool stuck = false;
    if (auto made = MakeRuntime(registry, access, true, tags, nullptr, "a temporary registry",
                                stuck, reason);
        !made) {
        if (!stuck) {
            registry_ = nullptr;
            registryContext_ = ScriptRegistryContext{};
        }

        return made;
    }

    registered_ = modules_.Size();
    return Result<void>::Success();
}

Result<void> ScriptSession::ReleaseRegistry(ObjectRegistry& registry) noexcept {
    if (registry_ != &registry) {
        Log::Error(LogScriptWorld, "Script session ReleaseRegistry got a registry it is not bound "
                                   "to");
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 붙은 instance가 남았으면 레벨 쪽 버그다(Shutdown이 회수했어야 한다): 알리고 hook 없이 뗀다
    // (EndWorld와 같은 순서 — session 닫기 → 클래스 해제 → runtime 소멸).
    auto closed = runtime_->CloseSession();
    if (!closed) {
        Log::Error(LogScriptWorld,
                   "Script session could not close the script runtime of a temporary registry "
                   "({Error}); it stays bound",
                   ErrorCodeName(closed.Error()));
        return Result<void>::Failure(closed.Error());
    }

    if (closed.Value() != 0) {
        Log::Error(LogScriptWorld,
                   "Script session of a temporary registry still had {Count} script instances "
                   "attached after the registry shut down; they were detached without hooks "
                   "({Code})",
                   closed.Value(), DiagScriptInstancesLeftAtEndWorld);
    }

    if (auto unregistered = runtime_->UnregisterClasses(); !unregistered) {
        Log::Error(LogScriptWorld,
                   "Script session could not unregister the script classes of a temporary "
                   "registry ({Error}); it stays bound",
                   ErrorCodeName(unregistered.Error()));
        return unregistered;
    }

    ClearReloadRegeneration();
    runtime_.Reset();
    registered_ = 0;
    registry_ = nullptr;
    registryContext_ = ScriptRegistryContext{};
    return Result<void>::Success();
}

config::ConfigContext* ScriptSession::LinkSettings() const noexcept {
    World* world = SettingsWorld();
    return world != nullptr ? world->Settings() : registryContext_.settings;
}

void ScriptSession::SetWorldCallbacks(World* world) noexcept {
    entryWorld_ = world;
    if (world == nullptr) {
        runtime_->SetEntryBoundary(nullptr, nullptr, nullptr);
        runtime_->Host().SetPendingDestroyQuery(nullptr, nullptr);
        runtime_->Host().SetLifetimeBundleQuery(nullptr, nullptr);
        runtime_->Host().SetRandomSeedQuery(nullptr, nullptr);
        runtime_->Host().SetStartWaitQuery(nullptr, nullptr);
        runtime_->SetStartObserver(nullptr, nullptr);
        runtime_->SetStartBeginObserver(nullptr, nullptr);
        runtime_->SetTickStateObserver(nullptr, nullptr);
        runtime_->SetRevisionObserver(nullptr, nullptr);
        runtime_->SetRegenerationHandler(nullptr);
        if (regeneration_) {
            regeneration_->SetWorld(nullptr);
        }

        return;
    }

    runtime_->SetStartObserver(&OnStartCompleted, world);
    runtime_->SetStartBeginObserver(&OnStartBegins, world);
    // Tick 계열 fault·격리는 그 객체의 외부 Tick 등록을 빼고(EI3b2 D5 — C++ Tick은 남는다),
    // reload의 Tick 중지 해제는 되살린다(a-D7).
    runtime_->SetTickStateObserver(&OnTickState, world);
    // R2 reload가 revision을 바꾼 객체의 hook·`@tick`을 World에 맞춘다(29장 32.9절 b2-D3).
    runtime_->SetRevisionObserver(&OnRevision, world);
    // 기반·엔진 배치가 바뀐 클래스의 Actor를 reload가 새로 만든다(30장 32.42절 c4b-D5). 만들지
    // 못하면 그 reload는 처리기 없음으로 거부된다.
    if (!regeneration_) {
        auto made = UniquePtr<detail::ScriptWorldRegeneration>::TryMake(*allocator_, *allocator_);
        if (made) {
            regeneration_ = Move(made.Value());
        } else {
            Log::Error(LogScriptWorld,
                       "Script session could not make its regeneration handler ({Error}); a reload "
                       "that changes the base class of a live Sparks Actor is refused",
                       ErrorCodeName(made.Error()));
        }
    }

    if (regeneration_) {
        regeneration_->SetWorld(world);
        runtime_->SetRegenerationHandler(regeneration_.Get());
    }

    // 스크립트 진입 안 파괴·활성 전환은 스크립트 단계 끝에 적용되고, 적용된 파괴 대기는 스크립트가
    // null로 읽는다(EI3b2 D2·D4 — EngineRuntime 7.4절 ERD104).
    runtime_->SetEntryBoundary(&OnEntryBegin, &OnEntryEnd, this);
    runtime_->Host().SetPendingDestroyQuery(&QueryPendingDestroy, world);
    runtime_->Host().SetLifetimeBundleQuery(&QueryOwningActor, world);
    // Random은 World seed와 객체의 안정 key에서 시작한다(SL 6.3절).
    runtime_->Host().SetRandomSeedQuery(&QueryRandomSeed, world);
    // 시작 전 객체의 RPC는 시작 hook 뒤까지 기다린다(58장 rp-D4).
    runtime_->Host().SetStartWaitQuery(&QueryStartWait, world);
}

Result<void> ScriptSession::Rebind(World& world, StringBuilderBase& reason) noexcept {
    // 편집 모드는 묶는 World 종류다(32.106절 — 편집 World 뒤 Game World면 풀린다).
    runtime_->SetEditMode(world.Kind() == WorldKind::Editor ? ScriptEditMode::World
                                                            : ScriptEditMode::None);
    // 링크된 Tag 값은 처음 사전의 번호다(18-EI5a 22절 a-D6 — 다른 사전의 World로는 가지 않는다).
    if (auto tagged = runtime_->SetTagDictionary(world.Tags()); !tagged) {
        reason.Append("the World uses another tag dictionary than the kept script runtime");
        return tagged;
    }

    // 새 World의 설정 문맥·범위를 관찰한다(21-EI5d 25.6절 d3-D4). 묶지 못하고 끝나면 푼다.
    if (auto watched = cvars_->Watch(world); !watched) {
        reason.Append("the CVar change observation could not be started");
        return watched;
    }

    ROCKS_ON_SCOPE_EXIT {
        if (world_ != &world) {
            cvars_->Unwatch();
        }
    };

    // 지금 runtime의 `@cvar` 변수를 새 World의 설정 문맥에 둔다(25.9절 d4-D3 — 같은 문맥이면 그
    // 번호 그대로).
    if (auto declared = cvars_->Reregister(reason); !declared) {
        return declared;
    }

    if (auto bound = runtime_->BindRegistry(world.Objects(), world.Access()); !bound) {
        reason.Append("the kept script runtime could not bind the registry of World ");
        reason.Append(world.Name());
        return bound; // 원인은 runtime 로그(다른 TypeRegistry 등)
    }

    // travel 사이에 더한 모듈을 넣은 순서로 묶음마다 등록한다(g1-D5·32.92절 e-D8). 실패한 묶음은
    // 목록에서 빼고 멈춰 묶음을 다시 푼다(World 초기화 실패 — 앞서 등록한 묶음은 남고 뒤 묶음은
    // 다음 묶기가 등록한다).
    while (registered_ < modules_.Size()) {
        usize end = modules_.Size();
        for (const usize groupEnd : groupEnds_) {
            if (groupEnd > registered_) {
                end = groupEnd;
                break;
            }
        }

        const Span<const sparks::BytecodeModule* const> group =
            modules_.View().Slice(registered_, end - registered_);
        if (auto registered = RegisterGroup(group, reason); !registered) {
            Log::Error(LogScriptWorld,
                       "Script session dropped a module group of {Count} added while unbound; "
                       "World {World} is not bound ({Error})",
                       static_cast<uint64>(end - registered_), world.Name(),
                       ErrorCodeName(registered.Error()));
            RemoveGroup(registered_, end);
            static_cast<void>(runtime_->ReleaseWorld());
            return registered;
        }

        registered_ = end;
    }

    SetWorldCallbacks(&world);
    world_ = &world;
    return Result<void>::Success();
}

Result<void> ScriptSession::AddExtension(const ScriptSessionExtension& extension) noexcept {
    const auto refuse = [&](ErrorCode error, const char* why) noexcept {
        Log::Error(LogScriptWorld, "Script extension '{Extension}' was not added: {Reason}",
                   extension.name, why);
        return Result<void>::Failure(error);
    };

    if (runtime_) {
        return refuse(ErrorCode::WrongContext,
                      "the script runtime already exists (add extensions before BindWorld)");
    }

    if (extension.name.IsEmpty() || extension.install == nullptr) {
        return refuse(ErrorCode::InvalidArgument, "the name is empty or install is null");
    }

    for (usize index = 0; index < extensionCount_; ++index) {
        if (extensions_[index].name == extension.name) {
            return refuse(ErrorCode::AlreadyExists, "an extension with this name already exists");
        }
    }

    if (extensionCount_ >= MaxSessionExtensions) {
        return refuse(ErrorCode::CapacityExceeded, "the extension table is full");
    }

    extensions_[extensionCount_++] = extension;
    return Result<void>::Success();
}

void ScriptSession::RemoveExtension(StringView name) noexcept {
    usize kept = 0;
    for (usize index = 0; index < extensionCount_; ++index) {
        if (extensions_[index].name != name) {
            extensions_[kept++] = extensions_[index];
        }
    }

    for (usize index = kept; index < extensionCount_; ++index) {
        extensions_[index] = ScriptSessionExtension();
    }

    extensionCount_ = kept;
}

Result<void> ScriptSession::DefineActorEvents() noexcept {
    const TypeId actor = ObjectTypeIdOf<Actor>();
    const ScriptHostEventParameter trigger[] = {
        {ScriptHostEventArgument::Object, actor},
        {ScriptHostEventArgument::Object, ObjectTypeIdOf<PrimitiveComponent>()}};
    const ScriptHostEventParameter collision[] = {
        {ScriptHostEventArgument::Object, actor},
        {ScriptHostEventArgument::Struct, TypeIdOf<HitResult>()}};
    // ScriptPhysicsHook 순서다(ActorPhysicsEvent가 hook 값으로 찾는다).
    const ScriptHostEventDesc events[actor_physics_events::Count] = {
        {actor, actor_physics_events::TriggerEnteredId, "TriggerEntered", trigger},
        {actor, actor_physics_events::TriggerExitedId, "TriggerExited", trigger},
        {actor, actor_physics_events::CollisionEnteredId, "CollisionEntered", collision},
        {actor, actor_physics_events::CollisionExitedId, "CollisionExited", collision}};
    for (uint32 at = 0; at < actor_physics_events::Count; ++at) {
        auto defined = runtime_->DefineHostEvent(events[at]);
        if (!defined) {
            return Result<void>::Failure(defined.Error()); // 원인은 host 로그
        }

        actorEvents_[at] = defined.Value();
    }

    return Result<void>::Success();
}

Result<void> ScriptSession::EndWorld(World& world, ScriptWorldEnd end) noexcept {
    if (world_ != &world) {
        Log::Error(LogScriptWorld,
                   "Script session EndWorld got World {World}, which is not the bound World",
                   world.Name());
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (world.State() != WorldState::Destroyed) {
        Log::Error(LogScriptWorld,
                   "Script session EndWorld called before World {World} finished Shutdown; its "
                   "registry is still open",
                   world.Name());
        return Result<void>::Failure(ErrorCode::WrongContext);
    }

    // travel: 묶음만 풀고 runtime·VM session·등록을 남긴다(g1-D4).
    if (end == ScriptWorldEnd::Travel) {
        auto released = runtime_->ReleaseWorld();
        if (!released) {
            Log::Error(LogScriptWorld,
                       "Script session could not release World {World} from its script runtime "
                       "({Error}); it stays bound",
                       world.Name(), ErrorCodeName(released.Error()));
            return Result<void>::Failure(released.Error());
        }

        if (released.Value() != 0) {
            Log::Error(LogScriptWorld,
                       "Script session of World {World} still had {Count} script instances "
                       "attached after the World ended; they were detached without hooks ({Code})",
                       world.Name(), released.Value(), DiagScriptInstancesLeftAtEndWorld);
        }

        SetWorldCallbacks(nullptr);
        cvars_->Unwatch();
        // 재생성 결과와 프레임 끝 재시도 클래스는 끝난 World의 것이다(32.80절 c6c-D3·32.118절 N1).
        ClearReloadRegeneration();
        runtime_->ClearRetriedTypes();
        world_ = nullptr;
        return Result<void>::Success();
    }

    // World가 끝나 엔진 객체가 없으니 붙은 instance가 남았으면 bridge 버그다: 알리고 hook 없이
    // 뗀 뒤 잇는다(EI3b2 D6 — 순서: session 닫기 → 클래스 해제 → 콜백 해제 → runtime 소멸).
    auto closed = runtime_->CloseSession();
    if (!closed) {
        Log::Error(LogScriptWorld,
                   "Script session could not close the script runtime of World {World} ({Error}); "
                   "it stays bound",
                   world.Name(), ErrorCodeName(closed.Error()));
        return Result<void>::Failure(closed.Error());
    }

    if (closed.Value() != 0) {
        Log::Error(LogScriptWorld,
                   "Script session of World {World} still had {Count} script instances attached "
                   "after the World ended; they were detached without hooks ({Code})",
                   world.Name(), closed.Value(), DiagScriptInstancesLeftAtEndWorld);
    }

    if (auto unregistered = runtime_->UnregisterClasses(); !unregistered) {
        Log::Error(LogScriptWorld,
                   "Script session could not unregister the script classes of World {World} "
                   "({Error}); it stays bound",
                   world.Name(), ErrorCodeName(unregistered.Error()));
        return unregistered;
    }

    // World를 가리키는 콜백을 먼저 푼다(runtime 소멸 전 — D6 순서).
    SetWorldCallbacks(nullptr);
    cvars_->Unwatch();
    ClearReloadRegeneration();
    runtime_.Reset();
    registered_ = 0;
    world_ = nullptr;
    return Result<void>::Success();
}

Result<void> ScriptSession::Close() noexcept {
    if (registry_ != nullptr) {
        Log::Error(LogScriptWorld, "Script session Close called while bound to a temporary "
                                   "registry; call ReleaseRegistry first");
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (world_ != nullptr) {
        Log::Error(LogScriptWorld,
                   "Script session Close called while bound to World {World}; end the World first",
                   world_->Name());
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (!runtime_) {
        return Result<void>::Success();
    }

    auto closed = runtime_->CloseSession();
    if (!closed) {
        Log::Error(LogScriptWorld, "Script session could not close its script runtime ({Error})",
                   ErrorCodeName(closed.Error()));
        return Result<void>::Failure(closed.Error());
    }

    // travel 뒤에는 묶인 World가 없으니 붙은 instance도 없다(ReleaseWorld가 뗐다).
    if (auto unregistered = runtime_->UnregisterClasses(); !unregistered) {
        Log::Error(LogScriptWorld,
                   "Script session could not unregister its script classes ({Error}); it stays "
                   "open",
                   ErrorCodeName(unregistered.Error()));
        return unregistered;
    }

    ClearReloadRegeneration();
    runtime_.Reset();
    registered_ = 0;
    return Result<void>::Success();
}

void ScriptSession::OnStartCompleted(void* user, ObjectHandle handle) noexcept {
    World& world = *static_cast<World*>(user);
    // 파괴 대기·회수는 성공이다(World 계약 — Shutdown 정리 hook 중이어도). 그 밖은 bridge
    // 버그이거나 다른 World의 handle이다.
    if (auto completed = world.CompleteExternalStart(handle); !completed) {
        Log::Error(LogScriptWorld,
                   "World {World} refused the completed script Start of slot {Slot}: {Error}",
                   world.Name(), handle.slot, ErrorCodeName(completed.Error()));
    }
}

void ScriptSession::OnStartBegins(void* user, ObjectHandle handle) noexcept {
    static_cast<World*>(user)->BeginExternalStart(handle);
}

void ScriptSession::OnTickState(void* user, ObjectHandle handle, bool stopped) noexcept {
    World& world = *static_cast<World*>(user);
    // 이미 파괴·회수된 객체는 바꿀 Tick이 없다. 그 밖은 bridge 버그이거나 다른 World의 handle이다.
    auto changed = stopped ? world.StopExternalTicks(handle) : world.RestoreExternalTicks(handle);
    if (!changed && changed.Error() != ErrorCode::StaleHandle &&
        changed.Error() != ErrorCode::Destroyed) {
        Log::Warning(LogScriptWorld,
                     "World {World} could not {Action} the script ticks of slot {Slot}: {Error}",
                     world.Name(), stopped ? StringView("stop") : StringView("restore"),
                     handle.slot, ErrorCodeName(changed.Error()));
    }
}

void ScriptSession::OnRevision(void* user, ObjectHandle handle,
                               const ExternalTickDefaults& previous) noexcept {
    World& world = *static_cast<World*>(user);
    // 이미 파괴·회수된 객체와 Actor·Component가 아닌 객체(StaleHandle)는 맞출 통로 상태가 없다.
    auto applied = world.ApplyExternalRevision(handle, previous);
    if (!applied && applied.Error() != ErrorCode::StaleHandle &&
        applied.Error() != ErrorCode::Destroyed) {
        Log::Warning(LogScriptWorld,
                     "World {World} could not apply the new script class revision of slot {Slot}: "
                     "{Error}",
                     world.Name(), handle.slot, ErrorCodeName(applied.Error()));
    }
}

void ScriptSession::OnEntryBegin(void* user) noexcept {
    ScriptSession& session = *static_cast<ScriptSession*>(user);
    if (session.entryWorld_ != nullptr) {
        session.entryWorld_->BeginScriptEntry();
    }
}

void ScriptSession::OnEntryEnd(void* user) noexcept {
    ScriptSession& session = *static_cast<ScriptSession*>(user);
    if (session.entryWorld_ != nullptr) {
        session.entryWorld_->EndScriptEntry();
    }

    // World 지연 변경 뒤 미룬 스크립트 객체 파괴다(so-D5 — 진입 표지는 이미 내려갔다).
    if (session.entryEndWork_ != nullptr) {
        session.entryEndWork_(session.entryEndContext_);
    }
}

bool ScriptSession::QueryPendingDestroy(void* user, ObjectHandle object) noexcept {
    return static_cast<const World*>(user)->IsPendingDestroy(object);
}

ObjectHandle ScriptSession::QueryOwningActor(void* user, ObjectHandle object) noexcept {
    return static_cast<const World*>(user)->GetOwningActor(object);
}

bool ScriptSession::QueryStartWait(void* user, ObjectHandle object, ObjectHandle& root) noexcept {
    World& world = *static_cast<World*>(user);
    root = world.GetOwningActor(object);
    // 편집 World에는 시작 처리가 없어 기다리면 끝나지 않는다.
    return world.Kind() != WorldKind::Editor && world.WaitsForStartHook(object);
}

uint64 ScriptSession::QueryRandomSeed(void* user, ObjectHandle object) noexcept {
    return static_cast<World*>(user)->RandomSeedOf(object);
}

} // namespace rocks
