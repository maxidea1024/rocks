#pragma once

#include <Core/TypeKey.h>
#include <Object/ObjectRefs.h>
#include <ScriptWorld/ScriptWorldContext.h>
#include <World/World.h>

namespace rocks {

class ScriptSession;

// Sparks를 World에 잇는 WorldSubsystem이다(Docs/Design/ScriptRuntime/11-EI3-Plan.ko.md 14절
// EI3b1c). Initialize에서 바깥 계층 창의 키 `SubsystemKeyOf<ScriptSession>()`로 session을 찾아
// ScriptSession::BindWorld로 묶고, 스크립트 엔진 단계 자리 넷(EI3a)에 콜백을 둔다:
//
//   ScriptInput        BeginFrame → OpenStage → RunWantedStarts(paused) (프레임 경계·입력·미룬
//   Start) ScriptFixedResume  FixedStep → SettleStarts              (고정 step 재개) ScriptResume
//   Advance(game, ui, paused) → SettleStarts (프레임마다 정확히 한 번) ScriptFrameEnd     남은 VM
//   요청 확인(처음 한 번 Error)
//
// 묶을 때 그 World Registry에 문맥 객체(ScriptWorldContext — Sparks `World`)를 하나 만들어 runtime
// 문맥으로 두고, World BeginPlay에 그 gameStarted를 발행한다(15-EI3f 19.1절 f1-D3·D4).
//
// 만드는 World: Game·Tryout 종류만(편집·미리보기 World의 Sparks runtime은 EI6·Strata 단계).
// runtime의 해제는 소유 계층이 World::Shutdown 뒤 ScriptSession::EndWorld로 한다(Deinitialize는
// 자리와 관찰자만 정리한다).
//
// 호스트가 World Subsystem 목록에 넣는다:
//   config.worldSubsystems.TryPushBack(ScriptWorldSubsystem::Type());
//
// 스레드: World의 게임 스레드 전용이다.
class ROCKS_SCRIPTWORLD_API ScriptWorldSubsystem final : public WorldSubsystem {
public:
    explicit ScriptWorldSubsystem(Allocator& allocator) noexcept;
    ~ScriptWorldSubsystem() override;

    // World Subsystem 목록에 넣을 생성 정보다(이름 "Script", Game·Tryout World만).
    static WorldSubsystemType Type() noexcept;

    // session을 찾아 묶고 `World` 문맥 객체를 만들어 둔 뒤 자리 넷에 콜백을 둔다. 오류: 창에
    // session 없음 NotFound(원인 로그 — 서비스를 넣고 session을 주지 않은 설정 오류), 묶기 실패는
    // 그 오류(원인 로그), 문맥 객체 생성 실패는 그 오류(원인 로그), 자리를 다른 쪽이 이미 씀
    // AlreadyExists. 묶은 뒤의 실패는 문맥·자리를 비운다(묶음은 남고 소유 계층이 Shutdown →
    // EndWorld로 푼다).
    Result<void> Initialize(World& world) noexcept override;

    // 문맥 객체의 gameStarted를 발행한다(Actor OnStart 앞 — Sparks handler는 다음 스크립트 단계).
    void OnWorldBeginPlay(World& world) noexcept override;

    // 자리 넷을 비우고 Start 관찰자를 떼며, runtime 문맥을 비우고 문맥 객체를 놓는다.
    void Deinitialize(World& world) noexcept override;

    // 묶은 World의 `World` 문맥 객체다(Initialize 전·Deinitialize 뒤 null).
    ObjectHandle Context() const noexcept {
        return context_.Handle();
    }

    // 묶은 session이다(Initialize 전·Deinitialize 뒤 nullptr).
    ScriptSession* Session() const noexcept {
        return session_;
    }

private:
    static Result<void> RunInput(World& world, const TickContext& context, void* user) noexcept;
    static Result<void> RunFixedResume(World& world, const TickContext& context,
                                       void* user) noexcept;
    static Result<void> RunResume(World& world, const TickContext& context, void* user) noexcept;
    static Result<void> RunFrameEnd(World& world, const TickContext& context, void* user) noexcept;

    // 둔 자리를 비운다.
    void ClearStages(World& world) noexcept;
    // runtime 문맥을 비우고 문맥 객체를 놓는다.
    void ReleaseContext() noexcept;

    Allocator& allocator_;
    ScriptSession* session_ = nullptr;
    // `World` 문맥 객체의 생성 루트다(묶은 동안).
    RootRef<ScriptWorldContext> context_;
    // 남은 VM 요청을 이미 알렸는지다(프레임마다 로그가 쌓이지 않게 묶음마다 한 번).
    bool pendingReported_ = false;
};

} // namespace rocks

ROCKS_DECLARE_NATIVE_TYPE_KEY(rocks::ScriptWorldSubsystem, ROCKS_SCRIPTWORLD_API)
