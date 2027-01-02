#pragma once

#include <Base/Compiler.h>
#include <Base/TypeTraits.h>
#include <Collision/CollisionProfileTable.h>
#include <Config/CVarDefinition.h>
#include <Base/Guid.h>
#include <Base/NumericLimits.h>
#include <World/LevelPlacementSyncPurpose.h>
#include <Core/Containers/HashMap.h>
#include <Core/Containers/HashSet.h>
#include <Core/Math/Transform.h>
#include <Core/Optional.h>
#include <Core/Text/String.h>
#include <Core/Time/GameClock.h>
#include <Core/Traits.h>
#include <Core/TypeKey.h>
#include <Object/ModuleRegistration.h>
#include <Object/ClassRef.h>
#include <Object/NativeClass.h>
#include <Object/ObjectOrigin.h>
#include <Object/ObjectRegistry.h>
#include <World/Actor.h>
#include <World/Component.h>
#include <World/ComponentCreateOptions.h>
#include <Core/Optional.h>
#include <World/EntityLinkTable.h>
#include <World/EntityRef.h>
#include <World/KeptLevelReferences.h>
#include <World/Level.h>
#include <World/ActorNoise.h>
#include <World/ActorPlacement.h>
#include <World/PlacedNetActors.h>
#include <World/PrefabOrigins.h>
#include <World/ActorRegeneration.h>
#include <World/ComponentAnchorFrame.h>
#include <World/ActorObserver.h>
#include <World/Physics/ExternalPhysicsNotice.h>
#include <World/Physics/SpawnCollisionMethod.h>
#include <World/Streaming/StreamingBlockScope.h>
#include <World/Streaming/WorldStreamingMode.h>
#include <World/Subsystem.h>
#include <World/WorldSettingsValues.h>

namespace rocks::config {

class ConfigContext;

} // namespace rocks::config

namespace rocks::tags {

class TagDictionary;

} // namespace rocks::tags

namespace rocks {

class ConstructionContext;
class StringBuilderBase;
class ObjectSlotHold;
class WorldCreationPermit;
struct ChildActorConfigure;
struct ChildActorTemplatePart;
class ChildActorComponent;
class PhysicsScene;
class NavigationSystem;
class MovementEventHold;
class WorldSaveSource;
struct SavedActorArrival;
struct SavedChildActor;
struct SpawnedPrefabInstance;
class BodyMaterialResolver;
class ScriptObjectHost;
class IStreamingCellLocator;
class IStreamingSourceProvider;
struct ScriptObjectPrepare;
struct StreamingSource;
class RenderLightScene;
class RenderVisualizerScene;
class RenderMaterialScene;
class RenderTerrainScene;
class World;

// World 수명과 같이하는 Subsystem의 기반이다(SubsystemCollection 참고).
class WorldSubsystem {
public:
    virtual ~WorldSubsystem() = default;

    // World 초기화 중 의존 순서대로 호출된다. 실패하면 World 초기화가 실패한다. 이때 Actor를
    // Spawn해도 된다(초기화 실패 시 함께 정리된다).
    virtual Result<void> Initialize(World&) noexcept {
        return Result<void>::Success();
    }

    // 모든 Subsystem의 Initialize가 끝난 뒤 같은 순서로 호출된다(다른 Subsystem의 초기화 결과를
    // 쓰는 자리 — UE PostInitialize).
    virtual void PostInitialize(World&) noexcept {
    }

    // World BeginPlay 안에서 Actor의 OnStart보다 먼저 호출된다(엔진 내부 단계 이름 BeginPlay가
    // Actor hook OnStart에 대응한다).
    virtual void OnWorldBeginPlay(World&) noexcept {
    }

    // 게임 진행이 끝날 때(Actor 정리 뒤) 초기화 역순으로 호출된다(UE OnWorldEndPlay — UE는
    // 정방향). 바깥 계층 Subsystem을 쓰는 정리는 여기서 끝낸다(이 뒤로 GetOuterSubsystem은
    // nullptr).
    virtual void OnWorldEndPlay(World&) noexcept {
    }

    // 모든 Deinitialize 전에 초기화 역순으로 한 번씩 호출된다(UE PreDeinitialize).
    virtual void PreDeinitialize(World&) noexcept {
    }

    // World 종료 중(모든 Actor 정리 후) 초기화 역순으로 호출된다.
    virtual void Deinitialize(World&) noexcept {
    }

    // 참이면 매 프레임 LateUpdate 시작의 엔진 단계 TickableSubsystems에서 OnTick을 받는다(초기화
    // 순서, 15.4절 — UE UTickableWorldSubsystem). 초기화 뒤 바뀌지 않아야 한다.
    virtual bool IsTickable() const noexcept {
        return false;
    }

    // 참이면 pause 중에도 unscaled delta로 OnTick을 받는다(UE IsTickableWhenPaused).
    virtual bool TickWhenPaused() const noexcept {
        return false;
    }

    // 참이면 Tick하지 않는 편집 World에서도 UpdateEditorFrame마다 OnTick을 받는다(UE
    // IsTickableInEditor — Docs/Design/EngineRuntime 16.10절 ERD202). IsTickable도 참이어야 한다.
    // 게임플레이를 진행하지 않고 화면에 보일 것을 맞추는 subsystem만 켠다. 초기화 뒤 바뀌지 않아야
    // 한다.
    virtual bool TickInEditor() const noexcept {
        return false;
    }

    // 편집 World가 쉬려 할 때 편집 프레임이 하나 더 필요한가다(16장 ERD250). TickInEditor인
    // Subsystem에게만 묻는다. 여러 프레임에 나누어 하는 일이 남았거나 방금 바꾼 표시를 다시 그려야
    // 하면 참이다. 끝나면 거짓이어야 한다. 늘 참이면 편집기가 쉬지 못한다.
    virtual bool WantsEditorFrame() const noexcept {
        return false;
    }

    virtual void OnTick(World&, const TickContext&) noexcept {
    }

    // 매 Tick 프레임 끝에 초기화 차례로 불린다(Docs/Design/EngineRuntime 15.4절 — UE
    // FWorldDelegates::OnWorldPostActorTick·FinishAsyncTrace 자리). 그 프레임의 모든 tick
    // phase·엔진 단계·시스템 상태 다시 만들기·파괴 정리 뒤, ScriptFrameEnd 앞이다. pause 중에도,
    // BeginPlay 전 프레임에도 불린다(판단은 context.paused로). context.phase는 PreRender이고
    // delta는 그 프레임 값이다. 편집 프레임(UpdateEditorFrame)에는 불리지 않는다.
    //
    // 이 안에서는 객체를 만들거나 파괴하지 않는다(그 프레임 정리가 끝났다 — 요청은 다음 프레임
    // 정리 몫이다). 그 프레임의 장면을 읽고 자기 상태를 마무리하는 자리다(예: Plume 비동기 충돌
    // 질의를 돌린다 — Docs/Design/Plume/09-DataPorts/09.22-Pu8g5CollisionQueryPort.ko.md 9.22.4절).
    virtual void OnFrameEnd(World&, const TickContext&) noexcept {
    }

    // 매 Tick 프레임 처음에 초기화 차례로 불린다(UE FWorldDelegates::OnWorldTickStart 자리 —
    // Docs/Design/Plume/12-GameplayIntegration/12.14-Pu11b1ChannelCore.ko.md 12.14.3절). 시계를
    // 진행한 뒤, 네트워크 수신(EngineStage::NetReceive)·스크립트 입력·시작 처리·모든 tick phase
    // 앞이다. pause 중에도, BeginPlay 전 프레임에도 불린다(판단은 context.paused로).
    // context.phase는 PrePhysics이고 delta는 그 프레임 값이다. 편집 프레임(UpdateEditorFrame)에는
    // 불리지 않는다.
    //
    // 이 안에서는 객체를 만들거나 파괴하지 않는다. 자기 상태의 프레임을 여는 자리다(예: Plume
    // 효과 채널이 지난 프레임 자료를 이전 프레임으로 돌린다).
    virtual void OnFrameBegin(World&, const TickContext&) noexcept {
    }

    // 매 Tick 프레임에 tick 단계마다 그 단계의 엔진 단계·tick보다 먼저 초기화 차례로 불린다(UE
    // Niagara World 관리자의 tick 그룹 맨 앞 일 — bHighPriority tick 함수 자리, Docs/Design/Plume/
    // 12-GameplayIntegration/12.14-Pu11b1ChannelCore.ko.md 12.14.3절). context.phase가 그 단계다.
    // Physics는 고정 스텝 수와 무관하게 프레임에 한 번, 첫 고정 스텝 앞에서다(delta는 프레임 값).
    // pause 중에도 불린다(판단은 context.paused로). 편집 프레임에는 불리지 않는다. 이 안에서는
    // tick과 같이 객체를 만들고 파괴할 수 있다(변경 창 안 — 스크립트 요청은 끝에 적용한다).
    // Subsystem 목록은 Initialize 뒤 바뀌지 않아 훅 안에서 더하거나 뺄 수 없고, 훅 안의
    // World::Shutdown은 Busy다(요청은 남는다 — OnFrameBegin도 같다). 고치지 않은 Subsystem의 비용은
    // 프레임마다 빈 가상 함수 11번(프레임 시작 1, 단계마다 시작·끝)이고 할당은 없다.
    virtual void OnPhaseBegin(World&, const TickContext&) noexcept {
    }

    // 매 Tick 프레임에 tick 단계마다 그 단계의 tick(Physics는 단계 끝 엔진 단계까지) 뒤에
    // 초기화 차례로 불린다. 나머지 규칙은 OnPhaseBegin과 같다. PreRender의 것은 시스템 상태 다시
    // 만들기·파괴 정리·OnFrameEnd 앞이다.
    virtual void OnPhaseEnd(World&, const TickContext&) noexcept {
    }

    // World::RegisterSubsystemTickFunction으로 등록한 Tick 함수 function(0–3)이 그 단계에서 불린다
    // (Docs/Design/EngineRuntime 16.8절 ERD195 — UE World 관리자가 거는 Actor 없는 FTickFunction).
    // context.phase가 등록한 단계다. 등록·해제·켜짐 바꾸기는 이 안에서도 된다(해제·끄기는 남은
    // 실행에서 바로 빠지고, 등록은 다음 단계 경계부터다).
    virtual void OnTickFunction(World&, uint8 function, const TickContext& context) noexcept {
        static_cast<void>(function);
        static_cast<void>(context);
    }
};

// World BeginPlay의 시작을 위임받는 쪽이다(Gameplay의 GameplayWorldSubsystem — 19.5절).
// World::BeginPlay가 Subsystem OnWorldBeginPlay 뒤 StartPlay를 부르고, StartPlay는 정확히 한 번
// World::DispatchBeginPlay를 불러야 한다(GameDirector StartPlay → GameState HandleBeginPlay →
// DispatchBeginPlay — UE StartPlay).
class BeginPlayDispatcher {
public:
    virtual Result<void> StartPlay(World& world) noexcept = 0;

protected:
    ~BeginPlayDispatcher() = default;
};

// World보다 바깥 계층(Engine·GameInstance)의 Subsystem을 키로 찾는 창이다. World는 해석하지 않는다
// (World 모듈은 Engine·Gameplay를 모른다 — 3절). 타입 있는 도우미는 바깥 모듈의 자유 함수다
// (GetEngineSubsystem<T> — Engine.h, GetGameInstanceSubsystem<T> — Gameplay). 16.3절 ERD10.
// 계약:
// - find는 찾은 Subsystem을 **그 계층 묶음의 Base
// 포인터**(EngineSubsystem*·GameInstanceSubsystem*)를
//   void*로 바꿔 돌려준다(도우미가 Base*로 되돌린 뒤 T*로 내린다 — 최파생·T* 포인터를 넣으면 다중
//   상속에서 주소가 어긋난다). 여러 계층을 잇는 창은 키가 맞는 계층의 Base 포인터를 돌려준다.
// - context(와 그 Subsystem)는 이 World의 Shutdown이 끝날 때까지 살아 있어야 한다. 엔진이 넣는 기본
//   창은 Engine이 World를 먼저 파괴하므로 지켜진다. 엔진 밖에서 만든 World에 엔진 창을 넣으면 그
//   World를 엔진보다 먼저 Shutdown해야 한다.
struct OuterSubsystemLookup {
    void* (*find)(const void* context, SubsystemKey key) noexcept = nullptr;
    const void* context = nullptr;
};

using WorldSubsystemType = SubsystemType<WorldSubsystem>;

// World Subsystem 공용 생성 판정이다(Docs/Design/RocksStrata 40.5절 1 — UE DoesSupportWorldType을
// 덮는 하위 형). owner는 판정 중인 World다(SubsystemShouldCreate 꼴 — type.shouldCreate에 그대로
// 넣는다). 판정이 없으면 World 기본(Game·Editor·Tryout)이다.
//
// 사용 예:
//   WorldSubsystemType type = MakeSubsystemType<WorldSubsystem, LevelLoader>("LevelLoader");
//   type.shouldCreate = &WorldSubsystemGameOnly;
//
// Game·Tryout World(UE IsGameWorld)에서만 참이다 — 편집 World에 두지 않는 런타임 형.
ROCKS_WORLD_API bool WorldSubsystemGameOnly(const void* owner) noexcept;
// Editor World에서만 참이다 — 편집 World 전용 형.
ROCKS_WORLD_API bool WorldSubsystemEditorOnly(const void* owner) noexcept;
// Game·Editor·Tryout·Preview World에서 참이다 — 에셋 미리보기 World에도 서야 하는 형(렌더 장면,
// 에셋 로드 — Docs/Design/RocksStrata 48.4절 2). 게임 규칙·저장 형은 넣지 않는다.
ROCKS_WORLD_API bool WorldSubsystemWithPreview(const void* owner) noexcept;

// World 모듈의 리플렉션 타입(Level·Actor·Component·SceneComponent — WorldOnly)을 registration에
// 등록한다(rocks::generated::World::RegisterModuleTypes — 의존 모듈 CoreTypeBindings의 struct를
// 먼저, 그다음 base 먼저 클래스). 같은 registration에 다시 부르거나, 다른 registration이 같은 C++
// 타입을 이미 등록했으면 새로 등록하지 않고 lease를 붙잡아 성공한다(멱등). 같은 ID가 다른 C++
// 타입이면 AlreadyExists다. 실패하면 이 호출이 남긴 기록은 되돌려진다. 게임 타입(리플렉션
// 모듈·native 파생)보다 먼저 부른다 — native 파생은 리플렉션 base가 등록된 뒤에만 등록된다.
//
// 수명: registration이 등록한 타입은 registration이 파괴돼도 해제되지 않는다(붙잡은 lease만
// 놓는다). 해제하려면 native 파생을 먼저 Unregister한 뒤 registration.Unregister()를 부르거나(남은
// 파생이 있으면 Busy), Engine처럼 Unregister하지 않고 registration 파괴 -> TypeRegistry::Shutdown
// 순서로 끝낸다(Shutdown은 남은 lease만 검사하고 dependent 순서로 반납한다).
//
// 사용 예:
//   TypeRegistry types(allocator);
//   ModuleRegistration modules(types, allocator);       // types 뒤에 선언해 먼저 파괴한다
//   if (auto registered = RegisterWorldTypes(modules); !registered) { ... }
//   auto spinner = RegisterNativeClass<Spinner>(types);  // Actor.generated.h를 include한 TU
ROCKS_WORLD_API Result<void> RegisterWorldTypes(ModuleRegistration& registration) noexcept;

// World GC 일정 방식이다(Docs/Design/GarbageCollectionScale.ko.md 17.3절).
// - Incremental: World 파괴가 있으면 프레임 끝마다 WorldDesc::gcBudget만큼 증분 slice를 진행한다.
// - FullCollection: 마지막 전체 수집 뒤 실제 경과 시간(Tick에 넘긴 unscaled delta의 합)이
//   WorldGcSchedule::fullCollectionIntervalSeconds를 지나면 프레임 끝에 STW 병렬 전체 수집을
//   한다(UE의 주기 수집 방식 — World 파괴가 있었는지는 보지 않는다).
enum class WorldGcMode : uint8 {
    Incremental,
    FullCollection
};

// World GC 일정이다. 어느 방식이든 World::RequestFullCollection은 다음 GC 단계(Tick 끝)에 STW 병렬
// 전체 수집을 하고, 회수(소멸자·저장소 반환)는 그 뒤 프레임마다 reclaimBudget씩 나눈다.
//
// 사용 예(주기 수집, 간격 30초):
//   WorldDesc desc;
//   desc.gcSchedule.mode = WorldGcMode::FullCollection;
//   desc.gcSchedule.fullCollectionIntervalSeconds = 30.0;
struct WorldGcSchedule {
    // FullCollection 간격 기본값이다(UE gc.TimeBetweenPurgingPendingKillObjects 61.1초에 대응).
    static constexpr double DefaultFullCollectionIntervalSeconds = 60.0;
    // 전체 수집 뒤 프레임마다의 회수 시간 기본값이다(UE gc.IncrementalGCTimePerFrame 2ms에 대응).
    static constexpr uint64 DefaultReclaimNanoseconds = 2000000;

    WorldGcMode mode = WorldGcMode::Incremental;
    // FullCollection에서 전체 수집 사이의 실제 경과 시간(초, 일시정지·시간 배율과 무관)이다. 0
    // 이하면 주기 수집을 하지 않는다(요청만).
    double fullCollectionIntervalSeconds = DefaultFullCollectionIntervalSeconds;
    // 회수 대기가 있을 때 프레임마다 회수에 쓰는 예산이다(ObjectRegistry::DrainRetired).
    GcBudget reclaimBudget{GcBudget::DefaultMaxObjects, DefaultReclaimNanoseconds};
    // 전체 수집의 회수가 끝난 GC 단계(미룬 회수가 다 빠졌을 때 — 회수할 것이 없었으면 수집 직후)에
    // World의 allocator에 Allocator::TrimMemory를 부른다: 쥐고만 있는 메모리를 OS에 돌려준다(UE가
    // GC purge 끝에 FMemory::Trim을 부르는 것에 대응 — GC 설계 18.11.6절). Engine도 이 World를
    // 파괴한 뒤에 같은 값을 보고 부른다. 증분 cycle이 끝날 때는 부르지 않는다. 끄면 호스트가 필요할
    // 때 TrimMemory를 직접 부른다.
    bool trimMemory = true;
};

// Actor Spawn 옵션이다.
struct SpawnParams {
    // 소속 Level이다. null이면 영구 Level이다. 파괴 대기 중인 Level이면 Spawn이 Destroyed로
    // 실패한다.
    ObjectHandle level;
    // hasTransform이면 FinishSpawning이 root SceneComponent에 쓴다(root 상대 Transform ×
    // transform이 root의 월드 Transform이다 — UE SpawnTransform, 17.3절). root가 이미 있으면
    // Component OnRegister 전에 쓰므로 OnRegister와 OnAwake가 옮긴 위치를 본다. OnRegister가 만든
    // root는 등록을 마친 뒤, Actor OnAwake가 만든 root는 OnAwake 뒤에 쓴다. root가 없으면 무시한다.
    Transform transform;
    bool hasTransform = false;
    // 참이면 root의 클래스 기본 상대 Transform을 곱하지 않고 transform을 그대로 쓴다. 전에 있던
    // Actor를 그 자리에 다시 만들 때 쓴다(Docs/Design/SaveGame.ko.md 7.1절 SV-D30).
    bool replacesRootTransform = false;
    // 자리가 막혔을 때 할 일이다(Docs/Design/PhysicsModule 5.7절). Default면 Actor의
    // SpawnCollision을 따른다. 이번 Spawn에만 쓰고 Actor의 값은 바꾸지 않는다. 만들지 않기로 하면
    // FinishSpawning(SpawnActor)이 NotFound로 실패한다. 편집 World에서는 보지 않는다.
    SpawnCollisionMethod spawnCollision = SpawnCollisionMethod::Default;
    // 참이면 지금이 Play 전이어도 게임 중에 만든 Actor로 다룬다(Runtime 출처,
    // Level::SpawnedActors). 맵을 여는 동안 저장된 Actor를 되살릴 때 쓴다. 그래야 다음 저장에도
    // 담긴다. 편집 World에는 게임 중이 없으므로 보지 않는다.
    bool spawnedDuringPlay = false;
    // 참이면 어느 종류의 World에서든 저장하지 않는 Actor다(UE RF_Transient — Docs/Design/
    // EngineRuntime 17.3절 ERD236): Runtime 출처와 Level::SpawnedActors라 레벨 저장과 Tryout 복사가
    // 부분 트리째 뺀다. 엔진이 다른 데이터에서 만들어 내는 Actor(지형의 grass)에 쓴다. 게임 중
    // Spawn 순번을 쓰지 않으므로 만드는 때가 달라져도 다른 Actor의 난수 seed가 바뀌지 않는다.
    // entityGuid와 함께 줄 수 없다(InvalidArgument).
    bool transient = false;
#if ROCKS_WITH_EDITOR_DATA
    // 편집기가 잠시 보이는 Actor다(끌어 놓기의 미리보기 — Docs/Design/RocksStrata 42.10절 6).
    // Level::SpawnedActors에 들고 저장과 ForEachActor에서 빠진다. 편집 World에서만 된다(아니면
    // Spawn이 InvalidArgument다).
    bool editorPreview = false;
#endif
    // 소유 Actor·원인(Actor::SetOwner·SetInstigator와 같은 검사 — 실패하면 Spawn이 실패한다).
    ObjectHandle owner;
    ObjectHandle instigator;
    // 영속 Entity ID다(Docs/Design/WorldEditing.ko.md 2.2절). 비어 있으면 새 무작위 값을
    // 발급한다(발급 실패는 Spawn 실패). 값을 주면 그 값을 쓴다 — 액터 교체·삭제 undo·네트워크
    // 수신처럼 옛 값을 이어받을 때다. 이 World의 살아 있는 Actor(파괴 요청 전)와 겹치면
    // AlreadyExists다.
    Guid entityGuid;
    // 공개 전 Actor와 그 선언 subobject에 값을 넣는다(null이면 부르지 않는다). subobjects는
    // 클래스의 선언 subobject 표와 같은 순서다. 등록과 게임 hook보다 앞이고 생성 트랜잭션 안이라
    // World를 바꿀 수 없다. 저장 게임의 값은 이 뒤에 쓰여 이긴다. 실패하면 Actor가 생기지 않고 그
    // 오류가 결과다. 컴포넌트 하나에는 ComponentCreateOptions::prepare를 쓴다.
    //
    // 사용 예:
    //   params.prepare = [](ConstructionContext& context, ObjectHandle actor,
    //                       Span<const ObjectHandle>, void* user) noexcept -> Result<void> {
    //       return ApplyPartialRecord(allocator, context, actor, *static_cast<Bytes*>(user), ...);
    //   };
    Result<void> (*prepare)(ConstructionContext& context, ObjectHandle actor,
                            Span<const ObjectHandle> subobjects, void* user) noexcept = nullptr;
    // prepare가 object(Actor나 선언 subobject)의 tickSettings를 정했는지다. 참이면 클래스의 Tick
    // 기본값(Sparks @tick)으로 덮지 않는다.
    bool (*setsTickSettings)(ObjectHandle object, void* user) noexcept = nullptr;
    void* user = nullptr;

    // 위치·회전만 정한 Spawn 인자다(scale 1).
    static SpawnParams At(const Transform& at, ObjectHandle level = {}) noexcept {
        SpawnParams params;
        params.level = level;
        params.transform = at;
        params.hasTransform = true;
        return params;
    }
};

// chain(먼저 적용하는 것부터 — 중첩 prefab이면 가장 안쪽 경로 transform부터)의 앵커 frame이다.
// 순수 함수라 어느 스레드에서나 부른다.
//
// 사용 예(경로 [N1, N2]의 frame — N2가 안쪽):
//   const Transform chain[] = {n2Transform, n1Transform};
//   auto frame = MakeComponentAnchorFrame(chain);
//
// 오류: 무효 Transform(비유한·단위가 아닌 rotation) InvalidArgument.
ROCKS_WORLD_API Result<ComponentAnchorFrame>
MakeComponentAnchorFrame(Span<const Transform> chain) noexcept;

// 편입 구움(ActorAdoptTransform::Bake)의 합성이다: frame이 null이거나 항등이면
// TryMultiply(relative, transform), 아니면 TryFromMatrix(M(relative) × frame.matrix ×
// M(transform)). 편입과 편집기 저장의 중첩 root shear 검사(Docs/Design/Prefab 15.29.3절)가 같은
// 판정을 쓴다. 순수 함수라 어느 스레드에서나 부른다. 항등 frame을 곱셈 길로 보내는 것은 판정을
// 바꾸지 않는다(둘 다 행렬 곱을 분해한다 — 반올림만 다를 수 있다). 실패 코드는 늘 Unsupported로
// 모은다(분해의 다른 코드를 넘기지 않는다).
//
// 사용 예(앵커 둔 root를 앵커 값으로 구울 수 있는지):
//   auto frame = world.GetComponentAnchorFrame(root);
//   auto baked = BakeAnchoredRelative(relative, &frame.Value(), anchor);
//
// 오류: 합성이 Transform으로 표현되지 않음(shear·비유한) Unsupported.
ROCKS_WORLD_API Result<Transform> BakeAnchoredRelative(const Transform& relative,
                                                       const ComponentAnchorFrame* frame,
                                                       const Transform& transform) noexcept;

// Actor 묶음 편입(World::AdoptActors)의 구간 하나다 — 묶음 Actor의 연속 구간이고 prefab 인스턴스
// 하나에 해당한다(Docs/Design/Prefab/09-Pf3Spawn.ko.md 12.2절). hook은 구간 단위로 원자적이다.
// 편입 구간의 transform을 최상위 root(부착 부모가 묶음 안에 없는 Actor root)에 쓰는 방식이다
// (Docs/Design/Prefab 14.6절).
enum class ActorAdoptTransform : uint8 {
    // 쓰지 않는다(원형 relative 그대로).
    None,
    // relative에 굽는다: relative = TryMultiply(relative, transform)(12.6절 — UE Child * Parent),
    // Actor frame(ActorAdoptOptions::rootFrames)이 있으면 TryFromMatrix(M(relative) × frame.matrix
    // × M(transform))이다. shear면 편입이 Unsupported다.
    Bake,
    // relative는 그대로 두고 앵커 = transform을 둔다(World::SetComponentAnchor와 같은 앵커 —
    // 월드 행렬 = 상대 × frame × 앵커 × 부모 frame, shear 실패 없음). Actor frame이 있으면 앵커
    // frame으로 둔다.
    Anchor
};

struct ActorAdoptGroup {
    // 이 구간의 Actor 수다(0이면 InvalidArgument).
    uint32 actorCount = 0;
    // transform을 최상위 root에 쓰는 방식이다(None이면 transform을 보지 않는다).
    ActorAdoptTransform transformMode = ActorAdoptTransform::None;
    Transform transform;
    // 선택 — 최상위 root를 붙일 이 World의 파괴 대기 아닌 SceneComponent다(구운 relative·앵커는
    // 그 부모 frame 기준이다).
    ObjectHandle attachParent;
    // 선택 — 구간의 모든 Actor의 owner·instigator다(SpawnParams와 같은 검사).
    ObjectHandle owner;
    ObjectHandle instigator;
    // 구간 Actor의 외부 장부 칸이다(World::BindActorLedger — 0이면 없음).
    uint32 ledgerEntry = 0;
    // 구간 Actor의 외부 장부 둘째 칸이다(Prefab 추적 인스턴스 번호 — Docs/Design/Prefab 14.5절,
    // 0이면 없음). ledgerEntry가 0이면 0이어야 한다(InvalidArgument).
    uint32 ledgerInstance = 0;
    // 최상위 root의 자리가 막혔을 때 할 일이다(Docs/Design/PhysicsModule 5.7절). Default면 그
    // root를 가진 Actor의 SpawnCollision을 따른다. 게임이 prefab을 새로 놓을 때만 AlwaysSpawn이
    // 아닌 것을 준다. 그 밖의 편입은 정해진 자리를 지킨다. 최상위 root가 하나가 아니거나
    // attachParent가 있으면 Default는 AlwaysSpawn과 같고 나머지는 InvalidArgument다. deferred나
    // Placed, fromLevel인 편입에는 AlwaysSpawn만 준다(InvalidArgument).
    SpawnCollisionMethod spawnCollision = SpawnCollisionMethod::AlwaysSpawn;
};

// 편입한 Actor를 넣을 Level 목록이다.
enum class ActorAdoptList : uint8 {
    // Level::spawnedActors(Transient — 실행 중 생성, 저장하지 않는다).
    Spawned,
    // Level::actors(영속 — 편집 World의 프리팹 편집 열기만).
    Placed
};

// World::AdoptActors 실패의 세부 원인이다(같은 ErrorCode를 여러 검사가 돌려줄 때 호출자가
// 구분한다).
enum class ActorAdoptFailure : uint8 {
    // 세부 원인이 없다(ErrorCode로 안다).
    None,
    // 구움 합성(최상위 root relative x 구간 transform)을 Transform으로 나타낼 수 없다(shear —
    // Unsupported).
    BakeNotRepresentable,
    // 자리가 막혀 만들지 않은 구간이 있다(ActorAdoptGroup::spawnCollision). 편입은 성공하고 그
    // 구간만 실패한다.
    SpawnBlocked
};

// 편입하는 Actor 안의 weak 자리가 아직 없는 Actor의 것을 가리킨다는 기록이다. 대상이 생길 때마다
// World가 그 자리를 채운다. 규칙은 World::AdoptEntityLinks의 연결과 같다.
struct ActorAdoptLink {
    // 참조를 담은 객체다. 편입하는 Actor이거나 그 안의 것이다.
    ObjectHandle referrer;
    // referrer 안 weak 자리의 경로다. Map 항목과 Set 원소는 되쓸 수 없어 받지 않는다.
    Span<const PathStep> path{};
    // 대상 Actor의 레벨 지역 Entity ID(ActorAdoptOptions::entityIds와 같은 뜻)와, 그 아래 이름을
    // '.'로 이은 것이다. 대상이 Actor 자신이면 비운다.
    Guid entity;
    StringView subPath{};
};

// World::AdoptActors 옵션이다.
struct ActorAdoptOptions {
    // 넣을 Level이다(null이면 영구 Level).
    ObjectHandle level;
    ActorAdoptList list = ActorAdoptList::Spawned;
    // Actor마다(묶음 순서) 레벨 지역 Entity ID다(0이 아니어야 한다). Level이 레벨 인스턴스면
    // (GetLevelInstanceGuid가 빈 값이 아님) World 안 ID는 DeriveGuid(LevelInstanceEntityDomain, 그
    // Guid, 이 값)이고(레벨 편입과 같다 — Docs/Design/Prefab 14.7절), 아니면 이 값이다. World 안
    // ID는 묶음과 World에서 유일해야 한다. Actor의 저장 값 entityGuid는 이 값(레벨 지역 값)이 된다.
    Span<const Guid> entityIds;
    // 구간들이다(actorCount 합 = Actor 수).
    Span<const ActorAdoptGroup> groups;
    // 선택 — Actor마다(묶음 순서) 앵커 frame이다(Docs/Design/Prefab 15.27절 PF6d2 — 중첩 prefab
    // 경로 합성). 비면 모두 항등, 아니면 길이 = Actor 수(다르면 InvalidArgument). 그 Actor의
    // 최상위 root(부착 부모가 묶음 안에 없는 root)에만 쓰고 구간 transformMode가 Anchor면 앵커
    // frame, Bake면 구움에 넣는다. None 구간에 항등이 아닌 frame이 있으면 InvalidArgument다(쓸 곳이
    // 없는 frame을 조용히 버리지 않는다).
    Span<const ComponentAnchorFrame> rootFrames;
    // 선택 — 주면 들어올 때 None으로 비우고, 실패에 세부 원인이 있으면 적는다.
    ActorAdoptFailure* failureCause = nullptr;
    // 레벨의 배치를 펼친 Actor다. 저장 상태 접점(WorldSaveSource)이 레벨 본문의 Actor처럼 다룬다.
    bool fromLevel = false;
    // 선택 — 게임이 만든 prefab 인스턴스다. World와 함께 저장할 Actor가 있으면 hook을 돌리기 전에
    // 저장 상태 접점에 알린다. actors의 순서와 수는 편입하는 Actor와 같다.
    const SpawnedPrefabInstance* spawnedPrefab = nullptr;
    // entityIds가 이번 spawn에 새로 낸 난수에서 왔다. 실행마다 다른 ID이므로 난수 key로 쓰지 않고
    // 게임 중 Spawn 순번을 매긴다(World::RandomSeedOf).
    bool freshIds = false;
    // 서버에서 복제로 받은 Actor들이다(World::MarkActorReceived와 같은 표시). OnAwake도 맞는
    // HasAuthority를 보게 hook보다 먼저 세운다.
    bool received = false;
    // 선택 — prefab으로 만든 인스턴스 하나의 출처와 배치 번호다. 주면 배치 번호를 components의
    // 차례가 아니라 여기서 받는다(World::UsesPlacedIndices). 명단이 있는 Level에 fromLevel로
    // 편입하면 InvalidArgument다. 그런 것의 번호는 명단이 정한다. 모양이 맞지 않아도
    // InvalidArgument다.
    const PrefabAdoption* prefabParts = nullptr;
    // hook을 돌리지 않고 World::SpawnActorDeferred가 만든 상태로 둔다. 부르는 쪽이 Actor마다
    // World::FinishSpawning을 부르거나 없앤다. fromLevel이나 spawnedPrefab과 함께 주면
    // InvalidArgument다.
    bool deferred = false;
    // 선택 — 이 묶음의 객체가 담은 연결이다. 이미 있는 대상은 hook 전에 알리지 않고 채운다. 담은
    // Actor가 없어지면 지운다. fromLevel이나 Placed와 함께 주거나, referrer가 묶음 밖이거나, 경로를
    // 읽을 수 없으면 InvalidArgument다. 부르는 동안만 살아 있으면 된다.
    //
    // 사용 예:
    //   const PathStep hull{hullField.id};
    //   const ActorAdoptLink link{turret, Span<const PathStep>(&hull, 1), hullEntity};
    //   options.entityLinks = Span<const ActorAdoptLink>(&link, 1);
    Span<const ActorAdoptLink> entityLinks{};
    // 선택 — Actor마다(묶음 순서) 대신할 Entity ID다. 빈 값이면 대신하지 않는다. 그 ID를 다른
    // Actor가 쥐고 있어 새 ID로 만들 때 쓴다. 시작을 마치면 연결(entityLinks)만 그 ID로 이 Actor를
    // 찾고, 쥐고 있던 것은 찾지 않는다. FindActorByEntityId의 답은 그대로다. 그 ID를 쥔 Actor가
    // 새로 오면 대신하기를 그친다. 비지 않은데 수가 Actor와 다르거나, 같은 ID가 둘이거나, 묶음의
    // Actor가 그 ID를 받거나, Placed나 레벨 인스턴스인 Level에 주면 InvalidArgument다.
    Span<const Guid> standsFor{};
};

// World::AdoptActors 결과다.
struct ActorAdoption {
    // 장부에 넣은 Actor 수다(구간 실패로 파괴된 Actor 포함).
    uint32 actors = 0;
    // hook 실패로 통째 파괴된 구간 수다.
    uint32 failedGroups = 0;
};

// Actor 레코드를 지울 때 부르는 외부 장부 통지다(World::BindActorLedger — entry는 0이 아니다).
// instance는 둘째 칸(ActorAdoptGroup::ledgerInstance — 0이면 없음)이다.
using ActorLedgerRelease = void (*)(ObjectHandle actor, uint32 entry, uint32 instance,
                                    void* user) noexcept;

// 실행 중 생성 Actor 하나의 새 외부 장부 칸이다(World::RetagActorLedgers — Docs/Design/Prefab/
// 24-Pf7e3OneLevel.ko.md 16.33.2절 O5, 한 층 풀기가 Actor를 다른 추적 인스턴스로 옮긴다).
struct ActorLedgerRetag {
    ObjectHandle actor;
    // 새 장부 칸이다(0이 아니어야 한다).
    uint32 ledgerEntry = 0;
    // 새 장부 둘째 칸이다(0이면 없음).
    uint32 ledgerInstance = 0;
};

// 펼친 Actor가 속한 배치 원소다(LevelPlacementHooks::memberOf·World::GetPlacementMember).
struct LevelPlacementMember {
    // 원소의 인스턴스 Guid(배치 기록이 저장하는 값)다. 빈 Guid면 배치에서 온 Actor가 아니다.
    Guid instance{};
    // 그 인스턴스의 첫 Actor(원형 순서로 처음 살아 있고 클래스가 EditorOnly가 아닌 것)인지다.
    // 배치 하나를 나타내는 값이 필요한 곳(스트리밍 격자·층)이 이 Actor의 값을 쓴다.
    bool first = false;
};

// 배치 기록 원소 타입 하나의 hook이다(World::BindLevelPlacementHooks — Docs/Design/Prefab/
// 11-Pf5Placement.ko.md 14.7절). Level::Placements의 원소 타입은 World가 모르므로 타입을 아는
// 모듈(Prefab)이 묶는다. Game 스레드에서 hook 밖으로(World 구조를 바꿔도 된다) 부른다. 배치 hook
// 안에서는 배치 API(SetLevelPlacements·Bind·Unbind·Spawn·SyncLevelPlacements)가 Busy다 —
// 테이블·원소 위치·hook 수명이 호출 사이에 바뀌지 않는다(묶은 쪽은 hook 안에서 자신을 없애지
// 않는다).
struct LevelPlacementHooks {
    // level의 Placements 중 elements 위치(그 타입 원소 — 오름차순)를 펼치고 펼치지 못한 수(≤
    // elements 수)를 돌려준다. 오류는 원소 전부의 실패로 센다(SpawnLevelPlacements).
    Result<uint32> (*spawn)(World& world, ObjectHandle level, Span<const uint32> elements,
                            void* user) noexcept = nullptr;
    // 그 타입의 새 원소(그 hook의 순서)를 out 끝에 더한다. null이면 그 타입 원소를 그대로 둔다(게임
    // World). 그 타입이 아닌 원소·빈 원소를 더하면 SyncLevelPlacements가 InvalidArgument다.
    // purpose는 SyncLevelPlacements가 받은 까닭 그대로다. spawn이 펼치지 못한 원소(spawn이 돌려준
    // 실패 수의 원소)는 원래 byte 그대로 다시 내거나 purpose Save를 거부해야 한다(Docs/Design/
    // Prefab 16.6a절 — 편집기 열기는 배치 실패로 레벨을 읽기 전용으로 두지 않으므로 저장이 그
    // 원소를 조용히 지우면 안 된다). spawn이 오류를 돌려주거나 원소 수보다 큰 실패 수를 내면 hook이
    // 어느 원소를 보관했는지 알 수 없으므로 World가 그 Level의 Save 목적 sync를 거부한다
    // (SyncLevelPlacements DependencyFailed — SetLevelPlacements가 기록을 통째로 정하면 풀린다).
    Result<void> (*sync)(World& world, ObjectHandle level, LevelPlacementSyncPurpose purpose,
                         Array<InstancedStruct<>>& out, void* user) noexcept = nullptr;
    // actor가 이 hook이 펼친 Actor면 어느 원소의 것인지 답한다(아니면 빈 값 —
    // World::GetPlacementMember, 레벨 저장이 펼친 Actor를 배치 원소에 잇는다). null이면 이 타입의
    // 펼친 Actor를 찾지 못한다. World 구조를 바꾸지 않는다.
    LevelPlacementMember (*memberOf)(World& world, ObjectHandle actor,
                                     void* user) noexcept = nullptr;
    // 묶음을 풀 때까지 살아야 한다.
    void* user = nullptr;
};

// World 하나에 묶을 수 있는 배치 원소 타입 수 한도다(14.7절).
inline constexpr usize MaxLevelPlacementHookTypes = 16;

// World 생성 설정이다.
struct WorldDesc {
    // 진단용 이름이다. World가 복사해 보관한다.
    StringView name;
    // World의 난수 seed다(World::Seed). 비우면 OS 난수로 정한다. 같은 결과를 되풀이해야 하는
    // 실행(replay·시험)은 값을 준다.
    Optional<uint64> seed;
    // 이 World 객체들의 실행 문맥이다. 살아 있는 World끼리 겹치지 않는 값이어야 한다.
    ContextId context;
    TimeStepPolicy timeStep;
    RegistryOptions objects;
    // 프레임 끝 증분 GC 한 번의 예산이다(WorldGcMode::Incremental).
    GcBudget gcBudget;
    // GC 일정(증분·주기 전체 수집, 전체 수집 뒤 회수 예산)이다.
    WorldGcSchedule gcSchedule;
    // 주면 World의 GC 마킹(증분 slice, 전체 수집, 종료 수집)을 이 scheduler로 병렬로 한다(GC 설계
    // GC-S4 — ObjectRegistry::StepCollection의 scheduler 규칙). 빌림이며 시작된 scheduler여야 하고
    // World보다 오래 살아야 한다. World를 그 worker 스레드에서 tick하지 않는다. 없으면 직렬
    // 마킹이다.
    WorkerScheduler* gcScheduler = nullptr;
    // 초기화할 WorldSubsystem 종류다. 배열은 Initialize가 끝날 때까지 살아 있어야 한다.
    Span<const WorldSubsystemType> subsystems;
    // World 종류다(Subsystem 기본 생성 판정 — 16.4절).
    WorldKind kind = WorldKind::Game;
    // 바깥 계층 Subsystem 조회 창이다(없으면 조회가 언제나 nullptr).
    OuterSubsystemLookup outerSubsystems;
    // Level마다 GC 클러스터를 만든다(기본 — Docs/Design/GarbageCollectionScale.ko.md 13.3절).
    // Level이 클러스터 루트이고 SpawnActor·AddComponent로 만든 리플렉션 Actor·Component가 가입한다.
    // 끄는 것은 측정 비교와 객체 단위 마킹 순서를 보는 시험용이다.
    bool levelClusters = true;
    // 설정 문맥이다(선택 — Docs/Design/CVarSystem/README.ko.md 14.2절). 있으면 Initialize가
    // Global의 자식 CVar 범위를 만들고 Shutdown이 파괴한다(CVarScope). World와 같은 게임 lane이
    // 소유하고 World보다 오래 살아야 한다(범위가 남은 채 문맥을 파괴하면 문맥이 Fatal로 잡는다).
    config::ConfigContext* settings = nullptr;
    // 계층 태그 사전이다(선택 — Docs/Design/TagDictionary.ko.md 7절). 빌림이며 World보다 오래
    // 살아야 한다. Engine::CreateWorld는 WorldCreateDesc::tags가 없으면 엔진 사전을 넣는다. 없으면
    // 이 World의 태그 판정·스크립트 태그 리터럴을 쓸 수 없다(World::Tags()가 nullptr).
    const tags::TagDictionary* tags = nullptr;
    // persistent Level과 편집 World의 새 Level에 만들 WorldSettings 클래스다(Docs/Design/
    // WorldSettings 2.4·2.6절 — Engine::CreateWorld는 시작 때 WorldClassesSettings에서 해석한 값을
    // 넣는다). 비면 WorldSettings다. WorldSettings 파생이고 만들 수 있는(추상 아님) 등록 클래스가
    // 아니면 Initialize가 InvalidArgument다.
    TypeId worldSettingsType{};
    // 게임 결과를 정하는 World(서버, 단독 실행)인지다(World::HasAuthority). Subsystem의
    // Initialize도 물을 수 있게 만들 때 정한다.
    bool hasAuthority = true;
    // 스트리밍 셀을 고르는 방식이다(World::StreamingMode).
    WorldStreamingMode streamingMode = WorldStreamingMode::BySources;
    // 화면을 그리지 않는 전용 서버의 World인지다(World::IsDedicatedServer).
    bool isDedicatedServer = false;
};

namespace detail {

struct ActorBatch;
struct BatchActor;

template <class R>
struct WithResult {
    using Type = Result<R>;
};

template <>
struct WithResult<void> {
    using Type = Result<void>;
};

template <class R>
struct WithResult<Result<R>> {
    using Type = Result<R>;
};

template <class R>
inline constexpr bool IsResultV = false;

template <class R>
inline constexpr bool IsResultV<Result<R>> = true;

template <class R>
inline constexpr bool IsSpanV = false;

template <class R>
inline constexpr bool IsSpanV<Span<R>> = true;

} // namespace detail

// 유효 WorldSettings가 바뀌었다는 알림이다(World::AddWorldSettingsListener — Docs/Design/
// WorldSettings 2.7절). previous·current는 바뀌기 전·뒤의 handle이다(null일 수 있다).
using WorldSettingsListener = void (*)(void* owner, World& world, ObjectHandle previous,
                                       ObjectHandle current) noexcept;

// world가 바라는 스트리밍 셀 가운데 scope의 것이 들어올 때까지 기다리는 함수다
// (World::SetStreamingBlocker). World Tick 밖에서 불린다.
using StreamingBlocker = void (*)(void* owner, World& world, StreamingBlockScope scope) noexcept;

// 지금 자리에서 읽어야 할 것을 모두 읽었는지 답한다(World::AddLoadQuery). 읽지 못해 포기한 것은
// 끝난 것이다. waiting이 null이 아니면 거짓일 때 무엇을 기다리는지 한 구절로 덧붙인다. World 구조를
// 바꾸지 않는다.
using LoadQuery = bool (*)(void* owner, World& world, StringBuilderBase* waiting) noexcept;

// Level이 World에 들어오거나 나간다는 알림이다(World::AddLevelListener — Docs/Design/Ignis
// 14.6.6절).
using LevelListener = void (*)(void* owner, World& world, ObjectHandle level,
                               LevelChange change) noexcept;

// Actor의 실행 환경이다. 자기 ObjectRegistry(독립 실행 문맥), Level(Actor 소유 묶음), Actor 수명
// 기록, TickScheduler, 게임 시계, WorldSubsystem을 소유한다. GameDirector 없이도 동작한다.
//
// 소유 사슬: World -> Level(RootRef) -> Actor(Level의 ObjectRefArray) -> Component(Actor의
// ObjectRefArray). World가 보유하는 객체 루트는 Level 루트뿐이다.
//
// 사용 예:
//   RegisterWorldTypes(modules);                       // 기본 타입 -> 게임 타입 순서로 등록
//   RegisterNativeClass<Spinner>(types);
//   auto created = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
//   World& world = *created.Value();
//   if (!world.Initialize() || !world.BeginPlay()) { ... }
//   auto actor = world.SpawnActor<Spinner>();          // OnAwake·OnEnable까지, OnStart는 프레임
//   시작 while (running) {
//       if (!world.Tick(frameSeconds)) { ... }
//   }
//   if (!world.Shutdown()) { ... }                     // 모든 Actor 정리·Registry 종료
//
// 프레임(Tick) 순서:
//   1) 게임 시계 진행 -> 2) 시작 대기 Actor/Component의 OnStart(Playing·활성일 때) -> 3) Tick 단계:
//   PrePhysics -> Physics(고정 스텝 수만큼) -> PostPhysics -> LateUpdate -> PreRender ->
//   4) 파괴 대기 객체 정리(OnDisable·OnDestroy·OnUnregister·회수 요청) -> 5) 증분 GC 한 조각.
//
// hook 순서(Actor A, Component C):
//   생성: C.OnRegister -> A.OnAwake -> C.OnAwake -> A.OnEnable -> C.OnEnable
//   시작: C.OnStart -> A.OnStart(BeginPlay 전 Spawn은 BeginPlay 안, 이후 Spawn은 다음 프레임 시작)
//   Tick: 같은 단계에서 (priority, 등록 순서) — 같은 priority면 먼저 등록되는 A가 C보다 먼저(자동
//   의존은 없다. 부착된 SceneComponent는 부모 뒤, 그 밖의 순서는 AddTickPrerequisite)
//   정리: C.OnDisable -> A.OnDisable -> C.OnDestroy -> A.OnDestroy -> C.OnUnregister
//   비활성 객체는 활성화될 때까지 OnStart를 미룬다. OnDestroy는 OnAwake가 성공한 객체만 받는다.
//
// 소유·수명 규약:
// - 외부 코드는 Actor·Component·Level의 ObjectHandle을 보관하고 필요할 때 With로 접근한다.
// RootRef를
//   따로 잡지 않는다(정리 후에도 저장소가 남는다). Resolve로 받은 Borrow와 PinForEncode 고정은
//   Tick·Shutdown 전에 반환한다(Borrow가 남으면 GC가 미뤄지고 Shutdown이 Busy다 —
//   WorldStats::externalBorrows. 고정한 Level에서 그 프레임에 Actor를 정리하면 Level 배열을 고칠 수
//   없어 Fatal이다).
// - 파괴 요청(DestroyActor·DestroyComponent·DestroyLevel)은 즉시 메모리를 해제하지 않는다. 대상은
//   곧바로 Tick에서 빠지고, 프레임 끝(4단계)에서 hook과 함께 정리된다. 같은 대상의 중복 요청은
//   성공이다.
// - Objects()로 Registry를 직접 조작해 Actor·Component·Level을 파괴하지 않는다. 그런 객체를 Tick이
//   만나면 World가 레코드를 정리하지만 hook은 받지 못한다.
// - Initialize·BeginPlay·Tick·Shutdown과 소멸은 hook 밖에서만 한다(hook 안에서 호출하면 Busy).
// - World registry에는 World API(SpawnActor·AddComponent·CreateLevel)로만 Actor·Component·Level을
//   만든다. 그 밖에서 만든 객체(직접 NewObject, 그래프 로드)는 World 장부 밖이다 — 수명 기록이 없어
//   Tick·hook을 받지 않는다. 그 객체의 계층 API(Actor::SetRootComponent·Destroy,
//   Component::Destroy, SceneComponent::AttachTo(그 객체를 부모로 쓰는 경우 포함)·Detach)와
//   DestroyComponent는 InvalidArgument이고, 수명 기록이 필요한 World API(DestroyActor·AddComponent·
//   GetComponents)는 StaleHandle이다(편입·외부 생성 거부 정책은 EngineRuntime 문서 4.6절). 컨테이너
//   순회는 원소 수 기준이고 null 원소를 건너뛴다.
//
// 생성 헤더 규약: 이 헤더는 리플렉션 생성 헤더를 include하지 않는다(Engine.h 소비자 전체로 컴파일
// 비용이 번지지 않게). native 파생 T의 SpawnActor<T>·AddComponent<T>는 T::StaticTypeId만 쓰지만,
// 리플렉션 World 타입(Actor·SceneComponent 등)을 템플릿 인자로 쓰는 TU와 RegisterNativeClass<T>를
// 부르는 TU는 그 타입의 생성 헤더 <World/<Type>.generated.h>를 include한다 — 없으면
// ObjectTypeIdOf·RegisterNativeClass의 static_assert가 안내한다(모듈 생성 헤더
// <World/World.module.generated.h>는 등록 함수의 선언만 담는다).
//
// 스레드: 생성한 게임 스레드에서만 사용한다.
class ROCKS_WORLD_API World final : private TickExecutor {
public:
    World(Allocator& allocator, TypeRegistry& types, const WorldDesc& desc) noexcept;
    World(const World&) = delete;
    World& operator=(const World&) = delete;
    // Shutdown하지 않았으면 Shutdown을 시도한다. 외부가 Borrow·RootRef를 보유해 끝낼 수 없으면
    // Fatal이다.
    ~World();

    // 영구 Level을 만들고 WorldSubsystem을 초기화한다. Created에서만 호출할 수 있다(그 외
    // InvalidArgument). 실패하면 초기화한 Subsystem을 역순 정리하고, 그동안 Spawn된 Actor와 Level을
    // 정리한 뒤 Created에 머문다.
    Result<void> Initialize() noexcept;

    // 게임플레이를 시작한다. Initialized에서만 호출할 수 있다. Subsystem의 OnWorldBeginPlay 뒤에
    // 시작 대기 중인 준비된 활성 Actor가 OnStart한다.
    Result<void> BeginPlay() noexcept;

    // 한 프레임을 실행한다(클래스 설명의 프레임 순서). Initialized·Playing에서만 가능하다(Created는
    // InvalidArgument, 종료 이후는 ShuttingDown). 재진입·hook 안 호출은 Busy다.
    Result<void> Tick(double realDeltaSeconds) noexcept;

    // 모든 Actor·Level을 정리하고 Subsystem·Registry를 닫는다. 여러 번 호출해도 안전하다(완료 후
    // Success). Tick·hook 안이면 Busy. 외부가 Borrow·RootRef를 보유해 회수할 수 없으면 그 오류이며
    // TearingDown에 머문다(반환 후 다시 호출). reason은 정리 이유다: Playing이면 EndPlay(reason)를
    // 먼저 부르고, 남은 Actor(EndPlay 뒤 Spawn·Play하지 않은 World)도 이 이유로 정리한다.
    Result<void> Shutdown(EndPlayReason reason = EndPlayReason::Quit) noexcept;

    // STW 병렬 전체 수집을 요청한다(일정 방식과 무관 — 레벨 전환·로딩 화면·메모리 압박). 요청은
    // 다음 GC 단계(Tick 끝)에서 소비된다: Tick 밖에서 부르면 다음 Tick 끝, Tick 안(hook)에서 부르면
    // 그 Tick 끝이다. 증분 cycle이 Marking이면 취소하고, sweep·회수 중이면 회수 없이 끝낸 뒤
    // 수집한다. 회수는 그 뒤 프레임마다 gcSchedule.reclaimBudget씩 나눈다. 외부가 Borrow를 보유해
    // 수집할 수 없으면 요청을 남겨 다음 GC 단계에서 다시 한다. 어느 스레드에서나 부를 수 있다(요청
    // 마커는 atomic이고 게임 스레드의 Tick이 소비한다 — 메모리 압박 신호용).
    //
    // 사용 예(레벨을 내린 뒤):
    //   world.DestroyLevel(level);
    //   world.RequestFullCollection();
    void RequestFullCollection() noexcept;

    // 요청한 전체 수집과 그 회수가 모두 끝났는지다. 참이면 요청 전에 파괴한 객체 중 외부가 쥐지
    // 않은 것은 메모리와 타입 lease까지 돌려줬다. 수집은 Tick 끝에 하므로 요청한 프레임에는
    // 거짓이다. 게임 스레드에서 Tick 밖에서 부른다.
    //
    // 사용 예(스크립트 모듈의 객체를 끝낸 뒤 클래스 등록을 풀기 전에):
    //   world.RequestFullCollection();
    //   ... 프레임마다: if (world.IsFullCollectionSettled()) { RemoveModuleClasses(); }
    bool IsFullCollectionSettled() const noexcept;

    // 이 World의 GC 일정이다(WorldDesc::gcSchedule의 사본).
    const WorldGcSchedule& GcSchedule() const noexcept {
        return gcSchedule_;
    }

    // GC 마킹에 쓰는 병렬 scheduler다(WorldDesc::gcScheduler — 없으면 nullptr, 직렬).
    WorkerScheduler* GcScheduler() const noexcept {
        return gcScheduler_;
    }

    // 설정 문맥이다(WorldDesc::settings — 없으면 nullptr). 물리 설정처럼 World 수명 Subsystem이
    // 등록된 설정 struct를 읽는 데 쓴다(FindSettings).
    config::ConfigContext* Settings() const noexcept {
        return settings_;
    }

    // 계층 태그 사전이다(WorldDesc::tags — 없으면 nullptr). 실행 태그 값(tags::TagId·TagIdSet)은
    // 이 사전의 번호다.
    const tags::TagDictionary* Tags() const noexcept {
        return tags_;
    }

    // 이 World의 물리 장면 접점이다(Docs/Design/PhysicsModule 2.2절 — UE UWorld::GetPhysicsScene).
    // Physics 모듈의 PhysicsWorldSubsystem이 꽂고, 없으면 nullptr이다(물리 없는 World).
    PhysicsScene* GetPhysicsScene() const noexcept {
        return physicsScene_;
    }

    // 이동의 hit과 overlap을 알리지 않는 동안이다(MovementEventHold).
    bool IsHoldingMovementEvents() const noexcept {
        return movementEventHold_ != nullptr;
    }

    // 이 World의 내비게이션 접점이다(Docs/Design/Navigation 4.6절 NV2a — UE
    // UWorld::GetNavigationSystem). Navigation 모듈의 NavigationWorldSubsystem이 꽂고, 없으면
    // nullptr이다(내비게이션 없는 World).
    NavigationSystem* GetNavigationSystem() const noexcept {
        return navigationSystem_;
    }

    // 내비게이션 접점을 꽂거나(system) 뗀다(nullptr). 규칙은 SetPhysicsScene과 같다: Initialized·
    // TearingDown에서만 받고 다른 상태는 InvalidArgument, 다른 접점이 꽂혀 있으면 AlreadyExists다.
    // 접점은 뗄 때까지 살아 있어야 한다.
    Result<void> SetNavigationSystem(NavigationSystem* system) noexcept;

    // 이 World의 저장 상태 접점이다(Docs/Design/SaveGame.ko.md 7절). WorldSave 모듈의
    // WorldSaveSubsystem이 꽂고, 없으면 nullptr이다(레벨은 늘 처음 상태로 올라온다).
    WorldSaveSource* GetSaveSource() const noexcept {
        return saveSource_;
    }

    // 저장 상태 접점을 꽂거나(source) 뗀다(nullptr). 규칙은 SetNavigationSystem과 같다.
    Result<void> SetSaveSource(WorldSaveSource* source) noexcept;

    // 공개 전 노드에 저장된 값을 쓴다(레벨 본문과 prefab을 만드는 모듈이 Commit 전에 부른다). nodes
    // 가운데 Actor만 보고 null은 건너뛴다. localEntities는 노드마다 레벨 지역 Entity ID이고, 비면
    // Actor의 저장 값을 쓴다. 접점이나 저장된 값이 없으면 할 일 없이 성공이다.
    //
    // 사용 예:
    //   auto applied = world.ApplySavedActorValues(transaction, options.levelInstanceGuid, nodes);
    //   if (!applied) { return applied; }   // transaction을 버린다
    //
    // 오류: 두 목록의 길이가 다름 InvalidArgument, 할당 실패, 접점의 오류.
    Result<void> ApplySavedActorValues(ConstructionContext& transaction,
                                       const Guid& levelInstanceGuid,
                                       Span<const ObjectHandle> nodes,
                                       Span<const Guid> localEntities = {}) noexcept;

    // 공개 전 Actor에 ApplySavedActorValues를 부를지다. fromLevel은 레벨이 준 Actor인지다.
    bool RestoresSavedValues(bool fromLevel) const noexcept;

    // level 에셋을 주 레벨로 준비하기 시작한다고 저장 상태 접점에 알린다(레벨 본문을 만드는 모듈이
    // 첫 노드를 만들기 전에 부른다). 접점이 없으면 할 일 없이 성공이다. 오류: 접점의 오류.
    Result<void> PrepareSavedState(AssetId level) noexcept;

    // level의 본문과 배치를 모두 만들었다고 저장 상태 접점에 알린다. 게임이 만들었던 Actor가 여기서
    // 다시 생긴다. 레벨 스크립트를 깨우기 전에 부른다.
    void RestoreSpawnedActors(ObjectHandle level) noexcept;

    // actor를 World 상태에 담는지다: Actor::SavesWithWorld를 켰고 스크립트 host가 막지 않았다
    // (ScriptObjectHost::MaySaveWithWorld). 자식 Actor는 부모가 다시 만드므로 늘 거짓이다. 오류:
    // actor에 닿지 못한 오류.
    Result<bool> SavesActor(ObjectHandle actor) noexcept;

    // object(Actor나 Component)에 저장된 값을 되돌렸다고 스크립트 host에 알린다. 저장 상태 접점이
    // OnActorArriving 안에서 부른다. 스크립트가 없는 World면 아무것도 하지 않는다.
    void NotifySavedValuesRestored(ObjectHandle object) noexcept;

    // 저장 상태 접점이 object(Actor나 Component)의 저장 필드를 읽을 때 부르는 셋이다. Component의
    // 같은 이름 함수에 넘긴다(Component::SavesField, OnSavingWorldState, OnWorldStateSaved).
    // Actor의 필드는 늘 저장하고 할 일이 없다. NotifySavingState의 오류: Component가 준 것.
    bool SavesField(ObjectHandle object, const Guid& field) noexcept;
    Result<void> NotifySavingState(ObjectHandle object) noexcept;
    void NotifyStateSaved(ObjectHandle object) noexcept;

    // EndPlay를 시작했는지다. Shutdown이 끝날 때까지 참이다. 참이면 Actor가 이미 정리됐거나
    // 정리되는 중이라 World의 상태를 담을 수 없다.
    bool HasEndedPlay() const noexcept {
        return endedPlay_ || state_ == WorldState::EndingPlay ||
               state_ == WorldState::TearingDown || state_ == WorldState::Destroyed;
    }

    // 게임이 파괴를 요청했지만 스크립트 단계가 끝나지 않아 아직 살아 있는 Actor를 out 뒤에 붙인다
    // (ERD104). World의 상태를 담는 쪽이 이미 지운 것으로 다룬다. 같은 Actor가 두 번 나올 수 있다.
    // 오류: 할당 실패.
    Result<void> CollectRequestedDestroys(Array<ObjectHandle>& out) const noexcept;

    // Spawn 인자의 Transform을 아직 쓰지 않은 Actor의 루트가 놓일 World 위치다. 지연 Spawn
    // 중이거나, OnRegister나 OnAwake가 루트를 막 만들어 그 hook이 끝나기를 기다리는 때다. 이미
    // 썼거나 루트나 인자가 없으면 NotFound, 나타낼 수 없는 합성이면 그 오류다.
    Result<Transform> GetPendingRootWorld(ObjectHandle actor) noexcept;

    // 레벨이 준 Actor인지다. 레벨 본문의 Actor와 배치를 펼친 Actor가 참이고, 게임이 만든 Actor와 이
    // World에 없는 handle은 거짓이다.
    bool IsActorFromLevel(ObjectHandle actor) const noexcept;

    // --- 객체 단위 권한(Docs/Design/EngineRuntime 44.9절) ---

    // actor와 그 Component들의 상태를 이쪽이 정하는지다(Actor::HasAuthority의 답). 권한 World면
    // 참이다. 클라이언트 World면 로컬 묶음만 참이다: 복제로 받은 Actor가 아니고, Actor와 그
    // Component에 복제 클래스가 하나도 없다. 정리 hook이 도는 동안에도 답이 바뀌지 않는다. 이
    // World에 없는 handle이면 World 값이다.
    bool HasActorAuthority(ObjectHandle actor) const noexcept;

    // 이 World의 Actor나 Component가 복제 클래스인지다. 자기나 base에 복제 필드가 있으면 참이고,
    // 모든 Actor와 Component가 갖는 Actor·Component 자신의 복제 필드는 세지 않는다. 이 World에 없는
    // handle이면 거짓이다.
    bool IsReplicatedClass(ObjectHandle object) const noexcept;

    // actor를 서버에서 복제로 받았다고 적는다. 클라이언트의 복제 계층이 Actor를 만든 직후, 끝내기
    // 전에 부른다. 되돌리지 않는다(복제가 끊겨 남은 Actor도 권한이 없다). 오류: 이 World에 없는
    // handle이면 StaleHandle.
    Result<void> MarkActorReceived(ObjectHandle actor) noexcept;

    // actor를 서버에서 복제로 받았는지다. 서버가 놓은 뒤에도 참이다. 이 World에 없는 handle이면
    // 거짓이다.
    bool IsActorReceived(ObjectHandle actor) const noexcept;

    // 서버에서 받았고 서버가 아직 놓지 않은 Actor인지다. 언제 없앨지는 서버가 정하므로 엔진이
    // 스스로 없애는 일(수명, killZ, 월드 경계 등)은 먼저 이것을 본다. 이 World에 없는 handle이면
    // 거짓이다.
    bool IsActorHeldByServer(ObjectHandle actor) const noexcept;

    // component를 서버에서 받는지(받은 Actor의 부분이거나 배치를 받는다) 적는다. 클라이언트의 복제
    // 계층이 부분을 만들거나 정할 때 켜고, 이제 이쪽 것이 되면 끈다. 오류: 이 World에 없는
    // handle이면 StaleHandle, 받지 않은 Actor의 것을 켜면 InvalidArgument.
    Result<void> SetComponentReceived(ObjectHandle component, bool received) noexcept;
    bool IsComponentReceived(ObjectHandle component) const noexcept;

    // 할 일을 마친 component를 엔진이 스스로 없앤다(다 흐려진 데칼, 끝난 효과와 소리). 서버가 놓지
    // 않은 Actor의, 서버에서 받은 component면 서버가 없앨 것이므로 아무것도 하지 않고 성공이다.
    // 오류는 DestroyComponent와 같다.
    Result<void> DestroyFinishedComponent(ObjectHandle component) noexcept;

    // 서버가 받은 Actor의 복제를 끝내고 이쪽에 남겼다고 적는다. 이제 이쪽이 없앨 수 있으므로
    // 수명(Actor::SetLifeSpan)을 지금부터 센다. 받은 Actor의 수명은 그 전에는 세지 않는다. 권한은
    // 생기지 않는다. NewNetObject로 만든 객체를 놓는다. 이제 Actor의 강한 참조가 살려 둔다.
    // keepNetObjects면 놓지 않는다. 하나씩 DropNetObject로 놓는다. 위치도 이제 이쪽이
    // 정한다(SetActorMovedByServer와, 모든 component의 SetComponentMovedByServer를 끈 것과 같다).
    // 오류: 이 World에 없는 handle이면 StaleHandle, 수명을 걸 메모리가 없으면 OutOfMemory(적은 것은
    // 남는다. 다시 부르면 된다).
    Result<void> ReleaseReceivedActor(ObjectHandle actor, bool keepNetObjects = false) noexcept;

    // 서버가 놓은 받은 Actor를 다시 받는 상태로 돌린다(ReleaseReceivedActor의 반대). 레벨에 놓인
    // Actor를 서버가 다시 복제할 때 클라이언트의 복제 계층이 부른다. 수명을 멈춘다. 놓을 때 풀린
    // 객체(NewNetObject)는 다시 쥐지 않으며, 서버가 옮기는지도 바꾸지 않는다. 할당하지 않는다.
    // 오류: 이 World에 없는 handle이면 StaleHandle, 받은 적이 없으면 InvalidArgument, 파괴를
    // 기다리는 중이면 Destroyed.
    Result<void> ReclaimReceivedActor(ObjectHandle actor) noexcept;

    // --- 레벨에 놓인 Actor의 명단(Docs/Design/EngineRuntime 44.16절, 게임 네트워킹 6f장) ---

    // 이 뒤에 편입하는 Level마다, 복제가 켜진 채 놓인 Actor의 명단을 적게 한다. 서버의 복제가
    // World에 붙을 때 맵을 편입하기 전에 켠다. 권한이 없는 World(클라이언트)는 켜지 않아도 적고,
    // 명단의 Actor를 서버에서 받은 것으로 표시한다. 편집 World와 레벨 key가 없는 Level에는 적지
    // 않는다. 편입하는 도중에 부르면 다음 Level부터다.
    void SetKeepsPlacedNetActors(bool keeps) noexcept;

    // 같은 레벨인지를 다른 컴퓨터와 견주는 값이다. 레벨 인스턴스 Guid, 레벨 에셋, 스트리밍 셀
    // 번호에서 유도한다. 에셋도 인스턴스 Guid도 없거나(코드로 만든 Level), 편입할 때
    // LevelAdoptOptions::hasNetKey를 껐거나, 이 World의 Level이 아니면 빈 Guid다.
    Guid GetLevelNetKey(ObjectHandle level) const noexcept;

    // level의 명단과 그 부분이다. LevelChange::AdoptionFinished부터 Entity ID 순이고 그 뒤로 항목이
    // 늘거나 줄지 않는다. 그 전에는 넣은 차례다. 명단이 없으면 비어 있다. 레벨을 편입하거나 내리면
    // span은 무효다.
    //   for (const PlacedNetActor& placed : world.PlacedNetActors(level)) {
    //       auto parts = world.PlacedNetParts(level).Slice(placed.firstPart, placed.partCount);
    //   }
    Span<const PlacedNetActor> PlacedNetActors(ObjectHandle level) const noexcept;
    Span<const PlacedNetPart> PlacedNetParts(ObjectHandle level) const noexcept;
    // entity의 항목이다. 없으면 null이다.
    const PlacedNetActor* FindPlacedNetActor(ObjectHandle level, const Guid& entity) const noexcept;
    // actor가 명단에 있는지다.
    bool IsPlacedNetActor(ObjectHandle actor) const noexcept;
    // actor가 명단이 있는 Level에 놓인 것인지다. 복제를 끈 채 놓였어도 참이다. 실행 중에 만든 것은
    // 거짓이다.
    bool IsActorPlacedInNetLevel(ObjectHandle actor) const noexcept;
    // 명단이 있는 Level에 놓인 actor의 저장된 구성이다. 복제를 끈 채 놓인 것도 답한다. 그런 것은
    // 자기 복제 필드가 있는 component도 건너뛴 component도 없으면 적어 두지 않으므로 null이다. 그런
    // 것의 PlacedNetActor::actor는 올릴 때의 것이다. 게임이 그 뒤에 더하고 뺀 것은 나타나지 않는다.
    // 유효한 때는 PlacedNetActors와 같다.
    const PlacedNetActor* FindSavedNetActor(ObjectHandle actor) const noexcept;
    // 그 구성의 복제하는 부분이다. 배치 번호 순이다. 없으면 비어 있다. prefab으로 만든 것도 원형에
    // 있던 부분을 답한다(출처를 적는 World와, 서버에서 받은 Actor만). 그때의 span은 actor가 있는
    // 동안 유효하다. 게임이 없앤 것도 남아 있다.
    Span<const PlacedNetPart> SavedNetParts(ObjectHandle actor) const noexcept;
    // 명단에는 없지만 저장 기록에 따라 없앤, 전에 복제하던 Actor의 Entity ID다.
    Span<const Guid> RemovedNetActors(ObjectHandle level) const noexcept;
    // LevelChange::AdoptionFinished를 보냈고 아직 없어지는 중이 아닌지다. 뒤늦게 붙은 쪽이 이미
    // 올라온 Level을 찾을 때 쓴다(ForEachLevel).
    bool IsLevelAdoptionFinished(ObjectHandle level) const noexcept;
    // 명단이 온전한지다. 온전하지 않으면 상대의 명단과 견줄 수 없다.
    LevelRosterState GetLevelRosterState(ObjectHandle level) const noexcept;

    // 이 뒤에 prefab으로 만드는 Actor마다 출처를 적게 한다(FindPrefabOrigin). 서버의 복제가 World에
    // 붙을 때 켠다. 적을 메모리가 없으면 그 편입이 실패한다.
    void SetKeepsPrefabOrigins(bool keeps) noexcept;
    bool KeepsPrefabOrigins() const noexcept {
        return keepsPrefabOrigins_;
    }
    // prefab으로 만든 actor의 출처다. 적지 않았으면 null이다. actor가 있는 동안 유효하고,
    // 재생성하면 새 Actor가 이어받는다. prefab으로 만들었는데 적지 않은 것은 GetActorLedgerEntry로
    // 가린다.
    //   if (const PrefabActorOrigin* origin = world.FindPrefabOrigin(actor)) {
    //       Write(origin->instance->prefab, origin->root);
    //   }
    const PrefabActorOrigin* FindPrefabOrigin(ObjectHandle actor) const noexcept;
    // actor를 스스로 복제하는 것으로 등록했다고 그 인스턴스에 적는다
    // (PrefabInstanceOrigin::replicated). 처음이면 참이다. 출처가 없으면 거짓이다.
    bool NotePrefabReplicated(ObjectHandle actor) noexcept;
    // actor를 더는 함께 만든 것에 딸려 보내지 않는다(PrefabActorOrigin::companion).
    void EndPrefabCompanion(ObjectHandle actor) noexcept;
    // actor의 component를 배치 번호로 가리키는지다. 명단이 있는 Level에 놓인 것과, prefab으로
    // 만들면서 번호를 받은 것(ActorAdoptOptions::prefabParts)이 참이다. 거짓이면 클래스가 선언한
    // subobject의 자리로 가리킨다.
    bool UsesPlacedIndices(ObjectHandle actor) const noexcept;

    // component가 소유 Actor의 저장된 component 가운데 몇 번째인지다. 1부터 세고, 실행 중에
    // 더했거나 65,535번째를 넘거나 이 World에 없으면 0이다. 레벨이나 prefab에서 온 Actor만 번호를
    // 갖는다. 앞의 component를 빼도 바뀌지 않는다. prefab으로 만든 것은 원형에서의 차례이고,
    // override가 지운 것도 번호를 차지하며 override가 더한 것은 0이다.
    uint16 GetPlacedIndex(ObjectHandle component) const noexcept;
    // 그 번호의 component다. 없으면 null이다.
    ObjectHandle FindPlacedComponent(ObjectHandle actor, uint16 placedIndex) const noexcept;

    // 레벨에서 온 actor를 클라이언트에서 없앴는지다(Actor::StopReplication(false)). 참이면 다시
    // 복제할 수 없다.
    bool IsActorGoneOnClients(ObjectHandle actor) const noexcept;
    // 명단이 있는 Level에 놓인 Actor와 그 저장된 component가 생기거나 없어질 때마다 커진다: 편입,
    // 파괴 요청, 레벨을 내림, 클라이언트에서 없앰, 재생성. 저장된 ID로 찾아 둔 handle이 아직 맞는지
    // 볼 때 쓴다. 같으면 다시 찾지 않아도 된다. 1부터다.
    uint64 PlacedRevision() const noexcept {
        return placedRevision_;
    }

    // component가 놓인 Actor의 저장된 component 가운데 첫 번째부터 이것까지의 타입으로 만든 값이다.
    // 배치 번호가 같은 두 컴퓨터의 component가 정말 같은 것인지 견준다(한쪽이 모르는 타입을
    // 건너뛰면 번호가 밀린다). 명단이 있는 Level에 놓인 것이 아니면 0이다.
    uint32 GetPlacedLayout(ObjectHandle component) const noexcept;

    // actor를 재생성하려고 없애는 중인지다. Ending을 받은 쪽이 파괴와 가른다. 같은 Entity ID의 새
    // Actor가 곧 시작한다.
    bool IsActorBeingRegenerated(ObjectHandle actor) const noexcept;
    // actor를 없앤 것을 클라이언트가 알아야 하는지다. 지금 복제하거나 이미 클라이언트에서 없앴으면
    // 참이다. 파괴를 저장하는 쪽이 함께 적는다(SavedActorArrival::replicated).
    bool TellsClientsOfDestroy(ObjectHandle actor) noexcept;

    // level을 올린 곳에 내렸다 다시 올리라고 부탁한다. 맡은 곳이 부탁만 적고 다음 갱신에 하므로
    // 알림 안에서도 부를 수 있다. 오류: 이 World의 Level이 아니면 StaleHandle, 이미 내리는 중이면
    // Destroyed, 맡은 곳이 없으면 NotFound, reloader 안이면 Busy.
    Result<void> RequestLevelReload(ObjectHandle level) noexcept;
    // 그 부탁을 받을 곳을 더하고 뺀다. owner는 뺄 때까지 살아 있어야 한다. 오류: null이면
    // InvalidArgument(빼기는 NotFound), 이미 있으면 AlreadyExists, 없으면 NotFound, reloader 안이면
    // Busy, OutOfMemory.
    //   (void)world.AddLevelReloader(&OnReload, this);
    Result<void> AddLevelReloader(LevelReloader reloader, void* owner) noexcept;
    Result<void> RemoveLevelReloader(LevelReloader reloader, void* owner) noexcept;

    // actor와 함께 복제되는, Component가 아닌 객체를 actor 아래에 만들고 actor가 없어질 때까지
    // 살려 둔다. 받은 객체와, 복제 계층이 Actor마다 두는 객체에 쓴다. 이름은 AddComponent처럼
    // 자동으로 붙인다. World가 쥐므로 World를 닫는 데 방해가 되지 않는다. World가 시작하기 전이어도
    // Runtime 출처다. 오류: 이 World에 없는 actor면 StaleHandle, 파괴 대기면 Destroyed, type이
    // Actor나 Component를 물려받았으면 InvalidArgument, 등록하지 않은 타입이면 NotFound, World가
    // 끝나는 중이면 ShuttingDown, 객체 생성의 오류, OutOfMemory. 실패하면 아무것도 남지 않는다.
    Result<ObjectHandle> NewNetObject(ObjectHandle actor, TypeId type) noexcept;
    // 그렇게 잡은 객체를 놓는다. 잡지 않은 객체면 거짓이다.
    bool DropNetObject(ObjectHandle actor, ObjectHandle object) noexcept;
    bool HoldsNetObject(ObjectHandle actor, ObjectHandle object) const noexcept;
    // actor에 그렇게 잡은 객체의 수와 그 하나다. index가 넘으면 null이다. 하나를 놓으면 마지막 것이
    // 그 자리로 오므로, 놓으며 훑을 때는 뒤에서부터 본다.
    usize CountNetObjects(ObjectHandle actor) const noexcept;
    ObjectHandle GetNetObject(ObjectHandle actor, usize index) const noexcept;

    // --- 위치의 복제(Docs/Design/EngineRuntime 44.15절, 게임 네트워킹 6d장) ---

    // actor의 배치가 바뀌면 적게 한다. 루트를 바꿔도 따라간다. 켜기 전의 이동은 적지 않으므로,
    // 켠 쪽이 처음 한 번 읽는다. 오류: 이 World에 없는 handle이면 StaleHandle.
    //
    // 사용 예(복제 계층):
    //   (void)world.TrackActorTransform(actor, ActorTransformTracking::Own);
    //   ...
    //   if (world.TakeMovedActors(moved)) {
    //       for (const MovedActor& entry : moved) { ... }
    //   }
    Result<void> TrackActorTransform(ObjectHandle actor, ActorTransformTracking tracking) noexcept;

    // 추적하는 actor를 스스로 움직인 것으로 적는다. 다음에도 봐야 할 때 부른다. 추적하지 않는
    // 것이면 무시한다. 메모리가 없어도 잃지 않는다.
    void MarkActorMoved(ObjectHandle actor, bool teleported = false) noexcept;
    // 꺼냈지만 다루지 못한 것을 그대로 되돌려 적는다. 그 밖의 규칙은 위와 같다.
    void MarkActorMoved(const MovedActor& moved) noexcept;

    // 지난번 뒤로 움직인 Actor를 적힌 순서로 꺼내고 비운다. 파괴 대기인 것도, 이미 없어진 것도 줄
    // 수 있다. 목록에 넣을 메모리가 없었던 것은 뒤에 온다. 오류: OutOfMemory(적은 것은 그대로
    // 남는다).
    Result<void> TakeMovedActors(Array<MovedActor>& out) noexcept;
    // 아직 꺼내지 않은 순간이동(teleported, ownTeleported)을 돌려주고 그것만 지운다. actor 하나를
    // 먼저 읽을 때 쓴다(복제를 끝낼 때). 이 World에 없으면 모두 거짓이다.
    MovedActor TakeActorTeleport(ObjectHandle actor) noexcept;
    // Actor나 component의 이동을 적은 횟수와 파괴를 요청한 횟수의 합이다. 꺼낸 뒤에 읽어 둔 것이
    // 아직 맞는지를 값 하나로 안다. 이미 적힌 것에 더 적어도 는다.
    uint64 MoveMarks() const noexcept {
        return moveMarks_;
    }

    // component 하나의 배치와 상태를 같은 규칙으로 적게 한다(6.35절). Actor의 추적과는 따로다. 한
    // component가 둘 다일 수 있다. 소유 Actor의 루트가 바뀌면 추적하는 component를 모두 적는다(누가
    // 루트인지에 따라 보낼 것이 달라진다). 오류: 이 World에 없는 handle이면 StaleHandle.
    //
    // 사용 예(복제 계층):
    //   (void)world.TrackComponentTransform(turret, ComponentTransformTracking::Own);
    //   ...
    //   if (world.TakeMovedComponents(moved)) {
    //       for (const MovedComponent& entry : moved) { ... }
    //   }
    Result<void> TrackComponentTransform(ObjectHandle component,
                                         ComponentTransformTracking tracking) noexcept;
    // MarkActorMoved, TakeMovedActors, TakeActorTeleport와 같다.
    void MarkComponentMoved(ObjectHandle component, bool teleported = false) noexcept;
    // actor는 보지 않는다. 소유 Actor는 World가 안다.
    void MarkComponentMoved(const MovedComponent& moved) noexcept;
    Result<void> TakeMovedComponents(Array<MovedComponent>& out) noexcept;
    bool TakeComponentTeleport(ObjectHandle component) noexcept;

    // component 아래에 붙은 것 가운데 추적하는 component(어느 Actor의 것이든)와, 추적하는 다른
    // Actor와, 자기 component 아래에 루트가 붙은 Actor를 움직인 것으로 적는다. 사이에 다른
    // component를 두고 붙은 것도 든다. 자리는 그대로인데 붙은 곳을 가리키는 법이 바뀌었을 때(루트를
    // 바꿈, 부분으로 더하거나 뺌) 부른다. component의 부모가 바뀌면 World가 부른다. 그 위의 Actor가
    // 무엇인지 달라졌기 때문이다. component 자신은 적지 않는다. 메모리가 없어도 잃지 않는다.
    void MarkAttachedMoved(ObjectHandle component) noexcept;

    // 아직 끝내지 않은 actor(SpawnActorDeferred)의 Spawn 위치를 월드 값으로 정한다.
    // FinishSpawning이 루트에 쓴다. 루트를 나중에 만드는 Actor도 같다. 오류: 이 World에 없는
    // handle이면 StaleHandle, 이미 끝냈거나 끝내는 중이거나 유효하지 않은 변환이면 InvalidArgument.
    Result<void> SetSpawnTransform(ObjectHandle actor, const Transform& transform) noexcept;

    // 받은 actor의 위치를 서버가 정하는지다. 켜면 루트의 물리 body가 Kinematic이 되고 엔진의 이동
    // 코드가 루트를 옮기지 않는다. 끄면 다시 이쪽이 옮긴다. 시뮬레이션하는 루트가 용접되지 않은 채
    // 붙어 있었으면 뗀다. 오류: 이 World에 없는 handle이면 StaleHandle, 받지 않았거나 서버가 놓은
    // Actor를 켜면 InvalidArgument.
    Result<void> SetActorMovedByServer(ObjectHandle actor, bool moved) noexcept;
    bool IsActorMovedByServer(ObjectHandle actor) const noexcept;

    // component의 배치를 서버에서 받는지다. 루트라서 서버가 옮기는 것과 따로 켜고 끈다. 둘 가운데
    // 하나라도 켜져 있으면 이쪽이 옮기지 않는다(SceneComponent::IsMovedByServer). 오류: 이 World에
    // 없는 handle이면 StaleHandle, SceneComponent가 아니면 TypeMismatch, 받지 않았거나 서버가 놓은
    // Actor의 것을 켜면 InvalidArgument.
    Result<void> SetComponentMovedByServer(ObjectHandle component, bool moved) noexcept;

    // 받은 속도를 루트와, 그 루트를 옮기는 이동 component와, 시뮬레이션하는 body에 준다.
    void SetReceivedVelocity(ObjectHandle actor, const Vec3d& velocity) noexcept;

    // 지난번 뒤로 루트가 바뀌었거나, 재생성하며 새로 만들었거나 다시 붙인 받은 Actor를 꺼내고
    // 비운다. 배치를 받는 component가 그렇게 된 것도 그 소유 Actor로 든다. 받은 배치를 다시 써야
    // 한다. 오류: OutOfMemory(적은 것은 남는다).
    Result<void> TakeRerootedActors(Array<ObjectHandle>& out) noexcept;

    // --- Actor의 복제(Docs/Design/GameNetworking 6.23절) ---

    // actor를 클라이언트에 만들어야 하는지다: 복제가 켜져 있고(ActorReplication::enabled), 게임이
    // 끝내지 않았고(Actor::StopReplication), 복제 계층이 포기하지 않았다. 이 World에 없는
    // handle이면 거짓이다. 서버에서만 뜻이 있고, 파괴 대기는 따로 본다.
    bool WantsActorReplication(ObjectHandle actor) noexcept;

    // 복제 계층이 actor를 복제할 수 없어 포기했다고 적는다(다시 해도 될 수 없는 까닭 — 상한, 복제할
    // 수 없는 타입). Actor::SetReplicated(true)가 지운다. 메모리를 쓰지 않는다. 오류: 이 World에
    // 없는 handle이면 StaleHandle.
    Result<void> MarkActorReplicationRefused(ObjectHandle actor) noexcept;

    // actor와 함께 복제할 객체다(Actor::AddReplicatedSubobject로 더한 순서). 이미 없어진 객체의
    // handle이 남아 있을 수 있다. 목록을 바꾸거나 Actor가 정리될 때까지만 유효하다.
    Span<const ObjectHandle> ReplicatedSubobjects(ObjectHandle actor) const noexcept;

    // --- 스크립트 객체(Docs/Design/ScriptRuntime/46-ScriptObjects.ko.md 33.12절 so-D2) ---

    // 스크립트 객체 host다(스크립트 session을 묶은 Game·Tryout World의 ScriptWorld가 꽂는다 —
    // 없으면 nullptr, 스크립트 없는 World·레벨 편집 World).
    ScriptObjectHost* ScriptObjects() const noexcept {
        return scriptObjectHost_;
    }

    // 스크립트 객체 host를 꽂거나(host) 뗀다(nullptr). 다른 host가 꽂혀 있으면 AlreadyExists다.
    // host는 뗄 때까지 살아 있어야 한다.
    Result<void> SetScriptObjectHost(ScriptObjectHost* host) noexcept;

    // type(Sparks 클래스)의 객체를 outer 아래 만들고 수명 hook(`$init` → prepare → Awake →
    // Enable)을 부른다(ScriptObjectHost::CreateScriptObject). host가 없으면 Unsupported다(스크립트
    // session이 없거나 레벨 편집 World — 호출자가 맥락과 함께 로그를 남긴다).
    //
    // 사용 예(Ai 스크립트 노드 — outer는 소유 component):
    //   auto made = world.CreateScriptObject(nodeType, component, ScriptObjectPrepare{});
    //   if (!made) { /* Error 로그 뒤 노드 실패 */ }
    //   nodes.Add(made.Value().Handle());   // 강한 참조를 넣은 뒤 루트를 놓는다
    Result<RootRef<Object>> CreateScriptObject(TypeId type, ObjectHandle outer,
                                               const ScriptObjectPrepare& prepare) noexcept;

    // CreateScriptObject로 만든 객체를 끝낸다(Disable → Destroy hook 뒤 파괴 — 스크립트 호출 안이면
    // 그 호출 끝까지 미룬다). host가 없으면(스크립트 session이 끝났다 — instance는 이미 떨어졌다)
    // Registry 파괴 요청만 한다(이미 파괴된 객체는 할 일 없음, 그 밖의 실패는 Warning).
    void DestroyScriptObject(ObjectHandle object) noexcept;

    // object를 this로 기다리는 스크립트 비동기를
    // 취소한다(ScriptObjectHost::CancelPendingScriptCalls — UE AbortLatentActions). host가 없으면
    // 할 일이 없다.
    void CancelPendingScriptCalls(ObjectHandle object) noexcept;

    // 스크립트를 다시 읽을 때마다 달라지는 번호다(ScriptObjectHost::ScriptRevision). 함수 본문만
    // 바뀌면 클래스의 revision은 그대로이므로, 스크립트에 기댄 것을 새로 만들지는 이것으로 본다.
    // host가 없으면 0이다.
    uint32 ScriptRevision() const noexcept;

    // 스크립트 클래스의 object가 거듭 멈춰 더는 함수를 받지 않는지다(
    // ScriptObjectHost::IsScriptObjectIsolated). CreateScriptObject로 만든 것, Actor, Component에
    // 묻는다. 스크립트 클래스가 아니거나 host가 없으면 거짓이다.
    bool IsScriptObjectIsolated(ObjectHandle object) const noexcept;

    // 중력 Z(cm/s²)다(UE UWorld::GetGravityZ — Docs/Design/WorldSettings 3.4.3절): 유효
    // WorldSettings overrideWorldGravity면 globalGravityZ, 아니면 프로젝트 기본(물리 장면의
    // DefaultGravityZ, 장면이 없으면 DefaultGravityZ −980)이다. 맡아 둔 값이라 프레임 시작에
    // 바뀐다(SettingsValues). 물리 장면도 이 값을 받고, 물리 볼륨의 중력(PhysicsVolume::GravityZ)도
    // 이 값이다(UE와 같다).
    double GravityZ() const noexcept {
        return settingsValues_.gravityZ;
    }

    // --- 물리 볼륨(Docs/Design/EngineRuntime 35.14절 — UE UWorld::AddPhysicsVolume·
    // RemovePhysicsVolume·GetNonDefaultPhysicsVolumeIterator) ---

    // 기본이 아닌 물리 볼륨(PhysicsVolume Actor) 목록이다. 비어 있으면 컴포넌트는 볼륨을 고르지
    // 않고 기본 볼륨(null)이다.
    Span<const ObjectHandle> PhysicsVolumes() const noexcept {
        return physicsVolumes_.View();
    }

    // PhysicsVolume이 시작·끝에서 부른다. 이미 있으면 그대로다. 오류: 할당 실패(OutOfMemory).
    Result<void> AddPhysicsVolume(ObjectHandle volume) noexcept;
    void RemovePhysicsVolume(ObjectHandle volume) noexcept;

    // Physics 단계의 고정 스텝 루프 안인지다(사용자 Fixed hook·PhysicsSimulate — 엔진 런타임
    // 15.4절). 힘 API가 고정 스텝 하나에만 줄지(참) 프레임의 모든 고정 스텝에 줄지(거짓 — UE
    // bAllowSubstepping, PhysicsModule 7.1.17절) 정할 때 쓴다.
    bool InFixedSteps() const noexcept {
        return inFixedSteps_;
    }

    // Tick 안이고 이번 프레임의 Physics 고정 스텝 루프가 아직 끝나지 않았는지다(Tick 시작부터
    // 루프 끝까지 참, Tick 밖은 거짓). 미룬 kinematic 갱신이 이번 프레임에 아직 반영될 구간이라,
    // skeletal이 부모에서 전해진 이동을 미뤄도 되는지 볼 때 쓴다(PhysicsModule 9.9.6절 — UE
    // PropagateFromParent deferral은 PrePhysics·StartPhysics tick 중만).
    bool FramePhysicsPending() const noexcept {
        return inTick_ && !framePhysicsDone_;
    }

    // 물리 장면 접점을 꽂거나(scene) 뗀다(nullptr). PhysicsWorldSubsystem만 부른다. World가
    // Initialized(Subsystem 초기화 중과 BeginPlay 전)·TearingDown(정리 중)일 때만 받고 다른 상태는
    // InvalidArgument, 이미 다른 장면이 꽂혀 있으면 AlreadyExists다(먼저 뗀다). 떼기는 body가 남아
    // 있어도 성공한다: 초기화 되돌림은 Subsystem 정리가 Actor 정리보다 먼저이고, 장면이 없으면
    // 컴포넌트는 body 지우기를 건너뛴다(PhysicsModule 7.1.5절). 장면은 뗄 때까지 살아 있어야 한다.
    // PhysicsModule 7.1.1절.
    Result<void> SetPhysicsScene(PhysicsScene* scene) noexcept;

    // body 물리 재질 해석 접점이다(PhysicsModule 7.1.31절 PH7a2 — PrimitiveComponent가 override
    // 재질 에셋을 요청한다). WorldIntegration의 BodyMaterialResolverSubsystem이 꽂고, 없으면
    // nullptr이다(재질 에셋을 읽지 않는 World — override가 있는 컴포넌트는 Warning).
    BodyMaterialResolver* GetBodyMaterialResolver() const noexcept {
        return bodyMaterialResolver_;
    }

    // 해석 접점을 꽂거나(resolver) 뗀다(nullptr). 규칙은 SetPhysicsScene과 같다: Initialized·
    // TearingDown에서만 받고 다른 상태는 InvalidArgument, 다른 접점이 꽂혀 있으면 AlreadyExists다.
    // 접점은 뗄 때까지 살아 있어야 한다.
    Result<void> SetBodyMaterialResolver(BodyMaterialResolver* resolver) noexcept;

    // 광원 렌더 장면 접점이다(Docs/Design/Renderer 24.3절 RS1b). WorldIntegration의
    // RenderSceneSubsystem이 꽂고, 없으면 nullptr이다(렌더 장면 없는 World — 광원은 Render 상태만
    // 갖고 보내지 않는다).
    RenderLightScene* GetRenderLightScene() const noexcept {
        return renderLightScene_;
    }

    // 광원 접점을 꽂거나(scene) 뗀다(nullptr). 규칙은 SetPhysicsScene과 같다: Initialized·
    // TearingDown에서만 받고 다른 상태는 InvalidArgument, 다른 접점이 꽂혀 있으면 AlreadyExists다.
    // 접점은 뗄 때까지 살아 있어야 한다.
    Result<void> SetRenderLightScene(RenderLightScene* scene) noexcept;

    // 시각화 컴포넌트 렌더 장면 접점이다(Docs/Design/Renderer 39.5e절 RS13d2c — 모양·Arrow·
    // Billboard·DrawFrustum). WorldIntegration의 RenderSceneSubsystem이 꽂고, 없으면 nullptr이다.
    RenderVisualizerScene* GetRenderVisualizerScene() const noexcept {
        return renderVisualizerScene_;
    }

    // 접점을 꽂거나(scene) 뗀다(nullptr). 규칙은 SetRenderLightScene과 같다.
    Result<void> SetRenderVisualizerScene(RenderVisualizerScene* scene) noexcept;

    // 지형 렌더 장면 접점이다(Docs/Design/Renderer 45.2.1절 TNR1). WorldIntegration의
    // RenderSceneSubsystem이 꽂고, 없으면 nullptr이다(렌더 장면 없는 World — 지형은 Render 상태만
    // 갖고 보내지 않는다).
    RenderTerrainScene* GetRenderTerrainScene() const noexcept {
        return renderTerrainScene_;
    }

    // 접점을 꽂거나(scene) 뗀다(nullptr). 규칙은 SetRenderLightScene과 같다.
    Result<void> SetRenderTerrainScene(RenderTerrainScene* scene) noexcept;

    // 런타임 머티리얼 접점이다(Docs/Design/Terrain 14.4.2절 TNR1c2 — 만들기와 값 바꾸기).
    // WorldIntegration의 RenderSceneSubsystem이 꽂고, 없으면 nullptr이다. 렌더 연결이 없어도 값은
    // 받는다.
    RenderMaterialScene* GetRenderMaterialScene() const noexcept {
        return renderMaterialScene_;
    }

    // 접점을 꽂거나(scene) 뗀다(nullptr). 규칙은 SetRenderLightScene과 같다.
    Result<void> SetRenderMaterialScene(RenderMaterialScene* scene) noexcept;

    // --- 후처리 소스 목록(Docs/Design/Renderer 51.9.3절 — UE UWorld::PostProcessVolumes) ---
    // 후처리 설정을 가진 등록된 컴포넌트다(PostProcessComponent). 컴포넌트가 Render 상태를 만들고
    // 없앨 때 스스로 넣고 뺀다. 순서는 뜻이 없다. 섞기(CollectPostProcessLayers)와 에셋 준비
    // (WorldIntegration)가 World 전체를 훑지 않고 이 목록만 본다.
    // 넣기 오류: 할당 실패. 이미 있으면 그대로다. 없는 것을 빼면 무동작이다.
    Result<void> AddPostProcessSource(ObjectHandle component) noexcept;
    void RemovePostProcessSource(ObjectHandle component) noexcept;
    Span<const ObjectHandle> PostProcessSources() const noexcept {
        return postProcessSources_.View();
    }

    WorldState State() const noexcept {
        return state_;
    }

    // Shutdown이 한 번이라도 불렸는지다(끝나지 못해 Busy로 미뤄진 경우 포함 — 바깥 생성 허가·tick·
    // hook 중·외부 보유). 묶인 World가 이미 끝나는 중인지 보는 쪽(ScriptSession의 미룬 파괴 문장)이
    // 쓴다. 한 번 참이 되면 거짓으로 돌아가지 않는다(끝난 World는 다시 시작하지 않는다).
    bool ShutdownRequested() const noexcept {
        return shutdownRequested_;
    }

    // 충돌 profile 테이블이다(Docs/Design/CollisionData.ko.md 9절 CD2): Initialize가 설정 문맥의
    // CollisionSettings로 만든다. 문맥이 없거나 CollisionSettings가 등록되지 않았으면 빈
    // 테이블이다(모든 이름이 profileMissing — PrimitiveComponent가 사용자 지정 값으로 해석한다).
    // 참조는 World 수명 동안 유효하고, Initialize가 테이블을 바꾸므로 그 전에 얻은 profile 포인터는
    // 쓰지 않는다.
    const CollisionProfileTable& CollisionProfiles() const noexcept {
        return collisionProfiles_;
    }

    StringView Name() const noexcept {
        return name_.View();
    }

    // 이 World의 CVar 범위다(CVarSystem 8·14.2절 — Initialize가 만들고 Shutdown이 파괴한다). World
    // 안 객체는 `ShadowDistance.Get(GetWorld().CVarScope())`로 World별 값을 읽는다. 설정 문맥이
    // 없거나 Initialize 전·Shutdown 뒤면 Global이다.
    cvar::CVarScopeId CVarScope() const noexcept {
        return cvarScope_;
    }

    // --- Actor ---

    // T를 만들어 Level에 넣고 레코드에 등록한다(Constructed). OnAwake 전이므로 Component
    // 추가·설정을 할 수 있다. FinishSpawning까지 hook·Tick이 없다. T의 선언 subobject(Actor 주석 —
    // Docs/Design/Prefab 10.7절)는 Actor와 같은 생성 트랜잭션에서 만들고(Outer = Actor, 이름 = 필드
    // 도구 이름, 기본값 덮기 InitSubobjectDefaults) Component 장부·부착 계층까지 만든다. 하나라도
    // 실패하면 Actor째 만들지 않는다(만든 객체는 파괴 요청한다).
    //
    // 오류: Created 상태는 InvalidArgument, T가 등록되지 않았으면 NotFound, 종료 중이면
    // ShuttingDown, params.level이 이 World의 Level이 아니면 StaleHandle이다. 선언 subobject는 생성
    // 오류 (CreateDeclaredSubobjects — InitSubobjectDefaults가 돌려준 오류 포함), 타입 규칙
    // (AddComponent와 같다 — AlreadyExists·DependencyFailed·InvalidArgument, 게임 World의
    // EditorOnly는 Unsupported), 부착 부모가 앞쪽 SceneComponent subobject가 아님(InvalidArgument),
    // 할당 (OutOfMemory)이다. Static subobject가 Static 아닌 부모에 붙도록 선언됐으면 부착을 끊고
    // 경고한다.
    //
    // 생성 출처: Actor는 게임 실행 중(CreatesRuntimeObjects)이면 Runtime, 아니면 Default다(선언
    // subobject는 ClassSubobject — Docs/Design/Prefab 14.4절). Runtime Actor는 Level의 실행 중 생성
    // 목록(Level::SpawnedActors — Transient)에 들어가 레벨 저장에서 부분 트리째 빠진다.
    //
    // 사용 예:
    //   auto lamp = world.SpawnActorDeferred<Lamp>();   // Lamp의 선언 root·전구가 함께 생긴다
    //   if (!lamp) { return Result<void>::Failure(lamp.Error()); }
    template <class T>
    Result<ObjectHandle> SpawnActorDeferred(const SpawnParams& params = {}) noexcept {
        static_assert(IsBaseOfV<Actor, T>);
        return SpawnActorDeferred(ObjectTypeIdOf<T>(), params);
    }

    // 런타임 TypeId로 만든다. 등록된 Actor 파생 타입이 아니면 TypeMismatch다.
    Result<ObjectHandle> SpawnActorDeferred(TypeId type, const SpawnParams& params = {}) noexcept;

    // Constructed Actor를 초기화한다(클래스 설명의 생성 hook 순서). hook 안에서 추가한 Component도
    // 같은 단계까지 진행시킨다. Actor OnAwake가 실패하면 그 오류를 반환하고 Actor는 OnDestroy 없이
    // 정리 대기한다. Tick 설정이 잘못되면(OnTick 단계가 Physics·LateUpdate, 음수·비유한 interval)
    // InvalidArgument로 실패하고 정리한다. 이미 끝났으면 InvalidArgument, 진행 중 재진입은 Busy,
    // 파괴 대기면 Destroyed다.
    Result<void> FinishSpawning(ObjectHandle actor) noexcept;

    // SpawnActorDeferred + FinishSpawning이다. FinishSpawning이 실패하면 오류를 반환한다.
    template <class T>
    Result<ObjectHandle> SpawnActor(const SpawnParams& params = {}) noexcept {
        static_assert(IsBaseOfV<Actor, T>);
        return SpawnActor(ObjectTypeIdOf<T>(), params);
    }

    Result<ObjectHandle> SpawnActor(TypeId type, const SpawnParams& params = {}) noexcept;

    // 파괴를 요청한다. 이미 요청됐으면 성공, 이 World의 Actor가 아니면 StaleHandle이다. 대기 중인
    // 파괴는 요청한 순서대로 정리한다(안전 지점·EndPlay — EndPlay는 남은 Actor를 대기 뒤에
    // 붙인다. 21.3절 전환 정리가 이 순서에 기댄다).
    Result<void> DestroyActor(ObjectHandle actor) noexcept;

    // --- Actor 재생성(hot reload R3 — Docs/Design/ScriptRuntime/28-EI6-Plan.ko.md 32.38절) ---
    //
    // 스크립트 클래스 모양이 바뀐 reload가 옛 instance를 새 revision의 새 Actor로 바꾸는 World
    // 도우미다(UE FActorReplacementHelper 대응). 순서: 묶음의 Actor마다 Capture → 묶음 전체
    // EndActorsForRegeneration → Actor마다 SpawnActorForRegeneration → 새 Actor마다
    // RestoreActorRegeneration → 참조 교체 → FinishSpawning. 소유 스레드 전용이다.

    // actor의 재생성 기록을 record에 채운다(읽기 — 아무것도 바꾸지 않는다). 기록은 타입·level·
    // Entity Guid·owner·instigator·켜짐, root의 상대 transform과 부모(다른 Actor의 component)·
    // socket·자리, 이 Actor의 component에 붙은 다른 Actor의 component, 그리고 에디터 데이터
    // 빌드에서 Actor와 그 선언 subobject의 옮길 엔진 필드다(ScriptRuntime 31장 32.52절 — 기준과
    // 다른 최상위 필드, 스크립트·Transient·이벤트·소유 구조·엔진이 유지하는 상태 필드 제외). 분리할
    // 수 없는 모양의 필드는 Warning 뒤 record.unrecordedFields로 센다. 오류: 이 World의 Actor가
    // 아니면 StaleHandle, 파괴 대기면 Destroyed, FinishSpawning 전이면 InvalidArgument, 할당 실패
    // OutOfMemory, 기준·필드 분리의 오류(record는 비워진다).
    Result<void> CaptureActorRegeneration(ObjectHandle actor,
                                          ActorRegenerationRecord& record) noexcept;

    // actors를 지금 끝낸다(프레임 끝 정리와 같은 hook 순서 — EndPlay 관찰·프레임워크 EndPlay·
    // Disable·Destroy hook, 이유 Destroyed). 다른 Actor의 component가 붙은 자식은 먼저 월드
    // transform을 지키며 뗀다(KeepWorld). 끝나면 Entity 색인에서 빠져 같은 Entity Guid로 새 Actor를
    // 만들 수 있다. hook이 낸 다른 파괴 요청은 프레임 끝 정리로 남는다. Tick 밖, 또는 Tick의
    // 스크립트 프레임 끝 엔진 단계(EngineStage::ScriptFrameEnd — 그 프레임의 파괴 정리 뒤, hook
    // 밖 — hot reload 적용 자리)에서 부른다.
    // 끝내기 전에 Actor마다 재생성 자리(Entity Guid·Level·목록·끝내기 전 자리·출처·외부 장부 칸 —
    // ScriptRuntime 32장 32.75절 c6a-D2)를 쥔다. 장부 칸은 레코드에서 자리로 옮겨 레코드 삭제가
    // 장부 release를 부르지 않는다(SpawnActorForRegeneration이 새 Actor에 넘기고,
    // ReleaseRegenerationSlot이 넘기지 못한 칸을 놓는다). 같은 Entity의 놓지 않은 자리가 남아
    // 있으면(앞 묶음이 ReleaseRegenerationSlot을 부르지 않았다) Error 로그 뒤 그 자리를 놓는다.
    // 다른 묶음의 열린 자리가 있어도(묶음이 겹쳐도) 끝내기 전 자리를 테이블의 기준 목록으로 바꿔
    // 쥐므로 순서가 맞다(32.76절 c6a2-D3). 놓지 않은 자리는 World::Shutdown이 Error 로그 뒤 놓는다.
    // Constructed Actor(FinishSpawning 전 — 재생성이 만든 뒤 버리는 새 Actor)는 자리를 만들지 않고
    // 장부 칸이 레코드에 남아 보통처럼 release한다. 그 Entity의 채운 자리는 채우지 않음으로
    // 되돌린다(32.77절 c6a3-D1 — Error 로그 없음).
    // 오류: 그 밖의 Tick·hook 안이면 Busy, 목록에 이 World의 Actor가 아닌 것(StaleHandle)이나 파괴
    // 대기인 것(Destroyed)이 있으면 그 오류, 자리 할당 실패 OutOfMemory다 — 모두 아무것도 끝내지
    // 않는다(먼저 모두 검사한다).
    Result<void> EndActorsForRegeneration(Span<const ObjectHandle> actors) noexcept;

    // record의 level·Entity Guid로 type의 새 Actor를 지연 생성한다(Constructed — hook 없음).
    // 옛 Actor의 재생성 자리(끝내기가 쥔 것 — c6a-D2)대로 같은 목록(actors·spawnedActors)과 같은
    // 출처(Default·PrefabNode·InstanceAdded·Runtime — 선언 subobject는 ClassSubobject)로 만들고,
    // 외부 장부 칸을 새 레코드로 옮긴다. 편집 World의 actors면 원래 순서 자리에 끼운다(끝내기 전
    // 자리에서 같은 Level의 아직 채우지 않은 앞 자리 수를 뺀 번호 — 어떤 순서로 만들어도, 잃은
    // Actor가 있어도 남은 순서가 원래와 같다). 게임 World와 spawnedActors는 끝에 붙인다(순서가 저장
    // 값이 아니다). 옛 Actor가 Level의 WorldSettings였으면 World 종류와 상관없이 0번에 끼우고 새
    // Actor가 그 Level의 WorldSettings가 된다(Docs/Design/WorldSettings 2.5절 — 이벤트는
    // RemapRegeneratedHandles 끝에 한 번). owner·instigator·transform·부착은 같이 재생성되는
    // Actor가 아직 없을 수 있어 RestoreActorRegeneration이 맡는다. 오류: 옛 Actor를 끝내지 않았으면
    // Entity가 겹쳐 AlreadyExists, 재생성 끝내기로 끝낸 Entity가 아니면(자리 없음·이미
    // 채움·놓음)이나 WorldSettings 자리에 WorldSettings 파생이 아닌 type이면(Error 로그)
    // InvalidArgument, 그 밖은 SpawnActorDeferred와 같다.
    Result<ObjectHandle> SpawnActorForRegeneration(TypeId type,
                                                   const ActorRegenerationRecord& record) noexcept;

    // 재생성 끝내기로 끝낸 옛 Actor oldActor의 자리를 놓는다(c6a-D2 — 재생성 묶음 끝, 처리기가
    // 기록한 Actor마다). 새 Actor를 만들지 못했으면(Spawn 실패·만들기 전 잃음) 그 장부 칸을
    // oldActor로 release한다. 채우지 않고 놓은 자리도 다른 Actor 자리 계산에 남고(빠진 Actor),
    // 모든 자리를 놓으면 테이블을 비운다. 자리가 없으면 아무것도 하지 않는다(끝내기 전에 실패한
    // 묶음).
    void ReleaseRegenerationSlot(ObjectHandle oldActor) noexcept;

    // Constructed인 새 Actor actor에 record를 되쓴다. remap(user, old)은 같은 재생성 묶음의 옛 →
    // 새 객체(Actor·component)를 돌려준다(묶음 밖이면 old 그대로). 먼저 기록한 엔진 필드를 remap한
    // 새 객체마다 쓴다(에디터 데이터 빌드 — 32.52절 c5b-D3: 참조 기록의 묶음 객체는 새 객체로
    // 바꾸고, 새 객체가 없거나 새 타입에 같은 모양 필드가 없거나 참조 대상이 재생성되지 않고
    // 끝났으면 그 필드를 버리고, 쓰기 실패는 Error 로그로 그 필드만 잃는다 — fields가 있으면 결과를
    // 더한다, record의 상자는 쓰고 나면 쓰기 전 값을 담는다). 필드 쓰기는 새 객체 타입의 적용
    // hook(편집 효과 — Apply)을 Constructed 상태에서 부른다: 타입의 Apply는 등록 전 객체를 견뎌야
    // 한다(엔진 hook은 효과를 미뤄 둘 뿐이고 FinishSpawning이 값을 읽는다 — 32.56절 c5b2-D4). 이어
    // owner·instigator를 옮겨 쓰고, 꺼져 있었으면 끄고, 새 root를 옮긴 부모(없으면 뗀 채)에 기록한
    // socket·상대 transform·자리로 붙인다. 자식 항목은 자식이 묶음 안이면 건너뛰고(그 Actor의
    // 기록이 맡는다), 아니면 옮긴 옛 부모 component(묶음에 없으면 새 root, 새 root도 없으면 Warning
    // 뒤 뗀 채)에 다시 붙인다. 오류: Constructed가 아니면 InvalidArgument, 그 밖에는 각 연산의
    // 오류다(그때까지 쓴 것은 남는다 — 호출자가 새 Actor를 끝내 되돌린다).
    Result<void> RestoreActorRegeneration(ObjectHandle actor, ActorRegenerationRecord& record,
                                          ActorRegenerationRemap remap, void* user,
                                          ActorRegenerationFieldOutcome* fields = nullptr) noexcept;

    // --- 실행 중 더한 Component 재생성(ScriptRuntime 31장 32.54절 c5c-D2 — UE ReplaceObjectHelper)
    // ---
    //
    // 소유 Actor는 그대로 두고 component 하나를 새 revision 타입으로 바꾸는 World 도우미다. 순서:
    // component마다 Capture → 묶음 전체 EndComponentsForRegeneration → component마다
    // AddComponentForRegeneration → RestoreComponentRegeneration → 참조 교체 →
    // FinishComponentRegeneration. 소유 스레드 전용이다.

    // component의 재생성 기록을 record에 채운다(읽기 — 아무것도 바꾸지 않는다): 타입·소유 Actor·
    // 목록 안 자리·켜짐·root였는지, SceneComponent면 부착 부모·socket·상대 transform·자리와 붙은
    // component 전부, 에디터 데이터 빌드에서 옮길 엔진 필드(Actor 기록과 같은 규칙). 오류: 이 World
    // 장부의 Component가 아니면 StaleHandle, 파괴 대기(소유 Actor 포함)면 Destroyed, Constructed면
    // InvalidArgument, 할당 실패 OutOfMemory, 필드 분리 오류(record는 비워진다).
    Result<void> CaptureComponentRegeneration(ObjectHandle component,
                                              ComponentRegenerationRecord& record) noexcept;

    // components를 지금 끝낸다: 붙은 component를 월드 transform을 지키며 뗀 뒤 정리 round의
    // Component 처리와 같은 순서(Disable·Destroy hook, 이유 Destroyed — root였으면 Actor root를
    // 비운다)로 끝낸다. 허용 자리와 검사·오류는 EndActorsForRegeneration과 같다(StaleHandle·
    // Destroyed — 먼저 모두 검사해 아무것도 바꾸지 않는다, Tick·hook 안 Busy).
    Result<void> EndComponentsForRegeneration(Span<const ObjectHandle> components) noexcept;

    // components와 actors를 함께 끝낸다(component 먼저 — 남는 Actor의 component 단독 재생성과 Actor
    // 재생성을 한 묶음으로, ScriptRuntime 31장 32.61절 c5b5-D1). 두 목록을 먼저 모두 검사하므로
    // 끝나는 component의 hook이 묶음의 Actor에 파괴를 요청해도 그 Actor까지 끝낸다(실패하지
    // 않는다). 허용 자리·검사·오류는 위 두 함수와 같다(하나라도 틀리면 아무것도 바꾸지 않는다).
    Result<void> EndForRegeneration(Span<const ObjectHandle> actors,
                                    Span<const ObjectHandle> components) noexcept;

    // 이 World 장부의 모든 Actor(생성 중 포함)와 그 component 목록의 반사 밖 native handle을
    // remap으로 옮기고 바꾼 수를 돌려준다(Actor·Component::RemapRegenerationHandles — 31장 32.63절
    // c5d-D2, 재생성 묶음의 참조 교체 단계). 허용 자리는 재생성 끝내기와 같다.
    // 오류: Tick·hook 안 Busy, remap이 null이면 InvalidArgument.
    Result<uint32> RemapRegeneratedHandles(ActorRegenerationRemap remap, void* user) noexcept;

    // World 장부 밖 객체(LocalPlayer 등)의 native handle을 옮길 listener를 더한다·지운다(28장
    // 32.65절 c5d2-D3). RemapRegeneratedHandles가 장부를 돈 뒤 더한 순서로 listener(owner, remap,
    // user)를 부르고 바꾼 수를 더한다. 그 객체를 가진 쪽(GameInstance 등)이 World에 붙을 때 더하고
    // 떨어질 때 지운다 — owner는 그동안 살아 있어야 한다.
    // 오류: listener가 null이면 InvalidArgument, 같은 (listener, owner)가 이미 있으면
    // AlreadyExists, 지울 것이 없으면 NotFound, 옮기는 중(listener 안)이면 Busy, 할당 실패
    // OutOfMemory.
    //
    // 사용 예:
    //   static uint32 MovePlayers(void* owner, ActorRegenerationRemap remap, void* user) noexcept {
    //       return static_cast<Players*>(owner)->Remap(remap, user);
    //   }
    //   (void)world.AddRegenerationHandleListener(&MovePlayers, &players);
    Result<void> AddRegenerationHandleListener(RegenerationHandleListener listener,
                                               void* owner) noexcept;
    Result<void> RemoveRegenerationHandleListener(RegenerationHandleListener listener,
                                                  void* owner) noexcept;

    // 스크립트 재생성이 대상을 모으기 앞에 부를 listener를 더한다·지운다(Docs/Design/WorldStreaming
    // 4.6절). 재생성은 World 장부 밖의 스크립트 객체를 만나면 실패한다. 편입 전 레벨처럼 World
    // 객체를 장부 밖에 쥐는 쪽이 이 listener에서 놓는다. listener 안에서 World 구조를 바꾸지
    // 않는다. owner는 뺄 때까지 산다. 오류: null listener InvalidArgument, 이미 있음 AlreadyExists,
    // 없음 NotFound, listener 안 Busy, 할당 실패.
    //
    // 사용 예:
    //   static bool DropPrepared(void* owner, World&) noexcept {
    //       return static_cast<Streamer*>(owner)->DropPrepared();
    //   }
    //   (void)world.AddRegenerationPrepareListener(&DropPrepared, &streamer);
    Result<void> AddRegenerationPrepareListener(RegenerationPrepareListener listener,
                                                void* owner) noexcept;
    Result<void> RemoveRegenerationPrepareListener(RegenerationPrepareListener listener,
                                                   void* owner) noexcept;

    // listener를 더한 순서로 부르고, 놓은 객체가 있으면 바로 회수한다. ScriptSession이 reload를
    // 적용하기 앞에 부른다. 오류: listener 안이거나 World 객체를 빌린 동안이라 회수할 수 없으면
    // Busy다(놓은 객체가 재생성 대상에 남는다).
    Result<void> NotifyRegenerationPrepare() noexcept;

    // object가 지금 재생성 묶음에서 끝났는지다(32장 32.79절 c6b-D1): object나 그 Outer 사슬의
    // 객체를 재생성 끝내기(EndActorsForRegeneration·EndComponentsForRegeneration·
    // EndForRegeneration)가 끝냈으면 참이다. 장부 밖 handle listener가 "옮겨지지 않았는데 끝난
    // 객체"(새 revision이 지운 선언 부분·잃은 Actor)를 가린다 — remap(old)이 old 그대로면 묶음
    // 밖이거나 끝났다. 테이블은 RemapRegeneratedHandles가 listener를 다 부른 뒤와 Shutdown이
    // 비운다. 회수된 handle도 테이블로 판정한다(Outer 사슬은 회수 전까지만 따라간다 — GC Sweeping
    // 중 cutoff된 객체에서 멈춘다). 할당하지 않는다.
    //
    // 사용 예(listener 안):
    //   const ObjectHandle fresh = remap(user, old);
    //   if (fresh == old && world.IsEndedForRegeneration(old)) { forget(old); }
    bool IsEndedForRegeneration(ObjectHandle object) const noexcept;

    // actor에 type의 새 Component를 record.position 자리(목록 끝을 넘으면 끝)에 만들고 hook
    // 단계(등록·OnAwake·OnEnable)는 FinishComponentRegeneration으로 미룬다(Constructed). 이름과
    // 출처는 기록의 옛 이름·출처다(32.75절 c6a-D5 — 이름이 다른 객체에 있으면 AddComponent처럼 새
    // 이름이고 Warning). 타입 규칙·클러스터는 AddComponent와 같고 오류도 같다. position은 지금 목록
    // 안 번호다 — 같은 Actor의 component 여럿을 끝낸 뒤 다시 만들면 기록한 자리 오름차순으로
    // 만들어야 원래 순서다 (다른 순서면 호출자가 아직 만들지 않은 앞 component 수만큼 줄여 넘긴다).
    // actor가 기록한 그 Actor면 받은 표시, 서버가 옮기는 까닭, 추적 범위도 잇는다. 새로 만든
    // Actor면 잇지 않는다.
    Result<ObjectHandle>
    AddComponentForRegeneration(ObjectHandle actor, TypeId type,
                                const ComponentRegenerationRecord& record) noexcept;

    // Constructed인 새 Component component에 record를 되쓴다: 엔진 필드(remap한 새 객체마다 —
    // RestoreActorRegeneration과 같은 규칙, fields가 있으면 결과를 더한다), 꺼져 있었으면 끄고,
    // root였으면 소유 Actor root로, SceneComponent면 remap한 부모(없으면 뗀 채)·socket·상대·자리에
    // 붙이고 붙어 있던 component를 다시 붙인다(같이 재생성되는 자식은 건너뛴다). 새 타입이
    // SceneComponent가 아니면 부착을 건너뛰고 붙어 있던 component는 Warning 뒤 뗀 채다. 오류:
    // 장부 밖 StaleHandle, Constructed가 아니거나 remap이 null이면 InvalidArgument, 그 밖은 각
    // 연산의 오류다(그때까지 쓴 것은 남는다 — 호출자가 새 Component를 끝내 되돌린다).
    Result<void>
    RestoreComponentRegeneration(ObjectHandle component, ComponentRegenerationRecord& record,
                                 ActorRegenerationRemap remap, void* user,
                                 ActorRegenerationFieldOutcome* fields = nullptr) noexcept;

    // 새 Component의 생성을 끝낸다: 소유 Actor가 깨어 있으면 지금 등록·OnAwake·OnEnable(OnStart는
    // Actor 시작 또는 다음 프레임 시작)이고, 소유 Actor가 아직 Constructed면 그 FinishSpawning이
    // 맡는다. 실패하면 AddComponent처럼 Component를 정리 대기로 두고 그 오류다. 장부 밖
    // StaleHandle, Constructed가 아니면 InvalidArgument.
    Result<void> FinishComponentRegeneration(ObjectHandle component) noexcept;

    // 되살릴 수 있게 파괴를 요청한다(Docs/Design/RocksStrata/17-StructuralChanges.ko.md 17.7절 —
    // 에디터 삭제의 undo). 요청 때 CollectSubtree(actor) 목록을 빈 hold에 등록하고, 정리 단계의
    // 회수 요청 뒤 부분 트리의 이름을 Discard로 놓는다(새 객체가 그 이름을 쓸 수 있고 되살리기가 옛
    // 이름과 부딪히지 않는다). 회수가 끝나면 슬롯이 붙잡혀 같은 handle로 되살릴 수 있다
    // (RestoreActor). hold는 Registry보다 먼저 놓아야 한다.
    //
    // 되살린 뒤에도 등록이 남으므로(17.4절) 기록은 되살린 뒤 hold를 놓는다(Release — 살아 있는
    // 슬롯은 등록만 지운다). 그래야 같은 객체의 다음 삭제(redo·새 삭제)가 빈 hold에 다시 등록한다.
    //
    // 오류: hold가 비어 있지 않거나 Actor가 이미 파괴 대기면 InvalidArgument, 이 World의 Actor가
    // 아니면 StaleHandle, 외부 장부 칸이 있는 실행 중 생성 Actor(spawnedActors·ledgerEntry — 펼친
    // prefab 인스턴스)면 Unsupported(Error 로그 — RestoreActor는 영속 목록에 되살려 저장 본문에
    // 섞이고 장부 칸·앵커를 잃는다. 인스턴스 단위로 지운다, Docs/Design/Prefab 14.7절), 등록 오류
    // (ObjectRegistry::HoldSlots — 다른 hold가 아직 붙잡은 슬롯 InvalidArgument 등)는 그 오류.
    // 실패하면 아무것도 바꾸지 않는다.
    //
    // 사용 예(삭제 기록):
    //   ObjectSlotHold hold;
    //   if (auto destroyed = world.DestroyActor(actor, hold); !destroyed) {
    //       return destroyed;
    //   }
    //   world.Settle(); // 정리·이름 놓기, 이어서 Collect하면 슬롯이 붙잡힌다
    Result<void> DestroyActor(ObjectHandle actor, ObjectSlotHold& hold) noexcept;

    // root 뒤에 그 Inner를 깊이 우선(같은 Outer 안 이름 순 — ObjectRegistry::CollectInners)으로
    // out 끝에 붙인다. 구조 기록의 스냅샷 노드 목록과 hold 목록이 이 하나를 쓴다(17.4절 열쇠 없는
    // 되살리기 순서). root는 살아 있어야 한다(아니면 그 오류). 실패하면 out은 호출 전 길이다.
    Result<void> CollectSubtree(ObjectHandle root, Array<ObjectHandle>& out) noexcept;

    // 편집·undo 쓰기가 미뤄 둔 부수 효과를 지금 한다(Docs/Design/WorldEditing.ko.md 3.1절 3항 —
    // relativeTransform 같은 setter의 Apply는 쓰기 borrow 안이라 전파를 대기열에 넣는다). Tick하지
    // 않는 편집 World는 UpdateEditorFrame이 프레임마다 부르고, Tick 시작에서도 돈다. 대기열이 비면
    // 아무것도 하지 않는다. 처리 중 다시 쌓인 항목도 같은 호출에서 돈다.
    void FlushDeferredEditEffects() noexcept;

    // 대기 중인 미룬 부수 효과 수다(시험·진단). 대기열에 넣지 못해 다음 flush가 모두 훑는 것은 세지
    // 않는다(HasDeferredEditEffects로 본다).
    usize DeferredEditEffectCount() const noexcept {
        return pendingEditEffects_.Size();
    }

    // FlushDeferredEditEffects가 할 일이 있는지다.
    bool HasDeferredEditEffects() const noexcept {
        return pendingEditEffects_.Size() != 0 || rescanEditEffects_;
    }

    // Tick하지 않는 World(에디터 편집 World)의 프레임 갱신이다(Docs/Design/RocksStrata 37.14절
    // 4b STD232·37.18절 STD278 — UE 편집 World Tick(LEVELTICK_TimeOnly)의 시간 진행과 끝의
    // SendAllEndOfFrameUpdates 자리). WorldSettings 값을 다시 읽고 시계를 realDeltaSeconds만큼
    // 진행한 뒤(LastStep이 그 계획이 된다 — view delta·시간의 소스) Tick과 같은 순서로 미룬 편집
    // 효과 → 넘긴 지연 변경 → TickInEditor인 subsystem의 OnTick → 시스템 상태 다시 보내기 → 대기
    // 중인 파괴 정리를 한다. Tick 함수·고정 스텝·물리는 하지 않는다(고정 스텝 수는 계획에 남지만
    // 돌리지 않는다). 호스트가 장면을 그리기 직전 프레임마다 앞 프레임과의 실제 시간 차를 넘겨
    // 부른다. 오류는 Settle 진입과 같다: Tick·hook·스크립트 진입 안 Busy, Created InvalidArgument,
    // 종료 이후 ShuttingDown. 음수·비유한 delta는 InvalidArgument이고 시계와 대기열은 그대로다.
    //
    // 사용 예:
    //   if (auto updated = world.UpdateEditorFrame(frameSeconds); !updated) {
    //       Log::Error(...);
    //   }
    //   scenes.Frame();   // 다시 만든 Render 상태와 진행한 시간이 이번 장면에 실린다
    Result<void> UpdateEditorFrame(double realDeltaSeconds) noexcept;

    // UpdateEditorFrame이 할 일이 남았는지다(미룬 편집 효과·넘긴 지연 변경·시스템 상태 다시 보내기·
    // 파괴 정리·Subsystem의 요청 가운데 하나 — 호스트의 유휴 대기 판정).
    bool HasPendingFrameUpdates() const noexcept {
        return HasDeferredEditEffects() || deferredChanges_.Size() != 0 ||
               systemStateUpdates_.Size() != 0 || destroyComponents_.Size() != 0 ||
               destroyActors_.Size() != 0 || SubsystemsWantEditorFrame();
    }

    // 편집 프레임을 더 원하는 Subsystem이 있는가다(WorldSubsystem::WantsEditorFrame). 편집
    // viewport는 이 값이 참이면 Realtime이 꺼져 있어도 다음 프레임에 다시 그린다. 멈춘 World에서는
    // TickWhenPaused인 것만 센다.
    //
    // 사용 예(viewport):
    //   if (world.SubsystemsWantEditorFrame()) { viewport.RequestRedraw(); }
    bool SubsystemsWantEditorFrame() const noexcept;

    // 저장 전에 미룬 일을 끝낸다(Docs/Design/LevelPackage/06-World.ko.md 6.3절): 미룬 편집 효과 →
    // World API 밖 파괴 복구 → 대기 중인 파괴 → 빈 파괴 대기 Level 회수를, 모두 빌 때까지
    // 되풀이한다 (파괴 hook이 편집 효과·파괴를 다시 쌓을 수 있다). Tick의 정리 단계와 같은 함수를
    // 부르며 hook은 그 World 종류의 규칙대로 돈다(편집 World는 OnDestroy가 없다 — 6.6절). 오류:
    // Tick·hook 안 Busy, Created InvalidArgument, 종료 이후 ShuttingDown, MaxSettlePasses번 안에
    // 비지 않으면 Error 로그 뒤 Busy(hook이 끝없이 다시 쌓는다).
    //
    // 사용 예(편집기 저장):
    //   if (!world.IsSettled()) { auto settled = world.Settle(); ... }
    Result<void> Settle() noexcept;

    // Settle을 지금 부를 수 있는지다(바꾸지 않는 검사 — 에디터 구조 기록의 적용 전 검사,
    // Docs/Design/RocksStrata/17-StructuralChanges.ko.md 17.11절). 오류는 Settle의 진입 오류와
    // 같다: Tick·hook 안 Busy, Created InvalidArgument, 종료 이후 ShuttingDown.
    Result<void> CheckSettle() const noexcept;

    // Tick·hook 밖이고 미룬 편집 효과·파괴 대기 Actor·Component·파괴 대기 Level이 하나도 없는지다.
    // 레벨 저장은 이것이 거짓이면 Busy다(저장은 World를 바꾸지 않는다 — 6.3절).
    bool IsSettled() const noexcept;

    // Settle가 되풀이하는 최대 횟수다.
    static constexpr uint32 MaxSettlePasses = 8;
    // Tick 안 파괴 정리(PreRender 끝 정리와 우회 파괴 복구 뒤 정리)가 프레임마다 나눠 쓰는 round
    // 수다(Docs/Design/EngineRuntime 7.4절 ERD102). round 하나는 그 round 시작 때 큐에 있던
    // 항목만큼이고, 다 쓰면 남은 항목은 다음 프레임 정리로
    // 넘어간다(WorldStats::deferredDestroyFrames). Settle·EndPlay·Shutdown의 정리는 빌 때까지 한다.
    static constexpr uint32 MaxFrameDestroyRounds = 64;

    // 스크립트 진입 경계를 알린다(Docs/Design/EngineRuntime 7.4절 ERD104 — 스크립트 bridge 전용,
    // World 스레드). 진입 계수가 0보다 크면 DestroyActor·DestroyComponent·Actor·Component
    // SetEnabled는 검사만 하고 World 큐에 넣는다(성공). 파괴 대상은 적용 때까지 살아 있고 Tick도
    // 돌며, 활성 전환은 원하는 값만 바로 바뀌고 hook·실효 상태는 적용 때 바뀐다. 적용은 스크립트
    // 단계 끝(World 내부 창 — phase dispatch·시작 처리·엔진 단계 콜백·파괴 정리 round)이고, 창
    // 밖이면 가장 바깥 EndScriptEntry다. 진입은 중첩할 수 있고 짝이 맞아야 한다(계수가 0일 때
    // End는 계약 위반 Fatal). 진입 안에서 Shutdown·EndPlay는 Fatal, DestroyLevel은 WrongContext다.
    //
    // 사용 예(bridge가 스크립트 hook을 부를 때):
    //   world.BeginScriptEntry();
    //   RunScriptHook(...); // 안에서 낸 파괴·활성 전환은 미뤄진다
    //   world.EndScriptEntry();
    void BeginScriptEntry() noexcept;
    void EndScriptEntry() noexcept;

    // 스크립트 진입 안인지다(계수 > 0).
    bool InScriptEntry() const noexcept {
        return scriptEntryDepth_ != 0;
    }

    // RunAfterScriptCall이 부르는 함수다.
    using AfterScriptCall = void (*)(void* context) noexcept;

    // 지금 도는 스크립트가 모두 돌아온 뒤에 run(context)를 한 번 부르기로 한다(Docs/Design/
    // EngineRuntime 7.4절 ERD221). 스크립트가 부른 C++이 그 스크립트의 실행을 취소하거나 같은
    // 객체의 스크립트를 다시 시작하려는데, 도는 조각이 아직 있어 못 할 때 쓴다. 가장 바깥
    // EndScriptEntry가 지연 변경 다음에 요청 순서로 부른다. World 스레드에서만 부른다.
    //
    // 결과: 부르기로 했으면 참이다. 스크립트 진입 밖이면 거짓이고 run을 부르지 않으므로 그 자리에서
    // 바로 하면 된다. 할당 실패는 OutOfMemory이고 부르지 않는다. context는 불리거나
    // CancelAfterScriptCall로 거둘 때까지 살아 있어야 한다. 같은 요청을 두 번 하면 두 번 부른다.
    //
    // 사용 예:
    //   auto later = world.RunAfterScriptCall(&FinishStops, this);
    //   if (later && !later.Value()) {
    //       FinishStops(this); // 스크립트가 돌고 있지 않다
    //   }
    Result<bool> RunAfterScriptCall(AfterScriptCall run, void* context) noexcept;

    // context로 한 요청 가운데 아직 부르지 않은 것을 모두 거둔다. context가 사라지기 전에 부른다.
    void CancelAfterScriptCall(void* context) noexcept;

    // 스크립트 진입이 한 번 끝날 때 RunAfterScriptCall의 요청을 부르는 수의 한도다. 요청이
    // 스크립트를 부르고 그 스크립트가 다시 요청을 만드는 일이 끝나지 않을 때 멈춘다. 남은 요청은
    // 다음 진입 끝이나 그 프레임의 파괴 정리 앞에서 이어서 부른다.
    static constexpr uint32 MaxAfterScriptCalls = 1024;

    // 적용을 기다리는 지연 변경 수다(시험·진단 — 같은 대상·같은 종류는 하나).
    usize DeferredChangeCount() const noexcept {
        return deferredChanges_.Size();
    }

    // 지연 변경 적용 한 번이 도는 최대 round 수다(7.4절 ERD104 — SL 9.3절). round 하나는 그 round
    // 시작 때 큐에 있던 항목만큼이고, 다 쓰면 남은 항목은 다음 창 끝이나 그 프레임 파괴 정리 앞에
    // 적용한다(WorldStats::deferredChangeApplies).
    static constexpr uint32 MaxChangeApplyRounds = 64;

    // 영속 Entity ID로 Actor를 찾는다(Docs/Design/WorldEditing.ko.md 2.3절). 색인은 Spawn·편입이
    // 넣고 파괴 요청이 뺀다. 없으면(빈 값·파괴 요청된 Actor·다른 World) null handle이다.
    //
    // 사용 예(편집 명령이 대상을 찾는다):
    //   const ObjectHandle target = world.FindActorByEntityId(command.entity);
    //   if (target.IsNull()) { return Result<void>::Failure(ErrorCode::StaleHandle); }
    ObjectHandle FindActorByEntityId(Guid entityId) const noexcept;

    // Actor의 World 안 Entity ID다. 단독 Spawn·편입이면 Actor::GetEntityGuid와 같고, 레벨
    // 인스턴스로 편입했으면 DeriveGuid(LevelInstanceEntityDomain, levelInstanceGuid,
    // entityGuid)다(2.3절). 이 World 장부의 Actor가 아니면 빈 Guid다.
    Guid GetEntityId(ObjectHandle actor) const noexcept;

    // target(Actor 또는 Actor 아래 객체)을 가리키는 EntityRef를
    // 만든다(Docs/Design/WorldEditing.ko.md 2.5절). referrerLevel이 target Actor의 Level이면
    // entity는 그 Actor의 원래 entityGuid(같은 레벨 패키지 안 참조 — 레벨 인스턴스마다 그 인스턴스
    // 안으로 풀린다), 아니면(빈 handle 포함) World 안 Entity ID다(WE-D19). subPath는 Actor 아래
    // 객체 경로('.'로 이은 이름 — Actor면 빈 값)다. 오류: target이 이 World 장부의 Actor나 그 아래
    // 객체가 아니면(Level·World 밖 객체) InvalidArgument, 객체 접근 오류(StaleHandle 등)는 그 오류,
    // 할당 실패 OutOfMemory.
    //
    // 사용 예:
    //   auto ref = world.MakeEntityRef(allocator, component);
    //   const ObjectHandle same = ref ? world.Resolve(ref.Value()) : ObjectHandle{};
    Result<EntityRef> MakeEntityRef(Allocator& allocator, ObjectHandle target,
                                    ObjectHandle referrerLevel = {}) noexcept;

    // ref가 가리키는 객체다(2.5절 — 약한 풀기). referrerLevel을 주면 먼저 그 Level의 인스턴스
    // Guid로 결합한 Entity ID를 찾아 그 Level의 Actor면 그것을 쓰고, 아니면 값 그대로 World 색인을
    // 찾는다. 그 Actor 아래로 subPath를 이름마다 내려간다. 없으면(상주하지 않음·파괴 요청됨·경로
    // 없음) null handle이다.
    ObjectHandle Resolve(const EntityRef& ref, ObjectHandle referrerLevel = {}) noexcept;

    // 레벨 인스턴스 Entity ID 결합의 도메인이다(Docs/Design/WorldEditing.ko.md WE-D15·WE-D18 —
    // 형식을 바꾸면 새 판 이름을 쓴다).
    static constexpr StringView LevelInstanceEntityDomain = "Rocks.World.LevelInstanceEntity.v1";

    // 레벨 에셋 복제의 Entity Guid 다시 매기기 도메인이다(Docs/Design/LevelPackage/06-World.ko.md
    // 6.10절, WE-D17 — DeriveGuid(DuplicatedEntityDomain, 새 AssetId, 옛 값). 형식을 바꾸면 새 판
    // 이름을 쓴다 — WE-D18).
    static constexpr StringView DuplicatedEntityDomain = "Rocks.World.DuplicatedEntity.v1";

    // 레벨 에셋 복제의 배치 인스턴스 Guid 다시 발급 도메인이다(Docs/Design/Prefab/
    // 11-Pf5Placement.ko.md 14.9절 — DeriveGuid(DuplicatedPlacementDomain, 새 AssetId, 옛 값),
    // Entity ID와 다른 공간). 형식을 바꾸면 새 판 이름을 쓴다.
    static constexpr StringView DuplicatedPlacementDomain = "Rocks.World.DuplicatedPlacement.v1";

    // EntityRef subPath의 이름 구분자와 Actor 아래 경로의 최대 깊이다(MakeEntityRef — 더 깊으면
    // InvalidArgument).
    static constexpr StringView EntityRefPathSeparator = ".";
    static constexpr usize MaxEntityRefDepth = 16;

    // 이 World에 레코드가 있는 Actor인지다(Constructed·파괴 대기 포함, 정리 완료 후 false).
    bool HasActor(ObjectHandle actor) const noexcept;

    Result<ActorState> GetActorState(ObjectHandle actor) const noexcept;

    // actor가 owner이거나, actor에서 소유자(Actor::Owner)를 따라 올라가면 owner가 나오는지다(UE
    // AActor::IsOwnedBy). 소유 사슬은 이것으로 걷는다: 복제로 받은 소유자들은 잠깐 고리를 이룰 수
    // 있는데, 고리에 들면 거짓으로 끝난다. owner가 null이거나 사슬에 사라진 Actor가 있으면
    // 거짓이다.
    //
    // 사용 예(내 무기가 쏜 것인지):
    //   const bool mine = world.IsActorOwnedBy(projectile, myPawn);
    bool IsActorOwnedBy(ObjectHandle actor, ObjectHandle owner) noexcept;

    // Actor의 게임 숨김·충돌 켬 마커다(Actor::IsHidden·GetActorEnableCollision의 장부 사본 —
    // Docs/Design/WorldSettings 3.4.1절). 레코드가 없으면 숨김 거짓·충돌 참이다(Actor 마커가
    // 없으면 컴포넌트 자기 값).
    bool IsActorHiddenInGame(ObjectHandle actor) const noexcept;

    // 저장하지 않는 Actor(SpawnParams::transient)인지다. 레코드가 없으면 거짓이다. 저장할 결과를
    // World에서 만드는 도구(조명 굽기)는 이런 Actor를 건너뛴다: 카메라가 온 길에 따라 있고 없다.
    bool IsTransientActor(ObjectHandle actor) const noexcept;

    // --- 자식 Actor(Docs/Design/EngineRuntime 47장) ---

    // actor를 자식으로 만든 ChildActorComponent와 그 소유 Actor다(Actor::ParentComponent·
    // ParentActor). 자식이 아니거나 그 컴포넌트가 이미 정리됐으면 null handle이다.
    ObjectHandle ParentComponentOf(ObjectHandle actor) const noexcept;
    ObjectHandle ParentActorOf(ObjectHandle actor) const noexcept;
    // component의 자식 Actor다(ChildActorComponent::ChildActor). 없으면 null handle이다.
    ObjectHandle ChildActorOf(ObjectHandle component) const noexcept;
    // actor가 서버에서 받아 컴포넌트에 이은 자식인지다(SpawnReceivedChildActor). 부모를 다시
    // 만들어도 이 자식은 새로 만들지 않고 새 부모에 잇는다.
    bool IsReceivedChildActor(ObjectHandle actor) const noexcept;
    // 서버가 만든 자식 Actor를 클라이언트에 만든다(47.15절). 복제 계층이 부른다. component의
    // 템플릿을 공개 전에 쓰고 component에 이은, 시작하지 않은 Actor를 돌려준다. 이어서
    // MarkActorReceived와 FinishSpawning은 부르는 쪽이 한다. 루트를 붙이는 것도 복제가 한다.
    //
    // - type은 서버가 만든 클래스다. component의 클래스와 달라도 된다.
    // - params의 level은 비어 있으면 부모의 Level이고, 위치를 주지 않으면 component의 자리다.
    //   transient는 늘 켠다. prepare와 entityGuid는 줄 수 없다.
    // - Entity ID는 서버의 자식과 같은 방법으로 구한다. 레벨이 준 부모의 자식이면 서버와 같다.
    // - component에 다른 자식이 있으면 새것으로 잇는다. 받은 자식은 연결만 끊고(서버의 파괴가
    //   없앤다) 이쪽이 만든 자식은 없앤다.
    //
    // 받은 자식은 서버가 없앤다. component나 부모를 없애도 연결만 끊기고, 그 뒤로는 보통의 받은
    // Actor다: 부모의 시작을 기다리지 않고 숨김도 따르지 않는다. 끊기면 새 Entity ID를 받는다.
    // 전의 ID는 같은 자리의 새 자식이 받는다. 이어져 있는 동안에는 컴포넌트의 CreateChildActor와
    // DestroyChildActor가 Unsupported다.
    //
    // 사용 예:
    //   auto child = world.SpawnReceivedChildActor(mount, type, params);
    //   if (child && world.MarkActorReceived(child.Value())) {
    //       (void)world.FinishSpawning(child.Value());
    //   }
    //
    // 오류: component가 이 World의 ChildActorComponent가 아님, 없어지는 중(Destroyed), 권한 World나
    // 줄 수 없는 인자(InvalidArgument), 템플릿과 Spawn의 오류. 실패하면 새 Actor가 없다. 전의
    // 자식과는 이미 끊겼을 수 있다.
    Result<ObjectHandle> SpawnReceivedChildActor(ObjectHandle component, TypeId type,
                                                 const SpawnParams& params) noexcept;
    // actor의 ChildActorComponent들이 만든 Actor를 out 뒤에 더한다(UE AActor::GetAllChildActors).
    // includeDescendants면 자식의 자식까지, 가까운 것부터다. 오류: 이 World에 없는 Actor면
    // StaleHandle, 할당 실패(그때까지 더한 것은 남는다).
    //
    // 사용 예(전차와 그 부품을 모두 무시하는 추적):
    //   Array<ObjectHandle> ignored(allocator);
    //   (void)ignored.TryPushBack(tank);
    //   (void)world.CollectChildActors(tank, true, ignored);
    Result<void> CollectChildActors(ObjectHandle actor, bool includeDescendants,
                                    Array<ObjectHandle>& out) const noexcept;
#if ROCKS_WITH_EDITOR_DATA
    // source와 그 선언 subobject의 값 가운데 클래스 기본값과 다른 것을 자식 Actor 템플릿으로
    // 만든다(ChildActorComponent::SetChildActorTemplate에 넣는다 — 47.12절). 저장하는 필드를
    // ReadOnly까지 담고, 루트의 위치와 회전은 담지 않는다. source는 바뀌지 않는다.
    //
    // 오류(out은 빈다): 이 World에 없는 Actor면 StaleHandle, 담을 수 없는 값(객체 참조,
    // InstancedStruct 등)이 있으면 Unsupported, 값이 객체 그래프의 한도(64 MiB)보다 크면
    // CapacityExceeded — 둘 다 어느 필드인지 Error 로그에 남는다, 할당 실패.
    //
    // 사용 예(놓아 둔 포탑의 모습을 전차의 자식에 옮긴다):
    //   Array<ChildActorTemplatePart> parts(allocator);
    //   if (auto captured = world.CaptureChildActorTemplate(turret, parts); captured) {
    //       (void)mount.SetChildActorTemplate(parts);
    //   }
    Result<void> CaptureChildActorTemplate(ObjectHandle source,
                                           Array<ChildActorTemplatePart>& out) noexcept;
#endif

#if ROCKS_WITH_EDITOR_DATA
    // Actor의 편집기 임시 숨김 사본이다(Actor::IsTemporarilyHiddenInEditor). 레코드가 없으면
    // 거짓이다.
    bool IsActorTemporarilyHiddenInEditor(ObjectHandle actor) const noexcept;
    // 편집기가 잠시 보이는 Actor인지다(Actor::IsEditorPreview의 장부 사본). 레코드가 없으면
    // 거짓이다.
    bool IsEditorPreviewActor(ObjectHandle actor) const noexcept;
#endif
    bool IsActorCollisionEnabled(ObjectHandle actor) const noexcept;

    // object가 이 World의 파괴 대기 Actor·Component인지다(스크립트 host의 PendingDestroy 조회 —
    // ScriptRuntime 12장 15절 EI3b2 D4, SparksBinding B12). Actor는 상태가 PendingDestroy,
    // Component는 자기 파괴 요청이 적용됐거나 소유 Actor가 파괴 대기다. 스크립트 진입 안에서 미뤄진
    // 요청은 적용 전이라 거짓이다(EngineRuntime 7.4절 ERD104). 정리가 끝난 객체·이 World 밖 객체는
    // 거짓이다 (Registry가 죽음으로 알린다). 할당하지 않고 객체를 빌리지 않는다(레코드만 본다).
    // 스크립트 관찰마다 불리므로 파괴 대기 객체가 없으면(정리 목록이 비면) 레코드를 보지 않는다.
    bool IsPendingDestroy(ObjectHandle object) const noexcept;

    // IsPendingDestroy와 같지만 스크립트 진입 안에서 미뤄져 아직 적용되지 않은 파괴 요청도 참이다
    // (Component면 자기 요청만이다 — 소유 Actor의 미뤄진 요청은 Actor로 묻는다). 같은 자리를 새
    // Component로 채우려는 쪽이 "곧 사라질 것"을 없는 것으로 볼 때 쓴다 — Component 타입
    // 규칙(unique 등)도 이 함수로 본다. 할당하지 않고 객체를 빌리지 않는다.
    //
    // 사용 예:
    //   (void)world.DestroyComponent(old);
    //   if (world.IsDestroyRequested(old)) { auto added = world.AddComponent<Shield>(actor); }
    bool IsDestroyRequested(ObjectHandle object) const noexcept;

    // 맵을 채우는 중(MapDesc::populate)인지다. 이 동안 만든 Actor는 놓은 자리를 지킨다:
    // Actor의 SpawnCollision을 보지 않고, 인자로 직접 준 값만 본다(Docs/Design/PhysicsModule
    // 5.7절). GameInstance가 켜고 끈다.
    bool IsPopulating() const noexcept {
        return populating_;
    }

    void SetPopulating(bool populating) noexcept {
        populating_ = populating;
    }

    // object의 소유 Actor다(수명 묶음 — ScriptRuntime 12장 15절 b2-D7): Actor면 자기, Component면
    // 그 레코드의 소유 Actor, 이 World의 레코드가 없으면 null이다. 할당하지 않고 객체를 빌리지
    // 않는다.
    //
    // 사용 예:
    //   const bool sameActor = world.GetOwningActor(component) == world.GetOwningActor(actor);
    ObjectHandle GetOwningActor(ObjectHandle object) const noexcept;

    // Actor의 Spawn 순번이다(이 World에서 Spawn할 때마다 1씩 커지는 번호 — 먼저 Spawn한 것이 작다).
    // Level의 Actor 배열은 순서를 정하지 않으므로(7.2절) 만든 순서가 필요한 곳(PlayerStart 선택 —
    // Docs/Design/EngineRuntime 19.2절)은 이 번호를 쓴다. 레코드가 없으면 StaleHandle이다.
    Result<uint64> GetSpawnOrder(ObjectHandle actor) const noexcept;

    // 이 World의 난수 seed다(WorldDesc::seed, 없으면 만들 때 OS 난수로 정한 값). 되풀이하려면 이
    // 값을 남겼다가 다음 World의 WorldCreateDesc::seed로 준다.
    uint64 Seed() const noexcept {
        return seed_;
    }

    // object의 난수 stream seed다. World seed와 객체의 안정 key를 섞은 값이라, 같은 World seed로
    // 같은 순서로 실행하면 같은 객체가 같은 값을 받는다. 안정 key는 다음과 같다.
    // - 레벨에 놓인 Actor와 게임이 ID를 정해 Spawn한 Actor: Entity ID. 레벨을 내렸다 올리면
    // 처음부터
    //   다시 뽑는다.
    // - 게임 중 Spawn한 Actor(prefab 포함): 이 World에서 게임 중 Spawn한 순번. 레벨에 놓인 Actor는
    //   세지 않는다. 스트리밍으로 올라온 Actor가 Spawn한 것은 세므로, 올라오는 시점이 다르면 그
    //   뒤의 순번이 달라질 수 있다.
    // - 저장에서 되살린 Actor: 되살린 순번(위의 순번과 따로 센다)
    // - Actor 아래 객체(Component 등): 그 Actor의 key와 Actor부터의 이름들
    // - 자식 Actor: 만든 ChildActorComponent의 key와 그 컴포넌트가 만든 차례. 다시 만들면 달라진다
    // - Actor에 속하지 않은 객체: 이 함수를 처음 부른 순번 — 결과를 보관해 쓴다(부를 때마다
    //   다르다)
    // null은 World 자체의 stream seed다. 암호용 값이 아니다.
    //
    // 사용 예(Actor마다 다르고 되풀이되는 난수):
    //   RandomStream random(world.RandomSeedOf(actor));
    uint64 RandomSeedOf(ObjectHandle object) noexcept;

    // 레코드가 있는 모든 Actor(Constructed·파괴 대기 포함)의 handle을 visitor(ObjectHandle)로
    // 넘긴다. 순회 중 Spawn·Destroy 요청은 허용하며 새 Actor는 이번 순회에 포함되지 않을 수 있다.
    // 편집기가 잠시 보이는 Actor(SpawnParams::editorPreview)는 넘기지 않는다.
    template <class Visitor>
    void ForEachActor(Visitor&& visitor) noexcept {
        for (const ActorRecord& record : actors_) {
#if ROCKS_WITH_EDITOR_DATA
            if (record.editorPreview) {
                continue;
            }
#endif
            visitor(record.handle);
        }
    }

    // ForEachActor와 같고 편집기가 잠시 보이는 Actor도 넘긴다. 화면에 그릴 것을 모두 모을 때 쓴다.
    template <class Visitor>
    void ForEachActorWithPreviews(Visitor&& visitor) noexcept {
        for (const ActorRecord& record : actors_) {
            visitor(record.handle);
        }
    }

    // --- Tick 의존·설정(Docs/Design/EngineRuntime 15절) ---

    // dependent hook이 prerequisite hook 뒤에 실행되게 한다(UE AddTickPrerequisiteActor·Component).
    // Actor·Component 어느 쪽이든, hook 세 종류 어느 것이든 된다. 시작 전(Spawn 직후·AddComponent
    // 직후)에도 선언할 수 있고, 양쪽이 Tick을 등록할 때 적용한다. 선행이 더 늦은 단계면 dependent가
    // 그 단계로 늦춰진다(다음 프레임부터). 순서는 다음 단계 경계부터 반영된다.
    // - 판정은 선언 시점의 TickSettings다: 그 hook을 켜지 않은 대상은 InvalidArgument(생성자에서
    // 정한다).
    // - 오류: 이 World의 Actor·Component가 아니면 StaleHandle, 파괴 대기면 Destroyed, 정의되지 않은
    // 출처·같은 hook 자신·Fixed hook과 다른 hook
    //   사이 의존은 InvalidArgument, 사용자 간선이 순환을 만들면 CycleDetected(상태 불변,
    //   World.Tick Warning — 시작 전 선언을 포함한 선언 전체에서 검사한다). 자동
    //   출처(User가 아닌 것)는 순환이면 걸지 않고 Warning 뒤 성공이다. World가
    //   기억했다가 막던 의존이 없어지면 건다. 이미 있는 의존은 성공(출처만 더한다)이다.
    //
    // 사용 예:
    //   world.AddTickPrerequisite({turret}, {vehicle});                    // vehicle OnTick 먼저
    //   world.AddTickPrerequisite({arm, TickHook::Late}, {body, TickHook::Late});
    Result<void> AddTickPrerequisite(TickPoint dependent, TickPoint prerequisite,
                                     TickEdgeSource source = TickEdgeSource::User) noexcept;

    // 그 출처의 의존을 뗀다. 모든 출처가 떼면 간선이 없어진다. 없으면 NotFound다.
    Result<void> RemoveTickPrerequisite(TickPoint dependent, TickPoint prerequisite,
                                        TickEdgeSource source = TickEdgeSource::User) noexcept;

    // OnTick 단계를 바꾼다(PrePhysics·PostPhysics·PreRender). 시작 뒤면 다음 프레임부터다. OnTick을
    // 받지 않는 대상·Physics·LateUpdate는 InvalidArgument, 이 World의 대상이 아니면
    // StaleHandle이다.
    Result<void> SetTickPhase(ObjectHandle object, TickPhase phase) noexcept;

    // 같은 단계 안 순서 값(모든 hook 공통)을 바꾼다. 시작 뒤면 다음 단계 경계부터다.
    Result<void> SetTickPriority(ObjectHandle object, int32 priority) noexcept;

    // 실행 간격(초, 모든 hook 공통)을 바꾸고 누적을 0으로 되돌린다. 음수·비유한 값은
    // InvalidArgument다.
    Result<void> SetTickInterval(ObjectHandle object, double intervalSeconds) noexcept;

    // hook이 지금 실행되는 단계(늦춤 반영)다. Tick을 등록하지 않았으면 NotFound다.
    Result<TickPhase> GetTickEffectivePhase(TickPoint point) const noexcept;

    // --- 보조 Tick 항목(Docs/Design/EngineRuntime 15.6절 ERD148 — UE 추가 FTickFunction) ---

    // Component의 보조 Tick 항목 function(0–3)을 등록한다. Component::OnTickFunction이 그 단계에서
    // 불린다. 의존 지점은 {component, TickFunctionHook(function)}이고 선언해 둔 의존은 등록 때
    // 걸린다. 반영은 다음 단계 경계부터다(지금 단계가 지났으면 다음 프레임). 켜짐은 Component
    // 활성(Enable·Disable, Start 보류)을 따르고 주 Tick 켜짐(SetTickEnabled)과는 따로다.
    // Component가 Tick에서 빠지는 모든 경로(파괴·EndPlay·정리)가 함께 해제한다.
    //
    // 사용 예(Component::OnRegisterTickFunctions에서):
    //   TickFunctionSettings settings;
    //   settings.phase = TickPhase::PostPhysics;
    //   if (auto registered = GetWorld().RegisterTickFunction(Handle(), 1, settings); !registered)
    //   {
    //       ...
    //   }
    //
    // 오류(실패하면 아무것도 바꾸지 않는다): 이 World의 Component가 아니면 StaleHandle, Component나
    // 소유 Actor가 파괴 대기면 Destroyed, 번호 ≥ ComponentTickFunctionCount·선언하지 않은 번호·
    // 잘못된 설정(Physics·범위 밖 단계, 음수·비유한 interval)은 InvalidArgument, Component나 소유
    // Actor가 아직 Playing이 아니면 NotReady, 이미 등록됐으면 AlreadyExists, 할당 실패
    // OutOfMemory다.
    Result<void> RegisterTickFunction(ObjectHandle component, uint8 function,
                                      const TickFunctionSettings& settings) noexcept;

    // 보조 Tick 항목 등록을 푼다(실행 중이면 남은 실행에서 바로 빠진다). 선언한 의존은 남는다.
    // 오류: 이 World의 Component가 아니면 StaleHandle, 번호 범위 밖 InvalidArgument, 등록돼 있지
    // 않으면 NotFound.
    Result<void> UnregisterTickFunction(ObjectHandle component, uint8 function) noexcept;

    // 보조 Tick 항목이 등록돼 있는지다(아닌 대상·범위 밖 번호는 거짓).
    bool IsTickFunctionRegistered(ObjectHandle component, uint8 function) const noexcept;

    // --- WorldSubsystem Tick 함수(Docs/Design/EngineRuntime 16.8절 ERD195) ---

    // 이 World의 Subsystem Tick 함수 function(0–3)을 settings 단계에 등록한다. 그 단계마다
    // WorldSubsystem::OnTickFunction이 불린다(UE World 관리자가 tick 그룹마다 거는 FTickFunction).
    // Actor·Component와 같은 스케줄러·pause 정책(tickWhenPaused)을 쓰고, 선행 의존은 걸지 않는다
    // (UE World 관리자에도 없다). 게임 진행 중(Playing)에만 돈다(tickable Subsystem의 OnTick과
    // 달리 Initialized World의 Tick에서는 돌지 않는다). 등록 반영은 다음 단계 경계부터다.
    // Subsystem 초기화가 모두 끝난 뒤에만 부를 수 있다: PostInitialize·OnWorldBeginPlay·게임 진행
    // 중(어느 Subsystem의 Initialize 안이든 InvalidArgument — 초기화 되돌림에 항목이 남지 않게).
    //
    // 사용 예(Subsystem PostInitialize에서):
    //   TickFunctionSettings settings;
    //   settings.phase = TickPhase::PostPhysics;
    //   if (auto registered = world.RegisterSubsystemTickFunction(*this, 1, settings); !registered)
    //   {
    //       ...
    //   }
    //
    // 오류(실패하면 아무것도 바꾸지 않는다): 이 World의 초기화된 Subsystem이 아니거나, Subsystem
    // 초기화 중이거나, 번호 ≥
    // SubsystemTickFunctionCount, 잘못된 설정(Physics·범위 밖 단계, 음수·비유한 interval)은
    // InvalidArgument, World가 Initialized·Playing이 아니면 NotReady, 이미 등록됐으면
    // AlreadyExists, 할당 실패 OutOfMemory다.
    // 수명: World 종료(TearingDown)가 PreDeinitialize 전에 모든 Subsystem 항목을 푼다.
    Result<void> RegisterSubsystemTickFunction(WorldSubsystem& subsystem, uint8 function,
                                               const TickFunctionSettings& settings) noexcept;

    // Subsystem Tick 함수 등록을 푼다(실행 중이면 남은 실행에서 바로 빠진다). 오류: 이 World의
    // Subsystem이 아니거나 번호 범위 밖 InvalidArgument, 등록돼 있지 않으면 NotFound.
    Result<void> UnregisterSubsystemTickFunction(WorldSubsystem& subsystem,
                                                 uint8 function) noexcept;

    // Subsystem Tick 함수를 켜거나 끈다(꺼진 항목은 실행하지 않는다 — 실행 중인 단계에서도 아직
    // 돌지 않은 항목이면 바로 반영된다). 오류는
    // UnregisterSubsystemTickFunction과 같다.
    Result<void> SetSubsystemTickFunctionEnabled(WorldSubsystem& subsystem, uint8 function,
                                                 bool enabled) noexcept;

    // Subsystem Tick 함수가 등록돼 있는지다(아닌 Subsystem·범위 밖 번호는 거짓).
    bool IsSubsystemTickFunctionRegistered(const WorldSubsystem& subsystem,
                                           uint8 function) const noexcept;

    // 외부 instance 수명 통로의 Start가 끝났다(ScriptRuntime 11장 14절 EI3b1a): 통로 Start가
    // Pending을 돌려줘 보류한 object(Actor·Component)의 Tick 보류를 풀고, 활성이고 Tick이 켜져
    // 있으면 바로 켠다(그 프레임의 다음 해당 단계부터 돈다). 스크립트 bridge가 Start 실행의 끝을
    // 보고 부른다.
    //   world.CompleteExternalStart(component);
    // 실패: 보류 마커가 없는 객체(보류하지 않았거나 이미 완료 — 호출자 버그) InvalidArgument, 다른
    // World의 handle StaleHandle. 파괴 대기·회수된 객체는 할 일이 없다(성공).
    Result<void> CompleteExternalStart(ObjectHandle object) noexcept;

    // 외부 instance 수명 통로가 object(Actor·Component)의 시작 함수를 이제 부른다. 통로가 Start를
    // 받고도 pause 때문에 나중에 부를 수 있으므로, 실제로 부르기 바로 앞에 알린다.
    // WaitsForStartHook이 이때부터 거짓이다. 다시 알려도 되고, 이 World의 Actor나 Component가 아닌
    // handle은 무시한다.
    //   world.BeginExternalStart(component); // 바로 뒤에 스크립트의 Start를 부른다
    void BeginExternalStart(ObjectHandle object) noexcept;

    // 외부 통로의 Tick 계열(Tick·FixedTick·LateTick 전체)을 이 object(Actor·Component)에서 멈춘다
    // (ScriptRuntime 12장 15절 EI3b2 D5 — 스크립트 Tick fault·격리, SL 8.3절). 런타임 마커(저장하지
    // 않는다)를 세우고 Tick을 다시 등록한다: C++ Tick 계열을 원하지 않는 hook은 등록이 빠지고,
    // 원하면 등록은 남고 통로 호출만 없다. 저장된 Tick 설정은 그대로이고
    // Enable·SetTickEnabled·SetTickPhase 같은 Tick 재등록이 되살리지 않는다(되살림은 reload 뒤
    // RestoreExternalTicks — EI6). 스크립트 bridge가 VM의 Tick 중지·격리를 보고 부른다.
    //   world.StopExternalTicks(actor);
    // 이미 멈췄으면 할 일이 없다(성공). 실패: 이 World의 객체가 아님 StaleHandle, 회수된 Component
    // Destroyed.
    Result<void> StopExternalTicks(ObjectHandle object) noexcept;

    // StopExternalTicks의 마커를 지우고 Tick을 다시 등록한다(ScriptRuntime 28장 32.4절 a-D7 — 멈춘
    // 스크립트 모듈을 reload해 VM이 Tick 중지를 풀었다). 저장된 Tick 설정대로 되살아난다.
    //   world.RestoreExternalTicks(actor);
    // 멈추지 않았으면 할 일이 없다(성공). 실패: 이 World의 객체가 아님 StaleHandle, 회수된
    // Component Destroyed.
    Result<void> RestoreExternalTicks(ObjectHandle object) noexcept;

    // object(Actor·Component)의 타입 revision이 바뀐 뒤 외부 통로 상태를 새 revision에 맞춘다
    // (ScriptRuntime 29장 32.9절 b2-D3 — Sparks R2 reload가 수명 hook·`@tick`을 바꿨다). 스크립트
    // bridge가 객체 교체마다 부른다. previous는 교체 직전 revision의 클래스 Tick 기본값이다.
    // - 깨어난 객체의 통로 hook 비트를 지금 타입에서 다시 읽는다(Tick 추가·삭제가 등록에 반영된다).
    // - Tick phase·interval·priority는 값마다 저장 값이 옛 실효값(옛 지정, 없으면 TickSettings
    //   기본값)과 같으면 새 실효값으로 바꾼다(UE 클래스 기본값 전파와 같다 — 바꾼 값은 둔다).
    //   결과가 유효하지 않으면 Warning 뒤 그대로다.
    // - 그다음 Tick을 다시 등록한다(StopExternalTicks로 멈춘 Tick은 그대로 멈춘다).
    //   world.ApplyExternalRevision(actor, oldDefaults);
    // 파괴 대기 객체는 할 일이 없다(성공). 실패: 이 World의 객체가 아님 StaleHandle, 회수된
    // Component Destroyed.
    Result<void> ApplyExternalRevision(ObjectHandle object,
                                       const ExternalTickDefaults& previous) noexcept;

    // 엔진 단계 자리에 콜백을 둔다(자리마다 하나 — 이미 있으면 AlreadyExists, null·범위 밖은
    // InvalidArgument). 물리·애니메이션·Gameplay 모듈이 World를 만든 뒤 등록한다.
    Result<void> SetEngineStage(EngineStage stage, EngineStageFunction function,
                                void* user) noexcept;

    // 엔진 단계 자리를 비운다(비어 있어도 성공).
    void ClearEngineStage(EngineStage stage) noexcept;

    // 외부 물리 관찰자를 둔다(ScriptRuntime 15장 19.9절 f3-D4 — 하나, null이면 끈다). World는
    // 스크립트를 모른다: 컴포넌트 overlap 시작·끝과 hit 이벤트를 발행한 바로 뒤, 그 이벤트와 같은
    // 조건으로 쌍의 양쪽마다 ExternalPhysicsNotice를 넘긴다. 관찰자는 값을 복사만 한다(그 자리에서
    // 스크립트를 부르지 않는다).
    //   world.SetExternalPhysicsObserver(&OnPhysicsNotice, this);   // Initialize
    //   world.SetExternalPhysicsObserver(nullptr, nullptr);         // Deinitialize
    void SetExternalPhysicsObserver(ExternalPhysicsObserver observer, void* context) noexcept {
        physicsObserver_ = observer;
        physicsObserverContext_ = context;
    }

    // 관찰자가 있으면 notice를 넘긴다(물리 이벤트 발행 자리 — PrimitiveComponent).
    void NotifyExternalPhysics(const ExternalPhysicsNotice& notice) noexcept {
        if (physicsObserver_ != nullptr) {
            physicsObserver_(physicsObserverContext_, notice);
        }
    }

    // 소음 처리기를 둔다(UE AActor::SetMakeNoiseDelegate — Docs/Design/AiRuntime 8.20절, 하나,
    // null이면 끈다). AI perception의 hearing 감각이 Initialize에서 걸고 Deinitialize에서 뗀다.
    // 처리기가 없으면 소음은 아무도 듣지 않는다(정상 상태).
    //   world.SetNoiseHandler(&OnNoise, this);    // Initialize
    //   world.SetNoiseHandler(nullptr, nullptr);  // Deinitialize
    void SetNoiseHandler(NoiseHandler handler, void* context) noexcept {
        noiseHandler_ = handler;
        noiseHandlerContext_ = context;
    }

    // 처리기가 있으면 noise를 넘긴다(Actor::MakeNoise가 부른다 — 검사한 값).
    void ReportNoise(const ActorNoise& noise) noexcept {
        if (noiseHandler_ != nullptr) {
            noiseHandler_(noiseHandlerContext_, noise);
        }
    }

    // Actor의 시작·끝·소유자·Component 변화를 듣는 관찰자를 더하고 뺀다(Docs/Design/EngineRuntime
    // 44.13절 — 알림 종류와 시점은 ActorNoticeKind). 더한 순서로 부른다. 알림을 받는 도중에도
    // 더하고 뺄 수 있다. 더한 것은 다음 알림부터 받고, 뺀 것은 그 뒤로 받지 않는다(지금 도는
    // 알림에서 아직 차례가 오지 않았어도).
    //
    // 늦게 더한 관찰자는 앞서 시작한 Actor의 Starting을 받지 못하지만 그 Actor의 나머지 알림은
    // 받는다. 이미 시작한 Actor는 ForEachActor와 IsActorStartAnnounced로 찾는다.
    //
    // 오류: observer가 null이면 InvalidArgument, 같은 observer와 context가 이미 있으면
    // AlreadyExists(더하기), 없으면 NotFound(빼기), 할당 실패 OutOfMemory. context는 뺄 때까지 살아
    // 있어야 한다.
    //   (void)world.AddActorObserver(&OnActor, this);       // Initialize
    //   (void)world.RemoveActorObserver(&OnActor, this);    // Deinitialize
    Result<void> AddActorObserver(ActorObserver observer, void* context) noexcept;
    Result<void> RemoveActorObserver(ActorObserver observer, void* context) noexcept;

    // actor의 Starting 알림을 보냈는지다. 정리가 시작되면(Ending) 거짓이고, 이 World에 없는
    // handle도 거짓이다.
    bool IsActorStartAnnounced(ObjectHandle actor) const noexcept;

    // 아직 시작하지 않은 Actor나 Component가 곧 시작할 것인지다. 꺼진 채 첫 시작 처리를 지난 것은
    // 켜질 때까지 시작하지 않으므로 거짓이다. Component는 자기나 Actor가 꺼졌으면 꺼진 것이다. 외부
    // 언어의 시작 함수가 멈춰 있는 것(CompleteExternalStart 전)은 켜져 있는 동안 참이다. 이미
    // 시작했거나 끝나는 중이거나 이 World에 없는 handle은 거짓이다.
    //
    // 사용 예:
    //   // 시작한 뒤에 할 일을 미룬다
    //   if (world.WaitsToStart(actor)) { return; }
    bool WaitsToStart(ObjectHandle object) noexcept;

    // 곧 시작할 것이고 시작 함수가 아직 돌기 시작하지 않았는지다. WaitsToStart와 같되, 시작 함수를
    // 부르기 시작했으면 거짓이다. 그래서 시작 함수가 멈춰서 기다리는 요청을 막지 않는다. pause에
    // 붙잡혀 아직 부르지 않은 것은 참이다. Component의 답은 그 Component 자신의 것이다.
    //
    // 사용 예:
    //   // 시작 함수가 돌기 전에 온 요청을 미룬다
    //   if (world.WaitsForStartHook(component)) { return; }
    bool WaitsForStartHook(ObjectHandle object) noexcept;

    // actor의 변화를 관찰자에게 알리는 중인지다. Starting을 보낸 Actor와, 아직 시작하지 않았지만
    // Placed를 보냈거나 명단이 있는 Level에서 복제를 켠 Actor다. 정리가 시작되면(Ending) 거짓이다.
    bool IsActorAnnounced(ObjectHandle actor) const noexcept;

    // 걸린 소음 처리기다(없으면 null).
    NoiseHandler CurrentNoiseHandler() const noexcept {
        return noiseHandler_;
    }

    // --- 진단(Docs/Design/EngineRuntime 22.1절) ---

    // Tick 그래프를 사람이 읽는 줄로 out 끝에 붙인다: 단계마다 실행 순서대로 항목(타입#slot·hook·
    // priority·interval·켜짐·pause 중 실행·아직 순서에 없음·늦춰진 경우 원래 단계)과 선행 목록, 그
    // 단계의 엔진 단계 자리 등록 여부. 순서를 다시 만들지 않는다(다음 경계에 바뀌는 단계는
    // 표시한다). 오류: 할당 실패(그때까지 붙인 줄은 남는다).
    //
    // 사용 예:
    //   String text(allocator);
    //   if (world.DumpTickGraph(text)) { Log::Info(LogWorldTick, "{Graph}", text.View()); }
    Result<void> DumpTickGraph(String& out) noexcept;

    // WorldSubsystem 초기화 순서와 생략 이유를 out 끝에 붙인다(계층 "World <이름>"). 오류: 할당
    // 실패.
    Result<void> DumpSubsystems(String& out) const noexcept;

    // actor가 속한 Level이다. 이 World의 Actor가 아니면 StaleHandle이다.
    Result<ObjectHandle> GetActorLevel(ObjectHandle actor) const noexcept;

    // --- 바깥 생성 허가(Docs/Design/LevelPackage/06-World.ko.md 6.7절) ---

    // World API 밖(레벨 로더·프리팹 spawn·붙여넣기·Tryout 복제·시험)에서 이 World registry에
    // WorldOnly 객체를 만들 허가를 발급한다. World registry는 키 정책(RegistryPolicy::
    // worldOnlyCreationKey)으로 만들어져 키 없는 WorldOnly 생성이 Unsupported다. 조건은
    // SpawnActor와 같다(Initialized·Playing·EndingPlay — hook 안도 된다). 오류: Created
    // InvalidArgument, 종료 이후 ShuttingDown. 허가를 쥔 동안 Shutdown은 Busy다.
    //
    // 사용 예:
    //   auto permit = world.BeginExternalCreation();
    //   auto context = permit.Value().CreateContext(allocator);
    Result<WorldCreationPermit> BeginExternalCreation() noexcept;

    // 살아 있는 바깥 생성 허가 수다(진단·시험).
    uint32 ExternalCreationPermits() const noexcept {
        return externalPermits_;
    }

    // --- Level ---

    // 영구 Level이다. Initialize 전과 Shutdown 후에는 null handle이다. World가 끝날 때까지 파괴할
    // 수 없다.
    ObjectHandle PersistentLevel() const noexcept {
        return persistentLevel_;
    }

    // --- WorldSettings(Docs/Design/WorldSettings 2장) ---

    // 유효 WorldSettings다: 예약한 주 Level의 것 → 주 Level의 것 → persistent Level의 것 가운데
    // 앞에서 처음 살아 있는 것(UE UWorld::GetWorldSettings). Initialize 전·Shutdown 뒤는 null이고,
    // EndPlay·Shutdown의 전체 정리가 지운 뒤에도 null이다.
    //
    // 사용 예:
    //   ObjectHandle settings = world.WorldSettingsActor();
    ObjectHandle WorldSettingsActor() const noexcept;

    // level의 WorldSettings다(없으면 null — 장부에 없는 Level, 코드로 만든 비주 Level, 게임
    // World의 CreateLevel).
    ObjectHandle LevelWorldSettings(ObjectHandle level) const noexcept;

    // persistent Level·편집 CreateLevel·수리가 만드는 WorldSettings 클래스다(WorldDesc::
    // worldSettingsType — 비었으면 WorldSettings, Docs/Design/WorldSettings 2.6절).
    TypeId WorldSettingsType() const noexcept {
        return worldSettingsType_;
    }

    // type이 Level에 둘 수 있는 WorldSettings 클래스인지다: types에 등록된, 추상이 아니고 만들 수
    // 있는 WorldSettings 파생(WorldSettings 자신 포함 — Docs/Design/WorldSettings 2.6절).
    static bool IsWorldSettingsClass(TypeRegistry& types, TypeId type) noexcept;

    // World 없는 Registry(정책 없는 임시 Registry — 새 레벨 본문 등)의 편입 전 Level에
    // WorldSettings를 만들어 actors 0번에 끼운다(Docs/Design/WorldSettings 4.1절 — UE
    // InitializeNewWorld). 클래스는 worldSettingsType(비면 WorldSettings)이고 선언 subobject도 함께
    // 만든다. 새 Entity Guid와 label "WorldSettings"(편집 데이터 빌드)를 둔다. 반환은 만든 Actor
    // handle이고 level의 강한 간선이 소유한다. 오류: IsWorldSettingsClass가 아닌 클래스·Level이
    // 아닌 객체·World에 편입한 Level InvalidArgument, Level이 이미 WorldSettings 형 Actor를 가짐
    // AlreadyExists, 객체 접근 오류는 그 오류, 생성·Guid·할당 실패는 그 오류(그때 level은 바꾸지
    // 않았다 — 만든 객체는 GC가 회수한다).
    //
    // 사용 예:
    //   ObjectRegistry temporary(allocator, types, context);
    //   auto level = temporary.NewObject<Level>(access, GeneratedType<Level>::Id());
    //   auto settings = World::AddNewLevelWorldSettings(temporary, access,
    //                                                   level.Value().Handle(), {});
    static Result<ObjectHandle> AddNewLevelWorldSettings(ObjectRegistry& registry,
                                                         const ObjectAccessContext& access,
                                                         ObjectHandle level,
                                                         TypeId worldSettingsType) noexcept;

    // 주 Level이다(LevelAdoptOptions::main으로 편입한 Level — 없거나 파괴를 요청했으면 null).
    ObjectHandle MainLevel() const noexcept {
        return mainLevel_;
    }

    // 아직 편입하지 않은 Level을 주 Level로 예약한다(맵 열기의 Director 선택 — 2.4절). 예약 동안
    // 유효 WorldSettings는 그 Level의 것이다. 그 Level을 main으로 편입하면 풀리고(편입 실패로도
    // 풀린다) ReleaseMainLevelReservation으로도 푼다. 예약 중 다른 Level의 주 편입·둘째 예약은
    // AlreadyExists다.
    // 오류: 종료 중 ShuttingDown·Created InvalidArgument, 장부에 이미 있는 Level·persistent
    // Level·Level이 아닌 객체·이 World registry 밖 handle InvalidArgument, 주 Level·예약이 이미
    // 있으면 AlreadyExists, actors의 WorldSettings가 정확히 하나가 아니면 InvalidArgument.
    //
    // 사용 예:
    //   if (auto reserved = world.ReserveMainLevel(prepared.Level()); !reserved) { ... }
    //   ... Director 선택 — world.WorldSettingsActor()는 맵의 것 ...
    //   options.main = true;   // 편입이 예약을 푼다
    Result<void> ReserveMainLevel(ObjectHandle committedLevel) noexcept;

    // 예약을 푼다(없으면 아무것도 하지 않는다).
    void ReleaseMainLevelReservation() noexcept;

    // 주 Level로 예약한 편입 전 Level이다(없으면 null — 주 편입·ReleaseMainLevelReservation이
    // 푼다). PreparedLevel이 소멸할 때 자기 예약인지 본다.
    ObjectHandle ReservedMainLevel() const noexcept {
        return reservedLevel_;
    }

    // 유효 WorldSettings를 T로 빌려 function(T&)을 부른다. 반환 규칙은 With와 같다(void면
    // Result<void>, Result<X>면 그대로, X면 Result<X>). 유효 것이 T(파생 포함)가 아니면
    // TypeMismatch, 없으면 With의 null handle 오류다.
    //
    // 사용 예:
    //   auto killZ = world.WithWorldSettings<ArenaWorldSettings>(
    //       [](ArenaWorldSettings& settings) noexcept { return settings.killZ; });
    template <class T, class Function>
    auto WithWorldSettings(Function&& function) noexcept {
        return With<T>(WorldSettingsActor(), function);
    }

    // 편입 전 본문 Level의 WorldSettings를 고친다(2.5절 편집 수리 — 편집 World가 레벨을 열 때,
    // Commit 뒤·AdoptLevel 전). 없으면 설정 클래스로 만들어 actors 0번에 끼우고, 여럿이면 첫
    // 것만 남기고, 0번이 아니면 옮기고, 클래스가 설정 클래스와 다르면 FieldId로 값을 옮겨 바꾼다
    // (Entity Guid·label 이어받음). 고칠 때마다 Warning 한 줄이다. 만든 객체는 permit 문맥으로
    // 만든 장부 밖 객체이고 level의 강한 간선이 소유한다. 뺀 것은 장부 밖 객체라 GC가 회수한다.
    // 오류: 편집 World가 아니면 InvalidArgument, 장부에 이미 있는 Level·Level이 아닌 객체
    // InvalidArgument, permit이 이 World 것이 아니면 WrongContext, 생성·값 옮기기·할당 실패는 그
    // 오류(그때 level은 바꾸지 않았다 — 만든 객체는 GC가 회수한다).
    //
    // 사용 예:
    //   auto permit = world.BeginExternalCreation();
    //   ... Commit ...
    //   auto repaired = world.RepairLevelWorldSettings(level, permit.Value());
    //   if (repaired && repaired.Value().Changed()) { /* 레벨 dirty */ }
    Result<LevelWorldSettingsRepair>
    RepairLevelWorldSettings(ObjectHandle committedLevel,
                             const WorldCreationPermit& permit) noexcept;

    // 유효 WorldSettings가 바뀔 때(예약·예약 해제·주 편입·주 Level 파괴 요청·재생성·World API
    // 밖 파괴 — 앞뒤 handle이 같으면 없음, EndPlay·Shutdown 정리 중에는 없음) 더한 순서로
    // 부를 listener를 더한다·지운다. owner는 그동안 살아 있어야 한다.
    // 오류: listener가 null InvalidArgument, 같은 (listener, owner)가 있으면 AlreadyExists,
    // 지울 것이 없으면 NotFound, 알리는 중(listener 안)이면 Busy, 할당 실패 OutOfMemory.
    //
    // 사용 예:
    //   static void OnSettings(void* owner, World&, ObjectHandle, ObjectHandle current) noexcept {
    //       static_cast<Gravity*>(owner)->Rebind(current);
    //   }
    //   (void)world.AddWorldSettingsListener(&OnSettings, &gravity);
    Result<void> AddWorldSettingsListener(WorldSettingsListener listener, void* owner) noexcept;
    Result<void> RemoveWorldSettingsListener(WorldSettingsListener listener, void* owner) noexcept;

    // Level이 편입될 때(LevelChange::Adopted — 확정 뒤·Actor 시작 앞)와 파괴 요청될 때
    // (Removing — 첫 요청에서 한 번, Actor 파괴를 큐에 넣기 전) 더한 순서로 부를 listener를
    // 더한다·지운다(Docs/Design/Ignis 14.6.6절). CreateLevel·persistent Level·EndPlay·Shutdown
    // 정리는 알리지 않는다. 조명을 다시 구우면 LightingDataChanged가 온다(SetLevelLightingData).
    // 배치된 prefab까지 펼친 뒤에는 AdoptionFinished가 온다(NotifyLevelAdoptionFinished).
    // Removing은 Adopted를 받은 Level만 받는다(CreateLevel로 만든 Level의
    // 파괴는 알리지 않는다). listener는 hook이다 — 그 안의 편입(AdoptLevel)·파괴(DestroyLevel)·
    // Shutdown은 Busy다. owner는 그동안 살아 있어야 한다.
    // 오류: listener가 null InvalidArgument, 같은 (listener, owner)가 있으면 AlreadyExists,
    // 지울 것이 없으면 NotFound, 알리는 중(listener 안)이면 Busy, 할당 실패 OutOfMemory.
    //
    // 사용 예:
    //   static void OnLevel(void* owner, World& world, ObjectHandle level,
    //                       LevelChange change) noexcept {
    //       static_cast<Registry*>(owner)->OnLevel(world, level, change);
    //   }
    //   (void)world.AddLevelListener(&OnLevel, &registry);
    Result<void> AddLevelListener(LevelListener listener, void* owner) noexcept;
    Result<void> RemoveLevelListener(LevelListener listener, void* owner) noexcept;

    // level의 편입이 끝났다고 레벨 listener에 LevelChange::AdoptionFinished를 알린다. 레벨 로더의
    // AdoptPreparedLevel이 배치 펼치기·참조 되살리기·레벨 스크립트 깨우기 뒤에 부른다. AdoptLevel을
    // 직접 쓰는 쪽은 펼칠 것을 마친 뒤 부른다(부르지 않으면 이 알림이 없다 —
    // Docs/Design/WorldStreaming 4.10절).
    // 오류: 이 World의 Level이 아니면 StaleHandle, 파괴를 요청한 Level이면 Destroyed, Adopted를
    // 알리지 않은 Level이면 InvalidArgument, 이미 알렸으면 AlreadyExists, 레벨 listener에 알리는
    // 중이면 Busy.
    //
    // 사용 예:
    //   auto adopted = world.AdoptLevel(Move(root), Move(options));
    //   /* 레벨에 딸린 것을 만든다 */
    //   (void)world.NotifyLevelAdoptionFinished(adopted.Value().level);
    Result<void> NotifyLevelAdoptionFinished(ObjectHandle level) noexcept;

    // 셀 스트리밍 소스 제공자를 더한다·뺀다(UE UWorldPartitionSubsystem::
    // RegisterStreamingSourceProvider — Docs/Design/WorldStreaming 4.2절). 스트리밍을 쓰지 않는
    // World에서도 된다. provider는 뺄 때까지 살아 있어야 한다. 주인 객체(StreamingSourceOwner)가
    // 있으면 그 객체가 끝난 뒤에는 부르지 않는다. hook 안에서도 된다.
    // 오류: 이미 있으면 AlreadyExists, 뺄 것이 없으면 NotFound, 소스를 모으는 중
    // (AppendStreamingSources 안)이면 Busy, 할당 실패 OutOfMemory.
    //
    // 사용 예(컴포넌트 등록 hook):
    //   (void)GetWorld().AddStreamingSourceProvider(*this);
    Result<void> AddStreamingSourceProvider(IStreamingSourceProvider& provider) noexcept;
    Result<void> RemoveStreamingSourceProvider(IStreamingSourceProvider& provider) noexcept;

    // 등록된 제공자의 지금 소스를 등록 순으로 out 끝에 더한다. 플레이어를 대신하는 제공자가 있으면
    // (ReplacesPlayerViews) 플레이어 제공자는 건너뛴다. 오류: 제공자의 오류(이번에 더한 것은 모두
    // 뺀다), 모으는 중이면 Busy.
    //
    // 사용 예:
    //   Array<StreamingSource> sources(allocator);
    //   if (auto collected = world.CollectStreamingSources(sources); !collected) { ... }
    Result<void> CollectStreamingSources(Array<StreamingSource>& out) noexcept;

    // 바라는 스트리밍 셀이 들어올 때까지 이 World를 막고 기다리는 함수의 자리다(하나 —
    // Docs/Design/WorldStreaming 4.7.3절). WorldStreamingSubsystem이 단다. null이면 뗀다. owner는
    // 뗄 때까지 산다. 오류: 이미 있으면 AlreadyExists.
    Result<void> SetStreamingBlocker(StreamingBlocker blocker, void* owner) noexcept;

    // 자리에서 셀을 찾는 함수의 자리다(하나). WorldStreamingSubsystem이 단다. null이면 뗀다.
    // locator는 뗄 때까지 산다. 오류: 이미 있으면 AlreadyExists.
    Result<void> SetStreamingCellLocator(IStreamingCellLocator* locator) noexcept;

    // place에 선 것의 바닥이 있을 수 있는 셀 가운데, 지금 올라 있는 것의 Level을 out 끝에 더한다.
    // 주 격자의 셀만 보고, 격자 칸이 아니라 셀의 내용이 차지하는 상자로 고른다. 여럿일 수 있고
    // 순서는 정하지 않는다. 셀이 없는 자리이거나 스트리밍을 쓰지 않는 World면 아무것도 더하지
    // 않는다. place는 유한해야 한다. 오류는 할당 실패뿐이고, 그때는 out이 그대로다.
    //
    // 사용 예:
    //   Array<ObjectHandle> floors(allocator);
    //   if (world.AppendStreamingCellLevels(actor.GetActorLocation(), floors)) { ... }
    Result<void> AppendStreamingCellLevels(const Vec3d& place,
                                           Array<ObjectHandle>& out) const noexcept;

    // 이번 프레임의 World Tick이 끝나면 바라는 셀이 들어올 때까지 기다리게 한다(UE
    // UWorld::bRequestedBlockOnAsyncLoading). 여러 번 부르면 가장 넓은 범위다. Tick이나 hook
    // 안에서도 된다. 게임이 그동안 멈추므로 로딩 화면 뒤나 순간 이동 직후처럼 멈춰도 되는 때에
    // 쓴다.
    //
    // 사용 예(순간 이동한 자리의 셀을 그 프레임에 넣기):
    //   actor.SetActorLocation(destination);
    //   GetWorld().RequestStreamingBlock(StreamingBlockScope::AllCells);
    void RequestStreamingBlock(StreamingBlockScope scope) noexcept;

    // 아직 처리하지 않은 요청의 범위다. 없으면 빈 값이다.
    Optional<StreamingBlockScope> RequestedStreamingBlock() const noexcept {
        return requestedStreamingBlock_;
    }

    // 바라는 셀이 들어올 때까지 지금 기다리고 요청을 지운다(UE BlockTillLevelStreamingCompleted).
    // 스트리밍하는 맵이 없으면 바로 끝난다. 읽지 못한 셀은 기다리지 않는다. 엔진과 GameInstance가
    // 부르고, 게임 코드는 RequestStreamingBlock을 쓴다. 오류: Tick이나 hook 안이면 Busy, World가
    // 끝나는 중이면 ShuttingDown.
    Result<void> BlockTillStreamed(StreamingBlockScope scope) noexcept;

    // World에 레벨을 읽어 넣는 쪽이 IsLoadSettled에 답할 함수를 더한다·뺀다(Docs/Design/
    // GameNetworking 6.67절). owner는 뺄 때까지 산다. 오류: null이면 InvalidArgument, 이미 있으면
    // AlreadyExists, 뺄 것이 없으면 NotFound, 묻는 중이면 Busy, 할당 실패 OutOfMemory.
    //
    // 사용 예(WorldSubsystem::Initialize):
    //   if (auto added = world.AddLoadQuery(&IsLoadSettled, this); !added) { return added; }
    Result<void> AddLoadQuery(LoadQuery query, void* owner) noexcept;
    Result<void> RemoveLoadQuery(LoadQuery query, void* owner) noexcept;

    // 지금 등록된 스트리밍 소스 둘레의 셀과 그 안의 레벨 인스턴스를 모두 읽었는지다. 읽지 못해
    // 포기한 것은 기다리지 않는다(오류는 읽는 쪽이 이미 남겼다). 답할 쪽이 없으면 참이다. 소스가
    // 움직이면 다시 거짓이 될 수 있다. 매 프레임 부를 수 있지만 셀을 새로 고르는 만큼 든다.
    //
    // 사용 예(로딩 화면을 내릴 때):
    //   if (GetWorld().IsLoadSettled()) { HideLoadingScreen(); }
    bool IsLoadSettled() noexcept;

    // IsLoadSettled가 거짓이면 무엇을 기다리는지 out에 덧붙인다("streaming cells Cell_3_1,
    // Cell_3_2; 1 level instance"). 참이면 아무것도 쓰지 않는다. 로그와 콘솔에 쓴다. 오류: out의
    // 것.
    Result<void> DescribeUnsettledLoads(StringBuilderBase& out) noexcept;

    // 스트리밍 셀을 고르는 방식이다(Docs/Design/WorldStreaming 4.9절). 기본은 BySources다.
    // GameInstance가 NetMode에 맞춰 World를 만들 때 정한다(WorldDesc::streamingMode). 바꾸면 다음
    // 판정부터 듣는다.
    void SetStreamingMode(WorldStreamingMode mode) noexcept {
        streamingMode_ = mode;
    }

    WorldStreamingMode StreamingMode() const noexcept {
        return streamingMode_;
    }

    // 전용 서버의 World인지다(UE UWorld::GetNetMode() == NM_DedicatedServer —
    // Docs/Design/AnimationComposition 8.4절). 화면을 그리지 않으므로 보이는 것만을 위한 일은 하지
    // 않아도 된다. 만들 때 정하고(WorldDesc::isDedicatedServer — 기본은 거짓), GameInstance가
    // NetMode에 맞춰 넘긴다.
    //
    // 사용 예:
    //   if (!GetWorld().IsDedicatedServer()) { SpawnFootstepEffect(); }
    bool IsDedicatedServer() const noexcept {
        return isDedicatedServer_;
    }

    void SetDedicatedServer(bool value) noexcept;

    // 이 World가 게임 결과를 정하는 쪽(서버, 단독 실행)인지다(Docs/Design/EngineRuntime 44.9절).
    // 만들 때 정하고(WorldDesc::hasAuthority — 기본은 참), GameInstance는 NetMode가 Client면
    // 거짓으로 만든다. 객체를 두고 물을 때는 Actor::HasAuthority를 쓴다.
    void SetHasAuthority(bool authority) noexcept;

    bool HasAuthority() const noexcept {
        return hasAuthority_;
    }

    // 맡아 둔 유효 WorldSettings 값(중력·KillZ·시간 범위 — Docs/Design/WorldSettings 3.4.2절)이다.
    // 유효 WorldSettings가 바뀔 때(listener보다 먼저)·물리 장면 접점을 바꿀 때·BeginPlay·Tick 시작·
    // RefreshWorldSettingsValues·전체 정리(EndPlay·Shutdown) 끝에서 다시 읽는다. 유효 것이 없으면
    // 기본값이다. 예:
    //   const double killZ = world.SettingsValues().killZ;
    const WorldSettingsValues& SettingsValues() const noexcept {
        return settingsValues_;
    }

    // KillZ·월드 경계 판정을 하는지다(UE AreWorldBoundsChecksEnabled — Docs/Design/WorldSettings
    // 3.4.4절): 맡은 값 enableWorldBoundsChecks이고 이 World 범위의 CVar
    // world.bounds.disable_checks가 거짓이다(설정 문맥 없는 World는 CVar 기본 거짓). 예:
    //   if (world.AreWorldBoundsChecksEnabled() && z < world.SettingsValues().killZ) { ... }
    bool AreWorldBoundsChecksEnabled() const noexcept;

    // 유효 WorldSettings 값을 지금 다시 읽는다(같은 프레임 안에 반영해야 하는 도구·시험 — 보통은
    // 다음 Tick 시작이 읽는다). 비유한 값은 기본, 음수 시간 값은 0으로 쓰고 Warning을 한 번
    // 낸다(같은 필드가 같은 비정상 값인 동안). 중력이 바뀌었으면 물리 장면에 넘긴다. 예:
    //   (void)world.WithWorldSettings<WorldSettings>(
    //       [](WorldSettings& settings) noexcept { settings.killZ = -5000.0; });
    //   world.RefreshWorldSettingsValues();
    void RefreshWorldSettingsValues() noexcept;

    // 서브 Level을 만든다. Initialized·Playing에서만 가능하다(Created는 InvalidArgument, 종료
    // 이후는 ShuttingDown). name은 진단용이며 Level이 복사해 보관한다.
    Result<ObjectHandle> CreateLevel(StringView name) noexcept;

    // Level 파괴를 요청한다. 소속 Actor를 모두 파괴 대기로 만들고, 정리 단계에서 Actor가 모두
    // 정리되면 Level을 회수한다(Tick 밖에서 비어 있으면 즉시). 영구 Level은 InvalidArgument, 이미
    // 요청됐으면 성공, 모르는 handle은 StaleHandle, 레벨 listener 안이면 Busy다(Docs/Design/Ignis
    // 14.6.6절).
    Result<void> DestroyLevel(ObjectHandle level) noexcept;

    // --- 레벨 스크립트(Docs/Design/LevelScript 11장) ---

    // level의 레벨 스크립트 Actor다(LevelScript 4.1절). 장부에 없는 Level·파괴 대기 Level, 없거나
    // 파괴 대기인 LevelScript면 null이다.
    //
    // 사용 예:
    //   ObjectHandle script = world.GetLevelScript(level);
    ObjectHandle GetLevelScript(ObjectHandle level) const noexcept;

    // SetLevelScript(level, scriptClass)를 할 수 있는지 아무것도 바꾸지 않고 본다. 오류는
    // SetLevelScript와 같되 만들어 봐야 아는 것(충돌체·생성·hook)은 빠진다. 옛것을 먼저 지우는
    // 기록 경로(SetLevelScriptRecorded)가 지우기 전에 부른다.
    Result<void> CheckSetLevelScript(ObjectHandle level,
                                     const ClassRef<LevelScript>& scriptClass) noexcept;

    // 편집 World에서 level의 레벨 스크립트를 scriptClass로 새로 만든다(UE
    // ULevel::RegenerateLevelScriptActor — LevelScript 11.3절). 새 것을 Level actors 끝에 만들어
    // 등록까지 진행한 뒤 Level의 levelScript가 가리키게 하고, 있던 것은 파괴 대기로 둔다(다음
    // 정리 단계가 회수한다). 같은 클래스를 다시 줘도 새로 만든다(값이 클래스 기본값으로 돌아간다).
    // scriptClass가 비면 있던 것을 지우기만 하고 null을 돌려준다. 기록(undo)은 남기지 않는다.
    //
    // 사용 예:
    //   auto script = world.SetLevelScript(level, ClassRef<LevelScript>::Of<ArenaLevelScript>());
    //   auto removed = world.SetLevelScript(level, ClassRef<LevelScript>());   // 지우기
    //
    // 오류: Created World InvalidArgument, 종료 중 ShuttingDown, 게임·Tryout World Unsupported,
    // hook·스크립트 진입 안 Busy, 모르는 Level StaleHandle, 파괴 대기 Level Destroyed, 등록되지
    // 않았거나 LevelScript 파생이 아니거나 추상·생성 불가 클래스 InvalidArgument(Error 로그 —
    // 아무것도 바뀌지 않는다), 클래스가 PrimitiveComponent를 선언 subobject로 가짐 InvalidArgument
    // (LevelScriptCollider), 생성 실패는 그 오류, 깨우는 hook이 새 것의 파괴를 요청함 Destroyed
    // (모두 있던 것은 그대로다).
    Result<ObjectHandle> SetLevelScript(ObjectHandle level,
                                        const ClassRef<LevelScript>& scriptClass) noexcept;

    // AdoptLevel(options.deferLevelScript)이 미뤄 둔 level의 레벨 스크립트를 깨우고 켠다
    // (FinishSpawning — LevelScript 11.5절). 배치 펼치기(SpawnLevelPlacements)·펼친 노드 참조
    // 되살리기(ApplyLevelExpandedReferences) 뒤에 부른다 — 그래서 레벨 스크립트의
    // OnAwake·OnEnable이 같은 Level의 펼친 Actor와 되살린 참조를 본다(LD8). 레벨 스크립트가 없거나
    // 이미 진행했으면 성공이다. 실패하면 레벨 스크립트는 Spawn 실패처럼 정리되고 Level은 레벨
    // 스크립트 없이 남는다.
    //
    // 사용 예:
    //   options.deferLevelScript = true;
    //   auto adopted = world.AdoptLevel(Move(root), Move(options));
    //   (void)world.SpawnLevelPlacements(adopted.Value().level);
    //   auto finished = world.FinishLevelScript(adopted.Value().level);
    //
    // 오류: Created World InvalidArgument, 종료 중 ShuttingDown, 편입할 수 없는 자리
    // (CanAdoptLevelNow가 거짓 — LevelStreaming 단계 밖의 hook·Tick 안) Busy, 모르는 Level
    // StaleHandle, 파괴 대기 Level Destroyed, FinishSpawning의 오류.
    Result<void> FinishLevelScript(ObjectHandle level) noexcept;

    // 지금 AdoptLevel이 hook 규칙으로 Busy가 아닌지다(Docs/Design/EngineRuntime 15.4절 ERD169):
    // hook·Tick 밖이거나, Tick의 EngineStage::LevelStreaming 콜백 안(그 자리의 hook 깊이)이면
    // 참이다. Tick으로 진행하는 비동기 로더가 편입을 그 자리로 미룰지 정하는 데 쓴다. 상태 검사
    // (CanMutate)는 따로다.
    //
    // 사용 예:
    //   if (!world.CanAdoptLevelNow()) { return; }   // LevelStreaming 자리에서 다시 진행한다
    bool CanAdoptLevelNow() const noexcept;

    // 로드한 Level 그래프를 장부에 넣고 수명 단계로 진행한다(Docs/Design/EngineRuntime 29절 — 레벨
    // 편입). loaded는 호출자가 이 World registry(Objects()·Access())에 LoadObjectGraph로 읽은 Level
    // 루트다. 검증(장부 밖 객체, 유효한 relativeTransform, 부착 순환 없음, Component 중복 없음)을
    // 통과하면 null·root 밖 원소를 정리하고, Actor·Component 레코드를 만들고, attachParent에서 부착
    // 계층을 다시 만든 뒤 Actor마다 FinishSpawning한다. 실패한 Actor는 Spawn 실패처럼 정리되고
    // failedActors에 센다. 성공하면 loaded의 소유가 World로 넘어온다.
    // 오류: Created World(InvalidArgument)·종료 중(ShuttingDown)·hook 안(Busy — Tick의
    // EngineStage::LevelStreaming 콜백 안은 받는다, 15.4절 ERD169), 루트가 Level이 아님
    // (TypeMismatch), 이미 장부에 있는 Level(AlreadyExists), 검증 실패(InvalidArgument — 실행 중
    // 생성 목록 spawnedActors가 비어 있지 않음 포함), 타입 규칙
    // 위반(그 오류)·할당 실패(OutOfMemory). 오류면 만든 레코드를 되돌려 아무것도 바꾸지
    // 않는다(그래프 정리는 성공이 확정된 뒤에 한다).
    //
    // 사용 예(World registry로 읽기는 바깥 생성 허가가 있어야 한다 — LevelPackage 6.7절):
    //   auto permit = world.BeginExternalCreation();
    //   ObjectGraphLoadOptions load;
    //   load.worldOnlyCreationKey = permit.Value().CreationKey();
    //   auto root = LoadObjectGraph(allocator, world.Objects(), types, world.Access(), bytes,
    //                               load);
    //   LevelAdoptOptions options;
    //   options.levelAsset = levelAssetId;
    //   auto adopted = world.AdoptLevel(Move(root.Value()), Move(options));
    //   permit.Value().Release();
    //   // adopted.Value().level은 CreateLevel로 만든 Level처럼 쓴다
    // options.levelInstanceGuid를 주면 레벨 인스턴스로 편입한다: Actor의 World 안 Entity ID가
    // DeriveGuid(LevelInstanceEntityDomain, levelInstanceGuid, entityGuid)가 되어 같은 레벨
    // 패키지를 여러 번 편입할 수 있다(Docs/Design/WorldEditing.ko.md 2.3절). Actor의 entityGuid가
    // 비어 있으면 CorruptData, 같은 Entity ID가 이 Level 안이나 World에 이미 있으면
    // AlreadyExists다(둘 다 아무것도 바꾸지 않고 원인을 로그로 남긴다). 성공하면
    // options.keepAlive와 levelAsset이 Level 레코드로 간다(실패하면 keepAlive는 options에 남는다).
    // options.clustered(JoinLevelCluster 결과)면 Level과 완전한 필드 배치 Actor를 클러스터 소속으로
    // 기록해 이후 AddComponent가 가입한다.
    Result<LevelAdoption> AdoptLevel(RootRef<Object>&& loaded,
                                     LevelAdoptOptions&& options = {}) noexcept;

    // Commit한 Actor root 묶음을 기존 Level에 넣는다(Docs/Design/Prefab/09-Pf3Spawn.ko.md 12.2절 —
    // 프리팹 spawn). actors는 바깥 생성 허가(BeginExternalCreation)의 문맥으로 이 World registry에
    // 만든 장부 밖 Actor다(Outer 없음 — 그 Component는 Actor Outer). 검증(레벨 편입과 같은 규칙 +
    // Entity ID·구간·owner·부착 부모·구움)을 통과하면 options.list 목록 끝에 붙이고, 레코드를
    // 만들고, owner·instigator·장부 칸·구운 Transform·바깥 부착을 쓴 뒤 구간마다 hook을 원자적으로
    // 진행한다(앵커 방식이면 구움 대신 최상위 root에 앵커를 둔다): 구간 Actor를 모두 깨우고(등록 →
    // PreAwake → OnAwake → Component → PostAwake) 하나라도 실패하면 구간의 나머지를 DestroyActor로
    // 파괴 요청한다(깨운 Actor는 OnDestroy를 받는다). 모두 깨면 노드 순서로 켠다(OnEnable·시작 큐).
    // 편집 World는 등록까지다. 구간 실패는 오류가 아니다 — failedGroups와 groupFailed(주면 길이 =
    // 구간 수, 실패 1)에 남는다.
    //
    // actors는 늘 소비한다: 오류면 모두 파괴 요청해(장부에 넣지 않은 채) 아무것도 남기지 않는다.
    // hook 안에서도 부를 수 있다(SpawnActor와 같다). Level 클러스터 가입은 Commit 전에 호출자가
    // PrepareActorCluster로 하고, 레코드는 실제 소속을 질의해 적는다.
    //
    // 사용 예(프리팹 spawn — Prefab 모듈):
    //   auto permit = world.BeginExternalCreation();
    //   auto context = permit.Value().CreateContext(allocator);
    //   ...  // 본문 Stage → 생성·적용 → prepare(PrepareActorCluster) → Commit(roots, held)
    //   ActorAdoptGroup group;
    //   group.actorCount = held.Size();
    //   group.transformMode = ActorAdoptTransform::Bake;
    //   group.transform = at;
    //   ActorAdoptOptions options;
    //   options.entityIds = ids.View();
    //   options.groups = Span<const ActorAdoptGroup>(&group, 1);
    //   auto adopted = world.AdoptActors(held, options);
    //
    // 오류(검사 순서): Created World InvalidArgument·종료 이후 ShuttingDown, 모르는 Level
    // StaleHandle·파괴 대기 Level Destroyed, Placed인데 편집 World가 아님 Unsupported, 빈 actors·
    // entityIds 길이 다름·구간 합 다름·빈 구간·groupFailed 길이 다름·장부를 묶지 않았는데 장부 칸·
    // 잘못된 transform InvalidArgument, owner·instigator·attachParent가 이 World의 살아 있는 대상이
    // 아님 StaleHandle(파괴 대기 owner·instigator는 Destroyed), Actor가 아닌 root TypeMismatch,
    // Collect 규칙 위반(장부 밖이 아님·Outer·중복·부착 순환·깊이 InvalidArgument), Entity ID 0
    // InvalidArgument·겹침 AlreadyExists, 구움 shear Unsupported(options.failureCause에
    // BakeNotRepresentable), Static root를 Static 아닌 attachParent에 붙임 InvalidArgument, 타입
    // 규칙 위반(그 오류), 할당 실패 OutOfMemory.
    Result<ActorAdoption> AdoptActors(Span<RootRef<Object>> actors,
                                      const ActorAdoptOptions& options,
                                      Span<uint8> groupFailed = {}) noexcept;

    // 열린 생성 문맥의 노드를 level 클러스터에 가입시킨다(Commit 전 prepare에서 부른다 — 12.2절).
    // Outer 없는 Actor 노드(완전한 필드 배치 타입만 소속이 된다)와 소속이 된 Actor를 outermost로
    // 가진 Component 노드가 가입한다(Component가 아닌 Inner는 실행 중 파괴가 놓지 않으므로 넣지
    // 않는다 — SpawnActor·AddComponent 규칙). 노드는 Outer가 자손보다 앞서는 순서다(graph 노드
    // 순서). Level이 클러스터가 아니면 아무것도 하지 않는다.
    //
    // 사용 예(WorldBodyPrepare 콜백 안):
    //   return world.PrepareActorCluster(transaction, level, nodes);
    //
    // 오류: 모르는 Level StaleHandle, ConstructionContext의 DescribeOuter·AcquireType·JoinCluster
    // 오류.
    Result<void> PrepareActorCluster(ConstructionContext& transaction, ObjectHandle level,
                                     Span<const ObjectHandle> nodes) const noexcept;

    // 바깥 생성 허가(BeginExternalCreation)로 만들어 공개했지만 장부에 넣지 않은 root 묶음을
    // 정리한다(AdoptActors 전에 실패한 spawn — Docs/Design/Prefab 12.5절). root마다 부분 트리의
    // 노드를 안쪽부터 파괴 요청하고(클러스터 소속은 root가 살아 있으면 함께 살아 남으므로 root만
    // 놓으면 Level이 내려갈 때까지 남는다) root를 비운다. 빈 root는 건너뛴다. 이미 장부에 든
    // Actor·Component와 편입된 Level은 파괴하지 않고 Log Error와 함께 비우기만 한다(계약 위반 —
    // DestroyActor·DestroyComponent·DestroyLevel을 쓴다).
    // Game 스레드 전용이다. 오류는 없다(부분 트리 목록 실패는 root만 놓고 Log Error).
    //
    // 사용 예(이벤트 바인딩 실패 뒤):
    //   if (auto bound = FinishWorldBodyCommit(*stage); !bound) {
    //       world.DiscardUnadopted(held);
    //       return bound;
    //   }
    void DiscardUnadopted(Span<RootRef<Object>> roots) noexcept;

    // actors(이 편집 World의 한 Level에 든 Actor)를 그 Level의 목록 list로 옮긴다(Docs/Design/
    // Prefab/23-Pf7eUnpack.ko.md 16.32.3절 — prefab Unpack과 그 undo). 원래 목록에서 순서를 지켜
    // 떼고 list 끝에 actors 순서로 붙이며, 레코드의 목록 마커·위치와 외부 장부 칸 둘을
    // ledgerEntry·ledgerInstance로 바꾼다(통지 없음 — 장부 주인이 직접 센다). Placed로 옮길 때 장부
    // 칸은 0이어야 한다(영속 목록 Actor는 장부 칸이 없다). 레코드의 다른 칸(Entity ID·클러스터·hook
    // 상태·앵커)과 객체는 그대로다. 모두 검사한 뒤 바꾸고 붙이기가 실패하면 붙인 것을 떼므로
    // 실패하면 아무것도 바뀌지 않는다. Game 스레드에서 부른다.
    //
    // 사용 예(Unpack — 장부 칸을 비우며 영속 목록으로):
    //   if (auto moved = world.MoveActorsToList(actors, ActorAdoptList::Placed); !moved) {
    //       return moved;
    //   }
    //
    // 오류(검사 순서): 편집 World가 아님 Unsupported, Created InvalidArgument·종료 이후
    // ShuttingDown, hook·tick 안 Busy, 빈 actors·Placed인데 장부 칸·ledgerInstance만 있음·장부를
    // 묶지 않았는데 장부 칸 InvalidArgument, 이 World의 Actor가 아님 StaleHandle, 파괴 대기 Actor
    // Destroyed, 중복·Level이 섞임·이미 list에 있음 InvalidArgument, 파괴 대기 Level Destroyed,
    // Level 배열 한도(MaxElements) 초과·할당 실패는 그 오류.
    Result<void> MoveActorsToList(Span<const ObjectHandle> actors, ActorAdoptList list,
                                  uint32 ledgerEntry = 0, uint32 ledgerInstance = 0) noexcept;

    // actors를 되살릴 수 있게 한꺼번에 없앤다(Docs/Design/Prefab/38-Pf10Stages.ko.md 16.45.17절 —
    // 편집기의 prefab 인스턴스 삭제). DestroyActor(actor, hold)와 다른 점은 셋이다: 모두 없애거나
    // 하나도 없애지 않는다, hold 하나가 모든 부분 트리의 슬롯을 잡는다(Actor는 actors 순서),
    // 외부 장부 칸이 있는 Actor도 받는다. 장부 칸은 요청할 때 비우므로 정리할 때 장부 통지가 없다 —
    // 장부 주인이 계수를 직접 내린다. 정리와 회수, hold를 놓는 규칙은 DestroyActor와 같다.
    //
    // 사용 예:
    //   ObjectSlotHold hold;
    //   if (auto destroyed = world.DestroyActors(record.actors.View(), hold); !destroyed) {
    //       return destroyed; // 모두 그대로다
    //   }
    //
    // 오류: 편집 World가 아님 Unsupported, Created InvalidArgument·종료 이후 ShuttingDown,
    // hook·tick 안 Busy, 스크립트 진입 안 WrongContext, 빈 actors·비지 않은 hold·중복·이미 파괴
    // 대기· WorldSettings·레벨 스크립트 InvalidArgument, 이 World의 Actor가 아님 StaleHandle, 부분
    // 트리 모으기·등록(ObjectRegistry::HoldSlots) 오류는 그 오류. 실패하면 아무것도 바꾸지 않는다.
    Result<void> DestroyActors(Span<const ObjectHandle> actors, ObjectSlotHold& hold) noexcept;

    // 실행 중 생성 목록에 있고 이미 외부 장부 칸을 가진 Actor들의 장부 칸 둘(ledgerEntry·
    // ledgerInstance)만 바꾼다(Docs/Design/Prefab/24-Pf7e3OneLevel.ko.md 16.33.2절 O5 — 한 층
    // 풀기가 추적 인스턴스를 나눈다). 목록·순서·Entity·통지는 그대로다(장부 주인이 계수를 직접
    // 옮긴다). 검사도 바꾸기도 할당하지 않는다. 모두 검사한 뒤 바꾸므로 실패하면 아무것도 바뀌지
    // 않고, 방금 바꾼 값을 같은 Actor들에 되돌려 쓰는 호출은 실패하지 않는다(장부 주인의 되돌리기
    // 길이 이것을 믿는다). Game 스레드에서 부른다.
    //
    // 사용 예(Actor를 추적 항목 J로):
    //   const ActorLedgerRetag retag[] = {{actor, usage + 1, slot + 1}};
    //   if (auto retagged = world.RetagActorLedgers(retag); !retagged) { return retagged; }
    //
    // 오류(검사 순서): 편집 World가 아님 Unsupported, Created InvalidArgument·종료 이후
    // ShuttingDown, hook·tick 안 Busy, 빈 retags·장부를 묶지 않음 InvalidArgument, 원소마다 새 장부
    // 칸 0 InvalidArgument·이 World의 Actor가 아님 StaleHandle·파괴 대기 Destroyed·실행 중 생성
    // 목록이 아니거나 장부 칸 없음·중복 InvalidArgument.
    Result<void> RetagActorLedgers(Span<const ActorLedgerRetag> retags) noexcept;

    // --- 외부 장부 칸(Docs/Design/Prefab/09-Pf3Spawn.ko.md 12.2.3절) ---

    // Actor마다 불투명 u32 칸(AdoptActors의 ActorAdoptGroup::ledgerEntry)을 쓰는 외부 장부를
    // 묶는다. 칸이 0이 아닌 Actor의 레코드를 지울 때(정리 단계 — Spawn 실패·구간 실패·Shutdown의
    // 전체 파괴 포함) release를 한 번 부른다. 통지 안에서는 World 구조를 바꾸지 않는다(계수·lease
    // 반납만). 장부는 하나만 묶는다. user는 풀 때까지 살아야 한다.
    //
    // 사용 예(Prefab 모듈의 원형별 장부):
    //   if (auto bound = world.BindActorLedger(&PrefabWorld::OnRelease, this); !bound) { ... }
    //
    // WorldSubsystem Initialize 구간(그 hook 깊이)에서는 묶을 수 있다(Subsystem이 장부 주인을
    // 쥔다).
    //
    // 오류: 종료 이후 ShuttingDown, hook 안 Busy(Subsystem Initialize 구간 자체는 제외 — 그 안의 더
    // 깊은 hook은 Busy), null release InvalidArgument, 이미 묶임 AlreadyExists.
    Result<void> BindActorLedger(ActorLedgerRelease release, void* user) noexcept;

    // 장부를 푼다: 모든 레코드의 두 칸을 0으로 하고(통지 없음) 묶음을 지운다. 묶지 않았으면
    // 아무것도 하지 않는다. hook 안·Shutdown 뒤(Subsystem Deinitialize 포함)에도 부를 수 있다. 통지
    // 콜백 안에서만 부르지 않는다(호출자 계약 — 남은 통지가 사라진다).
    void UnbindActorLedger() noexcept;

    // actor의 장부 칸이다(없거나 모르는 Actor면 0).
    uint32 GetActorLedgerEntry(ObjectHandle actor) const noexcept;

    // actor의 장부 둘째 칸이다(ActorAdoptGroup::ledgerInstance — 없거나 모르는 Actor면 0).
    uint32 GetActorLedgerInstance(ObjectHandle actor) const noexcept;

    // component(이 World 레코드의 SceneComponent)에 앵커를 두거나 바꾼다(Docs/Design/Prefab
    // 14.6절 — 추적 프리팹 인스턴스의 최상위 root 원점). 월드 행렬 = 상대 TRS × 앵커 TRS × 부모
    // frame이다(행렬 곱이라 비균일 scale 아래 회전도 shear 그대로 정확하다). 절대 성분은 앵커도
    // 무시한다. 월드 행렬 dirty·Transform 통지는 상대 Transform 변경과 같다. 앵커는 저장하지 않고,
    // AttachTo·부모 있는 Detach가 지운다(앵커는 그때의 부모 frame 앞 값이다 — RestoreAttachment는
    // 건드리지 않는다). Game 스레드에서 부른다.
    //
    // 사용 예:
    //   Transform at;
    //   at.translation = Vec3d(100, 0, 0);
    //   if (auto anchored = world.SetComponentAnchor(root, at); !anchored) { return anchored; }
    //
    // 오류: 무효 Transform·레코드 없음·SceneComponent 아님 InvalidArgument, 파괴 대기 Destroyed,
    // Mobility 위반(시작한 게임 World의 Static·Stationary — 이동과 같다) InvalidArgument, 할당
    // 실패 OutOfMemory(바뀌지 않음).
    Result<void> SetComponentAnchor(ObjectHandle component, const Transform& anchor) noexcept;

    // component에 앵커 anchor와 앵커 frame frame을 함께 둔다(Docs/Design/Prefab 15.27절 PF6d2 —
    // 월드 행렬 = 상대 × frame.matrix × 앵커 × 부모 frame). 항등 frame이면 frame을 지운다. 앵커만
    // 바꾸는 SetComponentAnchor(s)는 frame을 그대로 두고, ClearComponentAnchor·AttachTo·부모 있는
    // Detach는 frame도 지운다. 편집기가 원형에서 붙어 있던 중첩 prefab root를 인스턴스에서 뗄 때
    // 그 노드 경로 frame(Prefab MakePrefabPathAnchorFrame — 붙어 있던 root는 앵커가 없어 읽을
    // frame이 없다)을 두는 길이다. Game 스레드에서 부른다.
    //
    // 사용 예(frame = 그 노드 경로 frame):
    //   if (auto anchored = world.SetComponentAnchor(root, instance, frame); !anchored) {
    //       return anchored;
    //   }
    //
    // 오류: frame 계약 위반(identity인데 값이 항등 아님은 검사하지 않는다 —
    // MakeComponentAnchorFrame 으로 만든다)과 그 밖은 SetComponentAnchor와 같다.
    Result<void> SetComponentAnchor(ObjectHandle component, const Transform& anchor,
                                    const ComponentAnchorFrame& frame) noexcept;

    // component의 앵커 frame이다(앵커는 있는데 frame이 없으면 항등). 오류: 앵커 없음·레코드 없음
    // NotFound.
    Result<ComponentAnchorFrame> GetComponentAnchorFrame(ObjectHandle component) const noexcept;

    // components 모두에 같은 앵커 anchor를 둔다(추적 프리팹 인스턴스 배치 이동 — Docs/Design/
    // Prefab 14.6절). 먼저 모두 검사하고(레코드·파괴 대기·SceneComponent·Mobility) 테이블을 바꾼 뒤
    // 통지한다 — 실패하면 아무 component도 바뀌지 않고 통지도 없다. 오류는 SetComponentAnchor와
    // 같다(첫 실패 component의 오류).
    //
    // 사용 예:
    //   const ObjectHandle roots[] = {first, second};
    //   if (auto moved = world.SetComponentAnchors(roots, at); !moved) { return moved; }
    Result<void> SetComponentAnchors(Span<const ObjectHandle> components,
                                     const Transform& anchor) noexcept;

    // component의 앵커를 지운다(없으면 그대로 성공). 오류는 SetComponentAnchor와 같다(Transform
    // 검사·할당 실패 없음).
    Result<void> ClearComponentAnchor(ObjectHandle component) noexcept;

    // component의 앵커다. 오류: 앵커 없음·레코드 없음 NotFound.
    Result<Transform> GetComponentAnchor(ObjectHandle component) const noexcept;

    // component 앵커를 relative에 구운 값이다(바꾸지 않는다 — 굽기 전 검사, Docs/Design/Prefab/
    // 23-Pf7eUnpack.ko.md 16.32.3절). 값은 BakeAnchoredRelative(relative, frame, anchor)이고 절대
    // 성분(absoluteLocation·Rotation·Scale)은 relative 성분 그대로다(월드 행렬에서 절대 성분은
    // 앵커를 보지 않는다). 앵커·frame이 모두 항등이면 relative 그대로다(bit가 같다). Game
    // 스레드에서 부른다.
    //
    // 사용 예(굽기 전에 모든 대상의 shear를 본다):
    //   auto baked = world.ComputeComponentAnchorBake(component);
    //   if (!baked && baked.Error() != ErrorCode::NotFound) { return baked.Error(); }
    //
    // 오류: 레코드 없음·SceneComponent 아님·Mobility 위반 InvalidArgument, 파괴 대기 Destroyed,
    // 앵커 없음 NotFound, shear·비유한 Unsupported.
    Result<Transform> ComputeComponentAnchorBake(ObjectHandle component) noexcept;

    // component 앵커를 relative에 굽고 앵커·frame을 지운다(16.32.3절 — prefab Unpack). relative가
    // null이면 ComputeComponentAnchorBake 값이고, 아니면 그 값을 그대로 쓴다(지난 굽기 값으로
    // 되돌릴 때). relative 쓰기는 생성 setter라 변경 통지가 나가고 그 안 관찰자는 앵커가 없는 최종
    // 월드 행렬을 본다(테이블은 쓰기 뒤에 지우므로 그 동안 GetComponentAnchor는 아직 앵커를
    // 돌려준다 — 관찰자는 앵커를 바꾸지 않는다). Transform 효과(월드 행렬 dirty·Transform 통지)는
    // 한 번이다. 구운 relative를 돌려준다. Game 스레드에서 부른다.
    //
    // 사용 예:
    //   auto baked = world.BakeComponentAnchor(root);
    //   if (!baked) { return baked.Error(); }
    //
    // 오류: ComputeComponentAnchorBake와 같다(relative를 주면 무효 값 InvalidArgument·앵커 없음
    // NotFound), relative 쓰기 실패(Busy 등 — 쓰이지 않았으면 바뀌지 않는다), 통지 안 관찰자가
    // 앵커를 다시 걸었음 InvalidArgument(Error 로그 — 그 앵커를 둔다). 쓰였는데 통지만 실패했으면
    // 굽기는 끝났으므로 성공이다(Warning 로그).
    Result<Transform> BakeComponentAnchor(ObjectHandle component,
                                          const Transform* relative = nullptr) noexcept;

    // 앵커 없는 component에 relative·앵커 anchor·앵커 frame frame을 함께 둔다(16.32.3절 — prefab
    // Unpack undo). 앵커·frame 테이블을 먼저 넣고(할당) relative를 쓴 뒤 Transform 효과는 한
    // 번이다. Game 스레드에서 부른다.
    //
    // 사용 예:
    //   if (auto put = world.RestoreComponentAnchor(root, old, anchor, frame); !put) { return put;
    //   }
    //
    // 오류: 무효 Transform·frame 계약 위반·앵커가 이미 있음 InvalidArgument, 레코드 없음·
    // SceneComponent 아님·Mobility 위반 InvalidArgument, 파괴 대기 Destroyed, 할당 실패, relative
    // 쓰기 실패(쓰이지 않았으면 바뀌지 않는다 — 실패하면 앵커를 남기지 않는다). 쓰였는데 통지만
    // 실패했으면 성공이다(Warning 로그) — BakeComponentAnchor와 같다.
    Result<void> RestoreComponentAnchor(ObjectHandle component, const Transform& relative,
                                        const Transform& anchor,
                                        const ComponentAnchorFrame& frame) noexcept;

    // 삭제한 Actor를 같은 handle로 되살린다(Docs/Design/RocksStrata/17-StructuralChanges.ko.md
    // 17.7절 — 에디터 삭제 undo). snapshot은 CollectSubtree(actor) 목록을 SaveObjectGraphSet으로
    // 찍은 graph(weak 외부 import 켬)이고, imports는 그 외부 대상 handle(slot 순 — 죽은 weak 대상
    // 가능)이다. hold(DestroyActor(actor, hold)가 붙잡은 슬롯)에 로드해 Level 배열의 position에
    // 넣고(범위 밖이면 끝 + Warning) 편입 규칙(레코드·Entity 색인·클러스터·부착
    // 재구성·FinishSpawning — 편집 World는 등록까지)대로 진행한다. 묶음 밖 부모가 이 World의
    // SceneComponent면 다시 붙인다. onLoaded가 있으면 로드·검사 뒤 Level 배열에 넣기 전(편입·등록
    // 전)에 한 번 부른다(17.5절 개정 22 — native 편집 데이터).
    //
    // 레벨 스크립트는 RestoreLevelScript로 되살린다(여기서는 InvalidArgument).
    //
    // 오류: 편집 World가 아니면 Unsupported, Created World InvalidArgument·종료 중 ShuttingDown·
    // hook 안 Busy, 모르거나 파괴 대기인 Level StaleHandle, 로드 오류(이름 점유 AlreadyExists,
    // 붙잡히지 않은 슬롯 InvalidArgument 등 — LoadObjectGraph), 되살린 Actor가 hold에 없으면(빈
    // hold·다른 객체의 hold — 새 handle로 조용히 만들지 않는다) InvalidArgument, 노드 1이 Actor가
    // 아니면 TypeMismatch, 편입 검증 오류(Entity ID 겹침 AlreadyExists 등). 실패하면 World는
    // 그대로이고 로드한 노드는 모두 파괴 요청된다 — 회수(Collect) 뒤 슬롯이 다시 붙잡혀 다시 시도할
    // 수 있다.
    //
    // 사용 예(삭제 undo):
    //   auto restored = world.RestoreActor(level, record.snapshot.View(), record.externals.View(),
    //                                      record.hold, record.position);
    Result<ObjectHandle> RestoreActor(ObjectHandle level, Span<const uint8> snapshot,
                                      Span<const ObjectHandle> imports, const ObjectSlotHold& hold,
                                      uint32 position, WorldRestoreLoaded onLoaded = {}) noexcept;

    // Level의 레벨 스크립트 actor를 되살릴 수 있게 지운다(LevelScript 11.10절 —
    // SetLevelScriptRecorded의 undo·redo). DestroyActor(actor, hold)와 같고 Level의 levelScript를
    // 비운다. 실패하면 아무것도 바꾸지 않는다.
    //
    // 오류: Created World InvalidArgument, 종료 중 ShuttingDown, 편집 World가 아니면 Unsupported,
    // hook·스크립트 진입 안 Busy, 이 World의 Actor가 아니면 StaleHandle, hold가 비어 있지 않거나
    // Level의 레벨 스크립트가 아니면(이미 지운 것 포함) InvalidArgument, 등록 오류
    // (ObjectRegistry::HoldSlots).
    //
    // 사용 예:
    //   if (auto gone = world.DestroyLevelScript(world.GetLevelScript(level), hold); !gone) {
    //       return gone;
    //   }
    Result<void> DestroyLevelScript(ObjectHandle actor, ObjectSlotHold& hold) noexcept;

    // DestroyLevelScript로 지운 레벨 스크립트를 같은 handle로 되살려 level의 levelScript가
    // 가리키게 한다. 인자와 규칙은 RestoreActor와 같다.
    //
    // 오류: RestoreActor의 오류, level에 레벨 스크립트가 이미 있음 AlreadyExists(아무것도 바꾸지
    // 않는다), 되살린 것이 LevelScript가 아님 TypeMismatch, PrimitiveComponent가 있음
    // InvalidArgument(LevelScriptCollider), 등록 hook이 파괴를 요청함 Destroyed. 실패하면 level에
    // 레벨 스크립트가 없는 채이고 회수 뒤 다시 시도할 수 있다.
    //
    // 사용 예:
    //   auto script = world.RestoreLevelScript(level, record.snapshot.View(),
    //                                          record.externals.View(), record.hold,
    //                                          record.position);
    Result<ObjectHandle> RestoreLevelScript(ObjectHandle level, Span<const uint8> snapshot,
                                            Span<const ObjectHandle> imports,
                                            const ObjectSlotHold& hold, uint32 position,
                                            WorldRestoreLoaded onLoaded = {}) noexcept;

    // 편입할 레벨 본문을 만드는 트랜잭션에서(Commit 전 — 레벨 로더의 prepare 콜백) nodes를 Spawn과
    // 같은 규칙으로 GC 클러스터에 넣는다(Docs/Design/LevelPackage/06-World.ko.md 6.9절 LP-W14):
    // nodes[0]의 Level이 루트, 완전한 필드 배치(completeFieldLayout) Actor가 소속, 소속 Actor 아래
    // 객체와 Level 아래 객체도 소속이다. native 파생 Actor(조상 배치만)와 그 아래는 밖에 남는다.
    // Level을 루트로 했으면 true다. Registry 클러스터가 꺼졌거나(WorldDesc::levelClusters·
    // RegistryOptions::clusters) Level 타입이 완전한 배치가 아니면 아무것도 하지 않고 false다
    // (CreateLevel과 같다). 결과를 LevelAdoptOptions::clustered로 넘긴다. nodes는 Outer가 Inner보다
    // 앞이어야 한다(그래프 노드 순서). 오류: nodes가 비었거나 nodes[0]이 Level이 아니면
    // InvalidArgument, 트랜잭션·가입 오류는 그 오류.
    //
    // 사용 예(LevelBody prepare 콜백):
    //   auto clustered = world.JoinLevelCluster(transaction, nodes);
    //   if (!clustered) { return Result<void>::Failure(clustered.Error()); }
    //   options.clustered = clustered.Value();
    Result<bool> JoinLevelCluster(ConstructionContext& transaction,
                                  Span<const ObjectHandle> nodes) const noexcept;

    // level을 편입할 때 받은 레벨 패키지 AssetId다(CreateLevel·패키지 없는 편입은 빈 값 —
    // LevelPackage 6.6절). 이 World의 Level이 아니면 StaleHandle이다.
    Result<AssetId> GetLevelAsset(ObjectHandle level) const noexcept;

    // level이 월드 스트리밍 셀이면 레벨 에셋 안 그 셀의 번호, 아니면 NoStreamingCell이다
    // (LevelAdoptOptions::streamingCell — Docs/Design/WorldStreaming 4.10절). 셀은 조명·내비게이션
    // 자료를 갖지 않으므로, 그 자료가 필요한 쪽은 셀이면 주 Level의 것을 본다. 이 World의 Level이
    // 아니면 StaleHandle이다.
    //
    // 사용 예:
    //   auto cell = world.GetLevelStreamingCell(level);
    //   const bool streamed = cell && cell.Value() != NoStreamingCell;
    //   const ObjectHandle baked = streamed ? world.MainLevel() : level;
    Result<int32> GetLevelStreamingCell(ObjectHandle level) const noexcept;

    // level의 형상과 navigation modifier가 저장한 navmesh에 들어 있는지다
    // (LevelAdoptOptions::baseNavigation — Docs/Design/Navigation 8.7절). 거짓이면 그 셀이 오르내릴
    // 때마다 닿는 tile을 다시 지어야 한다. 셀이 아닌 Level은 늘 참이다. 이 World의 Level이 아니면
    // StaleHandle이다.
    //
    // 사용 예:
    //   auto base = world.IsLevelBaseNavigation(level);
    //   if (base && !base.Value()) { /* 닿는 tile을 다시 짓기 */ }
    Result<bool> IsLevelBaseNavigation(ObjectHandle level) const noexcept;

    // level을 편입할 때 받은 레벨 조명 자료 AssetId다(LevelAdoptOptions::lightingData —
    // CreateLevel·자료 없는 편입은 빈 값, Docs/Design/Ignis 14.6.6절). 이 World의 Level이 아니면
    // StaleHandle이다.
    //
    // 사용 예:
    //   auto data = world.GetLevelLightingData(level);
    //   if (data && !data.Value().IsNull()) { /* 자료 요청 */ }
    Result<AssetId> GetLevelLightingData(ObjectHandle level) const noexcept;

    // level을 편입할 때 받은 구운 조명 결과다(LevelAdoptOptions::lightingPayload —
    // Docs/Design/Ignis 14.17.6절). 없으면 null이다. 이 World의 Level이 아니면 StaleHandle이다.
    //
    // 사용 예:
    //   auto payload = world.GetLevelLightingPayload(level);
    //   if (payload) { const auto* part = LightingPartPayload::From(payload.Value().Get()); … }
    Result<SharedPtr<const LevelLightingPayload>>
    GetLevelLightingPayload(ObjectHandle level) const noexcept;

    // level의 조명 자료를 바꾸고 레벨 listener에 LevelChange::LightingDataChanged를 알린다. 조명을
    // 구워 저장한 뒤 부른다(Docs/Design/Ignis 14.16.3절). id가 전과 같아도 알린다. 내용이
    // 바뀌었다는 뜻이다. 조명 등록부는 id가 다르면 새 자료를 읽고, 같으면 새 판이 준비될 때까지 옛
    // 판을 둔다(새 판은 AssetManager::RefreshAssets가 알린다). 빈 id면 구운 조명이 없어진다.
    //
    // 예:
    //   (void)world.SetLevelLightingData(world.MainLevel(), published.data);
    //
    // 오류: 이 World의 Level이 아니면 StaleHandle, Level 인스턴스나 스트리밍 셀이거나(자료는 주
    // Level의 것이다) 결과를 함께 읽은 Level이거나(GetLevelLightingPayload) Adopted를 알리지 않은
    // Level이면 InvalidArgument, 파괴를 요청한 Level이면 Destroyed, 레벨 listener에 알리는 중이면
    // Busy.
    Result<void> SetLevelLightingData(ObjectHandle level, AssetId lightingData) noexcept;

    // 이 World에 LightComponent가 새로 들어올 때마다 오르는 번호다(컴포넌트 더하기·Actor Spawn·
    // Level과 Actor 묶음 편입 — 묶음은 광원이 몇 개든 한 번). 광원을 찾는 테이블을 둔 쪽이 다시
    // 만들 때를 안다(Docs/Design/Ignis 14.9.10절). 광원이 빠지거나 값이 바뀔 때는 그대로이므로
    // 테이블에서 찾은 handle은 살아 있는지 확인하고 쓴다. 들어오다가 실패해 되돌려도 오를 수 있다.
    //
    // 사용 예:
    //   if (built != world.LightRevision()) { built = world.LightRevision(); /* 다시 만들기 */ }
    uint64 LightRevision() const noexcept {
        return lightRevision_;
    }

    // 이 World에 Actor가 들어올 때마다 오르는 번호다(Spawn, Level 편입, 편집의 되살리기, 재생성).
    // Stats().spawnedTotal과 같은 값을 세지 않고 준다. 저장된 ID로 찾아 둔 Actor의 표를 다시 만들
    // 때를 아는 데 쓴다. Actor가 없어질 때는 그대로다.
    uint64 SpawnedActorTotal() const noexcept {
        return spawnedTotal_;
    }

#if ROCKS_WITH_EDITOR_DATA
    // Actor::SetListedInOutliner가 값을 바꿀 때마다 오르는 번호다. Actor가 생기거나 없어질 때는
    // 그대로다. 편집기의 레벨 세션이 견주어 목록을 다시 만들게 한다.
    uint64 OutlinerListRevision() const noexcept {
        return outlinerListRevision_;
    }
#endif

    // level이 파괴 요청을 받았는지다(DestroyLevel 뒤 실제 파괴 전 — 레벨 listener Removing이 이미
    // 지났다). 편입 뒤 이미 있는 Level을 훑는 쪽이 파괴 대기 Level을 건너뛸 때
    // 쓴다(Docs/Design/Ignis 14.6.8절). 이 World의 Level이 아니면 StaleHandle이다.
    //
    // 사용 예:
    //   auto pending = world.IsLevelPendingDestroy(level);
    //   if (pending && !pending.Value()) { /* 맡기 */ }
    Result<bool> IsLevelPendingDestroy(ObjectHandle level) const noexcept;

    // level을 레벨 인스턴스로 편입했으면 그 Guid다(LevelAdoptOptions::levelInstanceGuid — 단독
    // 편입·CreateLevel은 빈 Guid, WorldEditing 2.3절). 그 Level의 Actor는 World 안 Entity ID가
    // DeriveGuid(LevelInstanceEntityDomain, 이 Guid, 레벨 지역 값)이다(AdoptActors도 같다). 이
    // World의 Level이 아니면 StaleHandle이다.
    Result<Guid> GetLevelInstanceGuid(ObjectHandle level) const noexcept;

    // level을 편입할 때 받은 레벨 Transform이다(LevelAdoptOptions::levelTransform — CreateLevel·
    // Transform 없는 편입은 identity, Docs/Design/Prefab/34-Pf9LevelInstance.ko.md 16.42.2절 T1).
    // 편입이 root·absolute 성분에 이미 적용했다(T2). 레벨 좌표로 미리 계산한 자료를 가진 쪽(배치
    // 펼치기· 내비게이션·레벨 listener)이 Adopted에서 본다(T7). 이 World의 Level이 아니면
    // StaleHandle이다.
    //
    // 사용 예:
    //   auto moved = world.GetLevelTransform(level);
    //   if (moved && !IsIdentityLevelTransform(moved.Value())) { /* 레벨 좌표 자료를 옮긴다 */ }
    Result<Transform> GetLevelTransform(ObjectHandle level) const noexcept;

    // --- 레벨 배치 기록(Docs/Design/Prefab/11-Pf5Placement.ko.md 14.7절) ---

    // level의 배치 기록(Level::Placements)을 통째로 placements로 바꾼다. 저장 직전 동기화 전용이다:
    // 편집 Transaction 밖이고(undo 대상이 아니다) 변경 통지·dirty를 내지 않는다 — 배치 기록은 펼친
    // 인스턴스 상태의 사본이고 저장 직전마다 다시 만든다. 원소는 Level 배열의 allocator(Registry
    // 객체 allocator)로 복제해 넣고(호출자 allocator는 Level 수명에 끼지 않는다) 성공하면
    // placements를 비운다.
    //
    // 오류: 배치 hook 안 Busy, 이 World의 Level이 아님 StaleHandle, 파괴 대기 Destroyed, 원소 수가
    // MaxLevelPlacements 초과 CapacityExceeded, 빈 원소·참조(강한·weak)를 담은 원소 InvalidArgument
    // (직접 대입은 Registry 참조 기록을 지나지 않는다), 복제 오류(할당 실패 등). 실패하면 아무것도
    // 바꾸지 않고 placements도 그대로다. 성공하면 SpawnLevelPlacements가 남긴 보관 못 한 마커를
    // 지운다(호출자가 기록을 통째로 정했다).
    Result<void> SetLevelPlacements(ObjectHandle level,
                                    Array<InstancedStruct<>>&& placements) noexcept;

    // level이 배치 API를 받는 이 World의 Level인지 본다(배치 hook 밖 서비스가 다시 펼치기 전에
    // 쓴다 — Prefab RetryFailedPrefabPlacements). 오류: 모르는 Level StaleHandle, 파괴 대기
    // Destroyed.
    Result<void> CheckPlacementLevel(ObjectHandle level) const noexcept;

    // level의 마지막 SpawnLevelPlacements에서 sync가 묶인 타입의 hook이 통째로 실패해(오류·잘못된
    // 실패 수·hook 중 Level이 사라짐) 보관을 장담할 수 없는 원소 수다. 0이 아니면 Save 목적
    // SyncLevelPlacements가 거부된다 — 편집기 열기는 이 수로 레벨을 읽기 전용으로 둔다(Docs/Design/
    // Prefab 16.6a절). SetLevelPlacements가 0으로 되돌린다. 오류: 모르는 Level StaleHandle.
    Result<uint32> GetUnkeptLevelPlacements(ObjectHandle level) const noexcept;

    // 배치 원소 타입 elementType(struct TypeId)의 hook을 묶는다. 원소 타입마다 하나다.
    //
    // 사용 예(Prefab 배치 서비스):
    //   LevelPlacementHooks hooks;
    //   hooks.spawn = &SpawnPlacements;
    //   hooks.user = this;
    //   auto bound = world.BindLevelPlacementHooks(GeneratedType<PrefabPlacement>::Id(), hooks);
    //
    // 오류: 종료 이후 ShuttingDown, 배치 hook 안 Busy, 빈 elementType·null spawn InvalidArgument,
    // 같은 타입 이미 묶임 AlreadyExists, 테이블이 MaxLevelPlacementHookTypes개로 참
    // CapacityExceeded, 할당 실패.
    Result<void> BindLevelPlacementHooks(TypeId elementType,
                                         const LevelPlacementHooks& hooks) noexcept;

    // elementType의 묶음을 푼다. World hook 안·종료 뒤에도 부를 수 있다. 오류: 배치 hook 안 Busy,
    // 묶이지 않음 NotFound.
    Result<void> UnbindLevelPlacementHooks(TypeId elementType) noexcept;

    // actor가 속한 배치 원소다(LevelPlacementHooks::memberOf — 묶인 순서로 처음 답한 값). 배치에서
    // 온 Actor가 아니면 instance가 빈 Guid다. 게임 실행 중 spawn한 인스턴스도 값을 가질 수
    // 있으므로, 저장하는 배치인지는 Level::Placements의 원소와 맞춰 본다. 예:
    //   const LevelPlacementMember member = world.GetPlacementMember(actor);
    //   if (member.instance != Guid{}) { /* 같은 instance의 배치 원소에 속한다 */ }
    LevelPlacementMember GetPlacementMember(ObjectHandle actor) noexcept;

    // level의 배치 기록을 원소 타입별로 나눠 묶인 spawn hook에 넘기고 펼치지 못한 원소 수의 합을
    // 돌려준다(레벨 편입 뒤 — LevelAssets AdoptLevelBody가 부른다). 묶인 hook이 없는 타입의 원소와
    // 빈 원소는 Warning(LevelPlacementHookMissing) 뒤 실패로 센다. hook 오류는 Error 로그 뒤 그
    // 타입 원소 전부를 실패로 센다(배치 하나·타입 하나의 실패는 이 함수의 오류가 아니다). 앞 hook이
    // Level을 파괴 요청했으면 남은 타입 원소는 Warning 뒤 실패로 센다.
    //
    // 오류: 배치 hook 안 Busy, 이 World의 Level이 아님 StaleHandle, 파괴 대기 Destroyed, 할당 실패.
    Result<uint32> SpawnLevelPlacements(ObjectHandle level) noexcept;

    // level의 펼친 노드 참조 행(Level expandedReferences — Docs/Design/Prefab/11-Pf5Placement.ko.md
    // 14.8절)으로 weak 값을 되살리고 행을 비운다(레벨 편입·배치 펼치기 뒤 — LevelAssets
    // AdoptLevelBody가 부른다). 행마다 Resolve(대상, level)이 객체를 찾으면 referrer의 경로 자리에
    // PathRestoreWeakReference로 쓴다(ReadOnly 허용·setter·변경 통지 없음 — 로드 fixup). 대상이
    // 없으면 (배치 override로 지운 노드·원형에서 사라진 노드·펼치지 못한 배치) 그 자리를 null로
    // 두고 고아로 센다: Warning 로그 PrefabPlacementReferenceOrphaned(레벨이 보관한 행이면
    // 게임에서도 난다). referrer가 null이거나 경로가 잘못됐거나 쓰기가 실패하면(스키마가 바뀐 경로
    // 등) Error 로그 뒤 고아로 센다. 고아는 이 함수의 오류가 아니다.
    //
    // 오류: 이 World의 Level이 아님 StaleHandle, 파괴 대기 Destroyed, 할당 실패 OutOfMemory. 오류면
    // 행은 Level에 그대로 남는다(그때까지 되살린 자리는 쓴 채다).
    //
    // 사용 예:
    //   auto applied = world.ApplyLevelExpandedReferences(level, cookedLoad);
    //   if (applied) { orphaned = applied.Value().orphaned; }
    //
    // 편집 World이고 cooked가 거짓이면 되살리지 못한 행을 보관한다(Docs/Design/Prefab/
    // 38-Pf10Stages.ko.md 16.45.16절). 저장이 MergeKeptReferences로 그 행을 다시 내므로 prefab에서
    // 노드가 사라진 것만으로 레벨의 참조를 잃지 않는다. 경로가 지금 타입에 없거나 referrer가 없는
    // 행은 보관하지 못한다.
    Result<LevelExpandedReferenceResult> ApplyLevelExpandedReferences(ObjectHandle level,
                                                                      bool cooked) noexcept;

    // level에서 보관하고 있는 참조 행 수다. 오류: 이 World의 Level이 아님 StaleHandle.
    Result<uint32> GetKeptReferenceCount(ObjectHandle level) const noexcept;

    // 저장 검증(ValidateLevelForSave)이 만든 rows에 보관한 행을 저장돼 있던 순서의 자리에 끼워
    // 넣는다. 고치지 않은 레벨이면 읽은 행과 같은 목록이 된다. 그 자리에 값이 들었거나 자리까지의
    // 배열 원소 수가 열 때와 다르거나 referrer를 지웠으면 끼우지 않는다. 보관은 바꾸지 않는다
    // (자동 저장 사본이나 실패한 저장 뒤에도 고치기를 되돌리면 행이 다시 나와야 한다). 끼운 행 수를
    // 돌려준다.
    //
    // 사용 예(레벨 저장):
    //   auto checked = ValidateLevelForSave(objects, types, access, level,
    //                                       LevelCheckPoint::EditorSave, found, &rows);
    //   auto merged = world.MergeKeptReferences(level, rows);
    //   if (!merged) { return Result<void>::Failure(merged.Error()); }
    //   // 파일까지 썼으면
    //   world.DropReplacedReferences(level);
    //
    // 오류: 이 World의 Level이 아님 StaleHandle, 행 수가 MaxLevelExpandedReferences를 넘음
    // CapacityExceeded, 할당 실패. 오류면 rows는 그대로다.
    Result<uint32> MergeKeptReferences(ObjectHandle level,
                                       Array<LevelExpandedReference>& rows) noexcept;

    // 보관한 행 가운데 그 자리에 값이 들었거나 배열 원소 수가 바뀐 것을 버린다. 레벨 파일을 쓴
    // 뒤에만 부른다: 버린 행은 고치기를 되돌려도 다시 저장되지 않는다. referrer를 지운 행은 남긴다.
    // 이 World의 Level이 아니면 아무것도 하지 않는다.
    void DropReplacedReferences(ObjectHandle level) noexcept;

    // 보관한 행의 대상이 생겼으면 비어 있는 자리를 그 대상으로 채우고 아직 남은 수를
    // 돌려준다(펼치지 못한 배치를 다시 펼친 뒤에 부른다). 로드와 같이 변경 통지를 내지 않는다.
    //
    // 오류: 이 World의 Level이 아님 StaleHandle, 파괴 대기 Destroyed, 할당 실패.
    Result<uint32> RestoreKeptReferences(ObjectHandle level) noexcept;

    // level의 셀 사이 참조 행(Level entityLinks — Docs/Design/ScriptRuntime/52-EI4e.ko.md 52.2절)을
    // World의 연결 표로 옮기고, 이 Level이 가져온 대상을 기다리던 자리를 채운다(레벨 편입·배치
    // 펼치기·펼친 노드 참조 되살리기 뒤, 레벨 스크립트를 깨우기 전 — LevelAssets
    // AdoptPreparedLevel이 부른다). 이 Level 객체의 자리는 통지 없이, 앞서 상주하던 객체의 자리는
    // 변경 통지와 함께 쓴다.
    //
    // 연결은 가리키는 쪽 Actor가 없어지거나 Level이 내려갈 때까지 남는다: 대상이 내려가면 weak 값이
    // null이 되고, 다시 올라오거나 같은 Entity ID로 다시 만들면 다시 채운다. 게임이 그 자리에 다른
    // 값(대상이 살아 있을 때의 null 포함)을 쓰거나 배열의 원소 수를 바꾸면 연결을 버린다. 자리에 더
    // 쓸 수 없으면(스키마가 바뀐 경로 등) Warning 뒤 버린다.
    //
    // 이미 지웠거나 파괴 대기인 Level이면 아무것도 하지 않는다. 오류: 할당 실패, 게임이 빌려 간
    // 객체(Busy). 그때까지 채운 자리는 쓰고 알렸으며, 나머지는 다음 Tick이 이어서 한다. 그때는 이
    // Level 객체의 자리도 알린다.
    //
    // 사용 예:
    //   if (auto linked = world.AdoptEntityLinks(level); !linked) { /* 원인 로그 */ }
    Result<void> AdoptEntityLinks(ObjectHandle level) noexcept;

    // 연결을 채우기 바로 앞에 물을 곳을 둔다. 거짓을 받은 연결은 채우지 않고 버린다. 클라이언트의
    // 복제가 서버에서 받은 필드를 지키는 데 쓴다(게임 네트워킹 6.58절). 하나만 둔다. filter가
    // null이면 owner가 둔 것을 뺀다. owner는 뺄 때까지 살아 있어야 한다. 오류: 다른 것이 있으면
    // AlreadyExists, 뺄 것이 없으면 NotFound.
    //
    // 사용 예:
    //   if (auto set = world.SetEntityLinkFilter(&KeepsLink, this); !set) { return set; }
    Result<void> SetEntityLinkFilter(EntityLinkFilter filter, void* owner) noexcept;
    // 지금 알리는 변경이 연결이 채운 object의 최상위 필드 field(FieldSchema::id)인지다. 게임이 쓴
    // 것과 가르는 데 쓴다. 참을 돌려주면 잊는다. 그 통지를 받은 코드가 같은 필드를 다시 써도 그것은
    // 연결이 채운 것이 아니다.
    bool TakeEntityLinkNotice(ObjectHandle object, const Guid& field) noexcept;

    // actor와 그 component, 그것들이 소유한 객체의 연결마다 keeps에 묻고, 거짓이면 버린다. 대상이
    // 아직 없는 연결도 묻는다. 클라이언트의 복제가 actor를 놓기 바로 앞에 부른다. 놓은 뒤에는 어느
    // 자리를 서버가 비웠는지 알 수 없어, 뒤에 올라온 레벨이 그 자리를 옛 대상으로 채운다.
    void DropActorEntityLinks(ObjectHandle actor, EntityLinkKeeper keeps, void* owner) noexcept;

    // object의 최상위 필드 field(FieldSchema::id)에 연결이 쓴 대상이 지금 그대로 들어 있는지다.
    // 배열 필드면 그런 원소가 하나라도 있는지다. 게임이 다른 값을 썼으면 거짓이다. 읽지 못하면(할당
    // 실패·빌려진 객체) 참이다. 그 Actor의 연결만 본다.
    //
    // 사용 예:
    //   if (world.IsFilledByEntityLink(actor, field.id)) { /* 게임이 바꾼 값이 아니다 */ }
    bool IsFilledByEntityLink(ObjectHandle object, const Guid& field) noexcept;

    // 지금 지키는 연결 수다. 셀 사이 참조와 ActorAdoptOptions::entityLinks를 함께
    // 센다(진단·시험용).
    usize EntityLinkCount() const noexcept {
        return entityLinks_.Links().Size();
    }

    // 다른 Actor가 대신하는 Entity ID의 수다(ActorAdoptOptions::standsFor. 진단·시험용).
    usize EntityStandInCount() const noexcept {
        return entityStandIns_.Count();
    }

#if ROCKS_WITH_EDITOR_DATA
    // level의 Component마다 Component::OnLevelSaving을 부른다(Docs/Design/LevelPackage 6.3절).
    // 펼친 prefab의 것도 부른다. 저장·Tryout 복사가 배치 기록을 다시 만들기 앞에 부른다. World가
    // 안전 지점(IsSettled)이어야 한다.
    //
    // 오류: 안전 지점이 아니거나(파괴를 기다리는 Level도 이것이다) 알림을 받은 쪽이
    // Actor·Component를 만들거나 없앰 Busy(뒤의 것은 Error 로그), 없는 객체 StaleHandle, Level이
    // 아닌 객체 TypeMismatch, OnLevelSaving의 첫 오류(Error 로그), 할당 실패. 앞서 알린 Component의
    // 값과 알림이 바꾼 구조는 되돌리지 않는다. 부착 변경은 찾지 않는다.
    Result<void> NotifyLevelSaving(ObjectHandle level) noexcept;
#endif

    // level의 배치 기록을 다시 만든다(레벨 저장 직전 — LevelAssetsEditor SaveLevel·SaveLevelCopy가
    // purpose Save로, Tryout 복제 직전 SyncLevelsForTryout이 Tryout으로 부른다 — hook에 그대로
    // 넘긴다). sync가 묶인 타입은 hook이 낸 새 원소로, 나머지 타입(sync 없음·hook 없음·빈 원소)은
    // 앞 원소 그대로 두고 타입 TypeId 순(같은 타입 안은 hook 순서·앞 순서)으로 이어
    // SetLevelPlacements한다. sync가 묶인 타입이 하나도 없으면 아무것도 하지 않는다.
    //
    // 빈 원소는 Warning(LevelPlacementEmptyDropped) 뒤 버린다(SetLevelPlacements·저장이 빈 원소를
    // 받지 않으므로 손으로 고친 파일에서만 온다 — 모르는 struct 원소는 로드가 거부한다).
    //
    // 오류: 배치 hook 안 Busy, 이 World의 Level이 아님 StaleHandle, 파괴 대기 Destroyed(hook이
    // Level을 파괴 요청한 경우 포함), purpose Save인데 sync가 묶인 타입의 spawn hook이 통째로
    // 실패했던 Level DependencyFailed(Error 로그 — LevelPlacementHooks::sync 계약), hook 오류는 그
    // 오류, hook이 다른 타입·빈 원소를 냄 InvalidArgument(Error 로그 — 계약 위반), 원소 수 한도
    // CapacityExceeded, 할당 실패. 실패하면 배치 기록은 그대로다.
    Result<void> SyncLevelPlacements(ObjectHandle level,
                                     LevelPlacementSyncPurpose purpose) noexcept;

    // 이 World에 레코드가 있는 Level인지다(파괴 대기 포함).
    bool HasLevel(ObjectHandle level) const noexcept;

    // 모든 Level handle을 visitor(ObjectHandle)로 넘긴다. 첫 번째는 영구 Level이다. 순회 중 Level
    // 생성·파괴를 요청해도 안전하지만 그 변경은 이번 순회에 반영되지 않을 수 있다.
    template <class Visitor>
    void ForEachLevel(Visitor&& visitor) noexcept {
        for (usize index = 0; index < levels_.Size(); ++index) {
            visitor(levels_[index].handle);
        }
    }

    // --- Component ---

    // actor에 T를 추가한다. Actor가 Constructed이면 FinishSpawning 때(그 hook 안에서 추가해도),
    // 이미 초기화됐으면 즉시 OnRegister·OnAwake·OnEnable을 부르고 OnStart는 Actor 시작 때 또는 다음
    // 프레임 시작에 부른다. OnRegister·OnAwake가 실패하거나 Tick 설정이 잘못되면 그 오류를 반환하고
    // Component를 정리한다. 파괴 대기 Actor는 Destroyed다.
    //
    // Component의 Outer는 actor이고 이름은 `<타입 도구 이름>_<n>`이다(Docs/Design/Prefab 10.7절 —
    // n은 그 Actor·타입의 다음 번호에서 시작해 비어 있는 첫 수이고 번호는 올라가기만 한다(UE처럼
    // 회수된 같은 타입 Component의 번호를 되쓰지 않고, 실패한 AddComponent도 번호 하나를 쓴다).
    // 파괴 요청한 Component의 이름은 회수 전까지 점유, Sparks 타입 `A.B`는 마지막 조각, 64 byte를
    // 넘지 않게 타입 이름을 자른다). 생성 출처는 Default이고(선언 subobject와 구분), 게임 hook을
    // 부르는 World에서 hook·Tick 안이거나 Playing·EndingPlay면 Runtime이다(레벨·원형 저장에서
    // 빠진다 — Docs/Design/Prefab 14.4절, SpawnActorDeferred의 Actor도 같다).
    //
    // 사용 예:
    //   auto light = world.AddComponent<PointLightComponent>(actor);   // "PointLightComponent_0"
    template <class T>
    Result<ObjectHandle> AddComponent(ObjectHandle actor) noexcept {
        static_assert(IsBaseOfV<Component, T>);
        return AddComponent(actor, ObjectTypeIdOf<T>());
    }

    Result<ObjectHandle> AddComponent(ObjectHandle actor, TypeId type) noexcept;

    // 이름과 공개 전 채우기를 정해 추가한다(Docs/Design/Prefab 16.43.9절 MR7). 나머지는 위와 같다.
    // 이름은 공개 뒤 바꿀 수 없으므로 도구가 정한 이름은 여기서 준다. 오류: 위의 오류, 쓰이는 이름
    // AlreadyExists, 이름으로 쓸 수 없는 글 InvalidArgument, options.prepare의 오류.
    //
    // 사용 예:
    //   ComponentCreateOptions options;
    //   options.name = "Generated_0";
    //   auto light = world.AddComponent(actor, ObjectTypeIdOf<PointLightComponent>(), options);
    Result<ObjectHandle> AddComponent(ObjectHandle actor, TypeId type,
                                      const ComponentCreateOptions& options) noexcept;

    // actor에 T를 추가하되 진행(등록·OnAwake·OnEnable)을 FinishAddingComponent로 미룬다
    // (Docs/Design/EngineRuntime 17.10절 — UE NewObject → 값 설정 → RegisterComponent). 생성·이름·
    // 출처·타입 규칙·장부 넣기와 오류는 AddComponent와 같고, 돌려준 Component는
    // Constructed다(hook을 하나도 부르지 않았다). 같은 호출 흐름 안에서 FinishAddingComponent로
    // 끝내거나 DestroyComponent로 없앤다(끝내지 않으면 등록되지 않은 Component로 남는다).
    //
    // 사용 예(등록이 읽는 값을 먼저 넣고, 넣기가 실패하면 없앤다):
    //   auto added = world.AddComponentDeferred<TerrainCollisionComponent>(proxy);
    //   if (added) {
    //       auto placed = world.With<TerrainCollisionComponent>(added.Value(), [&](auto& c)
    //       noexcept {
    //           c.sectionBase = base;
    //           return c.SetRelativeLocation(location);
    //       });
    //       if (!placed) {
    //           (void)world.DestroyComponent(added.Value());
    //       } else if (auto finished = world.FinishAddingComponent(added.Value()); !finished) {
    //           // 진행 실패 — Component는 이미 정리 대기다.
    //       }
    //   }
    template <class T>
    Result<ObjectHandle> AddComponentDeferred(ObjectHandle actor) noexcept {
        static_assert(IsBaseOfV<Component, T>);
        return AddComponentDeferred(actor, ObjectTypeIdOf<T>());
    }

    Result<ObjectHandle> AddComponentDeferred(ObjectHandle actor, TypeId type) noexcept;

    // AddComponentDeferred로 만든 Component의 진행을 끝낸다: 소유 Actor가 깨어 있으면 지금
    // 등록·OnAwake·OnEnable(OnStart는 Actor 시작 또는 다음 프레임 시작)이고, 소유 Actor가 아직
    // Constructed면 그 FinishSpawning이 맡는다(성공 — 그때까지는 다시 불러도 성공이다). 편집
    // World는 등록까지만 한다(AddComponent와 같다). 진행이 실패하면 AddComponent처럼 Component를
    // 정리 대기로 두고 그 오류다. 오류: 종료 중이면 ShuttingDown(초기화 전이면 InvalidArgument),
    // 장부 밖이면 StaleHandle, 소유 Actor가 파괴 대기면 Destroyed, 이미 끝냈거나(등록됨)
    // Component가 파괴 대기면 InvalidArgument.
    Result<void> FinishAddingComponent(ObjectHandle component) noexcept;

    // actor에 더할 Component의 이름을 짓는다: AddComponent와 같은 `<타입 도구 이름>_<n>`이고 번호도
    // 이어 쓴다. actor 아래에 있는 이름과 used에 든 이름은 건너뛴다(ASCII 대소문자 무시). 그래프로
    // Component 여럿을 만들 때 앞에서 지은 이름을 used로 준다(Docs/Design/RocksStrata/
    // 62-ComponentDuplicate.ko.md 62.3절). 게임 스레드 전용이다.
    //
    // 사용 예:
    //   String name(allocator);
    //   auto made = world.MakeComponentName(actor, type, names.View(), name); //
    //   "HealthComponent_2"
    //
    // 오류: 모르는 actor StaleHandle, 등록되지 않은 type NotFound, 할당 실패 OutOfMemory.
    Result<void> MakeComponentName(ObjectHandle actor, TypeId type, Span<const String> used,
                                   String& out) noexcept;

    // 바깥 생성 허가(BeginExternalCreation)의 문맥으로 만들어 공개한 Component들을 actor의 목록
    // 끝에 차례로 넣는다(Docs/Design/RocksStrata/62-ComponentDuplicate.ko.md 62.3절 — 복제). 편집
    // World 전용이다. 넣은 것은 AddComponentDeferred가 돌려준 것과 같은 상태다: hook을 부르지
    // 않았고 하나씩 FinishAddingComponent로 끝낸다. 저장된 부착 부모와 socket은 비우므로 부르는
    // 쪽이 붙인다. 값은 이미 읽은 것으로 본다(클래스 Tick 기본값을 다시 쓰지 않고, 외부 instance의
    // 생성 초기화를 부르지 않는다). 타입 규칙은 모두 넣은 뒤 본다.
    //
    // components의 Outer는 actor이고 어느 World에도 들지 않은 것이어야 한다. 늘 소비한다: 오류면
    // 모두 파괴 요청하고 actor는 그대로다.
    //
    // 사용 예:
    //   ...  // stage.CreateObjects(transaction, actor) → ApplyFields → PrepareComponentCluster →
    //   Commit if (auto adopted = world.AdoptComponents(actor, held.View()); adopted) {
    //       (void)world.FinishAddingComponent(made);
    //   }
    //
    // 오류: 초기화 전 InvalidArgument·종료 이후 ShuttingDown, 편집 World가 아님·기록하는 에디터
    // 버튼 안 Unsupported, hook 안 Busy, 모르는 actor StaleHandle·파괴 대기 Destroyed, 빈
    // 목록·null·겹침· 다른 Outer·이미 World에 든 것 InvalidArgument, Component가 아님 TypeMismatch,
    // 타입 규칙 위반(그 오류), 할당 실패 OutOfMemory.
    Result<void> AdoptComponents(ObjectHandle actor, Span<RootRef<Object>> components) noexcept;

    // 열린 생성 문맥의 components를 actor가 든 Level 클러스터에 가입시킨다(Commit 전). Component만
    // 준다. 그 아래 하위 객체는 가입하지 않는다(PrepareActorCluster와 같은 까닭). null은 건너뛴다.
    // actor가 가입하지 않았으면 아무것도 하지 않는다.
    //
    // 사용 예:
    //   if (auto joined = world.PrepareComponentCluster(transaction, actor, made.View()); !joined)
    //   {
    //       return joined;
    //   }
    //
    // 오류: 모르는 actor StaleHandle, ConstructionContext::JoinCluster의 오류.
    Result<void> PrepareComponentCluster(ConstructionContext& transaction, ObjectHandle actor,
                                         Span<const ObjectHandle> components) const noexcept;

    // 아직 진행하지 않은 component를, 소유 Actor의 FinishSpawning이 함께 끝내지 않게 한다.
    // FinishAddingComponent를 부르면 풀린다. 복제 계층이 붙을 곳을 기다리는 component에 쓴다. 푸는
    // 것을 잊으면 등록하지 않은 채 남는다. 오류: 이 World에 없는 handle이면 StaleHandle, 이미
    // 등록했으면 InvalidArgument, 파괴 대기면 Destroyed.
    Result<void> HoldComponentStart(ObjectHandle component) noexcept;

    // Component 파괴를 요청한다. 이미 요청됐으면 성공이다. 이 World의 Component가 아니면
    // StaleHandle, 이 World registry에 있지만 World 장부 밖(AddComponent 밖에서 만든) 객체면
    // InvalidArgument다.
    Result<void> DestroyComponent(ObjectHandle component) noexcept;

    // 되살릴 수 있게 Component 파괴를 요청한다(DestroyActor(actor, hold)와 같은 규칙 —
    // CollectSubtree(component) 등록, 정리 뒤 이름 놓기). 오류: hold가 비어 있지 않거나 이미 파괴
    // 대기(소유 Actor의 파괴 포함)면 InvalidArgument, 이 World의 Component가 아니면 StaleHandle,
    // 장부 밖 객체면 InvalidArgument, 등록 오류는 그 오류.
    Result<void> DestroyComponent(ObjectHandle component, ObjectSlotHold& hold) noexcept;

    // 삭제한 Component를 같은 이름·handle로 되살린다(RestoreActor와 같은 규칙 — 17.7절). snapshot은
    // CollectSubtree(component) graph이고 노드 1의 Outer가 actor다. Actor Component 목록의
    // position에 넣고(범위 밖이면 끝 + Warning) AddComponent의 등록 경로(타입 규칙·클러스터·등록·
    // 시스템 상태)를 탄다. 저장된 부착 부모가 이 World 장부의 파괴 대기 아닌 SceneComponent이고
    // Mobility 규칙에 맞으면 다시 붙이고, 아니면 Warning(DiagRestoreParentDropped)과 함께 비운다.
    // onLoaded가 있으면 로드·타입 규칙 검사 뒤 장부에 넣기 전(등록 전)에 한 번 부른다(17.5절 개정
    // 22).
    //
    // 오류: 편집 World가 아니면 Unsupported, 모르는 Actor StaleHandle, 파괴 대기 Actor Destroyed,
    // 로드 오류(이름 점유 AlreadyExists 등), 되살린 Component가 hold에 없거나 노드 1이 Component가
    // 아니거나 Outer가 actor가 아니거나 부모 사슬이 SceneComponent::MaxHierarchyDepth를 넘으면
    // InvalidArgument, 타입 규칙 오류. 그때 World는 그대로이고 로드한 노드는 파괴 요청된다(회수 뒤
    // 다시 시도). 등록 뒤 단계(AdvanceComponent — 등록 hook·시스템 상태)의 실패는 AddComponent와
    // 같이 그 오류를 돌려주고 Component는 World에 남는다(원인은 로그에 있다).
    Result<ObjectHandle> RestoreComponent(ObjectHandle actor, Span<const uint8> snapshot,
                                          Span<const ObjectHandle> imports,
                                          const ObjectSlotHold& hold, uint32 position,
                                          WorldRestoreLoaded onLoaded = {}) noexcept;

    Result<ComponentState> GetComponentState(ObjectHandle component) noexcept;

    // 생성을 마치지 못해(FinishSpawning의 실패) 정리를 기다리는 Actor인지다. 게임이 없앤 것은
    // 거짓이다. 정리가 끝났거나 이 World에 없는 handle도 거짓이다.
    bool DidActorFail(ObjectHandle actor) const noexcept;

    // 등록이나 OnAwake에 실패해 정리를 기다리는 Component인지다. 게임이 없앤 것은 거짓이다. 정리가
    // 끝났거나 이 World에 없는 handle도 거짓이다.
    bool DidComponentFail(ObjectHandle component) const noexcept;

    // actor가 가진 Component 중 T(또는 파생)인 첫 번째다. 없으면 null handle이다. null 원소는
    // 건너뛴다.
    template <class T>
    ObjectHandle FindComponent(ObjectHandle actor) noexcept {
        static_assert(IsBaseOfV<Component, T>);
        ObjectAccessScope scope(Access());
        for (usize index = 0;; ++index) {
            const ComponentSlot slot = ComponentSlotAt(actor, index);
            if (index >= slot.count) {
                return {};
            }

            if (!slot.component.IsNull() && objects_.Resolve<T>(Access(), slot.component).IsOk()) {
                return slot.component;
            }
        }
    }

    // 형식을 실행 중에 아는 위의 것이다(UE AActor::FindComponentByClass·FindComponentByInterface):
    // actor의 Component 중 type(또는 파생)이거나, type이 interface면 그것을 구현하는 첫 번째다.
    // 파괴 대기 Component는 뺀다. 없거나 이 World의 Actor가 아니면 null이다.
    //
    // 사용 예:
    //   const ObjectHandle found = world.FindComponent(actor, descs[index].type);
    ObjectHandle FindComponent(ObjectHandle actor, TypeId type) noexcept;

    // --- 태그 찾기(Docs/Design/EngineRuntime 31.5절) ---

    // tag를 가진 Actor를 out에 담는다(UE UGameplayStatics::GetAllActorsWithTag — 선형). out을 먼저
    // 비운다. 순서는 정하지 않는다. 파괴 대기 Actor는 뺀다. None이면 빈 채 성공이다. 할당 실패는
    // OutOfMemory이고 out은 빈다. 게임 스레드 전용이다.
    //
    // 사용 예:
    //   Array<ObjectHandle> enemies(allocator);
    //   (void)world.FindActorsWithTag(enemyTag, enemies);
    Result<void> FindActorsWithTag(rocks::Name tag, Array<ObjectHandle>& out) noexcept;

    // actor의 Component 중 type(또는 파생 — null이면 모두)이고 tag를 가진 것을 components 순서로
    // 담는다(UE AActor::GetComponentsByTag). 파괴 대기 Component는 뺀다. None이면 빈 채 성공이다.
    // 오류: 이 World의 Actor가 아니면 StaleHandle, 할당 실패 OutOfMemory(out은 빈다).
    Result<void> FindComponentsByTag(ObjectHandle actor, TypeId type, rocks::Name tag,
                                     Array<ObjectHandle>& out) noexcept;

    // 위의 첫째다(UE AActor::FindComponentByTag). 없거나 이 World의 Actor가 아니면 null이다.
    ObjectHandle FindComponentByTag(ObjectHandle actor, TypeId type, rocks::Name tag) noexcept;

    // actor의 Component 수와 handle(추가 순서)이다. out이 작으면 앞부분만 채우고 전체 수를
    // 반환한다.
    Result<uint32> GetComponents(ObjectHandle actor, Span<ObjectHandle> out) noexcept;

    // --- 객체 접근 ---

    // handle 객체를 T&로 빌려 function을 호출하고 결과를 돌려준다. function이 void면 Result<void>,
    // Result<X>면 그대로, X면 Result<X>를 반환한다. 대상이 없거나 타입이 다르면 그 오류다.
    // 호출 동안 이 World의 ObjectAccessScope를 세우므로 다른 Registry 문맥(엔진 hook 등) 안에서
    // 불러도 된다. 결과로 포인터·참조·Span을 돌려줄 수 없다(Borrow가 끝나면 무효이기 때문이다).
    //
    // 사용 예:
    //   auto moved = world.With<SceneComponent>(node, [](SceneComponent& scene) noexcept {
    //       return scene.SetRelativeLocation(Vec3d(0.0, 0.0, 100.0)); // 위로 100 cm, Result<void>
    //   });
    //   auto location = world.With<SceneComponent>(
    //       node, [](SceneComponent& scene) noexcept { return scene.WorldLocation(); });
    template <class T, class Function>
    auto With(ObjectHandle handle, Function&& function) noexcept {
        using Returned = decltype(function(DeclVal<T&>()));
        static_assert(
            !IsPointerV<Returned> && !IsReferenceV<Returned> && !detail::IsSpanV<Returned>,
            "World::With must not return pointers, references, or Spans into the borrowed "
            "object; copy the values out instead");
        using Output = typename detail::WithResult<Returned>::Type;
        ObjectAccessScope scope(Access());
        T* object = nullptr;
        const auto borrowed = objects_.Resolve(Access(), handle, object);
        if (!borrowed) {
            return Output::Failure(borrowed.Error());
        }

        if constexpr (IsSameV<Returned, void>) {
            function(*object);
            return Output::Success();
        } else if constexpr (detail::IsResultV<Returned>) {
            return function(*object);
        } else {
            return Output::Success(function(*object));
        }
    }

    // T(또는 파생) 객체의 Borrow다. 가능하면 With를 쓴다. 받은 Borrow는 Tick·Shutdown 전에
    // 반환하고, Get은 이 World의 문맥에서(또는 scope 없이) 호출한다.
    template <class T>
    Result<Borrow<T>> Resolve(ObjectHandle handle) noexcept {
        return objects_.Resolve<T>(Access(), handle);
    }

    // 이 World의 Registry다. 조회·진단용이며 Actor·Component·Level을 직접 파괴하지 않는다.
    ObjectRegistry& Objects() noexcept {
        return objects_;
    }

    ObjectAccessContext Access() const noexcept {
        return objects_.OwnerAccess();
    }

    // --- 시간·Tick·진단 ---

    GameClock& Clock() noexcept {
        return clock_;
    }

    const GameClock& Clock() const noexcept {
        return clock_;
    }

    // 게임 시간 배율을 정한다(UE AWorldSettings::SetTimeDilation — Docs/Design/WorldSettings
    // 3.4.5절). 유효 WorldSettings의 [minGlobalTimeDilation, maxGlobalTimeDilation]로 자르고(UE 5.8
    // FMath::Clamp = Max(Min(x, max), min) — min > max면 늘 min) GameClock::MaxTimeScale 이하로
    // 자른 값을 다음 프레임부터 쓴다. 범위는 World가 맡은 값이다(UE는 부를 때 읽는다): 이번
    // 프레임에 쓴 범위는 다시 읽은 뒤(다음 Tick 시작 또는 RefreshWorldSettingsValues)부터 쓴다.
    // 게임 코드는 이 함수를 쓰고, Clock().SetTimeScale은 범위를 보지 않는 낮은 층이다(엔진·시험).
    // 유효 설정이 나중에 바뀌어도 지금 배율을 다시 자르지 않는다.
    //
    // 사용 예:
    //   auto applied = world.SetTimeDilation(0.25);   // 슬로 모션 — 실제 적용 배율을 돌려준다
    //
    // 오류: dilation이 NaN이면 InvalidArgument이고 배율은 그대로다.
    Result<double> SetTimeDilation(double dilation) noexcept;

    // World 게임 pause다. 게임 코드·스크립트가 쓴다. pause 중에는 tickWhenPaused 등록만 unscaled
    // delta로 실행한다. 디버그 단일 스텝 프레임(Clock().RequestSingleStep())은 예외로 pause가 아닌
    // 것처럼 실행한다. 디버그 pause와는 별도 상태다(GameClock::SetPaused, 엔진 런타임 5.1절).
    void SetPaused(bool paused) noexcept {
        clock_.SetPaused(paused);
    }

    // World 디버그 pause다. 에디터 Tryout의 Pause·Resume과 디버거만 쓴다. 게임 pause를 바꾸지
    // 않으므로 게임이 스스로 건 pause는 Resume 뒤에도 남는다(GameClock::SetDebugPaused).
    void SetDebugPaused(bool paused) noexcept {
        clock_.SetDebugPaused(paused);
    }

    // 실제로 멈췄는가다(게임 pause 또는 디버그 pause).
    bool IsPaused() const noexcept {
        return clock_.IsPaused();
    }

    // 게임 pause만 본다(UE UGameplayStatics::IsGamePaused의 대응은 IsPaused다).
    bool IsGamePaused() const noexcept {
        return clock_.IsGamePaused();
    }

    // 디버그 pause만 본다.
    bool IsDebugPaused() const noexcept {
        return clock_.IsDebugPaused();
    }

    // 마지막(Tick 안이면 지금) 프레임을 pause로 실행하는가다: IsPaused이고 그 프레임이 디버그
    // 단일 스텝이 아니다. Tick 프레임·외부 수명 hook·Subsystem Tick이 같은 판정을 쓴다(단일 스텝
    // 프레임은 pause가 아닌 것처럼 실행 — UE frame step tick 동안 IsPaused가 거짓인 것과 같다).
    bool IsFramePaused() const noexcept {
        return clock_.IsPaused() && !lastStep_.singleStep;
    }

    TickScheduler& Ticks() noexcept {
        return ticks_;
    }

    // 마지막 Tick의 스텝 계획이다.
    const StepPlan& LastStep() const noexcept {
        return lastStep_;
    }

    // 마지막으로 그린 프레임에서 이 World를 본 카메라들의 world 위치(cm)다(UE UWorld::
    // ViewLocationsRenderedLastFrame — Docs/Design/EngineRuntime 43.12절 ERD235). 카메라 둘레에
    // 만들고 버리는 시스템(지형의 grass)이 게임 화면과 에디터 viewport를 같은 길로 본다. 아직
    // 그리지 않았으면 비어 있고, 그리기를 멈추면 마지막 값이 남는다. 다음 SetViewLocations까지
    // 유효하다.
    //
    // 사용 예:
    //   for (const Vec3d& view : world.ViewLocations()) {
    //       nearest = math::Min(nearest, (view - center).Length());
    //   }
    Span<const Vec3d> ViewLocations() const noexcept {
        return viewLocations_.View();
    }

    // 렌더 연결이 프레임을 만들 때 부른다(시험은 직접 부른다). 장면을 비추는 view만 넘긴다(반사
    // capture와 썸네일은 빼고). 유한하지 않은 위치는 뺀다. 할당 실패는 OutOfMemory이고 비워진다.
    Result<void> SetViewLocations(Span<const Vec3d> locations) noexcept;

    WorldStats Stats() const noexcept;

    WorldKind Kind() const noexcept {
        return kind_;
    }

    // 게임 진행을 끝낸다(17.6절 ERD17): 모든 Actor를 reason으로 정리(즉시) → WorldSubsystem
    // OnWorldEndPlay(역순) → 바깥 조회 창 닫기 → Initialized로 돌아간다. Playing이 아니면 아무것도
    // 하지 않고 성공이다(두 번째 호출 포함). Tick·hook 안이면 Busy다. Shutdown은 Playing이면
    // EndPlay(Quit)를 먼저 부른다.
    Result<void> EndPlay(EndPlayReason reason) noexcept;

    // BeginPlay의 시작을 위임한다(BeginPlay 전에만 — Created·Initialized가 아니면 InvalidArgument).
    // null이면 위임을 없앤다(BeginPlay가 바로 DispatchBeginPlay — Director 없는 World, 21.4절).
    Result<void> SetBeginPlayDispatcher(BeginPlayDispatcher* dispatcher) noexcept;

    // 상태를 Playing으로 바꾸고 BeginPlay 전에 Spawn한 Actor를 시작한다. dispatcher의 StartPlay
    // 안에서 한 번만 부른다(밖·두 번째는 WrongContext). StartPlay가 부르지 않으면 BeginPlay가
    // NotReady다.
    Result<void> DispatchBeginPlay() noexcept;

    // 바깥 계층 Subsystem을 키로 찾는다. 조회 창은 게임 진행이 끝날 때(Shutdown 시작) 닫히므로
    // PreDeinitialize·Deinitialize 안에서는 nullptr이다(바깥 Subsystem이 먼저 정리될 수 있다
    // — 16.3절).
    void* FindOuterSubsystem(SubsystemKey key) const noexcept {
        return outerOpen_ && outer_.find != nullptr ? outer_.find(outer_.context, key) : nullptr;
    }

    // 이 World Subsystem 묶음이 마지막 초기화에서 생략한 것이다(진단용).
    Span<const SkippedSubsystem> SkippedSubsystems() const noexcept {
        return subsystems_.Skipped();
    }

    template <class T>
    T* GetSubsystem() const noexcept {
        return subsystems_.template Get<T>();
    }

private:
    // CVar 범위를 파괴한다(Initialize 실패 되돌리기·Shutdown — 범위가 없으면 아무것도 하지 않는다).
    void ReleaseCVarScope() noexcept;

    friend class Actor;
    friend class WorldCreationPermit;
    friend class MovementEventHold;
    friend class Component;
    friend class SceneComponent;
    friend class PrimitiveComponent;
    friend class ChildActorComponent;

    // 이동의 알림을 쥐고 있으면 component의 overlap을 끝에 견주게 적고 참을 준다.
    bool HoldOverlaps(ObjectHandle component) noexcept;

    // Actor 하나에서 한 타입의 AddComponent 이름 다음 번호다(componentNameCounters_).
    struct ComponentNameCounter {
        TypeId type;
        uint64 next = 0;
    };

    // World가 관리하는 Actor 수명 기록이다. Actor 저장소는 Level이, Component는 Actor가 소유한다.
    struct ActorRecord {
        explicit ActorRecord(Allocator& allocator) noexcept : components(allocator) {
        }

        ObjectHandle handle;
        ObjectHandle level;
        // AddComponent로 붙인 Component handle이다(Actor의 components_와 같은 순서). Actor가 World
        // API 밖에서 파괴되어 Borrow로 목록을 읽을 수 없어도 Component를 빠짐없이 정리하려고 따로
        // 둔다(Docs/Design/GarbageCollectionScale.ko.md 13.3절 — 고아 소속 방지).
        Array<ObjectHandle> components;
        ActorState state = ActorState::Constructed;
        // 정리 이유다(파괴 대기로 바꿀 때 정한다 — 17.2절).
        EndPlayReason endReason = EndPlayReason::Destroyed;
        // OnFrameworkPreAwake가 성공했다(OnFrameworkEndPlay를 받는다 — OnAwake가 실패해도).
        bool frameworkAwake = false;
        // OnFrameworkComponentsRegistered를 받았다(정리에서 OnFrameworkComponentsUnregistering을
        // 받는다 — 17.8절).
        bool componentsRegistered = false;
        // Spawn 인자의 Transform이다(FinishSpawning이 root에 쓴다).
        bool hasSpawnTransform = false;
        bool spawnReplacesRoot = false;
        // Spawn 인자의 값이다(SettleSpawnedActor). 편입과 재생성은 자리를 지키므로 처음 값
        // 그대로다.
        SpawnCollisionMethod spawnCollision = SpawnCollisionMethod::AlwaysSpawn;
        Transform spawnTransform;
        // Spawn 순번이다(GetSpawnOrder — spawnedTotal_로 매긴다).
        uint64 spawnOrder = 0;
        // 게임 중 Spawn 순번이다(실행마다 다른 Entity ID를 받은 Actor만, 아니면 0 — RandomSeedOf).
        // respawned면 저장에서 되살린 순번이다.
        uint64 runtimeSpawn = 0;
        bool respawned = false;
        // 저장하지 않는 Actor다(SpawnParams::transient — IsTransientActor).
        bool transient = false;
        // World 안 Entity ID다(entityIndex_의 key — 레벨 인스턴스면 결합 값, WorldEditing 2.3절).
        Guid entityId;
        // 마지막 SetLifeSpan의 번호다(0이면 없음 — 힙의 오래된 항목은 번호가 달라 무시한다).
        uint64 lifeSpanSequence = 0;
        // Actor 필드 사본이다(SyncActorFlags — 질의·overlap 경로와 통계가 Actor를 빌리지 않게).
        // initialLifeSpan은 시작할 때 건다(0 이하면 없음).
        double initialLifeSpan = 0.0;
        bool hidden = false;
        bool collisionEnabled = true;
#if ROCKS_WITH_EDITOR_DATA
        bool temporarilyHiddenInEditor = false;
        // SpawnParams::editorPreview다.
        bool editorPreview = false;
#endif
        // Level 클러스터의 소속이다(Component도 같은 클러스터에 넣는다).
        bool clustered = false;
        bool awake = false;
        // 편집 World 모드로 등록만 했다(OnRegister·시스템 상태까지 — 게임 hook 없음, LevelPackage
        // 6.6절 LP-W9). 나중에 붙인 Component도 등록까지 진행한다.
        bool registeredOnly = false;
        bool enabledApplied = false;
        // FinishSpawning 진행 중(재진입 방지)과 활성 전환 중(재진입 hook의 중간 상태 노출
        // 방지)이다.
        bool finishing = false;
        // 생성을 마치지 못했다(FailActor).
        bool failed = false;
        // 함께 만들던 다른 Actor가 실패해 되돌린다. 게임이 없앤 것이 아니다.
        bool rolledBack = false;
        bool transitioning = false;
        // 꺼진 채 시작 큐에서 빠졌다(활성화가 다시 넣는다).
        bool startDeferred = false;
        // 시작 함수를 부르기 시작했다(WaitsForStartHook).
        bool startHookBegun = false;
        // Actor 관찰자에 Starting을 알렸다(관찰자가 없어도 세운다 — 정리가 Ending을 알리며 내린다).
        bool startAnnounced = false;
        // 정리 끝에 부분 트리의 이름을 Discard로 놓는다(DestroyActor(actor, hold)).
        bool discardOnDestroy = false;
        // 이 Actor를 자식으로 만든 ChildActorComponent다. 없으면 null이다. 정리가 끝날 때까지
        // 남는다.
        ObjectHandle parentComponent;
        // entityId를 부모의 ID에서 구했다. 저장 상태 접점에 알린다(47.14절).
        bool derivedChild = false;
        // 그 컴포넌트가 몇 번째로 만든 자식인지다. 자식마다 난수가 달라진다(RandomSeedOf).
        uint32 childNumber = 0;
        // 서버가 만든 자식이다(SpawnReceivedChildActor). 부모와 함께 없애지 않는다.
        bool receivedChild = false;
        // 자식 Actor를 만든 적이 있다. 거짓이면 컴포넌트를 훑지 않는다.
        bool hasChildActors = false;
        // 지연 변경 큐(모으는 쪽)에 있는 종류 비트다(ChangeQueuedBit — 큐를 바꿀 때 지운다).
        uint8 changeQueued = 0;
        // Level 배열에서의 위치다(파괴가 끝 원소와 바꿔 O(1)로 뗀다 — 게임 World의 Level 배열
        // 순서는 정하지 않는다). spawnedList면 spawnedActors_, 아니면 actors_의 자리다.
        uint32 levelPosition = 0;
        // Level의 spawnedActors_ 소속이다(AdoptActors Spawned — Docs/Design/Prefab 12.2절).
        bool spawnedList = false;
        // 레벨이 준 Actor다(레벨 본문이나 배치 prefab). 게임이 지우면 저장 상태 접점에 알린다.
        bool fromLevel = false;
        // 그 Level의 명단에 있다(PlacedNetActors).
        bool netPlaced = false;
        // 명단에서의 자리다. netPlaced일 때만 뜻이 있다(PlacedEntryOf).
        uint32 rosterIndex = 0;
        // Starting 전부터 관찰자에게 알린다. Placed를 보낼 때나 명단이 있는 Level의 Actor에 복제를
        // 켤 때 세우고 Ending이 내린다.
        bool placementAnnounced = false;
        // 클라이언트에서 없앴다(StopReplication(false)를 부른 레벨의 Actor).
        bool goneOnClients = false;
        // 게임이 복제를 끝냈다(Actor::StopReplication).
        bool netStopped = false;
        // 복제 계층이 복제를 포기했다(MarkActorReplicationRefused).
        bool netRefused = false;
        // 받은 Actor의 복제를 바꾸려 해서 경고했다. Actor마다 한 번이다.
        bool netChangeWarned = false;
        // 함께 복제할 객체다(ReplicatedSubobjects). 처음 더할 때 만든다.
        UniquePtr<Array<ObjectHandle>> netSubobjects;
        // 복제 클래스다(IsReplicatedClass).
        bool netClass = false;
        // Actor나 그 Component에 복제 클래스가 있다. Component 하나를 뺄 때만 다시 센다. Actor를
        // 정리하는 동안에는 그대로라 정리 hook이 같은 답을 받는다.
        bool netBundle = false;
        // 서버에서 복제로 받았다(MarkActorReceived).
        bool netReceived = false;
        // 받은 뒤 서버가 놓았다(ReleaseReceivedActor).
        bool netReleased = false;
        // 배치를 적는 범위다.
        ActorTransformTracking transformTracking = ActorTransformTracking::None;
        // movedActors_에 있으면 그 자리다. 거기에 있는 것이 이 Actor의 것일 때만 맞다.
        uint32 movedAt = 0;
        // 넣을 메모리가 없어 여기에 적었다. 꺼낼 때까지 여기에만 더한다.
        bool isMoveKept = false;
        MovedActor keptMove;
        // 서버가 위치를 정한다(SetActorMovedByServer).
        bool movedByServer = false;
        // 루트가 바뀌어 꺼내기를 기다린다(TakeRerootedActors).
        bool rerooted = false;
        // 부분인 동안 살려 두는 객체다(NewNetObject). 처음 쓸 때 만든다.
        UniquePtr<Array<RootRef<Object>>> netHeld;
        // 배치 번호를 prefab의 원형에서 받았다(ActorAdoptOptions::prefabParts).
        bool prefabIndices = false;
        // 출처와 원형의 부분이다. 적지 않았으면 null이다.
        UniquePtr<detail::PrefabActorRecord> prefab;
        // 외부 장부 칸이다(BindActorLedger — 0이면 없음).
        uint32 ledgerEntry = 0;
        // 외부 장부 둘째 칸이다(ActorAdoptGroup::ledgerInstance — 0이면 없음).
        uint32 ledgerInstance = 0;
        // RetagActorLedgers가 검사 중 중복을 보려고 잠시 세우는 마커다(할당 없이 중복을 찾는다 —
        // 함수가 끝나면 늘 내려가 있다).
        bool retagMark = false;
        // 외부 instance 수명 통로 마커다(ScriptRuntime 11장 14절 EI3b1a — Component 멤버와 같은
        // 뜻): 통로 Awake Done, 통로 Enable Done, Start Pending의 Tick 보류, 값을 decode한
        // 편입·복원 레코드(Awake의 fresh 거짓), 생성 중 Enable이 Faulted(ActivateActor가 Spawn
        // 실패로 정리).
        bool externalAwake = false;
        bool externalEnabled = false;
        bool startHeld = false;
        bool decoded = false;
        bool spawnFaulted = false;
        // 타입이 선언한 통로 hook 비트의 사본이다(Awake 때 — Tick 실행이 타입을 다시 읽지 않게).
        uint16 externalHooks = 0;
        // 통로 Tick 계열을 멈췄다(StopExternalTicks — 저장하지 않는다).
        bool externalTicksStopped = false;
        // 레벨 스크립트 파괴 거부를 이미 알렸다(instance마다 Warning 한 번 — LevelScript 11.4절).
        bool destroyRejectReported = false;
        TickHandle ticks[detail::TickHookCount];
    };

    // component 앵커다(없으면 null — SceneComponent 월드 행렬 계산이 anchored_일 때 부른다).
    const Transform* FindComponentAnchor(ObjectHandle component) const noexcept;
    // component 앵커 frame이다(없으면 null — 항등).
    const ComponentAnchorFrame* FindComponentAnchorFrame(ObjectHandle component) const noexcept;
    // 앵커 항목과 frame 항목을 지운다(할당하지 않는다).
    void EraseComponentAnchor(uint32 slot) noexcept;
    // 앵커 대상의 레코드 검사다(레코드 없음 InvalidArgument, 파괴 대기 Destroyed).
    Result<void> CheckComponentAnchorRecord(ObjectHandle component) const noexcept;
    // 앵커를 둘 수 있는 대상인지다 — 레코드 검사에 SceneComponent·Mobility(이동과 같은 검사)를
    // 더한다(SceneComponent 아님 InvalidArgument).
    Result<void> CheckComponentAnchorTarget(ObjectHandle component) noexcept;

    // World가 만든 Component의 레코드다(componentRecords_). Component 객체가 World API 밖에서
    // 파괴되면 객체를 읽을 수 없으므로 정리에 필요한 것을 World 쪽에 둔다.
    struct ComponentRecord {
        ObjectHandle component;
        ObjectHandle actor;
        // ChildActorComponent가 만든 Actor다. 파괴를 요청하면 비운다.
        ObjectHandle childActor;
        // 지금까지 만든 자식의 수다(ActorRecord::childNumber).
        uint32 childActorsMade = 0;
        // 복제 클래스다(IsReplicatedClass).
        bool netClass = false;
        // Component의 ticks_ 사본이다(등록 때 맞춘다). 이미 해제된 handle이 남아도 해제는 세대로
        // 거부되므로 안전하다.
        TickHandle ticks[detail::TickHookCount];
        // 보조 Tick 항목 등록이다(15.6절 — Component 객체가 아니라 여기에만 둔다).
        TickHandle functions[ComponentTickFunctionCount];
        // OnRegisterTickFunctions를 불렀다(시작 처리의 주 Tick 등록이 두 길로 올 수 있어 한 번만).
        bool tickFunctionsOffered = false;
        // 우회 파괴 정리가 파괴 큐에 넣었다(Tick 실행과 복구가 같은 Component를 두 번 넣지 않게).
        bool bypassQueued = false;
        // 정리 끝에 부분 트리의 이름을 Discard로 놓는다(DestroyComponent(component, hold)).
        bool discardOnDestroy = false;
        // 지연 변경 큐(모으는 쪽)에 있는 종류 비트다(ActorRecord와 같다).
        uint8 changeQueued = 0;
        // 자기 파괴 요청이 적용됐다(MarkComponentDestroy — IsPendingDestroy가 객체를 빌리지 않고
        // 본다. 소유 Actor의 파괴는 Actor 레코드로 본다).
        bool pendingDestroy = false;
        // 등록이나 OnAwake에 실패했다(FailComponent).
        bool failed = false;
        // 소유 Actor와 함께 끝내지 않는다(HoldComponentStart).
        bool startHeld = false;
        // 시작 함수를 부르기 시작했다(WaitsForStartHook).
        bool startHookBegun = false;
        // 저장된 component 가운데 몇 번째인지다(GetPlacedIndex). 0이면 없다.
        uint16 placedIndex = 0;
        // GetPlacedLayout이다.
        uint32 placedLayout = 0;
        // 서버에서 받는다(SetComponentReceived).
        bool netReceived = false;
        // 적는 범위와, ActorRecord의 것과 같은 셋이다.
        ComponentTransformTracking transformTracking = ComponentTransformTracking::None;
        uint32 movedAt = 0;
        bool isMoveKept = false;
        bool keptTeleported = false;
        bool keptRelinked = false;
    };

    // 레벨에 놓인 Actor의 명단이다(PlacedNetActors).
    struct LevelNetRoster {
        explicit LevelNetRoster(Allocator& allocator) noexcept
            : actors(allocator), parts(allocator), dormant(allocator), dormantParts(allocator),
              removed(allocator) {
        }

        Array<PlacedNetActor> actors;
        Array<PlacedNetPart> parts;
        // 복제를 끈 채 놓인 것 가운데 구성을 적어 둘 것이다(FindSavedNetActor). 늘어놓는 때는
        // actors와 같다. Actor의 handle은 고치지 않으므로 ID로만 찾는다.
        Array<PlacedNetActor> dormant;
        Array<PlacedNetPart> dormantParts;
        // 명단에 없지만 저장 기록이 없앤 복제 Actor다(RemovedNetActors).
        Array<Guid> removed;
        // 명단에 넣은 묶음의 수다. 복제하는 것이 없는 묶음도 센다.
        uint32 batches = 0;
        LevelRosterState state;
    };

    // Level 루트다. World가 보유하는 유일한 객체 루트다.
    struct LevelRecord {
        RootRef<Level> root;
        ObjectHandle handle;
        uint32 actorCount = 0;
        bool pendingDestroy = false;
        // Level이 클러스터 루트다(Level 타입이 완전한 필드 배치일 때 — GC-S7).
        bool clustered = false;
        // 레벨 인스턴스로 편입했으면 그 Guid다(단독 편입·CreateLevel은 빈 값 — WorldEditing 2.3절).
        Guid instanceGuid;
        // 편입한 레벨 패키지의 AssetId다(CreateLevel·패키지 없는 편입은 빈 값 —
        // LevelPackage 6.6절).
        AssetId levelAsset;
        // 편입 때 받은 스트리밍 셀 번호다(셀이 아니면 NoStreamingCell).
        int32 streamingCell = NoStreamingCell;
        // 저장한 navmesh에 든 셀인지다(편입 옵션 — 셀이 아니면 참).
        bool baseNavigation = true;
        // 다른 컴퓨터와 견줄 key를 갖는지다(편입 옵션). GetLevelNetKey만 본다.
        bool hasNetKey = true;
        // 편입 때 받은 레벨 조명 자료 AssetId다(Docs/Design/Ignis 14.6.6절 — 없으면 빈 값).
        AssetId lightingData;
        // 편입 때 받은 구운 조명 결과다(없으면 null).
        SharedPtr<const LevelLightingPayload> lightingPayload;
        // 편입 때 받은 레벨 Transform이다(Docs/Design/Prefab 16.42.2절 T1 — 기본 identity).
        Transform levelTransform;
        // 레벨 listener에 Adopted를 알렸다(Removing은 이 Level만 알린다 — 14.6.6절).
        bool announced = false;
        // 레벨 listener에 AdoptionFinished를 알렸다(한 번만 알린다).
        bool adoptionFinished = false;
        // 셀 사이 참조를 다 잇지 못했다. 다음 Tick이 이어서 한다(ResumeEntityLinks).
        bool entityLinksUnfinished = false;
        // 놓인 Actor의 명단이다. 적지 않는 Level이면 null이다.
        UniquePtr<LevelNetRoster> roster;
        // Level이 World에 있는 동안 살려 둘 것이다(편입 옵션 — 레코드를 지운 뒤 소멸, 6.8절).
        UniquePtr<LevelKeepAlive> keepAlive;
        // sync가 묶인 타입의 spawn hook이 통째로 실패해(오류·잘못된 실패 수) 보관을 장담할 수 없는
        // 원소 수다(Docs/Design/Prefab 16.6a절 — 0이 아니면 Save 목적 sync를 거부한다).
        uint32 unkeptPlacements = 0;
        // 대상을 찾지 못한 펼친 노드 참조 행이다(편집 World만 — Docs/Design/Prefab 16.45.16절).
        // 없으면 null이다.
        UniquePtr<detail::KeptLevelReferences> keptReferences;
        // 이 Level의 WorldSettings다(Docs/Design/WorldSettings 2.3절 — 없으면 null). 레코드를 지울
        // 때·재생성 옮기기가 고친다.
        ObjectHandle worldSettings;
        // 이 Level의 레벨 스크립트다(Level::levelScript_와 같은 handle — LevelScript 11.2절, 없으면
        // null). 편입·SetLevelScript·간선 끊기·재생성 채우기만 고친다.
        ObjectHandle levelScript;
    };

    // hook 실행 깊이를 세는 범위다. 깊이가 0이 아니면 Initialize·BeginPlay·Tick·Shutdown은 Busy다.
    struct HookScope {
        explicit HookScope(World& world) noexcept : owner(world) {
            ++owner.hookDepth_;
        }

        ~HookScope() {
            --owner.hookDepth_;
        }

        HookScope(const HookScope&) = delete;
        HookScope& operator=(const HookScope&) = delete;

        World& owner;
    };

    // 지연 변경 창이다(7.4절 ERD104): 가장 바깥 창이 닫힐 때 큐를 적용한다(적용 중·종료 정리
    // 중이면 적용하지 않는다). 창 안의 진입 끝은 적용하지 않는다.
    struct ChangeWindow {
        explicit ChangeWindow(World& world) noexcept : owner(world) {
            ++owner.changeWindowDepth_;
        }

        ~ChangeWindow() {
            if (--owner.changeWindowDepth_ == 0) {
                owner.ApplyDeferredChangesAtBoundary();
            }
        }

        ChangeWindow(const ChangeWindow&) = delete;
        ChangeWindow& operator=(const ChangeWindow&) = delete;

        World& owner;
    };

    // 종료 정리(Shutdown·EndPlay) 범위다: 그동안 창 끝·진입 끝은 적용하지 않고, 가장 바깥 범위가
    // 끝날 때 남은 지연 변경을 모두 버린다(버린 수 Info — 대상은 어차피 Disable → Destroy된다).
    struct ChangeTermination {
        explicit ChangeTermination(World& world) noexcept : owner(world) {
            ++owner.changeTerminationDepth_;
        }

        ~ChangeTermination() {
            if (--owner.changeTerminationDepth_ == 0) {
                owner.DropDeferredChanges();
            }
        }

        ChangeTermination(const ChangeTermination&) = delete;
        ChangeTermination& operator=(const ChangeTermination&) = delete;

        World& owner;
    };

    void ExecuteTick(const TickTarget& target, const TickContext& context) noexcept override;
    // Subsystem Tick 함수(16.8절 ERD195)를 실행한다(ExecuteTick의 TickKindSubsystem 갈래).
    void ExecuteSubsystemTick(const TickTarget& target, const TickContext& context) noexcept;
    // subsystem의 초기화 순서 번호를 slot에 넣는다. 이 World의 초기화된 Subsystem이 아니면 거짓.
    bool FindSubsystemSlot(const WorldSubsystem& subsystem, usize& slot) const noexcept;
    // 모든 Subsystem Tick 함수를 푼다(종료 — PreDeinitialize 전).
    void UnregisterSubsystemTickFunctions() noexcept;
    Result<ObjectHandle> CreateLevelInternal(StringView name, bool persistent) noexcept;
    LevelRecord* FindLevelRecord(ObjectHandle level) noexcept;
    const LevelRecord* FindLevelRecord(ObjectHandle level) const noexcept;
    // level 안의 저장 값 entity Actor다(레벨 인스턴스면 인스턴스 Guid로 결합한 ID — 그 Level의
    // Actor가 아니면 null). Resolve의 첫 단계이고 펼친 노드 참조 행 되살리기는 이것만 쓴다(행은
    // 정의상 같은 Level이다 — Prefab 14.8절).
    ObjectHandle FindLevelEntity(Guid entity, ObjectHandle level) const noexcept;
    // actor 아래로 path(subPath — '.'로 이은 이름)를 이름마다 내려간 객체다(없으면 null).
    ObjectHandle DescendEntityPath(ObjectHandle actor, StringView path) noexcept;
    // object를 담은 Actor다. object가 Actor면 자기다. Actor 밖의 것이면 null이다.
    ObjectHandle FindActorAround(ObjectHandle object) const noexcept;
    // 연결이 새로 채운 자리다(통지 대상).
    struct ChangedEntityLink {
        ObjectHandle referrer;
        Guid field;
    };

    // row를 연결로 바꿔 표에 넣는다. 담을 수 없는 행은 로그 뒤 버린다.
    Result<void> AddEntityLink(ObjectHandle level, const Guid& instance,
                               const LevelEntityLink& row) noexcept;
    // Level에서 행을 가져와 연결로 바꾼다. 다 넣지 못하면 남은 행을 Level에 돌려놓는다.
    Result<void> TakeEntityLinkRows(ObjectHandle level, const Guid& instance) noexcept;
    // batch.links를 표에 넣는다. 실패하면 ForgetActorBatch가 뺀다.
    Result<void> AddActorEntityLinks(const detail::ActorBatch& batch) noexcept;
    // batch의 Actor가 담은 연결을 알리지 않고 채운다. 못 한 것은 다음 Tick이 잇는다.
    void FillEntityLinksOf(const detail::ActorBatch& batch) noexcept;
    // actor를 기다리던 연결을 채우고 알린다. 못 한 것은 다음 Tick이 잇는다.
    void FillEntityLinksToActor(ObjectHandle actor) noexcept;
    // level의 연결을 다음 Tick에 다시 본다.
    void PostponeEntityLinks(ObjectHandle level) noexcept;
    // actor 안의 자리를 채운 것을 알릴지다. 시작하기 전이면 hook이 채운 값을 본다.
    bool TellsEntityLinkOf(ObjectHandle actor) const noexcept;
    void NotifyEntityLinks(Span<const ChangedEntityLink> changed) noexcept;
    // 앞 Tick까지 다 잇지 못한 Level을 이어서 한다.
    void ResumeEntityLinks() noexcept;
    // link를 채우고, 새 값을 썼으면 changed에 더한다. changed가 null이면 알리지 않을 자리다.
    Result<void> FillEntityLinkInto(detail::EntityLink& link,
                                    Array<ChangedEntityLink>* changed) noexcept;
    // link가 답이 아닌 살아 있는 Actor를 가리키는지다. actor는 FindEntityLinkTarget의 답이다. 옛
    // Actor에 이어졌는데, 대신하는 것이 없어졌거나 그 이름의 부분이 새 Actor에 없는 경우다.
    bool PointsAtLeftActor(const detail::EntityLink& link, ObjectHandle actor) const noexcept;
    // link의 대상이 상주하면 자리에 쓴다. 옛 Actor를 가리키던 자리는 비운다.
    // 새 값을 썼으면 참이다. 게임이 바꾼 자리거나 거르개가
    // 막으면 연결을 버린다(referrer를 비운다).
    Result<bool> FillEntityLink(detail::EntityLink& link) noexcept;
    // 자리의 값이 World가 마지막으로 쓴 것 그대로인지다.
    Result<bool> KeepsEntityLink(const detail::EntityLink& link) noexcept;
    // level의 Actor를 기다리는 다른 Level의 연결을 채우고 바뀐 자리를 changed에 더한다. 하나가
    // 실패해도 나머지를 채우고 첫 오류를 돌려준다.
    Result<void> FillEntityLinksTo(ObjectHandle level, Array<ChangedEntityLink>& changed) noexcept;
    // entity를 기다리는 연결을 채운다. 가리키는 쪽이 skippedLevel인 것은 건너뛴다.
    Result<void> FillEntityLinksToEntity(const Guid& entity, ObjectHandle skippedLevel,
                                         Array<ChangedEntityLink>& changed) noexcept;
    // 연결이 entity로 찾는 Actor다(ActorAdoptOptions::standsFor). 없으면 null이다.
    ObjectHandle FindEntityLinkTarget(const Guid& entity) const noexcept;
    // actor가 대신하는 Entity ID다. 없으면 빈 값이다.
    Guid FindStandInEntity(ObjectHandle actor) const noexcept;
    // batch.standsFor의 칸을 만든다. 실패해도 남은 빈 칸은 답을 바꾸지 않는다.
    Result<void> ReserveStandIns(const detail::ActorBatch& batch) noexcept;
    // 만든 칸에 batch의 Actor를 곧 대신할 것으로 적는다. 실패하지 않는다.
    void RecordStandIns(const detail::ActorBatch& batch) noexcept;
    // actor가 시작을 마쳤다. 적어 둔 것이면 지금부터 대신한다.
    void StartStandIn(ObjectHandle actor) noexcept;
    // actor가 제 Entity ID로 왔으면 그 ID를 더 대신하지 않는다.
    void RetireStandIn(const Guid& entity) noexcept;
    // 없어지는 actor가 마지막으로 쓰던 칸을 지운다.
    void ForgetStandIns(ObjectHandle actor) noexcept;
    // ending 말고는 남은 Actor가 없는 칸을 지운다.
    void EraseStandInsWithout(ObjectHandle ending) noexcept;
    // level이 내려간다: 그 Level의 연결을 버린다.
    void ReleaseEntityLinks(ObjectHandle level) noexcept;
    // entity로 찾는 Actor의 파괴를 요청하기 직전이다: 게임이 그 Actor 대신 다른 값(null 포함)을 쓴
    // 연결을 버린다. 사라진 뒤의 null은 지운 것과 구별되지 않는다.
    void JudgeEntityLinksTo(const Guid& entity) noexcept;
    // 재생성한 객체로 연결을 옮기고 바꾼 handle 수를 돌려준다.
    uint32 RemapEntityLinks(ActorRegenerationRemap remap, void* user) noexcept;
    // 재생성한 객체로 보관한 참조 행의 referrer를 옮긴다.
    void RemapKeptReferences(ActorRegenerationRemap remap, void* user) noexcept;
    // 대상을 찾지 못한 row를 보관할 수 있는지다. 참이면 counts는 경로의 배열 원소 수다. 오류: 할당
    // 실패.
    Result<bool> NoteOrphanedReference(const LevelExpandedReference& row,
                                       Array<uint32>& counts) noexcept;
    // referrer가 level의 본문에 저장될 객체인지다(지운 Actor와 Component의 것이면 거짓).
    bool IsReferrerSaved(ObjectHandle referrer, ObjectHandle level) noexcept;
    void WarnEntityLink(ObjectHandle referrer, Span<const PathStep> path, const Guid& entity,
                        ErrorCode error) noexcept;
    // SetLevelPlacements 본체다(hook 깊이 검사 없음 — SyncLevelPlacements가 hook 구간 뒤에 쓴다).
    Result<void> AssignLevelPlacements(ObjectHandle level,
                                       Array<InstancedStruct<>>&& placements) noexcept;
    // 파괴 대기 Level 중 Actor가 모두 정리된 것을 회수한다.
    void FinishLevelDestroys() noexcept;
    void ReleaseLevel(usize index) noexcept;
    // 모든 Actor를 파괴 대기로 만들고 정리한다(hook 포함). 다른 Actor → persistent가 아닌 Level의
    // WorldSettings → persistent 것 순서로 단계마다 정리한다. EndPlay·Shutdown·초기화 실패에서
    // 쓴다.
    void DestroyAllActors(EndPlayReason reason) noexcept;

    // actor의 index번째 Component와 지금의 Component 수다. 순회는 count로 끝을 판정하고 null
    // component(로드된 목록의 null 원소)는 건너뛴다 — null을 끝 마커로 쓰지 않는다. hook이 목록을
    // 바꿀 수 있으므로 원소마다 다시 얻는다. Actor에 접근할 수 없으면 count는 0이다.
    struct ComponentSlot {
        ObjectHandle component;
        usize count = 0;
    };

    ActorRecord* FindActorRecord(ObjectHandle actor) noexcept;
    const ActorRecord* FindActorRecord(ObjectHandle actor) const noexcept;
    // IsPendingDestroy의 레코드 판정이다(빠른 길 없이).
    bool IsPendingDestroyRecord(ObjectHandle object) const noexcept;
    ComponentSlot ComponentSlotAt(ObjectHandle actor, usize index) noexcept;
    // component가 파괴 대기가 아니고 type(null이면 모두)이며 tag를 가졌는지다(31.5절 찾기).
    bool ComponentMatchesTag(ObjectHandle component, TypeId type, rocks::Name tag) noexcept;
    // actor의 index번째 Component다. 범위 밖이거나 Actor에 접근할 수 없으면 null handle이다.
    ObjectHandle ComponentAt(ObjectHandle actor, usize index) noexcept;
    usize ComponentCountOf(ObjectHandle actor) noexcept;
    // Component의 수명 기록 사본이다. 접근할 수 없으면 실패다.
    Result<ComponentState> ReadComponentState(ObjectHandle component) noexcept;

    // Component를 Actor 단계에 맞춰 OnRegister·OnAwake·OnEnable까지 진행한다. 실패한 Component는
    // 정리 대기로 만들고 그 오류를 반환한다.
    // externalFault: 외부 수명 통로의 Awake·spawning Enable fault로 그 Component를 제거했으면
    // 참으로 둔다(spawn 묶음이면 Actor의 Spawn 실패로 올린다 — ScriptRuntime 11장 14절 EI3b1a).
    Result<void> AdvanceComponent(ObjectHandle actor, ObjectHandle component,
                                  bool* externalFault = nullptr) noexcept;
    // AddComponentAt의 목록 끝 자리다.
    static constexpr usize AppendComponentPosition = NumericLimits<usize>::Max();
    // AddComponent 본체다: position은 소유 목록 안 자리(끝을 넘으면 끝), advance가 거짓이면 hook
    // 단계를 미룬다(AddComponentForRegeneration — Constructed로 남는다). regeneration이 있으면 그
    // 기록의 이름·출처로 만들고(c6a-D5) options는 보지 않는다.
    Result<ObjectHandle> AddComponentAt(ObjectHandle actor, TypeId type, usize position,
                                        bool advance, const ComponentCreateOptions& options,
                                        const ComponentRegenerationRecord* regeneration) noexcept;
    // 재생성 연산의 허용 자리다(Tick·hook 밖, 또는 스크립트 프레임 끝 단계).
    bool RegenerationPlaceAllowed() const noexcept;
    // child가 부착 부모 parent를 잃을 때의 자리를 out에 담는다(parent가 null이면 비운다).
    Result<void> CaptureLostParentPlacement(ObjectHandle child, ObjectHandle parent,
                                            LostParentPlacement& out) noexcept;
    // child를 옛 부모 parent의 새 객체에 붙인다. 그 부모가 새 revision에 없으면 lost의 자리에
    // 둔다. 오류는 child를 빌리는 것과 SceneComponent::RestoreAttachment의 것이다.
    Result<void> RestoreRegenerationAttachment(ObjectHandle child, ObjectHandle parent,
                                               StringView socket, const Transform& relative,
                                               usize index, const LostParentPlacement& lost,
                                               ActorRegenerationRemap remap, void* user) noexcept;
    // 재생성 되쓰기의 앵커 두기다(부착 뒤 — 실패는 Warning, 32.75절 c6a-D3).
    void RestoreRegenerationAnchor(ObjectHandle actor, ObjectHandle component,
                                   const Transform& anchor,
                                   const ComponentAnchorFrame& frame) noexcept;
    // 재생성 끝내기의 허용 자리와 두 목록 검사다(아무것도 바꾸지 않는다 — Busy·StaleHandle·
    // Destroyed).
    Result<void> CheckRegenerationEnd(Span<const ObjectHandle> actors,
                                      Span<const ObjectHandle> components) noexcept;
    // 재생성 끝내기 전에 actors의 재생성 자리를 만들고 장부 칸을 자리로 옮긴다(c6a-D2 — 검사 뒤,
    // 끝내기 전). 실패(할당·출처 읽기)면 아무것도 바꾸지 않은 그 오류다.
    Result<void> PrepareRegenerationSlots(Span<const ObjectHandle> actors) noexcept;
    // 재생성 끝내기가 끝낼 actors·components를 끝낸 객체 테이블에 넣을 용량을 확보한다(32.79절
    // c6b-D1 — 검사 뒤, 무엇이든 바꾸기 전). 실패면 OutOfMemory이고 테이블은 그대로다.
    Result<void> ReserveRegenerationEnded(Span<const ObjectHandle> actors,
                                          Span<const ObjectHandle> components) noexcept;
    // 확보한 테이블에 actors·components를 넣는다(할당하지 않는다).
    void RecordRegenerationEnded(Span<const ObjectHandle> actors,
                                 Span<const ObjectHandle> components) noexcept;
    // 재생성 끝내기가 object(actor면 Actor, 아니면 Component — 검사를 지난 장부 객체)를 끝낸 객체
    // 테이블에 넣는지다(버리는 새 객체 Constructed는 넣지 않는다).
    bool RecordsRegenerationEnd(ObjectHandle object, bool actor) noexcept;
    // entity의 아직 채우지 않고 놓지 않은 재생성 자리 번호다(없으면 NotFound 값).
    // fresh가 채운 열린 자리를 채우지 않음으로 되돌린다(새 Actor 레코드 삭제 — 32.77절 c6a3-D1,
    // 32.78절 c6a4-D2).
    void UnfillRegenerationSlot(ObjectHandle fresh) noexcept;
    // 레코드를 지우기 직전에, 그 Actor의 열린 재생성 자리에 복제 상태를 맡긴다. 자리를 되돌리기
    // 전에 부른다.
    void KeepReplicationForRegeneration(ActorRecord& record) noexcept;
    usize FindOpenRegenerationSlot(Guid entity) const noexcept;
    // level의 지금 자리 position을 테이블의 기준 목록 자리로 바꾼다(테이블의 앞 count 자리 중
    // 채우지 않은 자리가 빠진 Actor다 — 32.76절 c6a2-D3).
    uint32 OriginalRegenerationPosition(ObjectHandle level, uint32 position,
                                        usize count) const noexcept;
    // 놓지 않은 자리를 모두 Error 로그 뒤 놓고 테이블을 비운다(Shutdown — c6a2-D4).
    void ReleaseOpenRegenerationSlots() noexcept;
    // index 자리를 놓는다(채우지 않았으면 장부 release — ReleaseRegenerationSlot의 본체).
    void ReleaseRegenerationSlotAt(usize index) noexcept;
    // 자식 Actor를 만들 자리다(47.14절).
    struct ChildActorPlace {
        ObjectHandle owner;
        // 부모의 ID에서 구한 Entity ID다. 비어 있으면 새 값을 받고 저장하지 않는다.
        Guid entity;
        // 서버가 만들었다. 저장된 값을 쓰지 않는다.
        bool received = false;
    };
    // Spawn의 목록·출처·끼울 자리다(재생성 — 없으면 SpawnActorDeferred 기본: 실행 중이면 Runtime
    // 출처·spawnedActors, 아니면 Default·actors 끝).
    struct ActorPlacement {
        bool spawnedList = false;
        bool transient = false;
        ObjectOrigin origin = ObjectOrigin::Default;
        // 참이면 actors의 insertAt에 끼운다(길이를 넘으면 끝).
        bool insert = false;
        uint32 insertAt = 0;
    };
    // child는 ChildActorComponent가 만드는 Actor일 때만 준다.
    Result<ObjectHandle> SpawnActorPlaced(TypeId type, const SpawnParams& params,
                                          const ActorPlacement* placement,
                                          const ChildActorPlace* child = nullptr) noexcept;
    // 검사를 마친 목록을 끝내는 본체다(목록의 중복·앞 hook이 이미 끝낸 것은 건너뛴다).
    Result<void> EndActorsNow(Span<const ObjectHandle> actors) noexcept;
    Result<void> EndComponentsNow(Span<const ObjectHandle> components) noexcept;
    // Actor 단계에 아직 못 미친 Component를 모두 진행한다(hook이 추가한 Component 포함).
    // 외부 통로 fault로 Component를 제거했으면 거기서 멈추고 참이다.
    bool AdvanceComponents(ObjectHandle actor) noexcept;
    // spawning은 그 객체를 처음 켜는 생성·편입 묶음 안이다(외부 수명 통로의 Enable 문맥 — Faulted면
    // Component는 제거, Actor는 spawnFaulted). EnableComponent는 그 fault로 제거했을 때만 거짓이다.
    void EnableActor(ObjectHandle actor, bool enabled, bool spawning = false) noexcept;
    bool EnableComponent(ObjectHandle component, bool enabled, bool spawning = false) noexcept;
    // ---- 외부 instance 수명 통로(ScriptRuntime 11장 14절 EI3b1a — WorldExternalLifecycle.cpp)
    // ---- object(Borrow 안 value)의 타입이 hook을 선언했으면 그 수명 함수 테이블, 아니면
    // nullptr다.
    static const RuntimeExternalInstanceOps*
    ExternalLifecycleOf(const Object& value, ExternalLifecycleHook hook) noexcept;
    // 타입이 선언한 통로 hook 비트다(통로가 없으면 0).
    static uint16 ExternalHooksOf(const Object& value) noexcept;
    // 타입 revision이 바뀐 value(Borrow 안 Actor·Component)의 저장 Tick 설정에 새 클래스 Tick
    // 기본값을 옮기고(ApplyExternalRevision 규칙) 새 통로 hook 비트를 돌려준다.
    template <class Target>
    uint16 ReviseExternalTicks(Target& value, ObjectHandle object,
                               const ExternalTickDefaults& previous) noexcept;
    // 외부 클래스 Tick 기본값(EI3b1d — Sparks `@tick`)을 value(Borrow 안 Actor·Component)의 저장된
    // Tick 설정 settings에 쓴다. 생성 경로(SpawnActorDeferred·AddComponent)가 공개 직후, 호출자와
    // hook 앞에 부른다(decode 경로는 부르지 않는다 — 저장 값이 이긴다). 쓴 결과가 유효하지 않으면
    // 쓰지 않고 Warning이다. 썼으면 참이다.
    bool ApplyExternalTickDefaults(const Object& value, ObjectHandle object,
                                   TickSettings& settings) noexcept;
    // World Tick hook 번호(detail::TickHook*)의 통로 hook과 그 비트다.
    static ExternalLifecycleHook ExternalTickHookOf(uint8 hook) noexcept;
    static uint16 ExternalTickBit(uint8 hook) noexcept;
    // hook 하나의 통로 호출 인자다(지금 프레임 번호·pause, 단계는 PrePhysics — Tick 계열은 Tick
    // 문맥으로 덮는다).
    ExternalLifecycleCall ExternalCall(ExternalLifecycleHook hook) const noexcept;
    // World 정리 이유의 통로 정리 이유다(switch — 값 동기에 기대지 않는다).
    static ExternalEndReason ToExternalEndReason(EndPlayReason reason) noexcept;
    // 통로를 부른다(Borrow 밖): 기반 오류는 Warning·계수, 계약 위반(허용하지 않는
    // Pending·Faulted)은 Error 로그 뒤 Done이다. 결과는 Done·Pending(Start)·Faulted(Awake·spawning
    // Enable)다.
    // failed는 통로가 Result 오류를 돌려줬을 때 참이다(그 hook이 전달되지 않았다 — Enable이면
    // externalEnabled를 세우지 않는다).
    ExternalLifecycleOutcome RunExternalLifecycle(ObjectHandle object,
                                                  const RuntimeExternalInstanceOps& ops,
                                                  const ExternalLifecycleCall& call,
                                                  bool* failed = nullptr) noexcept;
    // 편집 World 모드의 생성 초기화(통로 Construct — ScriptRuntime 35장 32.110절 f3c-D2)다. Actor는
    // decode하지 않았으면 자기 Construct 뒤 Component마다 ConstructExternalComponent다(게임 경로
    // Awake 순서). 예외: Spawn 중 Component 등록을 마친 뒤의 C++
    // hook(OnFrameworkComponentsRegistered, OnRegister가 만든 root를 놓을 때의
    // OnTransformUpdated)이 붙인 Component는 그 AddComponent에서 바로 Construct되어 Actor보다
    // 먼저다(게임 경로는 Actor Awake 뒤로 미룬다 — `$init`은 상수식·component 생성뿐이라 Sparks에서
    // 보이는 차이가 없다, 32.111절 리뷰 N2).
    // Component는 한 번만(externalConstructed_), decode했거나 파괴 대기면 하지 않는다. 거짓이면
    // Faulted다: 실패한 Component는 이미 파괴 표시했고(MarkComponentDestroy), Actor와 나머지
    // Component는 호출자가 DestroyActorFor로 정리한다(N4).
    bool ConstructExternalActor(ObjectHandle actor) noexcept;
    bool ConstructExternalComponent(ObjectHandle component) noexcept;
    // 선언한 Tick 계열 비트(hooks — Awake 직전 객체에 담은 값)를 더한 실효 Tick 설정이다.
    // externalOnly는 통로만 원한 hook 비트(1 << TickHook — 그 등록은 tickWhenPaused 거짓)다.
    static TickSettings EffectiveTickSettings(uint16 hooks, const TickSettings& settings,
                                              uint8& externalOnly) noexcept;
    // Tick 등록·실효 설정·dispatch가 보는 통로 hook 비트다: Tick을 멈춘 객체(StopExternalTicks)는
    // Tick 계열 비트가 없다(비트 사본은 지우지 않는다 — 재등록이 되살리지 않게, EI3b2 D5).
    static uint16 LiveExternalHooks(uint16 hooks, bool ticksStopped) noexcept;
    // 이 Actor 레코드가 spawn 묶음(SpawnActor — decode 안 함, 또는 실행 중 생성 목록의 편입)인지다.
    // 레벨 배치 객체는 아니다(그 Component fault는 Component만 제거 — SL 5.1절).
    static bool InSpawnBundle(const ActorRecord& record) noexcept {
        return !record.decoded || record.spawnedList;
    }

    // Component의 정리 hook(통로 Destroy → C++ OnDestroy)을 한 번 부른다(두 마커를 지운다).
    void RunComponentDestroyHooks(ObjectHandle component) noexcept;
    // 이 객체의 Tick을 켜도 되는지다(활성 적용 && 원하는 Tick && !Start 보류).
    static bool TicksActive(const ActorRecord& record, bool tickEnabled) noexcept {
        return record.enabledApplied && tickEnabled && !record.startHeld;
    }

    static bool TicksActive(const Component& component) noexcept;
    Result<void> SetActorEnabled(ObjectHandle actor, bool enabled) noexcept;
    Result<void> SetComponentEnabled(ObjectHandle component, bool enabled) noexcept;
    // 원하는 값(enabled_)에 hook·실효 상태를 지금 맞춘다(지연 없는 활성 전환 — 적용 루프와 진입
    // 밖 요청이 쓴다).
    Result<void> ApplyActorEnabled(ObjectHandle actor) noexcept;
    Result<void> ApplyComponentEnabled(ObjectHandle component) noexcept;
    // 생성을 마치지 못한 Actor를 없앤다(DidActorFail이 참이 된다). 이미 파괴 대기면 그대로다.
    void FailActor(ObjectHandle actor) noexcept;
    // Component를 지금 파괴 대기로 바꾼다(지연 없는 DestroyComponent — 생성 실패 경로·적용 루프).
    Result<void> MarkComponentDestroy(ObjectHandle component) noexcept;
    // 시작시키지 못한 Component를 없앤다(DidComponentFail이 참이 된다). 이미 파괴 대기면 그대로다.
    void FailComponent(ObjectHandle component) noexcept;
    // DestroyComponent의 검사다: 큐에 넣을 대상이면 참, 이미 파괴 대기면 거짓, 아니면 그 오류.
    Result<bool> CheckComponentDestroy(ObjectHandle component) noexcept;

    // 지연 변경 종류다(7.4절 ERD104). 적용은 round마다 Enable 먼저, Destroy 나중이다.
    enum class DeferredChangeKind : uint8 {
        Enable,
        Destroy
    };

    struct DeferredChange {
        ObjectHandle object;
        DeferredChangeKind kind = DeferredChangeKind::Enable;
        bool actor = false;
    };

    static constexpr uint8 ChangeQueuedBit(DeferredChangeKind kind) noexcept {
        return static_cast<uint8>(1u << static_cast<uint8>(kind));
    }

    // 지금 요청을 미루는지다(스크립트 진입 안이거나 적용 중 — 적용이 낳은 요청은 다음 round).
    bool DefersChanges() const noexcept {
        return scriptEntryDepth_ != 0 || changeApplying_;
    }

    // 활성 전환(EnableActor·EnableComponent·ApplyActorEnabled)의 범위다: 그 안의 경계 적용은 미루고
    // 가장 바깥 전환이 끝날 때 적용한다(전환 중인 대상의 큐 항목을 버리지 않게 — ScriptRuntime 12장
    // 15절 b2d의 b2a 정정).
    struct ActivationScope {
        explicit ActivationScope(World& owner) noexcept : world(owner) {
            ++world.activationDepth_;
        }

        ~ActivationScope() noexcept {
            if (--world.activationDepth_ == 0) {
                world.ApplyDeferredChangesAtBoundary();
            }
        }

        ActivationScope(const ActivationScope&) = delete;
        ActivationScope& operator=(const ActivationScope&) = delete;

        World& world;
    };

    // 검사를 통과한 요청을 큐에 넣는다(같은 대상·같은 종류는 하나). 오류: 할당 실패.
    Result<void> DeferChange(ObjectHandle object, DeferredChangeKind kind, bool actor) noexcept;
    // 두 큐에 객체 objects개 몫(종류 둘)의 용량을 확보한다(Spawn·AddComponent·편입·복원).
    bool ReserveDeferredChanges(usize objects) noexcept;
    // 창·진입 끝: 적용 중·종료 정리 중이 아니고 큐가 있으면 적용한다.
    void ApplyDeferredChangesAtBoundary() noexcept;
    // RunAfterScriptCall의 요청을 부른다. 스크립트 진입 안이거나 이미 부르는 중이면 아무 일도 없다.
    void RunAfterScriptCalls() noexcept;
    // 큐를 최대 MaxChangeApplyRounds round 적용한다(넘기면 남긴다 — 넘김 경고·요약).
    void ApplyDeferredChanges() noexcept;
    void ApplyDeferredChange(const DeferredChange& change) noexcept;
    // 모으는 쪽 큐를 적용 중 큐로 옮기고 객체의 '큐에 있음' 비트를 지운다.
    void TakeDeferredChanges() noexcept;
    // 남은 지연 변경을 모두 버린다(종료 정리 끝 — 버린 수 Info).
    void DropDeferredChanges() noexcept;
    Result<void> SetActorTickEnabled(ObjectHandle actor, bool enabled) noexcept;
    Result<void> SetComponentTickEnabled(ObjectHandle component, bool enabled) noexcept;
    // Initialize: 설정 문맥에서 충돌 profile 테이블을 만든다(없으면 빈 테이블). 오류: 할당 실패.
    Result<void> BuildWorldCollisionProfiles() noexcept;
    // externalOnly: 외부 통로만 원한 hook 비트(1 << TickHook) — 그 등록은 tickWhenPaused 거짓이다
    // (스크립트 Tick은 pause 중 없음 — ScriptRuntime 11장 14절 EI3b1a).
    void RegisterTicks(ObjectHandle object, uint8 kind, const TickSettings& settings, bool enabled,
                       TickHandle (&handles)[detail::TickHookCount],
                       uint8 externalOnly = 0) noexcept;
    void UnregisterTicks(TickHandle (&handles)[detail::TickHookCount]) noexcept;
    // Component 레코드의 보조 Tick 항목 등록을 모두 푼다(레코드가 없으면 아무것도 하지 않는다).
    void UnregisterTickFunctions(ObjectHandle component) noexcept;
    // 보조 Tick 항목 켜짐을 Component 활성(enabledApplied_ ∧ Start 보류 아님)에 맞춘다.
    void SyncTickFunctionsEnabled(ObjectHandle component, bool active) noexcept;
    // Playing Component의 Tick을 등록하고 소유 Actor의 같은 hook Tick 뒤에 오도록 선행 의존을 건다.
    // 소유 Actor가 아직 Playing이 아니면 아무것도 하지 않는다(Actor 시작 때 등록된다).
    void RegisterComponentTicks(ObjectHandle component) noexcept;
    void SetTicksEnabled(TickHandle (&handles)[detail::TickHookCount], bool enabled) noexcept;
    // Component를 시작한다(OnStart -> Playing -> Tick 등록). 시작 대상이 아니면 아무것도 하지
    // 않는다.
    void StartComponent(ObjectHandle component) noexcept;
    // 깨어난 Actor를 시작한다. 아직 준비되지 않아 시작 목록에 남아야 하면 참이다.
    bool StartActor(ObjectHandle actor) noexcept;

    // --- 자식 Actor(WorldChildActors.cpp, 47장) ---

    // component의 자식을 (다시) 만든다(ChildActorComponent::CreateChildActor).
    Result<ObjectHandle> MakeChildActor(ObjectHandle component,
                                        const ChildActorConfigure& configure) noexcept;
    // 등록이 끝난 컴포넌트의 자식을 만든다. 실패는 로그로 남긴다.
    void MakeRegisteredChildActor(ObjectHandle component) noexcept;
    // owner에 type의 자식을 두어도 고리나 깊이 한도에 걸리지 않는지다.
    Result<void> CheckChildActorChain(ObjectHandle owner, TypeId type) noexcept;
    // 깨어난 child의 루트를 component에 붙인다. 루트가 없으면 만든다.
    Result<void> AttachChildActor(ObjectHandle child, ObjectHandle component,
                                  const Vec3d& classScale) noexcept;
    // actor에 붙은 다른 Actor의 컴포넌트다. actor가 만든 자식과 없어지는 Actor는 뺀다.
    Result<void> ListActorsAttachedTo(ObjectHandle actor, Array<ObjectHandle>& out) noexcept;
    Result<void> AppendChildActors(ObjectHandle actor, Array<ObjectHandle>& out) const noexcept;
    // 게임이 component의 자식을 없앤다.
    Result<void> ReleaseChildActor(ObjectHandle component) noexcept;
    // 부모가 없어지면서 자식의 파괴를 함께 요청한다.
    void DestroyChildActorOf(ObjectHandle component, EndPlayReason reason) noexcept;
    void DestroyChildActorsOf(ObjectHandle actor, EndPlayReason reason) noexcept;
    // component가 만들 자식의 자리다. 오류: 컴포넌트의 이름을 읽지 못함(할당 등).
    Result<ChildActorPlace> PlaceChildActor(ObjectHandle owner, ObjectHandle component) noexcept;
    // 저장 상태 접점에 알릴 child다. owner는 바로 위 부모다.
    SavedChildActor DescribeSavedChild(ObjectHandle child, TypeId type,
                                       const ChildActorPlace& place) const noexcept;
    // 부모에 이은 child를 저장 상태 접점에 알린다.
    void AnnounceSavedChild(ObjectHandle child, TypeId type, const ChildActorPlace& place) noexcept;
    // 파괴를 요청한 자식을 저장 상태 접점에 알린다. 재생성하려는 파괴면 알리지 않는다.
    void EndSavedChild(const ActorRecord& record) noexcept;
    // 파괴를 미룬 children의 ID를 지금 놓는다. 같은 자리의 새 자식이 그 ID를 받는다.
    void ReleaseChildIdentities(Span<const ObjectHandle> children) noexcept;
    // 자리에서 구한 child의 ID를 놓고 새 ID를 준다.
    void ReissueChildIdentity(ObjectHandle child) noexcept;
    // 받은 child와 부모의 연결을 끊는다. child는 남는다. 부모를 재생성하는 중이면 새 부모가
    // 이어받을 때까지 ID를 지킨다(heldChildren_).
    void DetachReceivedChild(ObjectHandle child) noexcept;
    // 연결이 끊긴 받은 child와 그 자손에 새 ID를 주고 보통의 받은 Actor로 둔다.
    void SeparateReceivedChild(ObjectHandle child) noexcept;
    // 재생성한 component에 받은 child를 다시 잇는다. 이을 수 없으면 아무것도 하지 않는다.
    void RelinkReceivedChild(ObjectHandle child, ObjectHandle component) noexcept;
    // heldChildren_에서 새 부모를 얻지 못한 것을 정리하고 비운다.
    void SeparateHeldChildren() noexcept;
    // 연결이 끊긴 자식에게 보이는지가 바뀌었다고 알린다. hook을 부를 수 있는 자리에서 부른다.
    void ShowDetachedChildren() noexcept;
    // 파괴가 요청된 child를 그 컴포넌트에서 뺀다.
    void ForgetChildActor(const ActorRecord& child) noexcept;
    // component가 살아 있고 자식이 없는지다. 재생성한 자식을 이을 수 있는 자리다.
    bool CanLinkChildActor(ObjectHandle component) const noexcept;
    // 재생성한 child를 옛 Actor의 컴포넌트에 잇는다.
    void RelinkChildActor(ObjectHandle child, ObjectHandle component) noexcept;
    // 부모 Actor가 아직 시작하지 않은 자식인지다.
    bool WaitsForParentStart(const ActorRecord& record) const noexcept;
    // 막 시작한 component의 자식을 시작한다.
    void StartChildActorOf(ObjectHandle component) noexcept;
    // 다음 프레임 시작에 시작하도록 큐에 넣는다(중복 없이).
    void QueueComponentStart(ObjectHandle component) noexcept;
    void ProcessStarts() noexcept;
    // Actor 관찰자에 Starting을 한 번 알린다(이미 알렸으면 아무것도 하지 않는다).
    void AnnounceActorStart(ObjectHandle actor) noexcept;
    // 알리는 Actor(IsActorAnnounced)의 알림이면 관찰자에게 보낸다. 아니면 버린다.
    void NoticeAnnouncedActor(ActorNoticeKind kind, ObjectHandle actor,
                              ObjectHandle component) noexcept;
    // 관찰자를 더한 순서로 hook 범위 안에서 부른다.
    void NotifyActorObservers(const ActorNotice& notice) noexcept;
    // 복제 설정을 바꿀 수 있는 Actor의 레코드다. 없으면 StaleHandle, 파괴 대기면 Destroyed,
    // 서버에서 받은 것이면 경고를 남기고 InvalidArgument다.
    Result<ActorRecord*> FindReplicationRecord(ObjectHandle actor) noexcept;
    // 함께 복제할 객체의 목록에서 이미 없어진 것을 빼고 SubobjectRemoved를 알린다.
    void DropLostSubobjects(ObjectHandle actor) noexcept;
    // --- 레벨에 놓인 Actor의 명단(WorldPlacedNetActors.cpp) ---
    // 이 묶음을 명단에 적는지다. 본문 묶음에서 정하고 배치 묶음은 따른다.
    bool KeepsNetRoster(const detail::ActorBatch& batch) const noexcept;
    // RecordActorBatch의 마지막 단계다. 실패하면 ForgetPlacedNetActors가 되돌린다.
    Result<void> RecordPlacedNetActors(detail::ActorBatch& batch) noexcept;
    // actor의 component마다 GetPlacedLayout을 적는다.
    Result<void> NotePlacedLayouts(const detail::ActorBatch& batch,
                                   const detail::BatchActor& actor) noexcept;
    // listed가 거짓이면 복제를 끈 채 놓인 Actor의 것이다.
    Result<void> RecordPlacedNetPart(Array<PlacedNetPart>& parts, PlacedNetActor& owner,
                                     ObjectHandle component, bool root, bool listed) noexcept;
    void ForgetPlacedNetActors(detail::ActorBatch& batch) noexcept;
    // 그 묶음의 명단에 든 Actor를 알리는 Actor로 바꾸고 Placed를 보낸다.
    void AnnouncePlacedNetActors(const detail::ActorBatch& batch) noexcept;
    // 클라이언트에서, 위치를 복제하는 것을 서버가 옮기는 것으로 표시한다.
    void HoldPlacedNetActors(const detail::ActorBatch& batch) noexcept;
    void SortPlacedNetActors(LevelRecord& level) noexcept;
    PlacedNetActor* FindPlacedEntry(ObjectHandle level, const Guid& entity) noexcept;
    // 늘어놓은 뒤(sorted)면 반으로 나누어 찾는다. 없으면 null이다.
    static PlacedNetActor* FindNetEntry(Array<PlacedNetActor>& actors, const Guid& entity,
                                        bool sorted) noexcept;
    // 그 Actor가 지금 쥔 자리다. 없으면 null이다. 찾지 않으므로 편입 중에도 싸다.
    PlacedNetActor* PlacedEntryOf(const ActorRecord& record) noexcept;
    // 재생성한 Actor에 entity의 자리를 준다.
    void TakePlacedNetActor(ActorRecord& record, const Guid& entity) noexcept;
    // 정리하기 앞에, 복제를 남기고 끊은 Actor인지 적는다.
    void NotePlacedNetActorEnding(const ActorRecord& record) noexcept;
    // 정리한 Actor를 명단에서 빈 자리로 만든다.
    void DropPlacedNetActor(const ActorRecord& record) noexcept;
    // 저장 기록이 값을 되살렸거나 없앤 Actor를 적는다.
    void NoteSavedNetActor(const ActorRecord& record, const SavedActorArrival& arrival) noexcept;
    uint32 RosterBatchCount(ObjectHandle level) const noexcept;
    // 배치 placements개를 펼쳤다. batchesBefore 뒤로 명단에 든 묶음이 모자라면 온전하지 않다.
    void NoteRosterPlacements(ObjectHandle level, uint32 batchesBefore, usize placements,
                              ErrorCode error) noexcept;
    usize CountPlacedForRegeneration(Span<const ObjectHandle> actors,
                                     Span<const ObjectHandle> components) const noexcept;
    void KeepPlacedForRegeneration(ObjectHandle component) noexcept;
    // --- prefab으로 만든 Actor의 출처(WorldPrefabOrigins.cpp) ---
    // 편입 인자를 본다. 묶음을 모은 뒤, World를 바꾸기 전에 부른다.
    Result<void> CheckPrefabAdoption(const detail::ActorBatch& batch,
                                     const ActorAdoptOptions& options) const noexcept;
    // 배치 번호를 매기고 출처를 적는다. 실패하면 부르는 쪽이 묶음의 레코드를 지운다.
    Result<void> RecordPrefabActors(const detail::ActorBatch& batch) noexcept;
    // 레코드를 지우기 앞에, 함께 만든 Actor의 목록에서 뺀다.
    static void LeavePrefabInstance(ActorRecord& record) noexcept;
    // 재생성한 Actor가 옛 것의 출처를 이어받는다.
    static void TakePrefabOrigin(ActorRecord& record,
                                 UniquePtr<detail::PrefabActorRecord> prefab) noexcept;
    // 끝낸 component의 배치 번호와 명단의 자리를 대신하는 것으로 옮긴다.
    void RemapPlacedComponents(ActorRegenerationRemap remap, void* user) noexcept;
    // level의 배치 기록 원소 수다.
    usize PlacementCount(ObjectHandle level) noexcept;
    // 이쪽에서 actor의 복제 설정을 바꿔도 되는지다. 오류는 FindReplicationRecord와 같다.
    Result<void> CheckActorReplicationChange(ObjectHandle actor) noexcept;
    // Actor의 같은 이름 함수가 부른다.
    Result<void> SetActorReplicated(ObjectHandle actor, bool replicated) noexcept;
    // Actor의 복제 설정이 쓰였다(Actor::OnReplicationAssigned).
    void OnActorReplicationAssigned(ObjectHandle actor, bool enabled) noexcept;
    Result<void> StopActorReplication(ObjectHandle actor, bool keepOnClients) noexcept;
    Result<void> AddReplicatedSubobject(ObjectHandle actor, ObjectHandle object) noexcept;
    Result<void> RemoveReplicatedSubobject(ObjectHandle actor, ObjectHandle object) noexcept;
    // actor의 루트다. 없으면 null이다.
    ObjectHandle RootOf(ObjectHandle actor) noexcept;
    // 루트가 previous에서 root로 바뀌었다. 추적과 서버가 옮기는 상태를 새 루트로 옮긴다.
    void OnActorRootChanged(ObjectHandle actor, ObjectHandle previous, ObjectHandle root) noexcept;
    // HoldComponentStart로 미뤄 둔 component인지다.
    bool IsComponentStartHeld(ObjectHandle component) const noexcept;
    // 꺼내지 않은 이동이 목록에 있으면 그것이다. 없으면 null이다.
    MovedActor* FindMove(const ActorRecord& record) noexcept;
    MovedComponent* FindMove(const ComponentRecord& record) noexcept;
    // 이 World의 component의 레코드다. 없으면 null이다.
    ComponentRecord* FindComponentRecord(ObjectHandle component) noexcept;
    const ComponentRecord* FindComponentRecord(ObjectHandle component) const noexcept;
    // 받은 Actor의 루트나 배치를 받는 component가 받은 배치를 잃었다. TakeRerootedActors가 꺼낸다.
    void NoteRerooted(ObjectHandle actor) noexcept;
    // 서버가 위치를 정하는 Actor를 이쪽 코드가 옮겼다. component가 null이 아니면 루트가 아니라
    // 배치를 받는 그 component다. Actor나 component의 타입마다 한 번 경고한다.
    void ReportLocalMove(ObjectHandle actor, ObjectHandle component) noexcept;
    // object의 Outer 사슬에 actor가 있는지다(자기 자신은 아니다).
    bool IsWithinActor(ObjectHandle object, ObjectHandle actor) const noexcept;
    // 함께 복제할 객체의 handle을 재생성한 것으로 옮기고 바뀐 것을 알린다.
    uint32 RemapReplicatedSubobjects(ActorRecord& record, ActorRegenerationRemap remap,
                                     void* user) noexcept;
    // 파괴 큐가 빌 때까지 정리한다(Tick 밖 정리 — Settle·EndPlay·Shutdown).
    void FlushDestroys() noexcept;
    // Tick 안 정리다: rounds가 남은 동안 round를 돌고 쓴 만큼 줄인다. 큐가 비었으면 참이다.
    bool FlushDestroys(uint32& rounds) noexcept;
    // 그 round 시작 때 두 큐에 있던 항목만 정리한다(Component 큐 → Actor 큐, 각 요청 순서). 처리 중
    // 더해진 항목은 다음 round 몫이다.
    void FlushDestroyRound() noexcept;
    // Tick 안 정리가 큐를 비우지 못했으면(emptied 거짓) 넘긴 프레임을 세고 넘김이 시작된 프레임에
    // Warning을 남긴다. 넘김 뒤 큐가 비면(Tick 정리든 상한 없는 정리든) Info로 요약하고 되돌린다.
    void NoteCarriedDestroys(bool emptied) noexcept;
    // owner(actor의 Borrow 안)의 대표와 선언 subobject 소유 필드(Docs/Design/Prefab 10.7절)가
    // component면 Registry 참조 쓰기로 비운다. component가 null이면 아무것도 하지 않는다.
    void ClearComponentFields(ObjectHandle actor, Actor& owner, ObjectHandle component) noexcept;
    void DestroyComponentNow(ObjectHandle actor, ObjectHandle component,
                             bool ownerDestroyed) noexcept;
    void DestroyActorNow(ObjectHandle actor) noexcept;
    // 없어질 component에 붙어 살아남을 자식을 월드 자리를 지키며 옮긴다(ERD210). 없어지지 않을 가장
    // 가까운 바깥 조상에 붙이고, 없으면 루트로 만든다. actor가 null이 아니면 그 Actor의 자식은
    // 함께 없어지므로 두고, 다른 Actor의 자식만 옮긴다. 이 뒤로 component는 자식을 받지 않는다.
    void RehomeChildren(ObjectHandle component, ObjectHandle actor) noexcept;
    // component의 조상 가운데 없어지지 않을 가장 가까운 것이다. 없으면 null이다.
    ObjectHandle SurvivingAncestor(ObjectHandle component) noexcept;
    // 더 자식을 받지 않게 한다. Actor의 component를 하나씩 옮기는 동안 앞의 것에 새로 붙지 않는다.
    void CloseToChildren(ObjectHandle component) noexcept;
    // 미룬 편집 효과가 있는 객체를 대기열에 넣는다(Actor·Component::DeferEditEffect — WorldEditing
    // 3.1절 3항). 메모리가 없어 넣지 못하면 다음 flush가 World의 객체를 모두 훑게 한다.
    void QueueEditEffect(ObjectHandle object) noexcept;
    // World의 모든 Actor와 Component에서 비트가 켜진 효과를 한다.
    void FlushAllEditEffects() noexcept;
    // handles(object의 hook별 Tick)를 settings에 맞춘다: 꺼진 hook은 풀고, 남은 등록은 phase·
    // priority·interval을 제자리에서 고치고(tickWhenPaused가 바뀌면 그 hook만 다시 등록), 켜진
    // hook을 등록한다(RefreshTicks).
    void RefreshTickHandles(ObjectHandle object, uint8 kind, const TickSettings& settings,
                            bool enabled, TickHandle (&handles)[detail::TickHookCount],
                            uint8 externalOnly = 0) noexcept;
    // object의 대기 비트를 꺼내 지우고 효과를 한다(파괴된 객체·비트 없음은 건너뛴다).
    void FlushEditEffects(ObjectHandle object) noexcept;
    // Playing인 Actor·Component의 Tick을 지금 설정에 맞춘다(RefreshTickHandles — 시작 전이면 시작이
    // 등록한다). 실행 중 API(SetTickPhase 등)와 같은 결과다: 남은 등록의 순번·의존을 지킨다.
    void RefreshTicks(ObjectHandle object) noexcept;
    // record의 Entity 색인 항목을 뺀다(그 Actor의 항목일 때만 — WorldEditing 2.3절).
    void ForgetEntityId(const ActorRecord& record) noexcept;
    void StepGarbageCollection() noexcept;
    // STW 병렬 전체 수집(회수는 미룸)을 한다. 진행 중인 증분 cycle은 Marking이면 취소하고, 그
    // 뒤면 회수 없이 끝낸다. 수집하지 못했으면(Busy) 거짓이다.
    bool RunFullCollection() noexcept;
    // Registry가 Idle이고 회수 대기가 있으면 reclaimBudget만큼 회수한다(GC 설계 17.3절).
    void DrainDeferredReclaim() noexcept;
    // 전체 수집 뒤의 회수가 다 끝났으면 allocator의 TrimMemory를 한 번 부른다
    // (WorldGcSchedule::trimMemory). 회수가 끝나기 전에 전체 수집이 겹치면 합쳐서 한 번이다.
    void TrimAfterFullCollection() noexcept;
    // World가 소유한 객체의 RequestDestroy다. 결과를 확인한다(클러스터 이탈이 실패하면 고아 소속이
    // 남는다 — 13.3절). 이미 파괴됐거나 종료 중이면 무시하고, 그 밖의 실패는 불변식 위반으로
    // Fatal이다.
    void RequestDestroyOwned(ObjectHandle object) noexcept;
    // 회수 요청한 부분 트리의 이름을 놓는다(실패는 Warning — 이름은 회수 때 풀린다).
    void DiscardOwnedNames(ObjectHandle object) noexcept;
    // hold가 handle을 붙잡았는지다(되살린 루트가 hold의 슬롯인지 — O(hold 크기)).
    static bool HoldsHandle(const ObjectSlotHold& hold, ObjectHandle handle) noexcept;
    // 장부에 넣기 전 실패한 구조 복원의 로드 결과를 정리한다: 부분 트리의 노드마다 안쪽부터 파괴
    // 요청한다(클러스터 소속은 루트가 살아 있으면 함께 살아 남으므로 루트만 놓으면 고아로 남는다).
    void DiscardRestored(ObjectHandle root) noexcept;
    // 이 World 장부의 파괴 대기 아닌 SceneComponent인지다(구조 복원의 바깥 부모 — 17.7절).
    bool IsLiveSceneComponent(ObjectHandle component) noexcept;
    // start부터 부모 사슬을 따라 센 SceneComponent 수다(start 포함, null이면 0).
    // MaxHierarchyDepth를 넘으면 MaxHierarchyDepth + 1에서 멈춘다.
    uint32 SceneChainLength(ObjectHandle start) noexcept;
    // 우회 파괴된 Component를 파괴 큐에 한 번만 넣는다(Component 색인에 없거나 이미 넣었으면
    // 거짓).
    bool QueueBypassedComponent(ObjectHandle component) noexcept;
    // Component를 색인에서 빼고 사본 Tick 등록을 해제한다(World 정리가 회수 요청 직전에 부른다).
    void ForgetComponent(ObjectHandle component) noexcept;
    // OnRegister → 시스템 상태 생성(23.2절). 실패하면 만든 것을 되돌리고 OnUnregister(OnRegister가
    // 성공했으면)까지 한 뒤 그 오류다 — 호출자가 Component를 파괴한다.
    Result<void> RegisterComponentNow(ObjectHandle component) noexcept;
    // 있는 시스템 상태를 역순으로 지운다(해제 직전).
    void DestroySystemStates(Component& component) noexcept;
    // 다시 만들 표시가 있는 Component의 시스템 상태를 다시 만든다(PreRender 단계 끝).
    void FlushSystemStateUpdates() noexcept;
    // AdoptComponents가 받을 수 있는 component인지 본다(바꾸지 않는다).
    Result<void> CheckAdoptedComponent(ObjectHandle actor, ObjectHandle component) noexcept;
    // AddComponent의 타입 규칙·EditorOnly 검사다(등록 전).
    Result<void> CheckComponentRules(ObjectHandle actor, ObjectHandle component) noexcept;
    // 레코드에 든 actor의 모든 Component에 같은 검사를 한 번에 한다(묶음 편입 — Component마다
    // 후보를 한 번 읽고 규칙 있는 Component만 나머지와 대조해 O(규칙 Component 수 x n)).
    Result<void> CheckActorComponentRules(ObjectHandle actor) noexcept;
    // Commit한 component를 World 장부에 넣는다(world_·owner_, Component 색인, Actor 레코드 목록 —
    // AddComponent·SpawnActor 공용, Docs/Design/Prefab 10.7절). Actor 레코드가 있어야 하고 그 목록
    // 용량은 호출자가 확보했다. 색인 할당 실패(OutOfMemory)면 아무것도 바꾸지 않는다.
    Result<void> RecordComponent(ObjectHandle actor, ObjectHandle component) noexcept;
    // object의 클래스에 Actor(actor가 참)나 Component 자신의 것 말고 복제 필드나 RPC가 있는지
    // 타입에서 본다.
    bool HasOwnNetMembers(ObjectHandle object, bool actor) noexcept;
    // 네트워크가 열리지 않은 동안 RPC가 어디로 갈지 Registry에 알린다(Docs/Design/GameNetworking
    // 8.11절). 역할이 바뀔 때마다 부른다.
    void ApplyRpcWorld() noexcept;
    // 장부에 넣은 Actor의 복제 표시를 정한다(장부에 이미 있는 Component까지).
    void NoteActorNetClass(ObjectHandle actor) noexcept;
    // Component 하나를 목록에서 뺀 Actor의 netBundle을 다시 정한다.
    void RefreshNetBundle(ActorRecord& record) noexcept;
    // RecordComponent를 되돌린다(색인·Actor 레코드 목록에서 빼고 world_·owner_를 비운다).
    void ForgetRecordedComponent(ObjectHandle actor, ObjectHandle component) noexcept;
    // SpawnActor가 만든 선언 subobject(테이블 순서)를 장부에 넣고, 모두 넣은 뒤 타입 규칙을
    // 보고(편입과 같다 — 하나씩 보면 필수 타입 규칙이 거짓 실패한다), 부착 부모를 검사하고 자식
    // 목록 용량을 확보한다. 부착 부모가 앞쪽 subobject SceneComponent가 아니면 InvalidArgument,
    // Static 자식이 Static 아닌 부모에 붙으면 부착을 끊고 경고한다(ERD59 — UE AttachToComponent).
    // 실패하면 넣은 장부를 되돌린다.
    Result<void> RecordDeclaredSubobjects(ObjectHandle actor,
                                          Span<const ObjectHandle> subobjects) noexcept;
    // 장부에 넣은 선언 subobject의 attachParent로 부착 실행 상태를 만든다(Level 간선 뒤 — 실패하지
    // 않는다).
    void LinkDeclaredSubobjects(Span<const ObjectHandle> subobjects) noexcept;
    // 부착 실행 상태를 만든다(child의 parent_, parent의 자식 목록, Tick 간선 — 레벨 편입·SpawnActor
    // 공용). 자식 목록 용량은 호출자가 확보했다.
    void LinkAttachment(ObjectHandle child, ObjectHandle parent) noexcept;
    // AddComponent가 만들 Component 이름 `<타입 도구 이름>_<n>`을 out(MaxNameComponentBytes 이상)에
    // 쓰고 길이를 돌려준다. n은 그 Actor·타입의 다음 번호(componentNameCounters_)에서 시작해 actor
    // 아래 이름이 비어 있는 첫 수이고, n + 1을 다음 번호로 남긴다(Docs/Design/Prefab 10.7절 — UE
    // MakeUniqueObjectName의 Outer·클래스별 번호). 번호 칸을 늘리지 못하면 OutOfMemory, 타입 조회·
    // IsNameTaken 오류는 그대로 돌려준다.
    // used에 든 이름은 쓰지 않는다.
    Result<usize> ComposeComponentName(ObjectHandle actor, TypeId type, Span<char> out,
                                       Span<const String> used = {}) noexcept;

    // --- Actor 묶음 편입(WorldLevelAdoption.cpp — detail::ActorBatch 주석) ---

    // 묶음 Actor(Level 배열 순서, null 없음)와 그 Component를 검증하고(장부 밖·Outer·중복·부착
    // 순환·Entity ID) 뒤 단계가 할당 실패로 멈추지 않게 용량을 확보한다. 바꾸지 않는다.
    Result<void> CollectActorBatch(detail::ActorBatch& batch,
                                   Span<const ObjectHandle> actors) noexcept;
    // 구간의 최상위 root 구움을 batch.baked에 계산하고 구간 부착 부모를 잇는다(Actor 묶음 편입 —
    // 12.6절, CollectActorBatch 안). 바꾸지 않는다. shear Unsupported, Static root를 Static 아닌
    // 부모에 붙임 InvalidArgument, 부모를 읽지 못함 StaleHandle, 할당 실패.
    Result<void> CollectActorGroups(detail::ActorBatch& batch) noexcept;
    // Actor·Component 레코드와 Entity 색인을 만들고 타입 규칙을 본다. 실패하면 ForgetActorBatch로
    // 되돌린 뒤 그 오류다.
    Result<void> RecordActorBatch(detail::ActorBatch& batch) noexcept;
    void ForgetActorBatch(detail::ActorBatch& batch) noexcept;
    // 손상 정리(null Component·밖 root·끊은 부착) → 부착 재구성 → 수명이다. 구간이 없으면 Actor마다
    // FinishSpawning하고 실패한 Actor 수를, 구간이 있으면 구간마다 원자적으로 깨우고 켜서(12.2.2절)
    // 실패한 구간 수를 돌려준다(groupFailed에 구간마다 1).
    uint32 FinishActorBatch(detail::ActorBatch& batch, Span<uint8> groupFailed = {}) noexcept;
    // FinishActorBatch의 앞 단계(손상 정리·부착 재구성)와 뒤 단계(수명)다. Level 편입은 그 사이에
    // WorldSettings를 먼저 생성 마친다(Docs/Design/WorldSettings 2.5절). 앞 단계는 한 번만 부른다.
    void RebuildActorBatchGraph(detail::ActorBatch& batch) noexcept;
    // 레벨 Transform을 묶음 Scene Component의 relative에 적용한다(Docs/Design/Prefab 16.42.2절 T2 —
    // 정리 뒤 최종 부모 기준, 알림 없음). 부착 재구성 전에 부른다.
    void ApplyLevelTransformToBatch(detail::ActorBatch& batch,
                                    const Transform& levelTransform) noexcept;
    // 레벨이 준 Actor를 깨우기 전에 저장 상태 접점에 알리고, 지울 것을 지우고 옮길 것을 옮긴다
    // (Docs/Design/SaveGame.ko.md 7.1절 SV-D28·D29). 부착 재구성 뒤, 수명 앞에 부른다.
    void ReceiveSavedActorState(detail::ActorBatch& batch) noexcept;
    // 부모 없는 root를 World 위치 world에 둔다(등록 전 — 알림 없음).
    void PlaceSavedRoot(ObjectHandle root, const Transform& world) noexcept;
    uint32 FinishActorBatchLifetimes(detail::ActorBatch& batch,
                                     Span<uint8> groupFailed = {}) noexcept;
    // group번째 구간의 수명이다(12.2.2절 — Actor는 first부터 count개). 실패면 구간 Actor를 모두
    // 파괴 요청하고 거짓이다.
    bool FinishActorGroup(detail::ActorBatch& batch, usize group, usize first,
                          usize count) noexcept;
    // FinishSpawning에서 actor를 기다리던 연결을 채우는 일을 뺀 것이다.
    Result<void> StartSpawnedActor(ObjectHandle actor) noexcept;
    // FinishSpawning의 깨우기 단계다(Spawn Transform → 등록 → PreAwake → OnAwake → Component →
    // PostAwake. OnRegister가 만든 root는 등록 뒤에, OnAwake가 만든 root는 Component 단계 전에
    // Spawn Transform을 받는다). 성공하면 켜기가 남았는지다(참이면 finishing을 켠 채 돌아오고
    // ActivateActor가 끈다 — 편집 World·파괴 대기는 거짓). 실패면 Actor를 정리했고 그 오류다.
    Result<bool> AwakenActor(ObjectHandle actor) noexcept;
    // 막힌 자리에 만든 actor를 옮긴다(Docs/Design/PhysicsModule 5.7절). 만들지 않아야 하면
    // Warning을 남기고 NotFound다. 옮기는 동안 겹침 알림이 actor를 없앨 수 있다.
    Result<void> SettleSpawnedActor(ObjectHandle actor, SpawnCollisionMethod method) noexcept;
    // FinishSpawning의 켜기 단계다(Initialized → 활성이면 OnEnable → 시작 큐). AwakenActor가 참을
    // 돌려준 Actor에만 부른다. 생성 중 Enable이 외부 통로에서 Faulted면 Actor를 정리하고 그
    // 실패(DependencyFailed)다.
    Result<void> ActivateActor(ObjectHandle actor) noexcept;
    // 편집 World Level 배열의 at부터 끝까지 Actor 레코드 위치를 다시 적는다.
    void RenumberLevelPositions(ObjectHandle level, usize at) noexcept;

    // --- Tick 의존 선언(WorldTickDependencies.cpp) ---

    struct TickDependency {
        TickPoint point;
        uint8 sources = 0;
    };

    // (객체, hook) 하나의 선언이다. 등록 여부와 무관하게 의존 선언 전체를 담아 순환 검사와 늦은
    // 등록의 적용에 쓴다. 해제된 객체를 가리키는 항목은 다음 선언·적용 때 지운다.
    struct TickDeclarations {
        explicit TickDeclarations(Allocator& allocator) noexcept
            : prerequisites(allocator), dependents(allocator) {
        }

        TickPoint self;
        Array<TickDependency> prerequisites;
        Array<TickPoint> dependents;
        uint32 mark = 0;
    };

    // 순환이라 걸지 않은 자동 간선이다. 막던 간선이 없어지면 건다(15.3절 ERD254).
    struct SkippedTickEdge {
        TickPoint dependent;
        TickPoint prerequisite;
        uint8 sources = 0;
    };

    struct EngineStageSlot {
        EngineStageFunction function = nullptr;
        void* user = nullptr;
    };

    static uint64 TickPointKey(const TickPoint& point) noexcept;
    bool IsTickPointAlive(const TickPoint& point) const noexcept;
    TickHandle RegisteredTick(const TickPoint& point) const noexcept;
    // 이 World의 Actor·Component의 Tick 설정을 읽는다(아니면 StaleHandle). 판정용 실효
    // 설정이다(통로 hook 비트가 켠 hook 포함).
    Result<TickSettings> ReadTickSettings(ObjectHandle object) noexcept;
    // 실행 중 setter가 바꾼 필드 하나만 저장된 Tick 설정에 쓴다(실효 설정을 통째로 쓰면 통로만 원한
    // hook이 저장 값에 켜진다 — ScriptRuntime 12장 15절 b2d 정정).
    enum class TickSettingField : uint8 {
        Phase,
        Priority,
        Interval
    };
    Result<void> WriteTickSetting(ObjectHandle object, TickSettingField field,
                                  const TickSettings& source) noexcept;
    void PruneTickDeclarations(TickDeclarations& node) noexcept;
    // 순환이라 걸지 않은 자동 간선을 기억한다. 처음이면 경고한다. 오류: 할당 실패.
    Result<void> SkipTickPrerequisite(const TickPoint& dependent, const TickPoint& prerequisite,
                                      TickEdgeSource source) noexcept;
    // 기억한 간선에서 source를 뺀다. 기억하지 않았으면 거짓이다.
    bool ForgetSkippedTickEdge(const TickPoint& dependent, const TickPoint& prerequisite,
                               TickEdgeSource source) noexcept;
    // 앞서 부른 뒤로 간선이 없어졌으면, 기억한 간선 가운데 이제 순환이 아닌 것을 건다. 단계를
    // 시작하기 전에 부른다. 떼는 자리에서 바로 걸면, 다시 붙이는 도중에 옛 간선이 새 부착보다 먼저
    // 걸린다.
    void RetrySkippedTickEdges() noexcept;
    Result<bool> TickDeclarationReaches(const TickPoint& from, const TickPoint& to) noexcept;
    void WarnTickCycle(const TickPoint& before, const TickPoint& after, bool automatic) noexcept;
    // 막 등록한 지점 self(handle)에 선언된 의존(양방향)을 스케줄러에 건다. primary가 있으면 그
    // 객체의 등록 중인 주 hook 배열이다(같은 객체의 주 hook을 레코드 사본 대신 여기서 찾는다).
    void ApplyTickDeclarations(const TickPoint& self, TickHandle handle,
                               const TickHandle* primary) noexcept;
    // 의존 선언 판정: 그 지점의 hook을 받는지다(주 hook은 실효 Tick 설정, 보조 항목은 선언 비트).
    // 이 World의 대상이 아니면 StaleHandle이다.
    Result<bool> IsTickPointDeclared(const TickPoint& point) noexcept;
    // 파괴 대기(PendingDestroy)인 Actor·Component다.
    bool IsTickTargetDestroying(ObjectHandle object) noexcept;
    // 파괴되는 객체의 선언을 지운다(다른 선언의 참조는 다음 정리 때 지운다).
    void ForgetTickDeclarations(ObjectHandle object) noexcept;
    // SceneComponent 부모가 바뀌었다(자식 hook → 부모 같은 hook 간선, UE AttachToComponent).
    void UpdateAttachmentTicks(ObjectHandle child, ObjectHandle oldParent,
                               ObjectHandle newParent) noexcept;
    Result<void> RunEngineStage(EngineStage stage, TickPhase phase,
                                const TickPhaseFrame& frame) noexcept;
    // 물리 장면의 미룬 kinematic 갱신을 꺼내 컴포넌트마다 반영시킨다(UE StartFrame의
    // UpdateKinematicsOnDeferredSkelMeshes — PhysicsModule 9.9.6절).
    void FlushDeferredKinematicUpdates() noexcept;
    static void CloseOuterSubsystems(World& world) noexcept;
    // Spawn 인자 Transform을 root에 쓴다(FinishSpawning — UE MultiplyWithRoot).
    Result<void> ApplySpawnTransform(ObjectHandle actor) noexcept;
    // Actor::SetOwner·SetInstigator·SetLifeSpan 구현이다.
    Result<void> SetActorOwner(ObjectHandle actor, ObjectHandle owner) noexcept;
    Result<void> SetActorInstigator(ObjectHandle actor, ObjectHandle instigator) noexcept;
    Result<void> SetActorLifeSpan(ObjectHandle actor, double seconds) noexcept;
    // LifeSpan 타이머를 건다(seconds > 0이고 Playing일 때 — 아니면 지금 타이머만 푼다).
    Result<void> ArmActorLifeSpan(ObjectHandle actor, double seconds) noexcept;
    // Actor의 hidden·actorEnableCollision·initialLifeSpan 필드를 장부 사본에 옮긴다.
    void SyncActorFlags(ObjectHandle actor) noexcept;
    // 숨김·충돌 마커가 바뀐 뒤의 효과다(Docs/Design/WorldSettings 3.4.1절): 가시성은
    // SceneComponent마다, 충돌은 Component마다 OnActorEnableCollisionChanged 뒤 overlap 한 번(맨 위
    // SceneComponent마다 — 시작 처리와 같다). 둘 다 먼저 장부 사본을 맞춘다.
    void ApplyActorVisibility(ObjectHandle actor) noexcept;
    void ApplyActorCollision(ObjectHandle actor) noexcept;
    // 만료된 LifeSpan Actor를 파괴한다(엔진 단계 Timers의 World 부분).
    void ExpireLifeSpans() noexcept;
    // 켜진 Component가 모두 시작 준비됐는지다.
    bool ComponentsReadyToStart(ObjectHandle actor) noexcept;

    struct LifeSpanEntry {
        double expiry = 0.0;
        uint64 sequence = 0;
        ObjectHandle actor;
    };

    // 게임 중에 만든 prefab 인스턴스를 저장 상태 접점에 알린다. World와 함께 저장할 Actor가 없으면
    // 아무것도 하지 않는다.
    void NotifyPrefabSpawned(const SpawnedPrefabInstance& spawned) noexcept;
    // 게임이 요청한 파괴다. 레벨이 준 Actor면 저장 상태 접점에 알린다. 만들기에 실패해 되돌리는
    // 파괴는 DestroyActorFor를 바로 부른다. 그래야 레벨이 다시 올라올 때 새로 만든다.
    Result<void> DestroyActorByGame(ObjectHandle actor) noexcept;
    // 정리 이유를 주는 DestroyActor다(먼저 정한 이유를 유지).
    Result<void> DestroyActorFor(ObjectHandle actor, EndPlayReason reason) noexcept;
    // --- WorldSettings 내부(WorldSettingsLevels.cpp) ---
    // actor가 장부 Level에 기록된 WorldSettings이고 생성을 마쳤으면 참이다(파괴 거부 대상).
    bool IsProtectedWorldSettings(ObjectHandle actor) const noexcept;
    // handle이 살아 있는(파괴 대기가 아닌) Actor면 그대로, 아니면 null이다.
    ObjectHandle LiveWorldSettings(ObjectHandle actor) const noexcept;
    // level 객체의 actors에서 WorldSettings 형 Actor를 센다(첫 것과 그 자리를 돌려준다).
    struct ListedWorldSettings {
        ObjectHandle first;
        uint32 firstIndex = 0;
        uint32 count = 0;
    };
    Result<ListedWorldSettings> FindListedWorldSettings(ObjectHandle level) noexcept;
    // level(장부에 있는 Level)에 설정 클래스의 WorldSettings를 spawn해 기록한다. front면 actors
    // 0번에 끼운다(편집 World).
    Result<ObjectHandle> SpawnLevelWorldSettings(ObjectHandle level, bool front) noexcept;
    // --- 레벨 스크립트 내부(WorldLevelScripts.cpp — LevelScript 11장) ---
    // actor가 장부 Level에 기록된 레벨 스크립트이고 생성을 마쳤으며 Level이 파괴 대기가 아니면
    // 참이다(파괴 거부 대상).
    bool IsProtectedLevelScript(ObjectHandle actor) const noexcept;
    // 보호된 레벨 스크립트의 파괴 요청을 거부한다(instance마다 Warning 한 번 — InvalidArgument).
    Result<void> RejectLevelScriptDestroy(ObjectHandle actor) noexcept;
    // 실행 취소로 기록하는 에디터 버튼 호출 안이면 객체 생성·파괴·편입을 거부한다(Docs/Design/
    // ScriptRuntime/55-EI13.ko.md 13b-D10 — Error 로그 뒤 Unsupported, 그 호출 전체가 실패한다).
    // 필드 기록으로는 되돌릴 수 없다. request는 로그에 쓸 요청 이름이다.
    Result<void> CheckEditorButtonChange(StringView request) noexcept;
    // actor가 그 Level의 레벨 스크립트면 Level의 levelScript 간선과 레코드를 비운다(4.4절 — 파괴
    // 대기에 넣을 때, 강한 간선이 회수를 막지 않게).
    void CutLevelScriptEdge(ObjectHandle actor) noexcept;
    // type이 등록된 LevelScript 파생 클래스인지다(추상 여부는 보지 않는다).
    bool IsLevelScriptClass(TypeId type) noexcept;
    // actor(LevelScript)의 Component에 PrimitiveComponent가 있으면 Error(LevelScriptCollider) 뒤
    // InvalidArgument다(LD18).
    Result<void> CheckLevelScriptComponents(ObjectHandle actor) noexcept;
    // actor가 LevelScript이고 type이 PrimitiveComponent 파생이면 Error(LevelScriptCollider) 뒤
    // InvalidArgument다(AddComponent — 11.4절, 만들기 전).
    Result<void> CheckLevelScriptComponentType(ObjectHandle actor, TypeId type) noexcept;
    // 레벨 편입 묶음의 레벨 스크립트를 검증하고 그 handle(없으면 null)을 돌려준다(11.5절 —
    // 바꾸지 않는다). 둘 이상·Level 필드 null인데 하나면 DuplicateLevelScript, 필드가 묶음의 것과
    // 다르면 LevelScriptNotInLevel, 충돌체면 LevelScriptCollider — 모두 Error 뒤 InvalidArgument.
    Result<ObjectHandle> CheckAdoptedLevelScript(const detail::ActorBatch& batch) noexcept;
    // Actor 묶음 편입(AdoptActors·RestoreActor)에 레벨 스크립트가 있으면 Error
    // (LevelScriptSpawnRejected) 뒤 InvalidArgument다(11.4절 — 레벨 편입·SetLevelScript만 만든다).
    Result<void> RejectLevelScriptBatch(const detail::ActorBatch& batch) noexcept;
    // 묶음의 레벨 스크립트 script에 PrimitiveComponent가 있으면 Error(LevelScriptCollider) 뒤
    // InvalidArgument다.
    Result<void> CheckLevelScriptBatchComponents(const detail::ActorBatch& batch,
                                                 const detail::BatchActor& script) noexcept;
    // RestoreLevelScript의 묶음이 레벨 스크립트 하나인지다(아니면 TypeMismatch, 충돌체면 위 오류).
    Result<void> CheckRestoredLevelScript(const detail::ActorBatch& batch) noexcept;
    // DestroyActor(actor, hold)·DestroyLevelScript의 공통 몸이다: 부분 트리를 hold에 등록하고 파괴
    // 대기에 넣는다. 레벨 스크립트면 간선을 끊는다(실패하면 다시 잇는다).
    Result<void> DestroyActorIntoHold(ObjectHandle actor, ObjectSlotHold& hold) noexcept;
    // RestoreActor·RestoreLevelScript의 공통 몸이다(levelScript면 레벨 스크립트만 받는다. 간선은
    // 호출자가 잇는다).
    Result<ObjectHandle> RestoreActorOrLevelScript(ObjectHandle level, Span<const uint8> snapshot,
                                                   Span<const ObjectHandle> imports,
                                                   const ObjectSlotHold& hold, uint32 position,
                                                   WorldRestoreLoaded onLoaded,
                                                   bool levelScript) noexcept;
    // level 레코드의 levelScript를 actor로 잇는다(Level::levelScript_ 대입 — 옛 간선은 대입이
    // 끊는다).
    Result<void> LinkLevelScript(ObjectHandle level, ObjectHandle actor) noexcept;
    // WorldSettings 값을 다시 읽는다(3.4.2절). sceneAttached면 중력이 같아도 장면에 넘긴다(접점을
    // 막 꽂았다 — 장면이 다른 World에서 왔을 수 있다).
    void RefreshSettingsValues(bool sceneAttached) noexcept;
    // value가 비정상이면(invalid) Warning을 한 번(같은 필드·같은 값이 이어지는 동안) 내고
    // replacement를, 아니면 value를 돌려준다. field는 SettingsNoteField 번호다.
    double CheckSettingValue(usize field, double value, bool invalid, double replacement) noexcept;
    // 맡은 값을 기본으로 되돌리고 Warning 기억을 지운다(Shutdown·초기화 실패 뒤).
    void ResetSettingsValues() noexcept;
    // 맡은 프레임 시간 범위를 게임 시계에 넣는다(3.4.5절 — 다시 읽기·전체 정리 뒤).
    void ApplyFrameTimeRange() noexcept;
    // 유효 WorldSettings가 마지막으로 알린 것과 다르면 listener를 hook 범위 안에서 부른다(정리
    // 중이면 기록만, 알리는 중이면 바깥 알림이 끝난 뒤 다시 본다).
    void NotifyWorldSettingsIfChanged() noexcept;
    // 레벨 listener를 hook 범위 안에서 더한 순서로 부른다(Docs/Design/Ignis 14.6.6절).
    void NotifyLevelListeners(ObjectHandle level, LevelChange change) noexcept;

    struct StreamingProviderEntry {
        IStreamingSourceProvider* provider = nullptr;
        ObjectHandle owner;
    };
    WorldStreamingMode streamingMode_ = WorldStreamingMode::BySources;
    bool isDedicatedServer_ = false;
    bool hasAuthority_ = true;
    // Actor와 Component 자신의 복제 필드와 RPC를 더한 수다(HasOwnNetMembers가 처음 쓸 때 정한다).
    static constexpr uint32 UnknownNetMembers = NumericLimits<uint32>::Max();
    uint32 actorNetMembers_ = UnknownNetMembers;
    uint32 componentNetMembers_ = UnknownNetMembers;
    StreamingBlocker streamingBlocker_ = nullptr;
    void* streamingBlockerOwner_ = nullptr;
    IStreamingCellLocator* streamingCellLocator_ = nullptr;
    Optional<StreamingBlockScope> requestedStreamingBlock_;
    // 제공자의 주인 객체가 살아 있는지다(주인이 없으면 참).
    bool IsStreamingSourceProviderAlive(const StreamingProviderEntry& entry) noexcept;
    // World API 밖에서 파괴된 Actor를 World 파괴로 돌린다(Tick·GC 앞 복구). Level의 WorldSettings면
    // Error를 남기고 정리한 뒤 알린다.
    void DestroyBypassedActor(ObjectHandle actor) noexcept;
    // AdoptLevel 본체다(공개 AdoptLevel은 실패하면 예약을 푼다).
    Result<LevelAdoption> AdoptLevelInternal(RootRef<Object>&& loaded,
                                             LevelAdoptOptions&& options) noexcept;
    // tickable WorldSubsystem의 OnTick을 부른다(엔진 단계 TickableSubsystems의 World 부분).
    void RunTickableSubsystems(const TickPhaseFrame& frame) noexcept;
    // 편집 프레임에 TickInEditor인 Subsystem만 돌린다(UpdateEditorFrame).
    void RunEditorTickableSubsystems() noexcept;
    void TickSubsystem(WorldSubsystem& subsystem, const TickPhaseFrame& frame) noexcept;
    // 모든 Subsystem의 OnFrameBegin을 초기화 차례로 부른다(Tick 처음 — 12.14.3절).
    void RunFrameBeginSubsystems(const TickPhaseFrame& frame) noexcept;
    // 모든 Subsystem의 OnPhaseBegin(begin 참)·OnPhaseEnd를 초기화 차례로 변경 창 안에서 부른다.
    void RunPhaseSubsystems(TickPhase phase, const TickPhaseFrame& frame, bool begin) noexcept;
    // 모든 Subsystem의 OnFrameEnd를 초기화 차례로 부른다(Tick 끝 — 15.4절).
    void RunFrameEndSubsystems(const TickPhaseFrame& frame) noexcept;
    // World API 밖에서 파괴(RequestDestroy·Object::Destroy)된 Actor·Component·Level을 찾아 World
    // 파괴로 돌린다(Actor는 DestroyActor, Component는 파괴 큐, Level은 DestroyLevel — 영구 Level은
    // Fatal). 하나라도 있으면 참.
    bool RepairBypassedObjects() noexcept;
    // Actor를 Level의 actors_에서 O(1)로 뗀다(끝 원소와 바꾼다).
    void DetachFromLevel(ObjectHandle level, const ActorRecord& record) noexcept;
    // RepairBypassedObjects가 파괴 요청 목록을 한 번에 꺼내는 수다.
    static constexpr usize RepairBatch = 64;
    // 새 객체의 타입이 클러스터 소속 조건(완전한 필드 배치)을 맞추는지다.
    static bool JoinsCluster(ConstructionContext& transaction, ObjectHandle object) noexcept;
    bool CanMutate() const noexcept;

    // 게임 hook(PreAwake·OnAwake·PostAwake·OnEnable·OnStart·OnDestroy)을 부르는 World인지다. 편집
    // World(WorldKind::Editor)는 등록과 시스템 상태까지만 한다(LevelPackage 6.6절 LP-W9, Prefab
    // D18 (가) — UE 편집기 World도 액터 초기화·BeginPlay를 하지 않는다).
    bool RunsGameplayHooks() const noexcept {
        return kind_ != WorldKind::Editor;
    }

    // SpawnActor·AddComponent가 만드는 객체가 Runtime 출처인지다(Docs/Design/Prefab 14.4절 — 게임
    // hook을 부르는 World에서 hook·Tick 안이거나 Playing·EndingPlay). Runtime 객체는 레벨·원형
    // 저장에서 빠진다.
    bool CreatesRuntimeObjects() const noexcept {
        return RunsGameplayHooks() &&
               (hookDepth_ != 0 || inTick_ || state_ == WorldState::Playing ||
                state_ == WorldState::EndingPlay);
    }

    // World registry의 WorldOnly 생성 키다(World 내부 생성과 허가가 쓴다).
    const void* CreationKey() const noexcept {
        return &creationKeyTag_;
    }

    Allocator& allocator_;
    // World registry의 WorldOnly 생성 키(RegistryPolicy::worldOnlyCreationKey)다. 이 멤버의 주소를
    // 키로 쓴다(World마다 다르다 — 실수 방지 장치이지 비밀이 아니다, LevelPackage 6.7절).
    uint8 creationKeyTag_ = 0;
    // 살아 있는 바깥 생성 허가 수다(Shutdown이 0이어야 한다).
    uint32 externalPermits_ = 0;
    // Shutdown이 불렸다(ShutdownRequested).
    bool shutdownRequested_ = false;
    // 외부 장부(BindActorLedger)다.
    ActorLedgerRelease ledgerRelease_ = nullptr;
    void* ledgerUser_ = nullptr;
    // 재생성 끝내기가 쥔 옛 Actor의 자리다(ScriptRuntime 32장 32.75절 c6a-D2): Entity Guid·Level·옛
    // handle, 목록과 끝내기 전 자리, 출처, 옮겨 둔 장부 칸, 새 Actor를 만들었는지·놓았는지.
    struct RegenerationSlot {
        Guid entity;
        ObjectHandle level;
        ObjectHandle actor;
        uint32 position = 0;
        bool spawnedList = false;
        bool transient = false;
        bool fromLevel = false;
        bool netPlaced = false;
        bool placementAnnounced = false;
        bool goneOnClients = false;
        bool netReceived = false;
        bool netReleased = false;
        bool movedByServer = false;
        ActorTransformTracking transformTracking = ActorTransformTracking::None;
        bool netStopped = false;
        bool netRefused = false;
#if ROCKS_WITH_EDITOR_DATA
        // 옛 Actor가 편집기가 잠시 보이는 Actor였다.
        bool editorPreview = false;
#endif
        bool prefabIndices = false;
        // 옛 Actor의 출처다. 받고 돌려주는 때는 netSubobjects와 같다.
        UniquePtr<detail::PrefabActorRecord> prefab;
        // 옛 Actor와 함께 복제하던 객체다. 옛 Actor를 정리하는 끝에 받는다. 자리를 채운 Actor가
        // 갖고, 채우기를 되돌리면 돌아온다.
        UniquePtr<Array<ObjectHandle>> netSubobjects;
        ObjectOrigin origin = ObjectOrigin::Default;
        uint32 ledgerEntry = 0;
        uint32 ledgerInstance = 0;
        bool filled = false;
        bool released = false;
        // 옛 Actor가 그 Level의 WorldSettings였다(Docs/Design/WorldSettings 2.5절 — 새 Actor는
        // 0번에 서고 Level 레코드의 WorldSettings가 된다).
        bool worldSettings = false;
        // 옛 Actor가 그 Level의 레벨 스크립트였다(LevelScript 11.7절 — LevelScript 파생만 채우고 새
        // Actor가 Level의 levelScript가 된다).
        bool levelScript = false;
        // 옛 Actor를 자식으로 만든 ChildActorComponent다(47.4절).
        ObjectHandle parentComponent;
        // 옛 Actor의 ActorRecord::derivedChild와 childNumber다.
        bool derivedChild = false;
        uint32 childNumber = 0;
        bool receivedChild = false;
        // 자리를 채운 새 Actor다(채우지 않았거나 되돌렸으면 null — 32.78절 c6a4-D2).
        ObjectHandle fresh;
    };
    // 배치 원소 타입별 hook이다(BindLevelPlacementHooks — 묶은 순서, 한도
    // MaxLevelPlacementHookTypes).
    struct PlacementHookEntry {
        TypeId type;
        LevelPlacementHooks hooks;
    };
    Array<PlacementHookEntry> placementHooks_{allocator_};
    // 배치 hook 실행 깊이다(0이 아니면 배치 API가 Busy).
    uint32 placementHookDepth_ = 0;
    // WorldDesc::objects가 생성 키를 줬다(World 키로 덮였다 — Initialize가 거부한다).
    bool registryPolicyConflict_ = false;
    // 레코드의 RootRef보다 먼저 생성되고 나중에 파괴되어야 하므로 레코드보다 앞에 선언한다.
    ObjectRegistry objects_;
    String name_;
    GameClock clock_;
    TickScheduler ticks_;
    SubsystemCollection<WorldSubsystem, World> subsystems_;
    WorldKind kind_ = WorldKind::Game;
    OuterSubsystemLookup outer_;
    bool outerOpen_ = false;
    BeginPlayDispatcher* beginPlayDispatcher_ = nullptr;
    bool dispatchingBeginPlay_ = false;
    bool beginPlayDispatched_ = false;
    // EndPlay로 게임 진행을 끝냈다(다시 BeginPlay하지 않는다).
    bool endedPlay_ = false;
    // LifeSpan 만료 최소 힙((만료 게임 시각, 설정 번호) 순 — 같은 시각은 먼저 설정한 것부터).
    Array<LifeSpanEntry> lifeSpans_{allocator_};
    uint64 lifeSpanCounter_ = 0;
    // IsTickable()이 참인 Subsystem이다(초기화 순서, Deinitialize 전에 비운다).
    Array<WorldSubsystem*> tickables_{allocator_};
    // Subsystem Tick 함수 handle이다(번호 = 초기화 순서 × SubsystemTickFunctionCount + 함수 —
    // 첫 등록 때 Subsystem 수만큼 잡는다, 종료가 비운다).
    Array<TickHandle> subsystemTicks_{allocator_};
    Span<const WorldSubsystemType> subsystemTypes_;
    TimeStepPolicy timeStep_;
    SlotArray<ActorRecord> actors_;
    // 움직인 것이다. 추적을 끈 것은 handle이 null이다. 넣지 못한 것은 레코드에 적고, 그런 것이
    // 있으면 Lost가 참이라 꺼낼 때 레코드를 훑는다.
    Array<MovedActor> movedActors_;
    Array<MovedComponent> movedComponents_;
    // 루트가 바뀐 것이다. 표시는 레코드에 있다.
    Array<ObjectHandle> rerootedActors_;
    uint64 moveMarks_ = 0;
    bool movedActorsLost_ = false;
    // Actor나 component를 추적한 적이 있다.
    bool tracksPlacements_ = false;
    bool movedComponentsLost_ = false;
    bool rerootedActorsLost_ = false;
    // 서버에서 용접된 것으로 받은 primitive의 수다. 0이면 기다리는 자손을 찾지 않는다.
    uint32 receivedWelds_ = 0;
    // ReportLocalMove가 이미 알린 타입이다.
    Array<TypeId> reportedLocalMoves_;
    HashMap<uint32, SlotHandle> actorIndex_;
    // 영속 Entity ID → Actor 색인이다(WorldEditing 2.3절 — Spawn·편입이 넣고 파괴 요청이 뺀다).
    HashMap<Guid, ObjectHandle> entityIndex_;
    // 셀 사이 참조 연결이다(AdoptEntityLinks).
    detail::EntityLinkTable entityLinks_{allocator_};
    // 대신하는 Actor와, 그때 그 Entity ID를 쥐고 있던 Actor다(ActorAdoptOptions::standsFor).
    struct EntityStandIn {
        ObjectHandle actor;
        ObjectHandle hidden;
        // 아직 시작을 마치지 않은 다음 것이다. 마치면 위의 둘이 된다. 실패하면 앞의 것이 그대로다.
        ObjectHandle nextActor;
        ObjectHandle nextHidden;
    };
    // 대신할 Entity ID로 찾는다. 보통 비어 있다. 담은 Actor가 모두 없어지면 지운다.
    HashMap<Guid, EntityStandIn> entityStandIns_{allocator_};
    EntityLinkFilter entityLinkFilter_ = nullptr;
    void* entityLinkFilterOwner_ = nullptr;
    // 지금 알리는 자리다. 물어 간 뒤에는 null이다(TakeEntityLinkNotice).
    ChangedEntityLink entityLinkNotice_{};
    // LevelRecord::entityLinksUnfinished인 Level이 있을 수 있다.
    bool entityLinksUnfinished_ = false;
    // 미룬 편집 효과가 있는 객체다(FlushDeferredEditEffects — WorldEditing 3.1절 3항).
    Array<ObjectHandle> pendingEditEffects_{allocator_};
    // 위 목록에 넣지 못한 객체가 있다.
    bool rescanEditEffects_ = false;
    Array<LevelRecord> levels_;
    // Level 객체의 슬롯 번호 집합이다(값은 쓰지 않는다). 파괴 요청 목록에서 Level을 Level 수에
    // 비례하는 훑기 없이 가려낸다(RepairBypassedObjects).
    HashMap<uint32, uint32> levelSlots_;
    // Component 색인이다(슬롯 번호 → ComponentRecord). AddComponent가 넣고 World 정리가 회수 요청
    // 직전에 뺀다. 우회 파괴로 Borrow를 얻을 수 없는 Component의 소유 Actor·Tick 등록을 찾는다.
    HashMap<uint32, ComponentRecord> componentRecords_;
    // Component 앵커다(슬롯 번호 → 앵커 Transform — SetComponentAnchor, Docs/Design/Prefab 14.6절).
    // 앵커를 가진 Component만 항목이 있고, Component 레코드를 뺄 때 같이 뺀다.
    HashMap<uint32, Transform> componentAnchors_;
    // Component 앵커 frame이다(슬롯 번호 → 항등이 아닌 frame — Docs/Design/Prefab 15.27절 PF6d2).
    // componentAnchors_에 항목이 있는 Component만 가지며 앵커와 함께 지운다.
    HashMap<uint32, ComponentAnchorFrame> componentAnchorFrames_;
    // AddComponent 이름의 Actor별 타입별 다음 번호다(Actor 슬롯 번호 → 타입마다 한 칸 — Prefab
    // 10.7절). AddComponent를 쓴 Actor만 항목을 가진다(1M Actor 기록이 칸을 따로 지지 않게).
    // Actor 기록을 뺄 때 같이 뺀다. 타입 수가 작아 칸 찾기는 선형 탐색이다.
    HashMap<uint32, Array<ComponentNameCounter>> componentNameCounters_;
    ObjectHandle persistentLevel_;
    Array<ObjectHandle> pendingStart_;
    Array<ObjectHandle> pendingComponentStart_;
    Array<ObjectHandle> destroyActors_;
    Array<ObjectHandle> destroyComponents_;
    // 부모와의 연결이 끊겨 보이는지를 다시 알릴 Actor다(ShowDetachedChildren).
    Array<ObjectHandle> detachedChildren_;
    // 재생성으로 부모와 끊긴 받은 자식이다. 참조 교체가 끝나면 비운다.
    Array<ObjectHandle> heldChildren_;
    // 재생성 끝내기가 쥔 자리 테이블이다(RegenerationSlot).
    Array<RegenerationSlot> regenerationSlots_;
    // 지금 재생성 묶음이 끝낸 Actor·component다(IsEndedForRegeneration — 32.79절 c6b-D1).
    HashSet<ObjectHandle> regenerationEnded_;
    // 그 가운데 배치 번호가 있던 component다. 비우는 때도 같다.
    struct RegeneratedPlacement {
        ObjectHandle component;
        uint16 placedIndex = 0;
        uint32 placedLayout = 0;
        // 끝낼 때 서버에서 받던 것과, 서버가 옮기던 것이다.
        bool received = false;
        bool movedByServer = false;
    };
    Array<RegeneratedPlacement> regenerationPlaced_;
    // 재생성 handle 옮기기의 장부 밖 listener다(등록 순서 — 31장 32.65절 c5d2-D3).
    struct RegenerationListenerEntry {
        RegenerationHandleListener listener = nullptr;
        void* owner = nullptr;
    };
    Array<RegenerationListenerEntry> regenerationListeners_;
    // 재생성 준비 listener다(더한 순서).
    struct RegenerationPrepareEntry {
        RegenerationPrepareListener listener = nullptr;
        void* owner = nullptr;
    };
    Array<RegenerationPrepareEntry> regenerationPrepareListeners_;
    // NotifyRegenerationPrepare가 listener를 부르는 중이다.
    bool preparingRegeneration_ = false;
    // RemapRegeneratedHandles가 listener를 부르는 중이다(더하기·지우기 Busy).
    bool remappingHandles_ = false;
    // WorldSettings(Docs/Design/WorldSettings 2장): 만들 클래스, 주 Level, 예약한 Level과 그
    // WorldSettings, 마지막으로 알린 유효 것, listener.
    TypeId worldSettingsType_;
    ObjectHandle mainLevel_;
    ObjectHandle reservedLevel_;
    ObjectHandle reservedWorldSettings_;
    ObjectHandle notifiedWorldSettings_;
    struct WorldSettingsListenerEntry {
        WorldSettingsListener listener = nullptr;
        void* owner = nullptr;
    };
    Array<WorldSettingsListenerEntry> worldSettingsListeners_;
    bool notifyingWorldSettings_ = false;
    struct LevelListenerEntry {
        LevelListener listener = nullptr;
        void* owner = nullptr;
    };
    Array<LevelListenerEntry> levelListeners_;
    struct LevelReloaderEntry {
        LevelReloader reloader = nullptr;
        void* owner = nullptr;
    };
    Array<LevelReloaderEntry> levelReloaders_;
    // reloader를 부르는 중이다(더하기·빼기 Busy).
    bool askingReloaders_ = false;
    // SetKeepsPlacedNetActors
    bool keepsPlacedNetActors_ = false;
    // SetKeepsPrefabOrigins
    bool keepsPrefabOrigins_ = false;
    uint64 placedRevision_ = 1;
    bool notifyingLevels_ = false;
    Array<StreamingProviderEntry> streamingProviders_;
    bool collectingStreamingSources_ = false;
    struct LoadQueryEntry {
        LoadQuery query = nullptr;
        void* owner = nullptr;
    };
    Array<LoadQueryEntry> loadQueries_;
    // 묻는 중이다(더하기·빼기 Busy).
    bool askingLoadQueries_ = false;
    // 맡아 둔 유효 WorldSettings 값(3.4.2절)과 비정상 값 Warning 기억(필드마다 마지막 값의
    // bit — 같은 값이 이어지는 동안 한 번)이다.
    WorldSettingsValues settingsValues_;
    // settingsValues_를 읽은 WorldSettings다(플레이 중 고정하는 값이 새 설정인지 견준다).
    ObjectHandle settingsValuesSource_;
    struct SettingsNote {
        uint64 bits = 0;
        bool active = false;
    };
    static constexpr usize SettingsNoteFields = 6;
    SettingsNote settingsNotes_[SettingsNoteFields];
    // 전체 정리(EndPlay·Shutdown·초기화 실패)·World API 밖 파괴 복구·재생성 끝내기가 Level의
    // WorldSettings·레벨 스크립트 파괴를 허용하는 동안 참이다(WorldSettings 2.5절 파괴 경로 테이블,
    // LevelScript 11.4절).
    bool levelActorTeardown_ = false;
    // 맵을 채우는 중이다(MapDesc::populate — SetPopulating).
    bool populating_ = false;
    GcBudget gcBudget_;
    WorkerScheduler* gcScheduler_ = nullptr;
    // 설정 문맥과 그 안의 이 World 범위다(WorldDesc::settings — 없으면 Global).
    config::ConfigContext* settings_ = nullptr;
    // 계층 태그 사전이다(빌림 — WorldDesc::tags).
    const tags::TagDictionary* tags_ = nullptr;
    // 물리 장면 접점이다(빌림 — PhysicsWorldSubsystem이 소유).
    PhysicsScene* physicsScene_ = nullptr;
    // 지금 쥐고 있는 것이다. 스택에 있다.
    MovementEventHold* movementEventHold_ = nullptr;
    // 내비게이션 접점이다(빌림 — NavigationWorldSubsystem이 소유).
    NavigationSystem* navigationSystem_ = nullptr;
    // 저장 상태 접점이다(빌림 — WorldSaveSubsystem이 소유).
    WorldSaveSource* saveSource_ = nullptr;
    // 스크립트 객체 host다(빌림 — ScriptWorld의 ScriptWorldSubsystem이 소유).
    ScriptObjectHost* scriptObjectHost_ = nullptr;
    // body 물리 재질 해석 접점이다(빌림 — BodyMaterialResolverSubsystem이 소유).
    BodyMaterialResolver* bodyMaterialResolver_ = nullptr;
    // 광원 렌더 장면 접점이다(빌림 — RenderSceneSubsystem이 소유).
    RenderLightScene* renderLightScene_ = nullptr;
    RenderVisualizerScene* renderVisualizerScene_ = nullptr;
    RenderTerrainScene* renderTerrainScene_ = nullptr;
    RenderMaterialScene* renderMaterialScene_ = nullptr;
    // Physics 단계의 고정 스텝 루프 안이다(InFixedSteps).
    bool inFixedSteps_ = false;
    // 이번 Tick의 Physics 고정 스텝 루프가 끝났다(FramePhysicsPending).
    bool framePhysicsDone_ = false;
    cvar::CVarScopeId cvarScope_{};
    CollisionProfileTable collisionProfiles_;
    StepPlan lastStep_;
    // 마지막으로 그린 프레임의 카메라 위치다(SetViewLocations).
    Array<Vec3d> viewLocations_{allocator_};
    WorldState state_ = WorldState::Created;
    uint32 hookDepth_ = 0;
    // hook 깊이를 기록하는 엔진 단계(ScriptFrameEnd·LevelStreaming) 밖이라는 표시 값이다.
    // 스크립트 프레임 끝 엔진 단계를 도는 동안 그 단계의 hook 깊이다(아니면 NoEngineStageDepth —
    // EndActorsForRegeneration이 이 깊이에서만 Tick 안을 허용한다, ScriptRuntime 30장 32.40절).
    static constexpr uint32 NoEngineStageDepth = NumericLimits<uint32>::Max();
    uint32 frameEndHookDepth_ = NoEngineStageDepth;
    // 레벨 편입 엔진 단계를 도는 동안 그 단계의 hook 깊이다(아니면 NoEngineStageDepth —
    // AdoptLevel이 이 깊이에서만 Tick 안을 허용한다, 15.4절 ERD169).
    uint32 levelStreamingHookDepth_ = NoEngineStageDepth;
    // Subsystem Initialize 구간의 hook 깊이다(그 밖이면 0 — BindActorLedger가 이 깊이를 허용한다).
    // 예외는 Initialize만을 위한 것이다: 실패 되돌림의 Deinitialize도 같은 깊이에서 돌지만 장부를
    // 묶지 않는다(풀기만 한다 — UnbindActorLedger는 hook 안에서도 된다).
    uint32 subsystemInitHookDepth_ = 0;
    bool inTick_ = false;
    bool gcPending_ = false;
    bool destroyedDuringCycle_ = false;
    WorldGcSchedule gcSchedule_;
    // 마지막 전체 수집 뒤 실제 경과 시간(초)이다(FullCollection 간격 — Tick의 unscaled delta 합).
    double secondsSinceFullCollection_ = 0.0;
    // 이번 Tick에 넘긴 실제 경과 시간(초)이다.
    double lastRealDeltaSeconds_ = 0.0;
    // 전체 수집 요청 마커다(0·1, platform atomic — 다른 스레드가 세우고 게임 스레드가 소비한다).
    uint32 fullCollectionRequested_ = 0;
    // 회수 대기를 프레임마다 나눠 회수하는 중이다(끝날 때 한 번 기록한다).
    bool drainingDeferred_ = false;
    // 전체 수집을 했고 그 회수가 끝나면 TrimMemory를 부를 차례다.
    bool trimPending_ = false;
    uint32 componentCount_ = 0;
    uint64 lightRevision_ = 0;
#if ROCKS_WITH_EDITOR_DATA
    uint64 outlinerListRevision_ = 0;
#endif
    uint64 spawnedTotal_ = 0;
    // 난수 seed와 안정 key 순번이다(RandomSeedOf).
    uint64 seed_ = 0;
    uint64 runtimeSpawns_ = 0;
    uint64 respawns_ = 0;
    uint64 looseRandomSeeds_ = 0;
    uint64 destroyedTotal_ = 0;
    uint64 phaseNanoseconds_[TickPhaseCount] = {};
    uint64 tickNanoseconds_ = 0;
    uint32 skippedTicks_ = 0;
    uint32 repairedBypasses_ = 0;
    uint32 externalLifecycleFailures_ = 0;
    // 클래스 Tick 기본값이 무효 결과를 낸 타입이다(경고를 타입마다 한 번 — EI3b1d).
    Array<TypeId> invalidTickDefaultTypes_{allocator_};
    uint32 deferredDestroyFrames_ = 0;
    // 지금 이어지는 넘김의 프레임 수다(0이면 넘김 없음 — 끝날 때 요약 경고에 쓴다).
    uint32 destroyCarryFrames_ = 0;
    // 지연 변경 큐다(7.4절 ERD104): 모으는 쪽과 적용 중인 round(적용 중 요청은 모으는 쪽 — 다음
    // round). 용량은 생성 경로가 미리 잡는다(ReserveDeferredChanges).
    Array<DeferredChange> deferredChanges_{allocator_};
    Array<DeferredChange> applyingChanges_{allocator_};
    uint32 scriptEntryDepth_ = 0;
    // 스크립트가 돌아온 뒤에 부를 것이다(ERD221).
    struct AfterScriptCallRequest {
        AfterScriptCall run = nullptr;
        void* context = nullptr;
    };

    Array<AfterScriptCallRequest> afterScriptCalls_{allocator_};
    bool runningAfterScriptCalls_ = false;
    // 요청이 한도를 넘어 남은 뒤 아직 비지 않았는지다(경고를 한 번만 한다).
    bool afterScriptCallsCarried_ = false;
    uint32 changeWindowDepth_ = 0;
    // 활성 전환 깊이(ActivationScope)다.
    uint32 activationDepth_ = 0;
    uint32 changeTerminationDepth_ = 0;
    bool changeApplying_ = false;
    // 적용이 round 상한을 다 써 남긴 누적 횟수와 지금 이어지는 넘김 횟수다(0이면 넘김 없음).
    uint32 deferredChangeApplies_ = 0;
    uint32 changeCarryApplies_ = 0;
    // (객체 slot × 4 + hook) → 선언이다. 순환 검사 방문 번호와 탐색 스택은 재사용한다.
    HashMap<uint64, TickDeclarations> tickDeclarations_{allocator_};
    uint32 tickDeclarationMark_ = 0;
    Array<SkippedTickEdge> skippedTickEdges_{allocator_};
    // 간선이 없어져 skippedTickEdges_를 다시 볼 것인지다.
    bool retriesSkippedTickEdges_ = false;
    Array<TickPoint> tickDeclarationStack_{allocator_};
    EngineStageSlot engineStages_[EngineStageCount];
    uint32 engineStageFailures_ = 0;
    // 외부 물리 관찰자와 그 context다(SetExternalPhysicsObserver).
    ExternalPhysicsObserver physicsObserver_ = nullptr;
    void* physicsObserverContext_ = nullptr;
    // 소음 처리기와 그 context다(SetNoiseHandler).
    NoiseHandler noiseHandler_ = nullptr;
    void* noiseHandlerContext_ = nullptr;
    // Actor 관찰자다(AddActorObserver). 알리는 도중에 뺀 것은 observer를 비워 두고, 가장 바깥
    // 알림이 끝난 뒤 목록에서 지운다.
    struct ActorObserverEntry {
        ActorObserver observer = nullptr;
        void* context = nullptr;
    };
    Array<ActorObserverEntry> actorObservers_{allocator_};
    uint32 actorNoticeDepth_ = 0;
    bool actorObserversRemoved_ = false;
    // 시스템 상태를 다시 만들 Component다(MarkSystemStateDirty — 23.2절).
    Array<ObjectHandle> systemStateUpdates_{allocator_};
    // 후처리 소스다(PostProcessSources).
    Array<ObjectHandle> postProcessSources_{allocator_};
    // 기본이 아닌 물리 볼륨이다(AddPhysicsVolume — 35.14절).
    Array<ObjectHandle> physicsVolumes_{allocator_};
    uint64 engineStageNanoseconds_[EngineStageCount] = {};
};

} // namespace rocks

ROCKS_DECLARE_NATIVE_TYPE_KEY(rocks::World, ROCKS_WORLD_API)
