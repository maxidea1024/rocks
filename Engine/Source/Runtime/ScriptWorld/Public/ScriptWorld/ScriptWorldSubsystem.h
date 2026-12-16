#pragma once

#include <Core/Containers/Array.h>
#include <Core/TypeKey.h>
#include <Object/ObjectRefs.h>
#include <Object/RuntimeTypeOps.h>
#include <ScriptWorld/ScriptInputSystem.h>
#include <ScriptWorld/ScriptWorldContext.h>
#include <World/World.h>

namespace rocks {

class ScriptRuntime;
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
// 묶을 때 그 World Registry에 문맥 객체(ScriptWorldContext — Sparks `World`, ScriptInputSystem —
// Sparks `Input`, 20장 24.13절 c4b-D1)를 하나씩 만들어 runtime 문맥으로 두고, World BeginPlay에 그
// gameStarted를 발행한다(15-EI3f 19.1절 f1-D3·D4).
//
// WorldService 호스트다(15-EI3f 19.3·19.5절): Initialize가 runtime의 service 클래스마다 instance를
// 만들어 Awake·Enable을, BeginPlay가 Start를, 프레임마다 Tick(TickableSubsystems)·FixedTick
// (ScriptFixedResume)을, EndPlay(BeginPlay 없이 끝나면 Deinitialize)가 역순 Disable·Destroy를
// 부른다. runtime의 Start 완료·Tick 중지 관찰자를 자기 것으로 바꿔 service handle을 가로채고 그
// 밖은 World로 넘긴다.
//
// 물리 이벤트 batch다(15-EI3f 19.9절 f3-D5): Initialize가 World 외부 물리 관찰자를 두고 overlap
// 시작·끝과 접촉 쌍 시작·끝 통지를 값으로 쌓는다. ScriptResume의 재개 앞에서 쌓인 통지를 떼어 내
// 단계를 열고, 통지의 자기 Actor에 붙은 Sparks instance(Actor 먼저, 그다음 컴포넌트 추가 순)에
// TriggerEnter·TriggerExit·CollisionEnter·CollisionExit hook을 부른다(전달 중 생긴 통지는 다음
// batch다).
//
// 만드는 World: Game·Tryout 종류나 레벨 편집 World(Editor)이고 바깥 계층
// (`SubsystemKeyOf<ScriptSession>()`)이 session을 내놓을 때만이다(Docs/Design/ScriptRuntime/
// 35-EI6f.ko.md 32.93절 f-D1·32.102절 f3-D3 — 미리보기·프리팹 편집 World는 session을 받지
// 않는다). runtime의 해제는 소유 계층이 World::Shutdown 뒤 ScriptSession::EndWorld로 한다
// (Deinitialize는 자리와 관찰자만 정리한다).
//
// 편집 모드(Editor World — 32.104절 f3-D10·f3-D11): session이 묶을 때 runtime을 편집 모드로
// 둔다(ScriptRuntime::SetEditMode — 생성 초기화만, 수명 hook 없음, 32.106절). 등록·배치·저장만
// 한다. 문맥 객체와 revision 관찰자만
// 두고 WorldService·스크립트 단계·Start/Tick/물리 관찰자는 두지 않는다. 묶기가 실패해도 Error 한
// 줄과 함께 초기화를 성공한다(묶이지 않은 채 — Session()이 nullptr, 레벨은 Sparks 없이 열린다).
//
// ScriptWorld 모듈이 시작 때 World catalog에 올린다(모듈 Subsystem을 쓰는 호스트 — 게임 실행
// 파일·Tryout). catalog 없이 World를 만드는 호스트(시험)는 목록에 넣는다:
//   config.worldSubsystems.TryPushBack(ScriptWorldSubsystem::Type());
//
// 스레드: World의 게임 스레드 전용이다.
class ROCKS_SCRIPTWORLD_API ScriptWorldSubsystem final : public WorldSubsystem {
public:
    explicit ScriptWorldSubsystem(Allocator& allocator) noexcept;
    ~ScriptWorldSubsystem() override;

    // World Subsystem 목록에 넣을 생성 정보다(이름 "Script", 바깥 session이 있는 Game·Tryout
    // World만).
    static WorldSubsystemType Type() noexcept;

    // session을 찾아 묶고 `World` 문맥 객체를 만들어 둔 뒤 자리 넷에 콜백을 둔다. 생성 판정(Type의
    // shouldCreate)이 바깥 session을 요구하므로 session 없는 World에는 이 객체가 없다(ScriptRuntime
    // 35장 32.93절 f-D1). 편집 World는 위 편집 모드다(묶기 실패도 성공). 오류: 판정 뒤 창이
    // session을 주지 않음 NotFound(원인 로그 — 조회 창이
    // 판정과 초기화 사이에 달라진 호스트 오류), 묶기 실패는
    // 그 오류(원인 로그), 문맥 객체 생성 실패는 그 오류(원인 로그), 자리를 다른 쪽이 이미 씀
    // AlreadyExists. 묶은 뒤의 실패는 문맥·자리를 비운다(묶음은 남고 소유 계층이 Shutdown →
    // EndWorld로 푼다).
    Result<void> Initialize(World& world) noexcept override;

    // service Start(만든 순)를 부른 뒤 문맥 객체의 gameStarted를 발행한다(Actor OnStart 앞 —
    // Sparks handler는 다음 스크립트 단계).
    void OnWorldBeginPlay(World& world) noexcept override;

    // service를 역순으로 끝낸다(Disable → Destroy, f2b-D7).
    void OnWorldEndPlay(World& world) noexcept override;

    // 자리 넷을 비우고, 남은 service를 끝내고, 관찰자를 떼며, runtime 문맥을 비우고 문맥 객체를
    // 놓는다.
    void Deinitialize(World& world) noexcept override;

    // service Tick이다(TickableSubsystems — pause 중에는 World가 부르지 않는다).
    bool IsTickable() const noexcept override {
        return true;
    }

    void OnTick(World& world, const TickContext& context) noexcept override;

    // 묶은 World의 `World` 문맥 객체다(Initialize 전·Deinitialize 뒤 null).
    ObjectHandle Context() const noexcept {
        return context_.Handle();
    }

    // 묶은 World의 `Input` 문맥 객체다(Initialize 전·Deinitialize 뒤 null).
    ObjectHandle InputContext() const noexcept {
        return inputContext_.Handle();
    }

    // 묶은 session이다(Initialize 전·Deinitialize 뒤 nullptr).
    ScriptSession* Session() const noexcept {
        return session_;
    }

    // 살아 있는 WorldService instance 수와 index번째 instance다(만든 순 — 끝낸 뒤 0). 범위 밖
    // index는 Fatal이다.
    usize ServiceCount() const noexcept {
        return services_.Size();
    }

    ObjectHandle Service(usize index) const noexcept {
        return services_[index].object;
    }

private:
    // WorldService instance 하나의 호스트 상태다.
    struct ServiceState {
        ObjectHandle object;
        // 클래스 이름(runtime 모듈 문자열 — 원인 로그)과 수명 hook 비트, 함수표(타입 레코드 —
        // 객체가 사는 동안 유효)다.
        StringView name;
        uint32 hooks = 0;
        const RuntimeExternalInstanceOps* ops = nullptr;
        // Enable이 끝났고 Disable 전인지, Start가 끝났는지(Tick 계열을 부른다)다.
        bool enabled = false;
        bool started = false;
    };
    static Result<void> RunInput(World& world, const TickContext& context, void* user) noexcept;
    static Result<void> RunFixedResume(World& world, const TickContext& context,
                                       void* user) noexcept;
    static Result<void> RunResume(World& world, const TickContext& context, void* user) noexcept;
    static Result<void> RunFrameEnd(World& world, const TickContext& context, void* user) noexcept;

    // 둔 자리를 비운다.
    void ClearStages(World& world) noexcept;
    // runtime 문맥을 비우고 문맥 객체를 놓는다.
    void ReleaseContext() noexcept;
    // Initialize 실패를 되돌린다: 만든 service를 끝내고 문맥·관찰자를 비우고 session을
    // 놓는다(묶음은 소유 계층이 EndWorld로 푼다).
    void Unwind(World& world) noexcept;

    // runtime의 service 클래스를 검사하고(f2b-D2) 만들어 Awake·Enable을 부른다(f2b-D3). 실패는
    // 원인 Error 로그 뒤 그 오류다(만든 것은 services_에 남아 되돌림이 끝낸다).
    Result<void> CreateServices(World& world) noexcept;
    // `World.Audio` 객체를 만들어 문맥 `audio`에 넣는다(26장 30.1절 f-D1).
    Result<void> PlaceAudio(World& world) noexcept;
    // `World.Physics` 객체를 만들어 world를 채우고 문맥 `physics`에 넣는다(27장 31.1절 i-D1).
    Result<void> PlacePhysics(World& world) noexcept;
    // object(클래스 type)를 문맥 `services`·`serviceTypes`에 넣는다(19.7절 f2c-D5).
    Result<void> HoldService(World& world, ObjectHandle object, TypeId type) noexcept;
    // 만든 순으로 Start를 부른다(f2b-D5).
    void StartServices(World& world) noexcept;
    // Start가 끝났고 hook이 있는 service마다 Tick 계열 hook을 부른다(f2b-D6).
    void TickServices(World& world, ExternalLifecycleHook hook,
                      const TickContext& context) noexcept;
    // 역순으로 Disable(Enable된 것)·Destroy를 부르고 목록과 문맥 배열을 비운다(f2b-D7).
    void EndServices(World& world) noexcept;
    // service 하나의 hook이다(오류는 Warning 로그 — 생성 hook은 호출자가 실패로 본다).
    Result<ExternalLifecycleOutcome> RunServiceHook(World& world, const ServiceState& state,
                                                    const ExternalLifecycleCall& call) noexcept;
    // handle의 service 상태다(없으면 nullptr).
    ServiceState* FindService(ObjectHandle handle) noexcept;

    // runtime 관찰자(f2b-D4 — user는 이 subsystem): service handle은 자기 상태로, 그 밖은 World로.
    static void OnStartDone(void* user, ObjectHandle handle) noexcept;
    static void OnTickState(void* user, ObjectHandle handle, bool stopped) noexcept;
    // R2 reload 관찰자(29장 32.9절 b2-D5): service면 캐시한 함수표·hook 비트·이름을 새 revision에서
    // 다시 읽고, 그 밖은 World로 넘긴다.
    static void OnRevision(void* user, ObjectHandle handle,
                           const ExternalTickDefaults& previous) noexcept;
    // World 외부 물리 관찰자(f3-D4): overlap·접촉 통지를 physicsQueue_에 복사한다(hit는 버린다,
    // 실패는 Error 로그).
    static void OnPhysicsNotice(void* user, const ExternalPhysicsNotice& notice) noexcept;
    // 물리 이벤트 batch(f3-D5)다: 쌓인 통지를 떼어 내 단계를 열고 대상마다 물리 hook을 부른다.
    void DeliverPhysics(World& world, ScriptRuntime& runtime) noexcept;

    Allocator& allocator_;
    ScriptSession* session_ = nullptr;
    // 묶은 World다(관찰자가 넘길 곳 — Initialize 전·Deinitialize 뒤 nullptr).
    World* world_ = nullptr;
    // 만든 순의 WorldService다(instance 수명은 문맥 `services`가 쥔다).
    Array<ServiceState> services_;
    // `World` 문맥 객체의 생성 루트다(묶은 동안).
    RootRef<ScriptWorldContext> context_;
    // `Input` 문맥 객체의 생성 루트다(묶은 동안).
    RootRef<ScriptInputSystem> inputContext_;
    // `World.Physics` 객체의 생성 루트다(묶은 동안 — 놓을 때 world를 비운다).
    RootRef<ScriptPhysicsSystem> physics_;
    // 쌓인 물리 통지와 전달 중인 batch, batch 대상 handle 작업 칸이다(f3-D5 — 칸은 재사용한다).
    Array<ExternalPhysicsNotice> physicsQueue_;
    Array<ExternalPhysicsNotice> physicsBatch_;
    Array<ObjectHandle> physicsTargets_;
    // 남은 VM 요청을 이미 알렸는지다(프레임마다 로그가 쌓이지 않게 묶음마다 한 번).
    bool pendingReported_ = false;
};

} // namespace rocks

ROCKS_DECLARE_NATIVE_TYPE_KEY(rocks::ScriptWorldSubsystem, ROCKS_SCRIPTWORLD_API)
