#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Diagnostics/LogContext.h>
#include <Core/Text/StringBuilder.h>
#include <EditorBackend/EditorBackendLog.h>
#include <EditorBackend/Tryout/TryoutSession.h>
#include <EngineAssets/EngineAssetsSubsystem.h>
#include <Gameplay/GameInstanceClient.h>
#include <Platform/Fatal.h>
#include <LevelAssetsEditor/LevelAssetsEditor.h>
#include <LevelAssetsEditor/TryoutLevelCells.h>
#include <Prefab/PrefabSubsystem.h>
#include <PrefabEditor/PrefabCookedSupply.h>
#include <ScriptGame/ScriptGameSubsystem.h>
#include <StaticLightingWorld/LevelLightingRegistry.h>
#include <WorldStreaming/WorldStreamingSubsystem.h>

#include "TryoutCellSource.h"

// Tryout 세션이다(Docs/Design/RocksStrata/35-Tryout.ko.md 35.4·35.5절 — ST10b2).
namespace rocks::editor {

namespace {

// Tryout Engine Registry 문맥의 표지다("TRYOUT" — ContextId 둘째 값은 세션 번호).
constexpr uint64 TryoutEngineContextTag = 0x5452594f55540000ull;

} // namespace

const char* TryoutStateName(TryoutState state) noexcept {
    switch (state) {
    case TryoutState::Idle:
        return "Idle";
    case TryoutState::Running:
        return "Running";
    case TryoutState::Stopping:
        return "Stopping";
    case TryoutState::Stopped:
        return "Stopped";
    case TryoutState::Failed:
        return "Failed";
    }

    return "Unknown";
}

TryoutSession::TryoutSession(Allocator& allocator) noexcept
    : allocator_(allocator), mapName_(allocator), contextName_(allocator), body_(allocator) {
}

TryoutSession::~TryoutSession() {
    if (engine_.Get() != nullptr) {
        // RunFrame 안(hook·callback)에서 세션을 부수면 Engine을 끝낼 수 없다 — 호출 순서 계약
        // 위반이다(STD180 4).
        if (engine_->IsInFrame()) {
            platform::Fatal("TryoutSession was destroyed inside its engine frame");
        }

        LogContextScope context("Session", contextName_.View());
        Log::Warning(LogEditorBackend,
                     "Tryout session {Id} was destroyed while its engine was still alive; "
                     "shutting it down now",
                     sessionId_);
        // 실패는 Engine이 기록한다(Engine.h 로그 규칙 — 다시 기록하지 않는다).
        (void)engine_->Shutdown();
    }

    ReleaseEngine();
}

Result<void> TryoutSession::Start(TryoutStartArgs&& args, TryoutLevelBody&& body) noexcept {
    if (state_ != TryoutState::Idle) {
        Log::Error(LogEditorBackend, "Tryout session {Id} cannot start again from state {State}",
                   sessionId_, TryoutStateName(state_));
        return Result<void>::Failure(ErrorCode::Busy);
    }

    sessionId_ = args.sessionId;
    if (auto named = TryFormat(allocator_, "Tryout{}", sessionId_); named) {
        contextName_ = Move(named.Value());
    } else {
        Log::Error(LogEditorBackend, "Tryout session {Id} could not name its log context: {Error}",
                   sessionId_, ErrorCodeName(named.Error()));
        state_ = TryoutState::Failed;
        return Result<void>::Failure(named.Error());
    }

    LogContextScope context("Session", contextName_.View());
    if (args.modules == nullptr) {
        Log::Error(LogEditorBackend, "Tryout session {Id} needs a module loader to start",
                   sessionId_);
        state_ = TryoutState::Failed;
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 세션이 직접 판정한 단계(이름·client·Engine 할당)만 Error로 남긴다 — Initialize 실패는
    // Engine·편입이 이미 기록했다(Engine.h 로그 규칙).
    auto fail = [&](StringView stage, ErrorCode error) noexcept {
        Log::Error(LogEditorBackend, "Tryout session {Id} could not start ({Stage}): {Error}",
                   sessionId_, stage, ErrorCodeName(error));
        ReleaseEngine();
        state_ = TryoutState::Failed;
        return Result<void>::Failure(error);
    };

    body_ = Move(body);
    packages_ = args.packages;
    const StringView requested = !args.game.defaultMap.name.IsEmpty() ? args.game.defaultMap.name
                                 : !args.mapName.IsEmpty()            ? args.mapName
                                                                      : TryoutDefaultMapName;
    if (auto named = mapName_.TryAssign(requested); !named) {
        return fail("Map", named.Error());
    }

    game_ = args.game;
    game_.defaultMap.name = mapName_.View();
    game_.defaultMap.kind = WorldKind::Tryout;
    // 주 Level 본문만 prepare로 준비한다 — 맵 열기는 prepare가 주 Level을 주어야 하고 주 예약은
    // 주 편입에만 쓴다(Strata 40.20절). 주가 아니면 populate가 바로 편입한다.
    game_.defaultMap.prepare = body_.main ? &TryoutSession::PrepareTryoutWorld : nullptr;
    game_.defaultMap.prepareContext = body_.main ? this : nullptr;
    game_.defaultMap.populate = &TryoutSession::PopulateTryoutWorld;
    game_.defaultMap.populateContext = this;

    auto client = UniquePtr<GameInstanceClient>::TryMake(allocator_, allocator_, game_);
    if (!client) {
        return fail("Client", client.Error());
    }

    client_ = Move(client.Value());
    auto engine = UniquePtr<Engine>::TryMake(allocator_, allocator_);
    if (!engine) {
        return fail("Engine", engine.Error());
    }

    engine_ = Move(engine.Value());
    EngineConfig config;
    config.context = {TryoutEngineContextTag, sessionId_};
    config.subsystems = args.subsystems;
    config.moduleSubsystems = args.game.moduleSubsystems;
    config.client = client_.Get();
    config.hooks = args.hooks;
    config.modules = args.modules;
    config.registerModuleTypes = args.registerModuleTypes;
    config.settings = args.settings;
    config.sharedNames = args.names;
    config.sharedTags = args.tags;
    config.fixedFrameDeltaSeconds = args.fixedFrameDeltaSeconds;
    config.gcWorkers = args.gcWorkers;
    // 로그 프레임 번호·크래시 기록 단계는 프로세스에 하나라 셸이 알린다(STD180 3).
    config.publishProcessState = false;
    // 에디터 안 Engine이다(UE PIE의 GIsEditor — 언어별 에셋 판으로 바꾸지 않는다, Localization
    // 6.5절 LZ5d5).
    config.editor = true;
    diagnostic_ = AssetDiagnosticCode::None;
    // 기본 맵 열기(편입 포함)는 Initialize 안 OnEngineReady에서 한다.
    starting_ = true;
    auto initialized = engine_->Initialize(config);
    starting_ = false;
    if (!initialized) {
        if (engine_->State() == EngineState::Stopping) {
            // 실패 정리가 Busy로 끝나지 않았다 — Engine을 두고 다음 Step이 마저 정리한다(Engine
            // 계약: 호출자가 다시 Shutdown).
            startFailed_ = true;
            state_ = TryoutState::Stopping;
            return Result<void>::Failure(initialized.Error());
        }

        ReleaseEngine();
        state_ = TryoutState::Failed;
        return Result<void>::Failure(initialized.Error());
    }

    state_ = TryoutState::Running;
    Log::Info(LogEditorBackend,
              "Tryout session {Id} started on map {Map}: {Actors} actors, {EditorOnly} "
              "editor-only actors and {EditorOnlyComponents} editor-only components left out",
              sessionId_, mapName_.View(), adoption_.adopted.actors, adoption_.removedActors,
              adoption_.removedComponents);
    // 에셋 원천이 없는 Tryout Engine만 알린다(Strata 39.3절 4 ES4b — EngineAssets가 없거나 원천
    // 모드가 아니면 에셋 참조가 풀리지 않는다).
    const EngineAssetsSubsystem* assets = engine_->GetSubsystem<EngineAssetsSubsystem>();
    if (assets == nullptr || !assets->Stats().editorSource) {
        Log::Warning(LogEditorBackend,
                     "Tryout session {Id} has no editor asset source; asset references stay "
                     "unloaded",
                     sessionId_);
    }

    return Result<void>::Success();
}

Result<void> TryoutSession::SupplyLevel(World& world) noexcept {
    auto* prefabs = world.GetSubsystem<PrefabSubsystem>();
    if (packages_ == nullptr || prefabs == nullptr) {
        HoldClassAssets(body_.classTypes.View());
        return Result<void>::Success();
    }

    auto made = UniquePtr<PrefabCookedSupply>::TryMake(allocator_, allocator_, *packages_);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    // subsystem이 소유한다.
    PrefabCookedSupply& supply = *made.Value();
    if (auto used = prefabs->UseSupply(Move(made.Value())); !used) {
        Log::Error(LogEditorBackend,
                   "Tryout session {Id} could not supply the edited prefabs of its level: {Error}",
                   sessionId_, ErrorCodeName(used.Error()));
        return used;
    }

    Array<TypeId> classes(allocator_);
    if (auto copied = classes.TryAppend(body_.classTypes.View()); !copied) {
        return copied;
    }

    for (const AssetId& source : body_.placedSources) {
        // 펼치지 못하는 prefab은 배치를 펼칠 때 다시 알린다. 레벨은 연다.
        if (auto listed = supply.AppendClassTypes(source, classes); !listed) {
            Log::Warning(LogEditorBackend,
                         "Tryout session {Id} could not read the classes of placed asset {Asset} "
                         "({Error})",
                         sessionId_, source.value, ErrorCodeName(listed.Error()));
        }
    }

    SortLevelTypes(classes);
    HoldClassAssets(classes.View());
    return Result<void>::Success();
}

void TryoutSession::HoldClassAssets(Span<const TypeId> classes) noexcept {
    ScriptGameSubsystem* scripts = engine_->GetSubsystem<ScriptGameSubsystem>();
    if (scripts == nullptr || engine_->GetSubsystem<EngineAssetsSubsystem>() == nullptr) {
        return;
    }

    // 올리지 못한 에셋은 하나씩 로그에 남았고, 그것을 쓰는 스크립트가 다시 알린다. 레벨은 연다.
    if (auto held = scripts->HoldClassAssets(classes); !held) {
        Log::Warning(LogEditorBackend,
                     "Tryout session {Id} opened its level without some assets its Sparks classes "
                     "use ({Error})",
                     sessionId_, ErrorCodeName(held.Error()));
    }
}

Result<PreparedLevel> TryoutSession::PrepareTryoutWorld(World& world, void* context) noexcept {
    auto* session = static_cast<TryoutSession*>(context);
    if (auto supplied = session->SupplyLevel(world); !supplied) {
        return Result<PreparedLevel>::Failure(supplied.Error());
    }

    // 다시 쓰기의 임시 Registry는 Tryout Engine의 ScriptGameSubsystem이 TypeRegistry에 건 binder가
    // 묶는다(Docs/Design/ScriptRuntime/54-EI11.ko.md 54.3절). 이 World는 이미 그 session에
    // 묶였다(World::Initialize). Sparks가 없으면 Sparks 클래스 노드는 WrongContext로 실패한다.
    if (!session->body_.streaming.enabled) {
        return PrepareTryoutLevel(session->allocator_, world, session->body_, session->adoption_,
                                  &session->diagnostic_);
    }

    // 합친 인스턴스에는 자기 Level이 없어 등록부가 스스로 알 수 없다. 레벨을
    // 통째로 올려도 본문은 이미 합친 것이다.
    if (auto* lighting = world.GetSubsystem<LevelLightingRegistry>(); lighting != nullptr) {
        const Span<const Guid> embedded = session->body_.streaming.embeddedInstances.View();
        if (auto told = lighting->SetEmbeddedInstances(embedded); !told) {
            Log::Warning(LogEditorBackend,
                         "Tryout session {Id} draws its embedded level instances without their "
                         "volume lightmaps ({Error})",
                         session->sessionId_, ErrorCodeName(told.Error()));
        }
    }

    auto* streaming = world.GetSubsystem<WorldStreamingSubsystem>();
    if (streaming == nullptr) {
        Log::Warning(LogEditorBackend,
                     "Tryout session {Id} has no world streaming subsystem; the whole level is "
                     "loaded at once",
                     session->sessionId_);
        return PrepareTryoutLevel(session->allocator_, world, session->body_, session->adoption_,
                                  &session->diagnostic_);
    }

    TryoutLevelCells cells(session->allocator_);
    auto prepared = PrepareTryoutStreamingLevel(session->allocator_, world, session->body_, cells,
                                                session->adoption_, &session->diagnostic_);
    if (!prepared) {
        return prepared;
    }

    auto source = TryoutCellSource::Create(session->allocator_, world, session->body_, Move(cells));
    auto used = source ? streaming->UseCellSource(Move(source.Value()))
                       : Result<void>::Failure(source.Error());
    if (!used) {
        Log::Error(LogEditorBackend,
                   "Tryout session {Id} could not start streaming its level: {Error}",
                   session->sessionId_, ErrorCodeName(used.Error()));
        return Result<PreparedLevel>::Failure(used.Error());
    }

    return prepared;
}

Result<void> TryoutSession::PopulateTryoutWorld(World& world, PreparedLevel* prepared,
                                                void* context) noexcept {
    auto* session = static_cast<TryoutSession*>(context);
    if (prepared != nullptr) {
        return AdoptPreparedTryoutLevel(world, Move(*prepared), session->adoption_);
    }

    if (auto supplied = session->SupplyLevel(world); !supplied) {
        return supplied;
    }

    auto adopted =
        AdoptTryoutLevel(session->allocator_, world, session->body_, &session->diagnostic_);
    if (!adopted) {
        return Result<void>::Failure(adopted.Error());
    }

    session->adoption_ = adopted.Value();
    return Result<void>::Success();
}

void TryoutSession::RequestStop() noexcept {
    if (state_ == TryoutState::Running || starting_) {
        stopRequested_ = true;
    }
}

Result<EngineSubsystem*> TryoutSession::FindEngineSubsystem(SubsystemKey key) noexcept {
    if (state_ != TryoutState::Running || engine_.Get() == nullptr) {
        return Result<EngineSubsystem*>::Failure(ErrorCode::WrongContext);
    }

    // RunFrame 안(hook·callback)이면 Subsystem이 프레임 중간 상태다(STD180 4).
    if (engine_->IsInFrame()) {
        return Result<EngineSubsystem*>::Failure(ErrorCode::Busy);
    }

    EngineSubsystem* found = engine_->FindSubsystem(key);
    if (found == nullptr) {
        return Result<EngineSubsystem*>::Failure(ErrorCode::NotFound);
    }

    return Result<EngineSubsystem*>::Success(found);
}

Result<void> TryoutSession::Step() noexcept {
    // RunFrame 안(hook·callback)에서 부르면 Engine을 끝내거나 다시 돌릴 수 없다(STD180 4).
    if (engine_.Get() != nullptr && engine_->IsInFrame()) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    LogContextScope context("Session", contextName_.View());
    switch (state_) {
    case TryoutState::Idle:
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    case TryoutState::Stopped:
    case TryoutState::Failed:
        return Result<void>::Success();
    case TryoutState::Stopping:
        return FinishStop();
    case TryoutState::Running:
        break;
    }

    if (stopRequested_) {
        return FinishStop();
    }

    KeepPaused();
    ++frames_;
    // RunFrame 오류는 Engine이 기록한다(World Tick 연속 실패는 첫 번째와 요약 — Engine.h 로그
    // 규칙). 세션은 계속 돈다(UE PIE도 스스로 끝내지 않는다 — 35.5절 3).
    auto ran = engine_->RunFrame();
    if (engine_->IsExitRequested() && !stopRequested_) {
        // 게임이 끝내기를 요청했다(UE PIE의 quit → RequestEndPlayMap) — 다음 Step이 끝낸다.
        Log::Info(LogEditorBackend, "Tryout session {Id} game requested exit; stopping",
                  sessionId_);
        stopRequested_ = true;
    }

    return ran;
}

void TryoutSession::KeepPaused() noexcept {
    if (!paused_) {
        return;
    }

    // 게임 pause가 걸린 World도 디버그 pause를 따로 건다. 안 걸면 게임이 pause를 풀 때 에디터
    // Pause 중인데도 World가 돈다.
    for (usize index = 0; index < engine_->WorldCount(); ++index) {
        World* world = engine_->WorldAt(index);
        if (!world->IsDebugPaused()) {
            world->SetDebugPaused(true);
        }
    }
}

Result<void> TryoutSession::FinishStop() noexcept {
    state_ = TryoutState::Stopping;
    auto stopped = engine_->Shutdown();
    if (!stopped && engine_->State() == EngineState::Stopping) {
        // 외부 Borrow 등으로 World가 끝나지 않았다 — 다음 Step에 다시 한다(Engine 계약).
        if (!stopBusyNoted_) {
            stopBusyNoted_ = true;
            Log::Warning(LogEditorBackend,
                         "Tryout session {Id} could not stop yet ({Error}); retrying next frame",
                         sessionId_, ErrorCodeName(stopped.Error()));
        }

        return Result<void>::Success();
    }

    // Shutdown 실패는 Engine이 기록했다(다시 기록하지 않는다).
    ReleaseEngine();
    state_ = startFailed_ ? TryoutState::Failed : TryoutState::Stopped;
    stopRequested_ = false;
    paused_ = false;
    if (!startFailed_) {
        Log::Info(LogEditorBackend, "Tryout session {Id} stopped after {Frames} frames", sessionId_,
                  frames_);
    }

    return stopped;
}

void TryoutSession::ReleaseEngine() noexcept {
    engine_.Reset();
    client_.Reset();
}

Result<void> TryoutSession::SetPaused(bool paused) noexcept {
    if (state_ != TryoutState::Running) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (engine_->IsInFrame()) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    // 에디터 pause는 디버그 pause다(엔진 런타임 5.1절). 게임이 스스로 건 pause는 Resume 뒤에도
    // 남는다.
    for (usize index = 0; index < engine_->WorldCount(); ++index) {
        engine_->WorldAt(index)->SetDebugPaused(paused);
    }

    paused_ = paused;
    return Result<void>::Success();
}

Result<void> TryoutSession::RequestSingleStep() noexcept {
    if (state_ != TryoutState::Running || !paused_) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (engine_->IsInFrame()) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    // 일부 World에만 걸리지 않게 먼저 모두 pause로 맞춘다(SetPaused 뒤 열린 World).
    KeepPaused();
    for (usize index = 0; index < engine_->WorldCount(); ++index) {
        if (auto requested = engine_->WorldAt(index)->Clock().RequestSingleStep(); !requested) {
            return requested;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::editor
