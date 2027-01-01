#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/TypeKey.h>
#include <Object/ObjectRefs.h>
#include <Object/RuntimeTypeOps.h>
#include <ScriptWorld/ScriptInputSystem.h>
#include <ScriptWorld/ScriptWorldContext.h>
#include <ScriptWorld/ScriptWorldSystem.h>
#include <World/ScriptObjectHost.h>
#include <World/World.h>

namespace rocks {

class ScriptRuntime;
class ScriptSession;
struct ScriptServiceClass;

// Sparks를 World에 잇는 WorldSubsystem이다(Docs/Design/ScriptRuntime/11-EI3-Plan.ko.md 14절
// EI3b1c). Initialize에서 바깥 계층 창의 키 `SubsystemKeyOf<ScriptSession>()`로 session을 찾아
// ScriptSession::BindWorld로 묶고, 스크립트 엔진 단계 자리 다섯(EI3a, 58장)에 콜백을 둔다:
//
// - ScriptInput: BeginFrame → OpenStage → RunWantedStarts(paused) (프레임 경계·입력·미룬 Start)
// - ScriptStarted: RunWaitingRpcs → SettleStarts (객체의 시작을 기다리던 RPC)
// - ScriptFixedResume: FixedStep → SettleStarts (고정 step 재개)
// - ScriptResume: Advance(game, ui, paused) → SettleStarts (프레임마다 정확히 한 번)
// - ScriptFrameEnd: 남은 VM 요청 확인(처음 한 번 Error)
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
// 스크립트 객체 host다(Docs/Design/ScriptRuntime/46-ScriptObjects.ko.md 33.12절 so-D3): Game·
// Tryout World의 Initialize가 끝에 World::SetScriptObjectHost로 자신을 꽂는다. World 범위 Sparks
// 객체(Ai 스크립트 노드 등)를 만들어 `$init`·prepare·Awake·Enable을 부르고, 파괴 때 Disable·
// Destroy를 부른다(스크립트 호출 안의 파괴는 그 호출 끝까지 미룬다). EndPlay가 남은 객체를 끝내고
// host를 뗀다.
//
// 스레드: World의 게임 스레드 전용이다.
class ROCKS_SCRIPTWORLD_API ScriptWorldSubsystem final : public WorldSubsystem,
                                                         public ScriptObjectHost {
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

    // `World.System<T>()`의 객체다(15-EI3f 19.16절). 처음이면 만든다. 묶이지 않았거나 만들지 못하면
    // null이다(만들기 실패는 Error 로그). World가 끝나 객체를 놓기 시작하면 새로 만들지 않는다.
    ObjectHandle FindOrCreateSystem(TypeId type) noexcept;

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

    // ScriptObjectHost(33.12절 so-D4·so-D5·so-D9 — World::CreateScriptObject 등이 부른다).
    Result<RootRef<Object>>
    CreateScriptObject(TypeId type, ObjectHandle outer,
                       const ScriptObjectPrepare& prepare) noexcept override;
    void DestroyScriptObject(ObjectHandle object) noexcept override;
    void CancelPendingScriptCalls(ObjectHandle object) noexcept override;
    uint32 ScriptRevision() const noexcept override;
    bool IsScriptObjectIsolated(ObjectHandle object) const noexcept override;
    void OnSavedValuesRestored(ObjectHandle object) noexcept override;
    Result<uint64> BeginCreation() noexcept override;
    void EndCreation(uint64 creation) noexcept override;

    bool MaySaveWithWorld(ObjectHandle object) const noexcept override;

    // 경로가 modules에 든 모듈의 클래스로 만든 객체를
    // 끝낸다(Docs/Design/SparksRelease.ko.md 7.6절). 순서는 World가 끝날 때와 같다: Actor와 다른
    // Actor에 붙은 Component의 파괴를 먼저 요청하고, 그것이 모두 정리된 뒤의 호출이 스크립트 객체와
    // WorldService를 끝낸다. 결과는 아직 붙어 있는 instance 수다. 0이 아니면 다음 프레임에 다시
    // 부른다. 스크립트 호출 밖에서 부른다. 오류: 묶인 session 없음 NotReady, 스크립트 호출 안 Busy,
    // 할당 OutOfMemory.
    //
    // 사용 예(프레임 사이에):
    //   const StringView modules[] = {"Rain", "RainEffects"};
    //   auto left = scripts.EndModuleInstances(modules);
    //   if (left && left.Value() == 0) { /* 모듈을 뺀 reload를 요청한다 */ }
    Result<usize> EndModuleInstances(Span<const StringView> modules) noexcept;

    // 이 host가 만들어 아직 끝내지 않은 스크립트 객체 수다(파괴 대기 포함 — 시험·진단).
    usize ScriptObjectCount() const noexcept {
        return scriptObjects_.Size();
    }

    // 스크립트 호출 끝까지 미룬 파괴 수다(시험·진단).
    usize DeferredScriptObjectDestroys() const noexcept {
        return deferredDestroys_.Size();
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
        // Start를 이미 불렀는지다(정지한 Start를 다시 부르지 않는다).
        bool startAsked = false;
    };

    // `World.System<T>()`로 만든 객체 하나다.
    struct SystemState {
        SystemState(TypeId systemType, RootRef<ScriptWorldSystem>&& system) noexcept
            : type(systemType), object(Move(system)) {
        }

        TypeId type;
        RootRef<ScriptWorldSystem> object;
    };

    // host가 만든 스크립트 객체 하나다(so-D7 — 함수표는 캐시하지 않는다). pin은 미룬 파괴 동안의
    // 루트다(queued일 때만).
    struct ScriptObjectState {
        ObjectHandle object;
        RootRef<Object> pin;
        // Enable이 끝났고 Disable 전인지, 파괴를 미뤘는지다.
        bool enabled = false;
        bool queued = false;
    };

    static Result<void> RunInput(World& world, const TickContext& context, void* user) noexcept;
    static Result<void> RunStarted(World& world, const TickContext& context, void* user) noexcept;
    static Result<void> RunFixedResume(World& world, const TickContext& context,
                                       void* user) noexcept;
    static Result<void> RunResume(World& world, const TickContext& context, void* user) noexcept;
    static Result<void> RunFrameEnd(World& world, const TickContext& context, void* user) noexcept;

    // 둔 자리를 비운다.
    void ClearStages(World& world) noexcept;
    // runtime 문맥을 비우고 문맥 객체를 놓는다.
    void ReleaseContext() noexcept;
    // 만든 순으로 ScriptWorldSystem::OnFrame을 부른다(19.16절).
    void RunSystemFrames(World& world) noexcept;
    // 묶지 못한 객체를 목록에서 뺀다.
    void DropSystem(TypeId type) noexcept;
    // 만든 역순으로 ScriptWorldSystem을 놓는다. 문맥 객체를 놓기 전에 부른다.
    void ReleaseSystems() noexcept;
    // Initialize 실패를 되돌린다: 만든 service를 끝내고 문맥·관찰자를 비우고 session을
    // 놓는다(묶음은 소유 계층이 EndWorld로 푼다).
    void Unwind(World& world) noexcept;

    // runtime의 service 클래스를 검사하고(f2b-D2) 만들어 Awake·Enable을 부른다(f2b-D3). 실패는
    // 원인 Error 로그 뒤 그 오류다(만든 것은 services_에 남아 되돌림이 끝낸다).
    Result<void> CreateServices(World& world) noexcept;
    // service 하나를 만들어 문맥과 services_에 넣고 Awake·Enable을 부른다. 자리는 부르기 전에
    // 잡는다. 실패는 원인 Error 로그 뒤 그 오류다. services_에 넣은 뒤의 실패면 그 항목이 남는다.
    Result<void> CreateService(World& world, const ScriptServiceClass& entry) noexcept;
    // reload가 더한 service를 만든다(SparksRelease 7.5절). 실패한 것은 그것만 끝내고 이어 간다.
    void AddMissingServices(World& world) noexcept;
    // `World.Audio` 객체를 만들어 문맥 `audio`에 넣는다(26장 30.1절 f-D1).
    Result<void> PlaceAudio(World& world) noexcept;
    // `World.Rendering` 객체를 만들어 문맥 `rendering`에 넣는다(RenderTargetTexture 13장).
    Result<void> PlaceRendering(World& world) noexcept;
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
    // 그 가운데 only에 든 service만 끝내고 목록과 문맥 배열에서 뺀다(EndServices와 같은 순서).
    void EndServices(World& world, Span<const ObjectHandle> only) noexcept;
    // service 하나의 hook이다(오류는 Warning 로그 — 생성 hook은 호출자가 실패로 본다).
    Result<ExternalLifecycleOutcome> RunServiceHook(World& world, const ServiceState& state,
                                                    const ExternalLifecycleCall& call) noexcept;
    // handle의 service 상태다(없으면 nullptr).
    ServiceState* FindService(ObjectHandle handle) noexcept;
    // 클래스가 type인 service가 있는지다.
    bool HasService(World& world, TypeId type) noexcept;
    // 클래스가 type인 service의 모듈을 내리는 중인지다.
    bool IsClosing(TypeId type) const noexcept;

    // --- 스크립트 객체 host(ScriptWorldObjects.cpp — 33.12절) ---

    // 추적 표에 하나를 더 넣을 자리와 미룬 파괴 목록 자리를 잡는다(가득이면 회수된 항목을 먼저
    // 걸러 낸다 — so-D7). 실패는 OutOfMemory다.
    Result<void> ReserveScriptObject(World& world) noexcept;
    // CreateScriptObject의 만들기 단계(NewObject → 거울 → `$init` → prepare → Awake → Enable)다.
    // 실패하면 만든 것을 되돌린다(원인 Error 로그).
    Result<RootRef<Object>> MakeScriptObject(World& world, TypeId type, ObjectHandle outer,
                                             const ScriptObjectPrepare& prepare,
                                             StringView name) noexcept;
    // 만든 객체를 표 끝과 색인에 넣는다(표 자리는 ReserveScriptObject가 잡았다 — 색인 실패는
    // OutOfMemory로 표를 되돌린다).
    Result<void> TrackScriptObject(ObjectHandle object) noexcept;
    // 추적 항목이다(없으면 nullptr — 표가 바뀌면 무효).
    ScriptObjectState* FindScriptObject(ObjectHandle object) noexcept;
    // 추적 항목을 표·색인·미룬 목록에서 뺀다(끝 원소를 옮겨 채운다 — 할당 없음).
    void ForgetScriptObject(ObjectHandle object) noexcept;
    // 객체 파괴를 요청하고 추적 항목을 뺀다(만들기 되돌림·파괴 끝).
    void DropScriptObject(World& world, ObjectHandle object) noexcept;
    // 지금 끝낸다: Enable됐으면 Disable, 그다음 Destroy hook, 그다음 파괴 요청(so-D5).
    void DestroyScriptObjectNow(World& world, ObjectHandle object) noexcept;
    // 스크립트 객체 하나의 수명 hook이다(함수표는 부를 때 타입에서 읽는다 — 오류는 Warning 로그,
    // 생성 hook은 호출자가 실패로 본다).
    Result<ExternalLifecycleOutcome> RunObjectHook(World& world, ObjectHandle object,
                                                   const ExternalLifecycleCall& call) noexcept;
    // 남은 스크립트 객체를 표의 역순으로 모두 Disable → 모두 Destroy하고 표를 비운다(so-D6). 객체는
    // 소유자가 쥔 채 남는다(미룬 파괴는 파괴 요청까지 한다).
    void EndScriptObjects(World& world) noexcept;
    // session 진입 끝의 일(ScriptSession::SetEntryEndWork — user는 이 subsystem): 미룬 파괴를 요청
    // 순으로 적용한다(재진입은 바깥 적용이 이어 받는다).
    static void ApplyDeferredDestroys(void* user) noexcept;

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
    // 만든 순의 World 객체다(19.16절).
    Array<SystemState> systems_;
    // 놓기 시작했다. 다시 묶일 때까지 새로 만들지 않는다.
    bool systemsClosed_ = false;
    // host가 만든 스크립트 객체(빼면 끝 원소가 채운다 — so-D6), handle → 표 번호 색인, 미룬 파괴
    // 요청(요청 순 — 용량은 표 용량 이상)이다.
    Array<ScriptObjectState> scriptObjects_;
    HashMap<ObjectHandle, uint32> scriptObjectIndex_;
    Array<ObjectHandle> deferredDestroys_;
    // reload를 적용해 service 목록을 다시 볼 차례다(다음 프레임 첫 단계가 본다).
    bool servicesStale_ = false;
    // 미룬 파괴를 적용하는 중이다(진입 끝 재진입 막기).
    bool applyingDestroys_ = false;
    // 스크립트 객체 자동 이름의 다음 번호다(`<Class>_<n>` — so-D4).
    uint64 nextScriptObjectName_ = 0;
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
