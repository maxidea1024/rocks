#pragma once

#include <Core/Assert.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Transform.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Meta/TypeSchema.h>
#include <Object/AssetId.h>
#include <StaticLightingTypes/LevelLightingPayload.h>
#include <World/LevelKeepAlive.h>
#include <World/Navigation/LevelNavigationData.h>
#include <World/TickScheduler.h>

namespace rocks {

class World;
class Actor;
class Component;
struct GraphDeferredEvent;
struct ObjectGraphLimits;

// 같은 재생성 묶음의 옛 → 새 객체(Actor·component)다(Docs/Design/ScriptRuntime/28-EI6-Plan.ko.md
// 32.38절·32.63절). 묶음 밖 객체는 그대로 돌려준다.
using ActorRegenerationRemap = ObjectHandle (*)(void* user, ObjectHandle old) noexcept;

// handle 하나를 remap으로 옮긴다(RemapRegenerationHandles 재정의용 — 바꿨으면 1, 아니면 0).
inline uint32 RemapRegenerationHandle(ObjectHandle& handle, ActorRegenerationRemap remap,
                                      void* user) noexcept {
    if (handle.IsNull()) {
        return 0;
    }

    const ObjectHandle mapped = remap(user, handle);
    if (mapped == handle) {
        return 0;
    }

    handle = mapped;
    return 1;
}

// 스크립트 재생성을 준비하는 listener다(World::AddRegenerationPrepareListener). World 장부 밖에 쥔
// World 객체를 놓고, 놓은 것이 있으면 참을 돌려준다.
using RegenerationPrepareListener = bool (*)(void* owner, World& world) noexcept;

// 재생성 handle 옮기기의 World 장부 밖 객체 listener다(World::AddRegenerationHandleListener —
// ScriptRuntime 31장 32.65절 c5d2-D3). owner는 등록할 때 준 값, remap·user는 옮김 표다. 자기가
// 가진 handle마다 RemapRegenerationHandle을 부르고 바꾼 수를 돌려준다.
using RegenerationHandleListener = uint32 (*)(void* owner, ActorRegenerationRemap remap,
                                              void* user) noexcept;

// Actor의 수명 단계다. 존재(Constructed)·초기화 완료(Initialized)·게임플레이 참여(Playing)·파괴
// 대기(PendingDestroy)를 구분한다. 활성/비활성(enabled)은 이 단계와 별개 플래그다.
enum class ActorState : uint8 {
    // SpawnActorDeferred 직후. 존재하며 Component를 추가할 수 있지만 hook·Tick이 없다.
    Constructed,
    // FinishSpawning 완료. Component 등록과 OnAwake(·OnEnable)가 끝났다. 시작 대기 중이다.
    Initialized,
    // World가 Playing이고 IsReadyToStart()가 참이 된 프레임 시작에 OnStart를 마쳤다. Tick에
    // 참여한다.
    Playing,
    // DestroyActor 요청됨. Tick에서 빠지고 프레임 끝 안전 지점에서 정리된다.
    PendingDestroy
};

// Component의 수명 단계다.
enum class ComponentState : uint8 {
    // AddComponent 직후(소유 Actor가 아직 Constructed이면 FinishSpawning까지 이 상태다).
    Constructed,
    // OnRegister와 OnAwake(·OnEnable)를 마쳤다. 시작 대기 중이다.
    Initialized,
    // OnStart를 마쳤다. Tick에 참여한다.
    Playing,
    // DestroyComponent 요청됨(또는 소유 Actor가 파괴 대기).
    PendingDestroy
};

const char* ActorStateName(ActorState state) noexcept;

// Actor·Component가 정리되는 이유다(UE EEndPlayReason — Docs/Design/EngineRuntime 17.2절 ERD13).
// 정리를 시작한 쪽이 정하고, 파괴 대기 중에 더 큰 정리(Level·World)가 와도 먼저 정한 이유를
// 유지한다.
enum class EndPlayReason : uint8 {
    // DestroyActor·DestroyComponent·LifeSpan 만료·우회 파괴 복구.
    Destroyed,
    // World 전환(GameInstance OpenWorld)으로 이전 World를 끝낸다.
    LevelTransition,
    // DestroyLevel(Level 내림·스트리밍 아웃).
    RemovedFromWorld,
    // 앱 종료로 World를 끝낸다.
    Quit,
    // Tryout 종료(UE EndPlayInEditor).
    TryoutEnded
};

ROCKS_WORLD_API const char* EndPlayReasonName(EndPlayReason reason) noexcept;

// World 종류다(UE EWorldType — Game·Editor·PIE·EditorPreview·GamePreview·Inactive, Preview가
// EditorPreview·GamePreview를 합친다). Subsystem 생성 판정(16.3절 ERD9)과 GameDirector
// 생성(19.3절)에 쓴다. Docs/Design/EngineRuntime 16.4절.
enum class WorldKind : uint8 {
    // 독립 실행·서버의 게임 World다.
    Game,
    // 편집 World다(BeginPlay하지 않는다 — BeginPlay는 InvalidArgument).
    Editor,
    // 편집 World를 복제해 실행하는 World다(UE PIE).
    Tryout,
    // 에셋 미리보기·썸네일 World다.
    Preview,
    // 적재됐지만 실행하지 않는 World다(BeginPlay는 InvalidArgument, Engine이 Tick하지 않는다).
    Inactive
};

ROCKS_WORLD_API const char* WorldKindName(WorldKind kind) noexcept;
ROCKS_WORLD_API const char* ComponentStateName(ComponentState state) noexcept;

// World의 수명 단계다. 초기화와 게임플레이 시작을 분리한다(에디터·미리보기 World는 Initialized에서
// Tick만 하고 BeginPlay하지 않을 수 있다).
enum class WorldState : uint8 {
    Created,
    // WorldSubsystem 초기화 완료. Spawn·Tick 가능. Actor는 Initialized까지만 진행한다.
    Initialized,
    // BeginPlay 이후. 준비된 Actor가 OnStart하고 Tick에 참여한다.
    Playing,
    // EndPlay 진행 중. 모든 Actor를 정리하고 OnWorldEndPlay를 부른 뒤 Initialized로 돌아간다.
    // Spawn은 되지만 OnStart는 하지 않는다(17.6절).
    EndingPlay,
    // Shutdown 진행 중. 새 Spawn·Tick 등록을 ShuttingDown으로 거부한다.
    TearingDown,
    // Shutdown 완료. Registry가 닫혔다.
    Destroyed
};

// Actor·Component의 Tick 설정이다. 시작(OnStart) 시점에 등록한다. 어느 hook을
// 받을지(tick·fixedTick· lateTick)는 **생성자에서** 정한다 — 의존 선언·부착 간선이 선언 시점의 이
// 값으로 hook 유무를 판정하므로(UE bCanEverTick과 같다) OnAwake에서 켠 hook은 그 전에 건 의존·부착
// 간선을 받지 못한다. phase·priority·interval은 시작 전 OnAwake에서 바꿔도 되고, 시작 후에는
// SetTickEnabled와 World::SetTickPhase·SetTickPriority·SetTickInterval로 바꾼다.
//
// 사용 예(생성자에서):
//   TickSettings& tick = PrimaryTick();
//   tick.tick = true;                      // OnTick을 PrePhysics에서 매 프레임
//   tick.lateTick = true;                  // OnLateTick도 받는다
//   tick.intervalSeconds = 0.5;            // 0.5초마다(누적 delta 전달)
// 잘못된 설정(OnTick 단계가 Physics·LateUpdate·범위 밖, 음수·비유한 interval)은 FinishSpawning·
// AddComponent가 InvalidArgument로 거부한다(IsValidTickSettings). 리플렉션 struct다(Actor·
// Component의 tickSettings 필드 — 생성자 값은 클래스 기본값 레코드에 들어가고 인스턴스 값은
// 저장된다, RuntimeClassMetadata 'A5c 지문 연결'). 경로 쓰기·로드로 들어온 값은 Validate가 같은
// 규칙으로 거부한다.
ROCKS_STRUCT()
struct TickSettings {
    ROCKS_GENERATED_BODY()

    // 리플렉션 검증 hook이다(IsValidTickSettings가 거짓이면 InvalidArgument — 할당·전역 상태
    // 없음). Modular 대상의 다른 모듈(시험)도 부르므로 export한다.
    ROCKS_WORLD_API static Result<void> Validate(const TickSettings& settings) noexcept;

    // OnTick을 받는다. 실행 단계는 phase(PrePhysics·PostPhysics·PreRender 중 하나)다.
    ROCKS_PROPERTY(Edit, Category = "Tick Settings", DisplayName = "Tick",
                   Help = "Receive OnTick in the selected phase.")
    bool tick = false;
    ROCKS_PROPERTY(
        Edit, Advanced, Category = "Tick Settings", DisplayName = "Tick Phase",
        Help = "Frame phase that runs OnTick. Must be PrePhysics, PostPhysics or PreRender.")
    TickPhase phase = TickPhase::PrePhysics;
    // OnFixedTick을 Physics 단계(고정 스텝마다)에서 받는다.
    ROCKS_PROPERTY(Edit, Category = "Tick Settings",
                   Help = "Receive OnFixedTick on every fixed physics step.")
    bool fixedTick = false;
    // OnLateTick을 LateUpdate 단계에서 받는다.
    ROCKS_PROPERTY(Edit, Category = "Tick Settings",
                   Help = "Receive OnLateTick in the LateUpdate phase.")
    bool lateTick = false;
    // 같은 단계 안의 순서(작을수록 먼저)와 실행 간격(초, 0이면 매번)이다. 모든 hook에 공통이다.
    ROCKS_PROPERTY(Edit, Advanced, Category = "Tick Settings",
                   Help = "Order within the same phase. Lower values run first.")
    int32 priority = 0;
    ROCKS_PROPERTY(Edit, Category = "Tick Settings", DisplayName = "Tick Interval", Min = 0,
                   Units = "Seconds", Help = "Time between ticks. Zero ticks every frame.")
    double intervalSeconds = 0.0;
    // World pause 중에도 unscaled delta로 실행한다.
    ROCKS_PROPERTY(Edit, Advanced, Category = "Tick Settings",
                   DisplayName = "Tick Even When Paused",
                   Help = "Keep ticking with unscaled time while the world is paused.")
    bool tickWhenPaused = false;
};

// 등록할 수 있는 Tick 설정인지다(TickSettings 설명의 규칙).
bool IsValidTickSettings(const TickSettings& settings) noexcept;

// Tick hook 종류다. Update는 OnTick(TickSettings::phase), Fixed는 OnFixedTick(Physics), Late는
// OnLateTick(LateUpdate)이다. Function0–3은 Component 보조 Tick 항목(OnTickFunction — 등록 때
// 정한 단계, Docs/Design/EngineRuntime 15.6절 ERD148)이다.
enum class TickHook : uint8 {
    Update,
    Fixed,
    Late,
    Function0,
    Function1,
    Function2,
    Function3
};

// Component 하나의 보조 Tick 항목 수다(번호 0–3 — 15.6절).
inline constexpr uint8 ComponentTickFunctionCount = 4;

// WorldSubsystem 하나의 Tick 함수 수다(번호 0–3 — 16.8절 ERD195, Component 보조 항목과 같다).
inline constexpr uint8 SubsystemTickFunctionCount = 4;

// 보조 Tick 항목 번호의 의존 지점 hook이다. 범위 밖 번호는 계약 위반이다.
//
// 사용 예:
//   world.AddTickPrerequisite({cloth, TickFunctionHook(0)}, {cloth, TickHook::Update});
constexpr TickHook TickFunctionHook(uint8 function) noexcept {
    ROCKS_ASSERT(function < ComponentTickFunctionCount);
    return static_cast<TickHook>(static_cast<uint8>(TickHook::Function0) + function);
}

// 보조 Tick 항목 hook인지다.
constexpr bool IsTickFunctionHook(TickHook hook) noexcept {
    return static_cast<uint8>(hook) >= static_cast<uint8>(TickHook::Function0) &&
           static_cast<uint8>(hook) <= static_cast<uint8>(TickHook::Function3);
}

// 보조 Tick 항목의 등록 설정이다(15.6절 — UE FTickFunction TickGroup·TickPriority·TickInterval·
// bTickEvenWhenPaused, 기본값도 같다). 등록할 때 정하고, 바꾸려면 해제한 뒤 다시 등록한다.
//
// 사용 예:
//   TickFunctionSettings settings;
//   settings.phase = TickPhase::PostPhysics;
//   auto registered = world.RegisterTickFunction(Handle(), 1, settings);
struct TickFunctionSettings {
    // 실행 단계다(PrePhysics·PostPhysics·LateUpdate·PreRender — Physics는 안 된다). 선행이 더
    // 늦은 단계면 늦춰진다(15.3절 ERD3).
    TickPhase phase = TickPhase::PrePhysics;
    // 같은 단계 안의 순서(작을수록 먼저)다.
    int32 priority = 0;
    // 실행 간격(초, 0이면 매번 — 0 이상 유한)이다.
    double intervalSeconds = 0.0;
    // World pause 중에도 unscaled delta로 실행한다.
    bool tickWhenPaused = false;
};

// Tick 의존의 한쪽이다(이 World의 Actor·Component와 그 hook).
struct TickPoint {
    ObjectHandle object;
    TickHook hook = TickHook::Update;

    bool operator==(const TickPoint&) const noexcept = default;
};

// Tick 의존의 출처다. 같은 간선을 여러 출처가 걸 수 있고, 모든 출처가 뗄 때 간선이 없어진다. 엔진이
// 거는 자동 간선(User가 아닌 것)은 순환을 만들면 걸지 않고 Warning을 남긴다(사용자
// 간선은 CycleDetected로 거부 — Docs/Design/EngineRuntime 15.3절 ERD2).
enum class TickEdgeSource : uint8 {
    // AddTickPrerequisite를 부른 사용자 코드다.
    User = 1 << 0,
    // SceneComponent 부착(자식 hook이 부모의 같은 hook 뒤 — UE AttachToComponent).
    Attachment = 1 << 1,
    // 게임 프레임워크(Controller → Pawn 등, Gameplay 모듈).
    Framework = 1 << 2,
    // 움직이는 대상을 읽는 기능이다(대상을 옮기는 것 → 이 Actor를 옮기는 것, Docs/Design/
    // MotionWarping 2.2절). 대상을 바꿀 때 Framework가 건 같은 간선을 떼지 않도록 나눈다.
    Target = 1 << 3,
    // 다른 컴포넌트의 시간을 따르는 기능이다(Docs/Design/AnimationComposition 6.12.3절).
    Timing = 1 << 4
};

// 사용자 등록이 아닌 엔진 단계의 자리다(Docs/Design/EngineRuntime 15.4절 ERD7·ERD102). 한 프레임의
// 실행 순서: ScriptInput(시계 진행 뒤, 시작 처리 앞) → CrowdUpdate(시작 처리 뒤, PrePhysics Tick
// 항목 앞) → 고정 스텝마다 ScriptFixedResume → StepSimulate(그 스텝의
// 사용자 Fixed hook 앞)·PhysicsSimulate(Fixed hook 뒤) → Physics 단계 끝(프레임에 한 번)
// PhysicsResults → StepView → SkeletalPhysicsFinalize → ScriptResume(PostPhysics 단계 시작) →
// LateUpdate 단계 시작 Timers → TickableSubsystems → CameraUpdate → ScriptFrameEnd(PreRender 끝
// 파괴 정리 뒤, GC 앞) → LevelStreaming(ScriptFrameEnd 뒤, GC 앞). 열거 값은 등록 번호다(실행
// 순서와 다르다).
enum class EngineStage : uint8 {
    // 물리 장면을 고정 스텝 하나만큼 진행한다(UE FStartPhysicsTickFunction). 문맥은 그 고정 스텝의
    // 것이다(deltaSeconds = 고정 스텝 길이, fixedStepIndex = 스텝 번호).
    PhysicsSimulate,
    PhysicsResults,
    SkeletalPhysicsFinalize,
    Timers,
    TickableSubsystems,
    CameraUpdate,
    // 스크립트 입력 batch 자리다(ScriptRuntime 11장 14절 EI3a — SL 5.4절 1행). 문맥 phase는
    // PrePhysics다. 여기서 Spawn한 Actor는 같은 프레임 시작 처리에서 OnStart를 받는다.
    ScriptInput,
    // 스크립트 고정 재개 자리다(SL 5.4절 4행). 고정 스텝마다 그 스텝의 사용자 Fixed hook 앞에 돌고
    // 문맥은 그 고정 스텝의 것이다(PhysicsSimulate와 같다).
    ScriptFixedResume,
    // 물리 이벤트 batch → 스크립트 재개 자리다(SL 5.4절 5행). PostPhysics 단계 시작, PostPhysics
    // Tick 항목 앞이다.
    ScriptResume,
    // 스크립트 프레임 끝 자리다(SL 5.4절 7행 — 남은 지연 요청·reload 경계). PreRender 끝의 파괴
    // 정리와 우회 파괴 복구 정리 뒤, GC 조각 앞이다. 그 뒤 그 프레임에는 수명 hook이 돌지 않고,
    // 여기서 요청한 파괴는 다음 프레임 정리에서 처리한다. 문맥 phase는 PreRender다.
    ScriptFrameEnd,
    // Navigation crowd 계산 자리다(15.4절 ERD121 — UE UCrowdManager::Tick이 PrePhysics Actor Tick
    // 앞에 도는 것). PrePhysics 단계 시작, 시작 처리 뒤·PrePhysics Tick 항목 앞이다. pause 중에도
    // 부르고 진행 여부는 콜백이 context.paused로 정한다.
    CrowdUpdate,
    // 레벨 편입 자리다(15.4절 ERD169 — UE가 World Tick 밖에서 UpdateLevelStreaming으로 편입하는
    // 자리). PreRender 끝, ScriptFrameEnd 뒤·GC 조각 앞이다. 이 자리 콜백 안에서만 Tick 중
    // World::AdoptLevel을 받는다(다른 hook 안은 Busy). 문맥 phase는 PreRender이고 pause 중에도
    // 돈다.
    LevelStreaming,
    // 네트워크 수신 자리다(Docs/Design/EngineRuntime 44.2절 — UE는 World Tick 시작의 TickDispatch).
    // 시계 진행 뒤, ScriptInput 앞이라 여기서 복제로 만든 Actor는 같은 프레임 시작 처리에서
    // OnStart를 받는다. 문맥 phase는 PrePhysics이고 pause 중에도 돈다.
    NetReceive,
    // 네트워크 송신 자리다(44.2절 — UE TickFlush). LevelStreaming 뒤, GC 조각 앞이다. 이 콜백은
    // 게임 객체를 만들거나 파괴하지 않는다. 문맥 phase는 PreRender이고 pause 중에도 돈다.
    NetSend,
    // 네트워크가 고정 스텝을 시작하는 자리다(44.2절). 고정 스텝마다 맨 앞, ScriptFixedResume 앞이고
    // 문맥은 그 스텝의 것이다. 고정 스텝이 없는 프레임(pause 등)에는 돌지 않는다.
    NetStepBegin,
    // 받은 RPC 가운데 시작을 기다린 것을 돌리는 자리다(44.2절 ERD252). 시작 처리 바로 뒤,
    // CrowdUpdate와 PrePhysics Tick 항목 앞이다. 여기서 Spawn한 Actor는 다음 프레임에 시작한다.
    // 문맥 phase는 PrePhysics이고 pause 중에도 돈다.
    NetStarted,
    // 스크립트가 객체의 시작을 기다리게 한 일(시작 전에 부른 RPC)을 돌리는 자리다(44.2절). 시작
    // 처리 바로 뒤, NetStarted 앞이다. 여기서 Spawn한 Actor는 다음 프레임에 시작한다. 문맥 phase는
    // PrePhysics이고 pause 중에도 돈다.
    ScriptStarted,
    // 받은 권한 상태로 예측을 바로잡는 자리다(44.2절). NetReceive 바로 뒤, NetInterpolate 앞이다.
    // 문맥 phase는 PrePhysics이고 pause 중에도 돈다.
    NetReconcile,
    // 서버만 옮기는 객체를 보는 시각의 자리에 놓는 자리다(44.2절). NetReconcile 바로 뒤,
    // ScriptInput 앞이라 첫 Tick이 놓인 뒤의 위치를 본다. 문맥 phase는 PrePhysics이고 pause 중에도
    // 돈다.
    NetInterpolate,
    // 네트워크가 고정 스텝을 끝내는 자리다(44.2절). 고정 스텝마다 맨 뒤, PhysicsSimulate 뒤이고
    // 문맥은 그 스텝의 것이다. 고정 스텝이 없는 프레임(pause 등)에는 돌지 않는다.
    NetStepEnd,
    // 예측하는 객체의 고정 스텝을 돌리는 자리다(44.2절). 고정 스텝마다 ScriptFixedResume 뒤, 모든
    // 사용자 Fixed hook 앞이고 문맥은 그 스텝의 것이다. NetStepSubsystem(Gameplay)이 쓰고
    // 네트워크가 없어도 돈다. 고정 스텝이 없는 프레임(pause 등)에는 돌지 않는다.
    StepSimulate,
    // 고정 스텝으로 움직인 객체의 화면 자리를 정하는 자리다(44.2절). Physics 단계 끝,
    // PhysicsResults 뒤·SkeletalPhysicsFinalize 앞에 프레임마다 한 번이고 고정 스텝이 없어도 돈다.
    // 문맥 phase는 Physics이고 pause 중에도 돈다.
    StepView,
    Count
};

inline constexpr uint32 EngineStageCount = static_cast<uint32>(EngineStage::Count);

// "PhysicsResults" 같은 엔진 단계 이름이다. 범위 밖이면 "Unknown"이다.
ROCKS_WORLD_API const char* EngineStageName(EngineStage stage) noexcept;

// 엔진 단계 콜백이다. context.phase는 그 자리의 단계(PrePhysics·Physics·PostPhysics·LateUpdate·
// PreRender)이고, delta·pause 정보는 그 프레임의 값이다.
// NetStepBegin·ScriptFixedResume·StepSimulate·PhysicsSimulate·NetStepEnd만 그 고정 스텝의 값(고정
// 스텝 길이·스텝 번호)이다. pause 정책은 콜백이 context.paused로 정한다(CameraUpdate는 pause 중
// 부르지 않고, 고정 스텝 자리는 고정 스텝이 없으면 돌지 않는다). 실패는 그 프레임 Tick의 실패로
// 돌아가고 WorldStats::engineStageFailures에 센다. 실패해도 뒤 자리는 그대로 돈다.
using EngineStageFunction = Result<void> (*)(World& world, const TickContext& context,
                                             void* user) noexcept;

// Component가 엔진 시스템에 두는 상태의 종류다(Docs/Design/EngineRuntime 23.2절 — UE render·physics
// state). 등록 직후 이 순서로 만들고 해제 직전 역순으로 지운다. EditorSprite는 에디터 World의
// 뷰포트 아이콘이다(Docs/Design/RocksStrata 45.3절 — SceneComponent::EditorSprite).
enum class SystemStateKind : uint8 {
    Render,
    Physics,
    Audio,
    EditorSprite,
    Count
};

inline constexpr uint32 SystemStateKindCount = static_cast<uint32>(SystemStateKind::Count);

ROCKS_WORLD_API const char* SystemStateKindName(SystemStateKind kind) noexcept;

// Component 타입 규칙이다(23.2절 CR6 — Unity DisallowMultipleComponent·RequireComponent 대응,
// UE에는 없다). AddComponent가 등록 전에 소유 Actor의 기존 Component(파괴 대기 제외)에 대 본다.
// 타입 비교는 파생을 포함한다. Span이 가리키는 배열은 정적 저장 기간이어야 한다.
//
// 사용 예:
//   ComponentTypeRules TypeRules() const noexcept override {
//       static const TypeId needs[] = {ObjectTypeIdOf<SceneComponent>()};
//       ComponentTypeRules rules;
//       rules.unique = true;
//       rules.required = needs;
//       return rules;
//   }
// ComponentTypeRules::required에 둘 수 있는 타입 수 상한이다(넘으면 AddComponent가
// InvalidArgument).
inline constexpr usize MaxRequiredComponentTypes = 16;

struct ComponentTypeRules {
    // Actor당 하나다(같은 타입·파생이 이미 있으면 AlreadyExists).
    bool unique = false;
    // 먼저 있어야 하는 타입이다(없으면 DependencyFailed — 자동으로 더하지 않는다).
    Span<const TypeId> required;
    // 함께 있을 수 없는 타입이다(어느 쪽 규칙이든 걸리면 InvalidArgument).
    Span<const TypeId> excluded;
};

// World 진단 수치다. 값은 호출 시점 스냅샷이다.
struct WorldStats {
    uint32 levels = 0;
    uint32 actors = 0;
    uint32 components = 0;
    uint32 pendingDestroyActors = 0;
    uint32 pendingDestroyComponents = 0;
    uint32 waitingToStart = 0;
    uint64 spawnedTotal = 0;
    uint64 destroyedTotal = 0;
    TickStats ticks;
    // 마지막 Tick의 단계별 소요 시간(ns)과 전체 소요 시간이다.
    uint64 phaseNanoseconds[TickPhaseCount] = {};
    uint64 tickNanoseconds = 0;
    // 대상이 이미 파괴되어 건너뛴 Tick 실행 수(마지막 Tick 기준)다.
    uint32 skippedTicks = 0;
    // 엔진 단계 콜백이 실패한 누적 수다.
    uint32 engineStageFailures = 0;
    // 엔진 단계 자리마다 마지막 Tick 안 실행 소요 시간의 합(ns)이다(PhysicsSimulate는 스텝마다
    // 돈다). 그 Tick에 돌지 않았거나 콜백이 없으면 0이다.
    uint64 engineStageNanoseconds[static_cast<uint32>(EngineStage::Count)] = {};
    // LifeSpan이 걸려 만료를 기다리는 Actor 수(시작 전에 건 것 포함)다.
    uint32 pendingLifeSpans = 0;
    // Registry를 직접 조작해 우회 파괴된 Actor·Component·Level을 World가 발견해(Tick 실행·파괴
    // 요청 목록) 정리로 돌린 누적 수다.
    uint32 repairedBypasses = 0;
    // Tick 안 파괴 정리가 프레임 예산(World::MaxFrameDestroyRounds round)을 다 써서 남은 항목을
    // 다음 프레임으로 넘긴 누적 프레임 수다(Docs/Design/EngineRuntime 7.4절 ERD102).
    uint32 deferredDestroyFrames = 0;
    // 스크립트 진입 안 지연 변경의 적용 한 번이 round 상한(World::MaxChangeApplyRounds)을 다 써
    // 남은 요청을 뒤로 넘긴 누적 횟수다(Docs/Design/EngineRuntime 7.4절 ERD104).
    uint32 deferredChangeApplies = 0;
    // 지금 살아 있는 Borrow 수다. Tick 밖에서 0이 아니면 외부 코드가 Borrow를 쥐고 있어 GC가
    // 미뤄진다.
    uint32 externalBorrows = 0;
    // 외부 instance 수명 통로가 기반 오류를 돌려준 누적 수다(Awake·생성 중 Enable의 실패는 그
    // 생성의 실패라 세지 않는다 — ScriptRuntime 11장 14절 EI3b1a).
    uint32 externalLifecycleFailures = 0;
};

// 미룬 편집 효과의 종류다(Docs/Design/WorldEditing.ko.md 3.1절 3항). 편집·undo 쓰기의 setter
// Apply가 객체(Actor·Component)마다 비트를 켜고 World 대기열에 넣으면
// World::FlushDeferredEditEffects가 통지 묶음 밖에서 한다. 실행 중 API는 setter 전에 비트를 켜 두고
// setter 뒤 바로 한다.
enum class EditEffect : uint16 {
    // 변환 전파(dirty 표시·자손 전파·Render 상태·OnTransformUpdated·overlap)다.
    Transform = 1u << 0,
    // 절대 플래그 변경이다(깨끗한 표시를 지우고 변환 전파 — 자손까지 다시 dirty).
    AbsoluteFlags = 1u << 1,
    // 가시성 변경이다(Render 상태 dirty·OnVisibilityChanged).
    Visibility = 1u << 2,
    // 활성 전환이다(OnEnable·OnDisable — World::SetActorEnabled·SetComponentEnabled).
    Enabled = 1u << 3,
    // Tick 설정 변경이다(등록된 Tick을 풀고 지금 설정으로 다시 등록).
    Ticks = 1u << 4,
    // Actor 충돌 표지 변경이다(Component마다 OnActorEnableCollisionChanged, 그다음 root overlap 한
    // 번 — Docs/Design/WorldSettings 3.4.1절). Actor의 Visibility는 모든 SceneComponent의 가시성
    // 효과다.
    ActorCollision = 1u << 5,
    // 다른 객체나 물리 장면을 불러 다시 만드는 일이다. 종류마다 하는 일이 다르다: Primitive는 body
    // (Docs/Design/EngineRuntime 24.3.10절), 스프링 암은 팔 끝(27.9절), 물리 구속은 묶기(26.9절).
    Rebuild = 1u << 6,
    // navmesh에 드는 값의 변경이다(내비게이션 통지). Primitive와 Actor(OnNavigationValuesEdited —
    // Docs/Design/Navigation 11.3절)가 알린다.
    Navigation = 1u << 7,
    // 컴포넌트 모양 크기 변경이다(SceneComponent::OnGeometryEdited — bounds·Render 상태·body를
    // 고치고 부착된 자식에게 알린다).
    Geometry = 1u << 8,
    // 렌더에 보내는 값의 변경이다(Render 상태 dirty만).
    Render = 1u << 9,
    // Mobility 변경이다(등록돼 있으면 시스템 상태를 종류마다 다시 만든다).
    Mobility = 1u << 10
};

constexpr uint16 EditEffectBit(EditEffect effect) noexcept {
    return static_cast<uint16>(effect);
}

namespace detail {
// Tick 대상 종류와 hook 번호다. World 구현 전용이다(hook 번호는 TickHook 값과 같다).
inline constexpr uint8 TickKindActor = 0;
inline constexpr uint8 TickKindComponent = 1;
// WorldSubsystem Tick 함수다(16.8절 ERD195 — TickTarget::slot이 Subsystem 초기화 순서 번호,
// object는 빈 handle).
inline constexpr uint8 TickKindSubsystem = 2;
inline constexpr uint8 TickHookUpdate = 0;
inline constexpr uint8 TickHookFixed = 1;
inline constexpr uint8 TickHookLate = 2;
inline constexpr uint32 TickHookCount = 3;
// 보조 Tick 항목의 첫 hook 번호다(TickHook::Function0 — TickTarget::hook에 그대로 쓴다).
inline constexpr uint8 TickHookFunctionFirst = 3;
} // namespace detail

// Level이 World에 들어오거나 나가는 때다(World::AddLevelListener — Docs/Design/Ignis 14.6.6절).
enum class LevelChange : uint8 {
    // 편입이 확정된 뒤·Actor 시작 앞이다(내비게이션 OnLevelAdopting과 같은 자리 — 컴포넌트 등록
    // 전).
    Adopted,
    // Level 파괴 요청의 첫 번째 때·Actor 파괴를 큐에 넣기 전이다(OnLevelRemoving과 같은 자리).
    Removing,
    // 레벨 조명 자료를 다시 구웠다(World::SetLevelLightingData). Level은 그대로 있다.
    LightingDataChanged,
    // 편입이 끝났다. 배치된 prefab을 펼치고 참조를 되살리고 레벨 스크립트를 깨운 뒤, 새 Actor의
    // BeginPlay 앞이다. 레벨의 Actor를 모두 보아야 하는 쪽은 Adopted가 아니라 이것을 쓴다
    // (World::NotifyLevelAdoptionFinished — Docs/Design/WorldStreaming 4.10절).
    AdoptionFinished,
};

// 스트리밍 셀이 아니라는 셀 번호다(LevelAdoptOptions::streamingCell, World::GetLevelStreamingCell).
inline constexpr int32 NoStreamingCell = -1;

// 레벨 편입 옵션이다(World::AdoptLevel — Docs/Design/LevelPackage/06-World.ko.md 6.6·6.8절).
struct LevelAdoptOptions {
    // 레벨 인스턴스 Guid다. 비면 단독 편입이다(WE-D15 — Actor의 World 안 Entity ID가
    // DeriveGuid(LevelInstanceEntityDomain, levelInstanceGuid, entityGuid)가 된다).
    Guid levelInstanceGuid{};
    // 레벨 패키지의 AssetId다(비면 패키지 없는 Level — 시험·도구). Level 레코드가 기억하고
    // World::GetLevelAsset으로 조회한다(편집 dirty·entityLevels가 쓴다).
    AssetId levelAsset{};
    // 본문을 만든 트랜잭션에서 World::JoinLevelCluster가 Level을 클러스터 루트로 했는지다(그 결과를
    // 그대로 넘긴다 — LevelPackage 6.9절). 참이면 이후 AddComponent가 클러스터에 가입한다.
    bool clustered = false;
    // Level이 World에 있는 동안 살려 둘 것(레벨 패키지 lease 등)이다. 편입이 성공하면 Level
    // 레코드로 옮기고, 실패하면 그대로 둔다(호출자 소유).
    UniquePtr<LevelKeepAlive> keepAlive{};
    // 주 Level로 편입한다(Docs/Design/WorldSettings 2.4절 — 맵의 Level). 주 Level의 WorldSettings가
    // 유효 WorldSettings가 된다. World마다 많아야 하나다(둘째는 AlreadyExists, 예약이 있으면 예약한
    // Level만 주 편입할 수 있다). 주 Level은 WorldSettings를 정확히 하나 가져야 한다(아니면
    // InvalidArgument).
    bool main = false;
    // 레벨 navigation 데이터다(Docs/Design/Navigation 5.4·8.6.1절 — 비면 데이터 없음). World는
    // 형식을 모르고 NavigationSystem::OnLevelAdopting에 넘기기만 한다. 편입이 실패하면 그대로 둔다
    // (호출자 소유).
    LevelNavigationData navigationData{};
    // 레벨 스크립트의 FinishSpawning을 미룬다(Docs/Design/LevelScript 11.5절). 참이면 AdoptLevel이
    // 레벨 스크립트를 Constructed로 두고 호출자가 배치 펼치기·참조 되살리기 뒤
    // World::FinishLevelScript를 부른다(레벨 본문 편입 AdoptPreparedLevel이 그렇게 한다). 거짓이면
    // AdoptLevel이 다른 Actor 뒤에 바로 진행한다. 참으로 편입했으면 호출자가 FinishLevelScript를
    // 반드시 불러야 한다 — 부르지 않으면 레벨 스크립트는 Level과 함께 지워질 때까지 Constructed로
    // 남는다(hook·Tick 없음, 보호는 된다).
    bool deferLevelScript = false;
    // 레벨 조명 자료 에셋의 AssetId다(Docs/Design/Ignis 14.6.6절 — 비면 없음, UE
    // ULevel::MapBuildData). World는 형식을 모르고 Level 레코드에 두어
    // World::GetLevelLightingData로 돌려주기만 한다(로드는 조명 등록부가 한다).
    AssetId lightingData{};
    // Level과 함께 읽은 구운 조명 결과다(Docs/Design/Ignis 14.17.6절 — 쿠킹한 스트리밍 레벨의 주
    // Level과 셀). World는 내용을 모르고 World::GetLevelLightingPayload로 돌려주기만 한다.
    // lightingData나 levelInstanceGuid와 함께 주면 InvalidArgument다.
    SharedPtr<const LevelLightingPayload> lightingPayload{};
    // 레벨 Transform이다(Docs/Design/Prefab/34-Pf9LevelInstance.ko.md 16.42.2절 — UE AddToWorld의
    // LevelTransform). identity가 아니면 편입이 정리 뒤 최종 부모가 없는 Scene Component의 모든
    // 성분과 부모 있는 Component의 absolute 성분을 ApplyLevelTransformTo로 옮긴다(T2). 받을 수 없는
    // 값(IsAcceptableLevelTransform 위반)이나 main과 함께인 identity 아닌 값은
    // InvalidArgument다(T3). Level 레코드가 기억하고 World::GetLevelTransform으로 돌려준다.
    Transform levelTransform{};
    // 월드 스트리밍 셀의 본문이면 levelAsset 안 그 셀의 번호다(Docs/Design/WorldStreaming 4.3.1절).
    // Level 레코드가 기억하고 World::GetLevelStreamingCell로 돌려준다. 셀은 levelAsset이 있어야
    // 하고 main·levelInstanceGuid·항등이 아닌 levelTransform과 함께 쓸 수 없다(InvalidArgument).
    int32 streamingCell = NoStreamingCell;
    // 셀의 형상과 navigation modifier가 저장한 navmesh에 들어 있는지다(StreamingCellRecord의 같은
    // 이름 값 — Docs/Design/Navigation 8.7절). 셀이 아니면 보지 않는다.
    bool baseNavigation = true;
    // 본문을 읽으면서 모르는 타입이라 건너뛴 객체의 수다(WorldBodyStage::SkippedNodes). 목록의 빈
    // 원소보다 많을 수 있다. 진단에만 쓴다(LevelRosterState::skippedObjects).
    uint32 skippedObjects = 0;
    // 다른 컴퓨터와 견줄 key를 갖는지다(World::GetLevelNetKey). 거짓이면 key가 비어, 놓인 Actor의
    // 명단을 적지 않고 서버에 올렸다고 알리지도 않는다. 이 컴퓨터에만 있는 Level에 끈다(예: 전용
    // 서버가 만들지 않는 HLOD 셀 — Docs/Design/Hlod 7.5절). 끈 Level에는 복제하는 Actor를 두지
    // 않는다. 실행 중에 만든 것으로 다뤄진다.
    bool hasNetKey = true;
};

// 레벨 편입 결과다(World::AdoptLevel — Docs/Design/EngineRuntime 29절).
// 구조 되살리기(World::RestoreActor·RestoreComponent)가 노드를 로드해 검사를 마친 뒤·편입(등록·
// FinishSpawning) 전에 부르는 콜백이다(Docs/Design/RocksStrata/17-StructuralChanges.ko.md 17.5절
// 개정 22 — 리플렉션 밖 native 편집 데이터를 등록 전에 되읽어 등록이 만드는 렌더·물리 상태가 그
// 데이터로 만들어지게 한다, UE PreEditUndo → Serialize → PostEditUndo 순서). 실패를 돌려주지
// 않는다 — 콜백이 자기 실패를 기록하고 되살리기는 계속한다. 콜백 안에서 World 구조(Spawn·파괴·
// 부착)를 바꾸지 않는다. function이 null이면 부르지 않는다.
//
// 사용 예:
//   WorldRestoreLoaded loaded{+[](void* user) noexcept { ... }, &state};
//   auto restored = world.RestoreActor(level, snapshot, imports, hold, position, loaded);
struct WorldRestoreLoaded {
    void (*function)(void* user) noexcept = nullptr;
    void* user = nullptr;
    // 선택 — 대상이 아직 되살아나지 않은 이벤트 연결을 모은다(ObjectGraphLoadOptions::
    // deferredEvents). 여럿을 되살리는 쪽이 모두 되살린 뒤 BindDeferredEvents로 잇는다. null이면
    // 그런 연결은 버린다.
    Array<GraphDeferredEvent>* deferredEvents = nullptr;
    // 선택 — 스냅샷을 쓸 때의 그래프 한도다(ObjectGraphSaveOptions::limits). 기본보다 큰 한도로 쓴
    // 스냅샷은 같은 한도를 줘야 읽힌다. null이면 기본 한도다. 부르는 동안만 살아 있으면 된다.
    const ObjectGraphLimits* limits = nullptr;
    // 선택 — imports마다 찍을 때의 타입이다(ObjectGraphLoadOptions::importTypes). 주면 null인
    // import를 빈 참조로 읽는다.
    Span<const TypeId> importTypes;
};

// 편입 전 본문 Level의 WorldSettings 수리 결과다(World::RepairLevelWorldSettings —
// Docs/Design/WorldSettings 2.5절). 편집 열기가 dirty·읽기 전용을 정하는 데 쓴다.
struct LevelWorldSettingsRepair {
    // 없어서 설정 클래스로 새로 만들었다.
    bool created = false;
    // 첫 것 밖의 WorldSettings를 actors에서 뺀 수다.
    uint32 removed = 0;
    // 남긴 것을 0번으로 옮겼다(값은 그대로 — 저장 byte만 바뀐다).
    bool movedToFront = false;
    // 클래스가 설정 클래스와 달라 새 클래스로 바꿨다.
    bool replacedClass = false;
    // 클래스를 바꾸며 옮기지 못한(옛 클래스에만 있는) 필드 수다.
    uint32 droppedFields = 0;

    // 본문을 고쳤는지다(movedToFront 포함).
    bool Changed() const noexcept {
        return created || removed != 0 || movedToFront || replacedClass;
    }
};

struct LevelAdoption {
    ObjectHandle level;
    // 장부에 넣은 Actor 수다(실패한 Actor 포함).
    uint32 actors = 0;
    // FinishSpawning이 실패해 정리된 Actor 수다.
    uint32 failedActors = 0;
    // 정리한 null·root 밖·잘못된 부착 부모 원소 수다.
    uint32 droppedEntries = 0;
    // droppedEntries 가운데 null이 아닌데 끊은 연결(컴포넌트 목록 밖의 root, 잘못된 부착 부모)의
    // 수다. 나머지는 빈 원소라 잃는 값이 없다(건너뛴 노드의 자리 —
    // Docs/Design/BuildTargets 3.15절).
    uint32 brokenLinks = 0;
    // 펼치지 못한 배치 기록 원소 수다(World::SpawnLevelPlacements — World::AdoptLevel은 0이고 레벨
    // 본문 편입(LevelAssets AdoptLevelBody)이 채운다, Docs/Design/Prefab 14.7절).
    uint32 failedPlacements = 0;
    // 되살리지 못해 null로 둔 펼친 노드 참조 행 수다(World::ApplyLevelExpandedReferences —
    // World::AdoptLevel은 0이고 AdoptLevelBody가 채운다, Docs/Design/Prefab 14.8절).
    uint32 orphanedReferences = 0;
    // orphanedReferences 가운데 World가 보관해 저장할 때 다시 내는 수다(편집 World만).
    uint32 keptReferences = 0;
};

} // namespace rocks
