// Sparks World 서비스(Docs/Design/ScriptRuntime/11-EI3-Plan.ko.md 14절 EI3b1c).
#include "ScriptWorldLog.h"

#include <ScriptWorld/ScriptSession.h>
#include <ScriptWorld/ScriptWorldSubsystem.h>

ROCKS_DEFINE_NATIVE_TYPE_KEY(rocks::ScriptWorldSubsystem)

namespace rocks {

namespace {

// 서비스를 만드는 World 종류다(Game·Tryout — 편집·미리보기 World는 runtime을 공유하지 않는다,
// SR-D2).
bool WantsScripts(const void* owner) noexcept {
    const WorldKind kind = static_cast<const World*>(owner)->Kind();
    return kind == WorldKind::Game || kind == WorldKind::Tryout;
}

constexpr EngineStage ScriptStages[] = {EngineStage::ScriptInput, EngineStage::ScriptFixedResume,
                                        EngineStage::ScriptResume, EngineStage::ScriptFrameEnd};

// 자리 콜백의 runtime이다(묶음이 풀렸으면 nullptr — 자리는 Shutdown이 먼저 비우므로 계약 밖).
ScriptRuntime* RuntimeOf(void* user) noexcept {
    ScriptSession* session = static_cast<ScriptWorldSubsystem*>(user)->Session();
    return session != nullptr ? session->Runtime() : nullptr;
}

} // namespace

ScriptWorldSubsystem::ScriptWorldSubsystem(Allocator& allocator) noexcept : allocator_(allocator) {
}

ScriptWorldSubsystem::~ScriptWorldSubsystem() = default;

WorldSubsystemType ScriptWorldSubsystem::Type() noexcept {
    WorldSubsystemType type;
    type.key = SubsystemKeyOf<ScriptWorldSubsystem>();
    type.name = "Script";
    type.create = [](Allocator& allocator) noexcept -> Result<UniquePtr<WorldSubsystem>> {
        auto created = UniquePtr<ScriptWorldSubsystem>::TryMake(allocator, allocator);
        if (!created) {
            return Result<UniquePtr<WorldSubsystem>>::Failure(created.Error());
        }

        return Result<UniquePtr<WorldSubsystem>>::Success(
            UniquePtr<WorldSubsystem>(Move(created.Value())));
    };
    type.shouldCreate = &WantsScripts;
    return type;
}

Result<void> ScriptWorldSubsystem::Initialize(World& world) noexcept {
    auto* session =
        static_cast<ScriptSession*>(world.FindOuterSubsystem(SubsystemKeyOf<ScriptSession>()));
    if (session == nullptr) {
        Log::Error(LogScriptWorld,
                   "World {World} has the script service but its outer subsystems give no script "
                   "session",
                   world.Name());
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    StringBuilder<256> reason(allocator_);
    if (auto bound = session->BindWorld(world, reason); !bound) {
        Log::Error(LogScriptWorld,
                   "World {World} could not bind its script session ({Error}): {Reason}",
                   world.Name(), ErrorCodeName(bound.Error()), reason.View());
        return bound;
    }

    // 창은 정리 단계에서 닫히므로 찾은 session을 둔다.
    session_ = session;
    pendingReported_ = false;
    constexpr EngineStageFunction Functions[] = {&RunInput, &RunFixedResume, &RunResume,
                                                 &RunFrameEnd};
    for (usize index = 0; index < sizeof(ScriptStages) / sizeof(ScriptStages[0]); ++index) {
        if (auto staged = world.SetEngineStage(ScriptStages[index], Functions[index], this);
            !staged) {
            for (usize set = 0; set < index; ++set) {
                world.ClearEngineStage(ScriptStages[set]);
            }

            Log::Error(LogScriptWorld,
                       "World {World} could not take a script engine stage ({Error}); the "
                       "session stays bound until EndWorld",
                       world.Name(), ErrorCodeName(staged.Error()));
            session->Runtime()->SetStartObserver(nullptr, nullptr);
            session_ = nullptr;
            return staged;
        }
    }

    return Result<void>::Success();
}

void ScriptWorldSubsystem::ClearStages(World& world) noexcept {
    for (EngineStage stage : ScriptStages) {
        world.ClearEngineStage(stage);
    }
}

void ScriptWorldSubsystem::Deinitialize(World& world) noexcept {
    if (session_ == nullptr) {
        return;
    }

    ClearStages(world);
    // 뒤의 GC 회수 중 관찰자가 World를 부르지 않게 뗀다(runtime은 EndWorld가 놓는다).
    if (ScriptRuntime* runtime = session_->Runtime(); runtime != nullptr) {
        runtime->SetStartObserver(nullptr, nullptr);
    }

    session_ = nullptr;
}

Result<void> ScriptWorldSubsystem::RunInput(World&, const TickContext& context,
                                            void* user) noexcept {
    ScriptRuntime* runtime = RuntimeOf(user);
    if (runtime == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    // 프레임 경계(재개 단계 앞 NextTick이 다음 프레임에 풀리게 — SL 6.1절) → 1 입력 batch(이월 항목
    // 전달 — 입력 이벤트는 EI5) → 미룬 Start(시작 처리 앞).
    if (auto begun = runtime->BeginFrame(); !begun) {
        return begun;
    }

    if (auto opened = runtime->OpenStage(); !opened) {
        return opened;
    }

    return runtime->RunWantedStarts(context.paused);
}

Result<void> ScriptWorldSubsystem::RunFixedResume(World&, const TickContext&, void* user) noexcept {
    ScriptRuntime* runtime = RuntimeOf(user);
    if (runtime == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    auto stepped = runtime->FixedStep();
    runtime->SettleStarts();
    return stepped;
}

Result<void> ScriptWorldSubsystem::RunResume(World&, const TickContext& context,
                                             void* user) noexcept {
    ScriptRuntime* runtime = RuntimeOf(user);
    if (runtime == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    // World 프레임마다 정확히 한 번이다(pause·Initialized 프레임 포함 — VM 프레임이 World Tick 수와
    // 같이 간다).
    auto advanced =
        runtime->Advance(context.deltaSeconds, context.unscaledDeltaSeconds, context.paused);
    runtime->SettleStarts();
    return advanced;
}

Result<void> ScriptWorldSubsystem::RunFrameEnd(World& world, const TickContext&,
                                               void* user) noexcept {
    auto* self = static_cast<ScriptWorldSubsystem*>(user);
    ScriptRuntime* runtime = RuntimeOf(user);
    if (runtime == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    // VM EndFrame은 부르지 않는다(EI3b2가 World 경로로 바꾼다). 지금은 요청을 내는 native가 없어
    // 남은 요청은 계약 위반이다 — 묶음마다 처음 한 번 알린다.
    const uint32 pending = runtime->Session().PendingRequests();
    if (pending != 0 && !self->pendingReported_) {
        self->pendingReported_ = true;
        Log::Error(LogScriptWorld,
                   "World {World} ended a frame with {Count} pending Sparks VM request(s); "
                   "nothing drains them yet (reported once per binding)",
                   world.Name(), pending);
    }

    return Result<void>::Success();
}

} // namespace rocks
