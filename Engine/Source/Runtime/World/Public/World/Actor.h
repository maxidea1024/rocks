#pragma once

#include <Base/Compiler.h>
#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Color.h>
#include <Core/Math/Rotator.h>
#include <Core/Math/Vector3.h>
#include <Core/Optional.h>
#include <Core/Text/Name.h>
#include <Meta/Annotations.h>
#include <Object/AssetId.h>
#include <Object/ClassRef.h>
#include <Object/Event.h>
#include <Object/NativeClass.h>
#include <Object/ObjectRefArray.h>
#include <Object/ObjectRefs.h>
#include <Object/SoftObjectRef.h>
#include <World/ActorReplication.h>
#include <World/Component.h>
#include <World/Physics/HitResult.h>
#include <World/Physics/SpawnCollisionMethod.h>
#include <World/Pointer/PointerHit.h>
#include <World/WorldTypes.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Object/EditChange.h>
#endif

namespace rocks {

namespace detail {
struct LevelGraphTestAccess;
struct LevelStripAccess;
struct EntityRemapAccess;
class VanishedComponentRelocation;
} // namespace detail

class ActorDuplicateContext;
class SceneComponent;

// World에 배치되는 게임플레이 객체의 기반이다. World가 생성하고 Level이 소유하며, Actor는 자기
// Component를 소유한다.
//
// 사용 예(리플렉션 base(Actor)·SceneComponent를 쓰는 TU는 그 타입의 생성 헤더를 먼저 include한다):
//   #include <World/Actor.generated.h>
//
//   class Spinner final : public Actor {
//       ROCKS_NATIVE_TYPE(Spinner, Actor, 0x...ull, 0x...ull)
//   public:
//       explicit Spinner(Allocator& allocator) noexcept : Actor(allocator) {
//           PrimaryTick().tick = true;            // OnTick을 받는다
//       }
//       Result<void> OnAwake() noexcept override {
//           auto root = GetWorld().AddComponent<SceneComponent>(Handle());
//           if (!root) {
//               return Result<void>::Failure(root.Error());
//           }
//           return SetRootComponent(root.Value());
//       }
//       void OnTick(const TickContext& context) noexcept override {
//           angle += context.deltaSeconds;
//       }
//       double angle = 0.0;
//   };
//
//   RegisterNativeClass<Spinner>(types);                 // World 기본 타입 등록 뒤
//   auto spawned = world.SpawnActor<Spinner>();          // OnAwake·OnEnable까지 실행
//   if (spawned) {
//       auto destroyed = world.DestroyActor(spawned.Value());   // 프레임 끝에 OnDestroy·회수
//   }
//
// (OnAwake의 AddComponent는 실행 중 추가 예다. 클래스가 늘 갖는 Component는 아래처럼 선언한다 —
// 저장·로드·prefab이 같은 Component를 되살린다.)
//
// 선언 subobject 예(리플렉션 클래스 — Docs/Design/Prefab 10절, UE CreateDefaultSubobject):
//   ROCKS_CLASS()
//   class Lamp : public Actor {
//       ROCKS_GENERATED_BODY()
//   public:
//       using Actor::Actor;
//       // bulb를 Stationary로 둔다(정의는 Lamp.generated.h를 include한 cpp):
//       //   return context.With(&Lamp::bulb, [](PointLightComponent& light) noexcept {
//       //       light.SetMobility(ComponentMobility::Stationary);
//       //       return Result<void>::Success();
//       //   });
//       static Result<void> InitSubobjectDefaults(SubobjectDefaultsContext& context) noexcept;
//   protected:
//       ROCKS_PROPERTY(Subobject, Root) ObjectRef<SceneComponent> base;
//       ROCKS_PROPERTY(Subobject) ObjectRef<PointLightComponent> bulb;   // base에 붙는다
//   };
//
//   auto lamp = world.SpawnActor<Lamp>();   // base·bulb가 Actor와 같은 트랜잭션에서 생긴다
//
// 리플렉션(Docs/Design/ReflectionFoundations.ko.md 9.1절): WorldOnly 리플렉션 클래스다. 영속
// 필드는 components(소유 Component 목록 — 강한 GC 간선), rootComponent(대표 SceneComponent —
// 늘 components 안에 있는 강한 참조), enabled이고 모두 ReadOnly다(경로·리플렉션 쓰기가 World 장부 —
// ActorRecord·hook·Tick 등록 — 를 우회하지 않게)와 tickSettings(Tick 설정 — 생성자 값은 클래스
// 기본값, 시작 때 한 번 등록하므로 시작 뒤 변경은 반영하지 않는다)다. World 포인터·소속 Level·
// Tick 등록 handle은 ROCKS_NATIVE(저장하지 않는 런타임 상태)다. 영속 상태를 더하는 파생은
// ROCKS_CLASS(WorldOnly 상속)로 리플렉션 헤더에 선언하고, 영속 상태가 없는 런타임 전용 파생은
// 위처럼 ROCKS_NATIVE_TYPE으로 둔다(그 객체는 리플렉션 조상 배치로 저장된다 — 파생 C++ 멤버는
// 저장하지 않는다, Object/NativeClass.h).
//
// 소유: Level이 Actor를, Actor가 자기 Component를 강한 GC 간선 목록(ObjectRefArray)으로 소유한다.
// native 파생 클래스가 다른 객체로의 강한 간선(ObjectRef·ObjectRefArray)을 더하면
// `void Trace(TraceVisitor&) const noexcept`를 선언해 자기 필드만 방문한다. 리플렉션 기반(Actor)의
// 간선은 RegisterNativeClass가 생성 Trace로 방문한다(Super::Trace를 부르지 않는다 — Actor에는 손
// Trace가 없다).
//
// 수명(ActorState 참고):
// - 생성자에서는 World에 연결되기 전이다. GetWorld()·Handle() 기반 API를 쓰지 않는다. 기본값과 Tick
//   설정만 채운다. 실패할 수 있는 초기화는 OnAwake에서 한다.
// - hook 순서: OnAwake -> OnEnable(활성일 때) -> OnStart(시작 단계, 활성일 때) -> OnTick… ->
//   OnDisable(활성이었을 때) -> OnDestroy. OnDestroy는 OnAwake가 성공한 Actor에만 호출한다.
//   Component와 섞인 전체 순서는 World 설명을 참고한다.
// - 소멸자는 저장소 회수(GC) 시점에 불린다. World·다른 객체·에셋 관리자를 호출하지 않는다. 외부
//   자원은 OnDestroy에서 반환한다.
// - 객체 포인터는 World가 준 Borrow 범위(hook 호출 중, World::With 콜백 안)에서만 쓴다. 다른 객체는
//   ObjectHandle로 보관하고 필요할 때 World::With로 접근한다.
// - World 장부 밖 객체(그래프 로드 등 World::SpawnActor 밖에서 만든 Actor — HasWorld()가 거짓)는
//   레벨 편입(EngineRuntime 문서 4.6절) 전까지 World API를 쓰지 못한다: SetRootComponent·Destroy는
//   InvalidArgument다.
//
// - 선언 subobject(Docs/Design/Prefab 10절 — UE CreateDefaultSubobject 대응): 파생은
//   `ROCKS_PROPERTY(Subobject[, Root][, AttachParent="필드"]) ObjectRef<T>` 필드로 클래스가 늘 갖는
//   Component를 선언한다. SpawnActor가 Actor와 같은 트랜잭션에서 만들어(Outer = Actor, 이름 = 필드
//   도구 이름) components 목록 앞에 표 순서로 넣고, Root면 rootComponent에도 넣는다. 값 기본값은
//   static `InitSubobjectDefaults(SubobjectDefaultsContext&)`가 정한다.
//
// 스레드: World의 게임 스레드에서만 접근한다.
ROCKS_CLASS(WorldOnly, ScriptExtensible, SubobjectList = "components",
            SubobjectRoot = "rootComponent")
class ROCKS_WORLD_API Actor : public Object {
    ROCKS_GENERATED_BODY()

public:
    // allocator는 Registry allocator다(Object 생성 시 주입). 파생 클래스 생성자도 받아서 넘긴다.
    explicit Actor(Allocator& allocator) noexcept
        : actorHit(allocator), actorOverlapBegan(allocator), actorOverlapEnded(allocator),
          actorPointerPressed(allocator), actorPointerReleased(allocator),
          actorPointerEntered(allocator), actorPointerLeft(allocator), components_(allocator),
          tags_(allocator)
#if ROCKS_WITH_EDITOR_DATA
          ,
          label_(allocator), worldLayers_(allocator), hlodLayer_(allocator)
#endif
    {
    }

    virtual ~Actor() noexcept = default;

    // 소유한 Component의 handle 목록이다(추가 순서). 이 Actor의 Borrow 범위에서만 쓰며 Component
    // 추가·제거 후에는 다시 얻는다. World가 만든 목록에는 null이 없지만 로드된 목록에는 있을 수
    // 있다(Required는 로드에서 진단만 한다).
    Span<const ObjectHandle> Components() const noexcept {
        return components_.View();
    }

    // 소속 World다. Spawn이 연결한 뒤에만 유효하다(생성자 안이나 World 장부 밖 객체에서는 Fatal —
    // 확인이 필요하면 HasWorld).
    World& GetWorld() const noexcept;

    bool HasWorld() const noexcept {
        return world_ != nullptr;
    }

    // 소속 Level이다(Spawn 시 정해지며 바뀌지 않는다). World 연결 전이면 null handle이다.
    ObjectHandle GetLevel() const noexcept {
        return level_;
    }

    // 영속 Entity ID의 저장 값이다(Docs/Design/WorldEditing.ko.md 2.1절). Spawn이
    // 발급하고(SpawnParams:: entityGuid로 이어받기), 레벨 로드가 유지한다. 바꿀 수 없다. 레벨
    // 인스턴스로 편입한 Actor의 World 안 식별은 이 값이 아니라 World::GetEntityId다(인스턴스 결합
    // — 2.3절).
    Guid GetEntityGuid() const noexcept {
        return entityGuid_;
    }

    // 게임 중에 만든 이 Actor를 World 상태와 함께 저장하고 되살리는지다(Docs/Design/SaveGame.ko.md
    // 7절). 기본은 거짓이다. 레벨이 준 Actor에는 뜻이 없다(저장 표시 필드가 있으면 늘 저장한다).
    // prefab으로 만드는 Actor는 prefab 안에서 켜 둔다. 만든 뒤에 켜면 어느 prefab인지 알 수 없어
    // 저장하지 않는다. Play 전에 맵 코드(MapDesc::populate)가 만든 Actor도 저장하지 않는다. 맵을
    // 열 때마다 그 코드가 다시 만들기 때문이다. 두 경우 모두 Warning을 남긴다.
    //
    // 사용 예(플레이어가 떨어뜨린 물건):
    //   auto drop = world.SpawnActor<DroppedItem>(params);
    //   (void)world.With<Actor>(drop.Value(), [](Actor& actor) noexcept {
    //       actor.SetSavesWithWorld(true);
    //   });
    bool SavesWithWorld() const noexcept {
        return savesWithWorld_;
    }

    void SetSavesWithWorld(bool saves) noexcept {
        savesWithWorld_ = saves;
    }

    // 게임 중에 만드는 자리가 막혔을 때 할 일이다(Docs/Design/PhysicsModule 5.7절 — UE
    // SpawnCollisionHandlingMethod). 기본은 AlwaysSpawn이고 Pawn은 AdjustOrFail이다.
    // SpawnParams::spawnCollision이 Default가 아니면 그것이 이긴다. Spawn이 끝난 뒤에는 읽지
    // 않는다. 레벨에 놓인 Actor, 복제로 받은 Actor, 저장에서 되살린 Actor에는 쓰지 않는다.
    //
    // 사용 예(클래스 기본값은 생성자에서, 하나만 바꿀 때는 FinishSpawning 앞에서):
    //   Crate::Crate(Allocator& allocator) noexcept : Actor(allocator) {
    //       SetSpawnCollision(SpawnCollisionMethod::AdjustOrSpawn);
    //   }
    SpawnCollisionMethod SpawnCollision() const noexcept {
        return spawnCollision_;
    }

    void SetSpawnCollision(SpawnCollisionMethod method) noexcept {
        spawnCollision_ = method;
    }

    // World에 기록된 현재 수명 단계다. World 연결 전이면 Constructed다.
    ActorState GetState() const noexcept;

    // 활성 여부다. 기본은 활성이다. 비활성 Actor는 Tick하지 않는다. Initialized 이후의 변경은
    // OnEnable/OnDisable을 부르고 Component에도 전파한다.
    bool IsEnabled() const noexcept {
        return enabled_;
    }

    // 활성을 바꾼다. 스크립트에도 노출한다(Sparks `SetEnabled(false)` — `Result<void>`). 스크립트
    // 진입 안이면 원하는 값(IsEnabled)만 바로 바뀌고 hook·Tick 전환은 스크립트 단계 끝에 World가
    // 적용한다(ScriptRuntime 12장 15절 b2-D1·D3). 같은 단계 안의 왕복(끔 → 켬)은 hook이 없다.
    // 오류: setter 통지 실패(Busy — 값이 쓰였으면 전환은 한다), 스크립트에서 파괴 대기 대상은
    // host가 부르지 않고 실패를 돌려준다(SparksBinding B12).
    ROCKS_FUNCTION(ScriptCallable, ScriptStageDeferred)
    Result<void> SetEnabled(bool enabled) noexcept;

    // 이 Actor를 파괴 대기 상태로 만든다(World::DestroyActor와 같다). Object::Destroy를 가린다:
    // 저장소 파괴를 직접 요청하면 World가 OnDestroy·Component 정리를 할 수 없기 때문이다. World
    // 장부 밖 객체는 InvalidArgument다.
    Result<void> Destroy() noexcept;

    // 스크립트의 파괴 요청이다(SL 02장 `obj.RequestDestroy()` — C++ 코드는 Destroy를 쓴다).
    // 스크립트 진입 안이면 World가 스크립트 단계 끝에 적용하고 그때까지 객체는 살아 있고 Tick도
    // 돈다 (ScriptRuntime 12장 15절 b2-D3). 이미 파괴 대기이거나 사라진 대상은 할 일이 없다(반복
    // 호출 안전). 그 밖의 실패(World 장부 밖 객체 등)는 반환 값이 없으므로 Warning으로 남긴다.
    //
    // 사용 예(Sparks): `if (Health <= 0) { RequestDestroy(); }`
    ROCKS_FUNCTION(ScriptCallable, ScriptStageDeferred) void RequestDestroy() noexcept;

    // 소유 Actor다(UE AActor::Owner — 게임 논리 참조이며 수명 소유가 아니다. 17.3절 ERD15). 없거나
    // 파괴됐으면 null·stale handle이다. 복제하는 필드라 클라이언트에서는 소유자가 아직 오지
    // 않았으면 null이고, 받는 순서에 따라 소유 사슬이 잠시 고리일 수 있다. 사슬을 따라 걷는 코드는
    // 걸음 수에 상한을 둔다(Docs/Design/GameNetworking 6.22절).
    ObjectHandle Owner() const noexcept {
        return owner_.Handle();
    }

    // 소유 Actor를 바꾼다. null은 소유자 없음이다. 이 World의 살아 있는 Actor가 아니면 StaleHandle,
    // 소유 고리(자기 자신 포함)는 InvalidArgument(Error 로그)다. World 장부 밖 객체는
    // InvalidArgument다.
    //
    // 서버에서는 받는 연결도 바꾼다. 소유한 Spatial Actor는 거리와 무관하게 그 연결에 가고, 거기에
    // 붙어 있거나 그것이 붙은 Spatial Actor도 함께 간다. 적의 차에 붙인 폭탄을 소유하면 그 차가
    // 어디서나 보인다. 원하지 않으면 붙은 것의 소유자를 정하지 않는다.
    Result<void> SetOwner(ObjectHandle owner) noexcept;

    // 이 Actor를 만든 원인(보통 Pawn — UE Instigator)이다. 게임 논리 참조다.
    ObjectHandle Instigator() const noexcept {
        return instigator_.Handle();
    }

    Result<void> SetInstigator(ObjectHandle instigator) noexcept;

    // seconds 게임 시간 뒤 파괴한다(UE SetLifeSpan — 17.5절 ERD16, 사유 Destroyed). 0 이하는 해제,
    // 다시 부르면 새 값으로 바꾼다. 받은 값은 initialLifeSpan에도 쓴다(UE가 InitialLifeSpan에
    // 쓴다 — 0 이하 포함). 시작 전이면 타이머를 걸지 않고 시작이 initialLifeSpan으로 건다. 만료는
    // LateUpdate 시작 엔진 단계 Timers에서 판정한다(pause 중에는 게임 시계가 멈춰 흐르지 않는다).
    // 편집 World에서 부르면 영속 필드가 transaction 없이 바뀐다(실행 중 API 공통). 비유한 값은
    // InvalidArgument(아무것도 바꾸지 않음)다. World에 들기 전(생성자 — 클래스 기본값)에는
    // initialLifeSpan만 쓴다. setter 통지가 실패해도(Busy) 값이 쓰였으면 타이머를 맞춘다. 서버에서
    // 받은 Actor는 서버가 없애므로 값만 쓰고, 서버가 복제를 끝내고 남기면(StopReplication) 그때부터
    // 센다.
    //
    // 사용 예:
    //   MyProjectile() noexcept { (void)SetLifeSpan(3.0); }   // 시작하고 3초 뒤 파괴
    Result<void> SetLifeSpan(double seconds) noexcept;

    // 시작할 때 거는 LifeSpan(초 — UE InitialLifeSpan, 0 이하는 없음)이다.
    double InitialLifeSpan() const noexcept {
        return initialLifeSpan_;
    }

    // --- Actor 단위 숨김·충돌(Docs/Design/WorldSettings 3.4.1절) ---

    // 게임 World에서 Actor 전체를 숨기거나 보인다(UE SetActorHiddenInGame). 값이 바뀌면 모든
    // SceneComponent에 가시성 효과(Render 상태 dirty·OnVisibilityChanged)를 낸다. 편집 World의
    // 표시는 바꾸지 않는다(SceneComponent::IsVisible). 같은 값이면 아무것도 하지 않는다.
    //
    // 사용 예:
    //   (void)actor.SetActorHiddenInGame(true);   // 게임 화면에서 사라진다
    //
    // 오류: setter 통지 실패(Busy — 값이 쓰였으면 효과는 낸다).
    ROCKS_FUNCTION(ScriptCallable) Result<void> SetActorHiddenInGame(bool hidden) noexcept;

    // 게임 숨김 표지다(UE IsHidden).
    bool IsHidden() const noexcept {
        return hidden_;
    }

    // Actor 전체의 충돌을 켜거나 끈다(UE SetActorEnableCollision). 끄면 모든 PrimitiveComponent의
    // 실효 충돌(TryResolveCollision)이 NoCollision이 되어 질의·overlap·body 필터에서 빠진다.
    // body는 남는다(시뮬레이션 중이면 충돌 없이 계속 움직인다). 컴포넌트 자기 값
    // (ResolveOwnCollision)은 그대로라 다시 켜면 원래대로다. overlap은 한 번 갱신한다(맨 위
    // SceneComponent마다).
    // 같은 값이면 아무것도 하지 않는다.
    //
    // 사용 예:
    //   (void)ghost.SetActorEnableCollision(false);   // 벽을 지나간다
    //
    // 오류: setter 통지 실패(Busy — 값이 쓰였으면 효과는 낸다).
    ROCKS_FUNCTION(ScriptCallable) Result<void> SetActorEnableCollision(bool enable) noexcept;

    // 충돌 켬 표지다(UE GetActorEnableCollision).
    bool GetActorEnableCollision() const noexcept {
        return actorEnableCollision_;
    }

    // 모든 PrimitiveComponent의 물리 시뮬레이션을 끈다(UE DisableComponentsSimulatePhysics).
    void DisableComponentsSimulatePhysics() noexcept;

    // --- KillZ·월드 경계(Docs/Design/WorldSettings 3.4.4절) ---

    // 아직 월드 안에 있는지 판정한다(UE AActor::CheckStillInWorld). 순서:
    // 1. 파괴 대기거나 World 밖이면 거짓.
    // 2. 경계 검사가 꺼졌으면(World::AreWorldBoundsChecksEnabled) 참.
    // 3. root가 없으면 참(위치가 없다 — UE는 원점을 위치로 본다).
    // 4. root 위치 Z < killZ면 FellOutOfWorld를 부르고 거짓.
    // 5. root 경계가 ±HalfWorldMax 밖이면 Warning → OutsideWorldBounds → 충돌 끔 → 물리 시뮬레이션
    //    끔 → 거짓.
    // 6. 그 밖은 참.
    // 캐릭터 이동과 물리 결과 반영이 부른다. 게임 코드가 순간 이동 뒤에 불러도 된다. 클라이언트에서
    // 서버가 살려 둔 Actor는 판정하지 않고 참이다(예측이 틀려 벗어났을 수 있다).
    //
    // 사용 예:
    //   if (!actor.CheckStillInWorld()) { return; }   // 떨어졌거나 경계 밖 — 정리 중이다
    ROCKS_FUNCTION(ScriptCallable) bool CheckStillInWorld() noexcept;

    // KillZ 아래로 떨어졌을 때 불린다(UE FellOutOfWorld). 기본은 물리 시뮬레이션 끔 → 게임 숨김 →
    // 충돌 끔 → 파괴(UE와 같은 순서)다. 재정의는 기본을 부르지 않아도 된다(PlayerController는
    // 아무것도 하지 않는다). 피해 형 인자는 피해 시스템 단계가 더한다.
    virtual void FellOutOfWorld() noexcept;

    // 경계 상자가 월드 경계 밖으로 나갔을 때 불린다(UE OutsideWorldBounds). 기본은 파괴다. 부른
    // 쪽이 그 뒤 충돌·물리 시뮬레이션을 끈다(UE와 같다 — 파괴는 안전 지점까지 미뤄진다).
    virtual void OutsideWorldBounds() noexcept;

    // 소음을 낸다(UE AActor::MakeNoise — Docs/Design/AiRuntime 8.20절). World 소음 처리기(AI
    // perception hearing)에 ActorNoise를 넘긴다. 처리기가 없으면 아무도 듣지 않는다.
    // - instigator: 원인 Pawn. null이면 Instigator()이고 그래도 null이면 Warning 뒤 보내지 않는다.
    // - location: 소음 위치(cm). 없으면 ActorLocation()이다.
    // - maxRange: 최대 전달 거리(cm, 0 = 감각 설정 범위). tag: 소음 분류(None 가능).
    //
    // 사용 예:
    //   (void)pawn.MakeNoise(1.0f, pawn.Handle());
    //
    // 오류: World 장부 밖 InvalidArgument, loudness·maxRange가 비유한이면 InvalidArgument(음수는
    // UE처럼 그대로 넘긴다). 스레드: World의 게임 스레드다.
    Result<void> MakeNoise(float loudness, ObjectHandle instigator = {},
                           Optional<Vec3d> location = {}, float maxRange = 0.0f,
                           Name tag = {}) noexcept;

    // ---- 태그(Docs/Design/EngineRuntime 31.4절 — UE AActor::Tags) ----

    // tag가 들어 있는지다. None은 늘 거짓이다(UE ActorHasTag).
    bool HasTag(Name tag) const noexcept;

    // 태그 목록이다(순서·중복 그대로). 바꾸면 무효다.
    Span<const Name> Tags() const noexcept {
        return tags_.View();
    }

    // tag를 더한다(이미 있으면 아무것도 하지 않고 성공). tag는 이 객체 Registry의 이름 pool에서
    // 발급한 토큰이어야 한다(엔진 World는 Engine::Names()).
    //
    // 사용 예:
    //   auto enemy = engine.Names().TryIntern("Enemy");
    //   if (enemy) {
    //       (void)value.AddTag(enemy.Value());
    //   }
    //
    // 오류(값 그대로): World 장부 밖 객체 InvalidArgument, 파괴 대기 Destroyed, None·다른 pool·옛
    // 토큰 InvalidArgument, Registry에 이름 pool이 없으면 Unsupported, 할당 실패 OutOfMemory다.
    // 스레드: World의 게임 스레드다.
    Result<void> AddTag(Name tag) noexcept;

    // 같은 tag를 모두 뺀다(없으면 아무것도 하지 않고 성공). 오류: 장부 밖 InvalidArgument, 파괴
    // 대기 Destroyed, None InvalidArgument다.
    Result<void> RemoveTag(Name tag) noexcept;

    // 태그 목록을 통째로 바꾼다(중복은 그대로 둔다). 원소마다 AddTag와 같은 검사를 하고, 하나라도
    // 거부하면 값 그대로다. 오류는 AddTag와 같다.
    Result<void> SetTags(Span<const Name> tags) noexcept;

    // 표시 이름(label)의 byte 상한이다(Docs/Design/LevelPackage/06-World.ko.md 6.1절).
    static constexpr usize MaxLabelBytes = 256;
    // 표시 이름 필드의 경로 이름이다(아래 label_의 ROCKS_PROPERTY Name — 편집기 경로 쓰기·상한
    // 검사가 이 이름으로 필드를 찾는다).
    static constexpr StringView LabelFieldName = "label";
    // 공간 로드 필드의 경로 이름이다(아래 spatiallyLoaded_의 ROCKS_PROPERTY Name).
    static constexpr StringView SpatiallyLoadedFieldName = "spatiallyLoaded";

#if ROCKS_WITH_EDITOR_DATA
    // 편집기에서 잠시 숨겼는가다(UE IsTemporarilyHiddenInEditor — Docs/Design/RocksStrata 44.4.2절
    // 1). 편집 World의 표시만 끈다(SceneComponent::IsVisible). 저장·복제·Tryout에 들어가지 않아
    // 레벨을 다시 열면 모두 보인다.
    bool IsTemporarilyHiddenInEditor() const noexcept {
        return temporarilyHiddenInEditor_;
    }

    // 숨기거나 보인다. 값이 바뀌면 이 Actor의 모든 SceneComponent에 가시성 효과를 낸다(부착된 다른
    // Actor는 그대로다). undo 기록은 편집기 명령(WorldCommands::SetActorsHidden)이 한다.
    //
    // 사용 예:
    //   actor.SetTemporarilyHiddenInEditor(true);   // 편집 viewport에서 사라진다
    void SetTemporarilyHiddenInEditor(bool hidden) noexcept;

    // IsListedInOutliner의 기본 답을 바꾼다(UE bListedInSceneOutliner —
    // Docs/Design/RocksStrata 24.5절 세부 14). 클래스는 아무것이나 될 수 있지만 다른 것의 일부로
    // 다뤄야 하는 Actor(식생으로 놓은 Actor)를 가진 쪽이 쓴다. 저장, 복제, 되돌리기에 들지 않으므로
    // 그 Actor가 새로 생길 때마다 다시 부른다. 가진 쪽이 없어지면 보통 Actor로 보인다.
    //
    // 사용 예:
    //   actor.SetListedInOutliner(false);   // 목록에서 빠지고 고를 수 없다
    void SetListedInOutliner(bool listed) noexcept;

    // 편집기가 잠시 보이는 Actor인지다(UE bIsEditorPreviewActor — SpawnParams::editorPreview로만
    // 정한다, Docs/Design/RocksStrata 42.10절 6). 저장과 World::ForEachActor에서 빠진다.
    bool IsEditorPreview() const noexcept {
        return editorPreview_;
    }

    // 표시 이름이다(UE ActorLabel — 편집 전용, LevelPackage 6.1절 LP-W2). 정체성이 아니고 유일하지
    // 않아도 된다. 비어 있으면 편집기가 타입 도구 이름을 보인다. 쿠킹 본문·에디터 데이터 없는
    // 빌드에는 없다.
    StringView Label() const noexcept {
        return label_.View();
    }

    // label을 바꾼다(편집·경로 쓰기는 필드를 바로 쓴다). Level 안에서 겹치지 않게 짓는 일은 편집기
    // 생성 명령 몫이다. 오류: MaxLabelBytes를 넘으면 InvalidArgument,
    // 파괴 요청된 Actor Destroyed, 할당 실패 OutOfMemory(값은 그대로).
    //
    // 사용 예:
    //   (void)actor.SetLabel("Main Door");
    Result<void> SetLabel(StringView label) noexcept;

    // 이 Actor가 든 레벨 폴더의 id다(Level::Folders — Docs/Design/RocksStrata 46.3절, UE
    // AActor::GetFolderGuid). 영이면 레벨 맨 위다. 부착된 Actor는 맨 위 부모와 같은 값을 갖는다
    // (편집 명령이 맞춘다 — STD291).
    static constexpr StringView FolderIdFieldName = "folderId";

    const Guid& FolderId() const noexcept {
        return folderId_;
    }

    // 폴더를 바꾼다. 되돌리기 기록과 자손 맞추기는 편집 명령(EditorBackend ActorFolders)이 한다.
    void SetFolderId(const Guid& folder) noexcept {
        folderId_ = folder;
    }

    // --- 월드 스트리밍 편집 값(Docs/Design/WorldStreaming 2.3절 — UE AActor RuntimeGrid·
    // bIsSpatiallyLoaded·DataLayerAssets). 레벨 저장이 Actor 기술자로 옮겨 적고 쿠킹이 셀을
    // 나눌 때 쓴다. 쿠킹 본문·에디터 데이터 없는 빌드에는 없다 ---

    // 이 Actor가 들 격자 이름이다(None이면 주 격자 — WorldStreamingSettings::mainGrid).
    Name RuntimeGrid() const noexcept {
        return runtimeGrid_;
    }

    // 격자 이름을 바꾼다. grid는 World registry NamePool의 토큰이다. 오류: World 밖
    // InvalidArgument, 파괴 요청된 Actor Destroyed, 다른 pool의 토큰 WrongContext 등
    // (ValidateNameFieldToken — 값은 그대로).
    Result<void> SetRuntimeGrid(Name grid) noexcept;

    // 가까울 때만 읽는 Actor인지다. 거짓이면 위치와 무관한 셀에 든다(층이 없으면 늘 읽는다).
    // CanBeSpatiallyLoaded가 거짓인 클래스는 이 값과 무관하게 공간 로드를 하지 않는다.
    bool IsSpatiallyLoaded() const noexcept {
        return spatiallyLoaded_;
    }

    // 공간 로드를 켜고 끈다. 오류: 파괴 요청된 Actor Destroyed, 공간 로드를 막는 클래스에 참을 줌
    // InvalidArgument.
    Result<void> SetSpatiallyLoaded(bool spatial) noexcept;

    // 이 Actor가 든 월드 층 에셋(WorldLayerAsset)이다.
    Span<const SoftObjectRef<Object>> WorldLayers() const noexcept {
        return worldLayers_.View();
    }

    // 월드 층을 통째로 바꾼다. 오류: 파괴 요청된 Actor Destroyed, 할당 실패(값은 그대로).
    //
    // 사용 예:
    //   (void)actor.SetWorldLayers(Span<const SoftObjectRef<Object>>(&nightLayer, 1));
    Result<void> SetWorldLayers(Span<const SoftObjectRef<Object>> layers) noexcept;

    // --- HLOD 편집 값(Docs/Design/Hlod 2.3절 — UE AActor bEnableAutoLODGeneration·HLODLayer).
    // HLOD 굽기만 읽는다. 쿠킹 본문·에디터 데이터 없는 빌드에는 없다 ---

    // HLOD의 소스인지다. 거짓이면 이 Actor가 내려간 먼 셀에는 대신 그리는 것이 없다. Embedded 레벨
    // 인스턴스 Actor가 거짓이면 안쪽 Actor도 모두 아니다.
    bool IncludesInHlod() const noexcept {
        return includeInHlod_;
    }

    // 오류: 파괴 요청된 Actor Destroyed.
    Result<void> SetIncludeInHlod(bool include) noexcept;

    // 고른 HLOD 층 에셋(HlodLayerAsset)이다. 비면 이 Actor가 든 레벨 인스턴스의 층, 그것도 비면
    // 맵의 WorldStreamingSettings::defaultHlodLayer를 쓴다.
    const SoftObjectRef<Object>& HlodLayer() const noexcept {
        return hlodLayer_;
    }

    // 오류: 파괴 요청된 Actor Destroyed, 할당 실패(값은 그대로).
    Result<void> SetHlodLayer(const SoftObjectRef<Object>& layer) noexcept;

    // 편집 가능 판정 hook이다(UE AActor::CanEditChange — CanChangeIsSpatiallyLoadedFlag). 공간
    // 로드를 막는 클래스의 spatiallyLoaded를 사용자·도구 편집에서 잠근다. 파생이 자기 CanEdit을
    // 선언하면 이것을 가리므로 Actor::CanEdit(query)도 함께 본다. 편집 진입점이 부른다.
    bool CanEdit(const EditQuery& query) const noexcept;

    // 에디터의 Outliner가 이 Actor를 아래에 보일 Actor다(UE AActor::GetSceneOutlinerParent —
    // Docs/Design/RocksStrata 24.5절 세부 13). null이면 루트가 붙은 Actor 아래이거나 뿌리다.
    // 부착하지 않았지만 다른 Actor의 일부인 클래스(지형의 region)가 재정의한다. 부착과 transform은
    // 바꾸지 않는다.
    virtual ObjectHandle OutlinerParent() const noexcept {
        return {};
    }

    // 에디터의 Outliner와 레벨 선택 명령이 이 Actor를 보이고 고르는지다(UE AActor::
    // IsListedInSceneOutliner — Docs/Design/RocksStrata 24.5절 세부 14). 거짓이면 어떤 길로도
    // 선택되지 않는다. 사용자가 놓지 않은 Actor(맵 설정, 지형의 grass)가 재정의한다. 기본은
    // SetListedInOutliner의 값이다.
    virtual bool IsListedInOutliner() const noexcept {
        return listedInOutliner_;
    }

    // 편집기가 이 Actor를 복제해도 되는지다(UE AActor::ShouldExport — Docs/Design/RocksStrata/
    // 59-ActorDuplicate.ko.md STD424). 기본은 Outliner에 보이고 레벨 스크립트가 아닌 Actor다.
    // World가 하나만 있다고 보는 Actor와, 혼자서는 뜻이 없는 다른 Actor의 일부(지형의 region)가
    // 거짓으로 재정의한다. 주인이 AppendDuplicateParts로 부르면 거짓이어도 함께 복제된다.
    virtual bool CanBeDuplicated() const noexcept {
        return IsListedInOutliner() && !IsLevelScript();
    }

#if ROCKS_WITH_EDITOR_DATA
    // OnDuplicated가, 다른 Actor가 이 Actor와 함께 저장해 두는 안쪽 Guid(지형의 edit layer 등)를
    // 새로 짓는지다. 그런 값은 따라 고칠 사본만 알 수 있다. 놓은 prefab 인스턴스의 사본은
    // OnDuplicated를 받지 않으므로, 참이면 이 Actor를 가리키는 인스턴스와는 함께 복제하지
    // 못한다(Docs/Design/Prefab/41-Pf10dDuplicate.ko.md 16.45.20절).
    virtual bool RenewsDuplicateIds() const noexcept {
        return false;
    }

    // 이 Actor를 복제할 때 반드시 함께 복제할, 이 Actor의 일부인 Actor를 out 끝에 더한다(지형의
    // region — Docs/Design/Terrain 19.3절). 부착한 자식은 일부가 아니다. World를 바꾸지 않는다.
    // 둘이 같은 Actor를 일부라고 하거나 같은 것을 두 번 더하면 복제가 실패한다. 오류를 돌려주면
    // 복제가 실패한다.
    //
    // 사용 예:
    //   Result<void> Board::AppendDuplicateParts(Array<ObjectHandle>& out) const noexcept {
    //       return out.TryAppend(tiles_.View());
    //   }
    virtual Result<void> AppendDuplicateParts(Array<ObjectHandle>& out) const noexcept {
        (void)out;
        return Result<void>::Success();
    }

    // 이 Actor가 방금 만든 사본일 때, 필드와 부착과 자리와 이름을 모두 쓴 뒤 등록하기 앞에 한 번
    // 부른다(Docs/Design/Terrain 19.3절). 이 Actor의 component보다 먼저다. 복제하면 새 값이어야
    // 하는 것을 고친다. World에 Actor나 component를 더하거나 빼지 않는다. 파생은 기반을 부른다.
    // 오류면 복제 전체가 실패한다. undo와 redo는 부르지 않는다.
    virtual Result<void> OnDuplicated(ActorDuplicateContext& context) noexcept {
        (void)context;
        return Result<void>::Success();
    }
#endif

    // viewport에서 이 Actor의 그림을 눌렀을 때 고를 Actor다(Docs/Design/RocksStrata 42.9절 4).
    // 기본은 자신이고, ChildActorComponent가 만든 자식이면 가장 바깥 부모다(UE
    // GetRootSelectionParent). 다른 Actor가 만들어 보이는 Actor(지형 spline의 메시)가 만든 Actor를
    // 돌려준다. 자신이 아니면 눌린 component는 전하지 않는다. 없어진 Actor를 돌려주면 아무것도
    // 고르지 않는다.
    virtual ObjectHandle PickTarget() const noexcept;
#endif

    // 이 클래스가 공간 로드(가까울 때만 읽기)를 받는지다(UE CanChangeIsSpatiallyLoadedFlag —
    // Docs/Design/WorldStreaming 2.3절). 거짓이면 IsSpatiallyLoaded와 무관하게 늘 위치 없는
    // 셀에 든다 — 맵 전체에 하나인 Actor(하늘빛·안개 등)가 재정의한다. 생성자에서
    // SetDefaultSpatiallyLoaded(false)도 함께 부른다(Inspector 값이 맞게).
    virtual bool CanBeSpatiallyLoaded() const noexcept {
        return true;
    }

    // --- 자식 Actor(Docs/Design/EngineRuntime 47.6절) ---

    // ChildActorComponent가 만든 Actor인지다(UE AActor::IsChildActor). World 밖이거나 부모
    // 컴포넌트가 이미 정리됐으면 거짓이다.
    //
    // 사용 예(부품이 맞으면 몸체가 피해를 받는다):
    //   const ObjectHandle target = part.IsChildActor() ? part.ParentActor() : part.Handle();
    ROCKS_FUNCTION(ScriptCallable, Pure) bool IsChildActor() const noexcept;

    // 이 Actor를 자식으로 만든 ChildActorComponent다(UE GetParentComponent). 없으면 null
    // handle이다. 루트가 붙은 부모가 아니다: 붙이기만 한 Actor는 자식 Actor가 아니다.
    ObjectHandle ParentComponent() const noexcept;

    // ParentComponent를 가진 Actor다(UE GetParentActor). 없으면 null handle이다.
    ObjectHandle ParentActor() const noexcept;

    ROCKS_FUNCTION(ScriptCallable, Pure, ScriptName = "ParentComponent")
    WeakObjectRef<SceneComponent> ScriptParentComponent() const noexcept;
    ROCKS_FUNCTION(ScriptCallable, Pure, ScriptName = "ParentActor")
    WeakObjectRef<Actor> ScriptParentActor() const noexcept;

    // 충돌 원기둥이다(UE AActor::GetSimpleCollisionCylinder — Actor.cpp:2176, Docs/Design/
    // EngineRuntime 39.2절): 뿌리가 등록됐고 충돌이 켜져 있으면 뿌리의 경계 원기둥, 아니면 등록됐고
    // 충돌이 켜진 Primitive들의 경계 원기둥 반경·반 높이 각각의 최댓값(UE
    // GetComponentsBoundingCylinder — 원기둥 위치는 보지 않는다). 없으면 둘 다 0이다(cm).
    void SimpleCollisionCylinder(double& radius, double& halfHeight) const noexcept;

    // 뿌리 SceneComponent의 월드 위치다(UE AActor::GetActorLocation — 뿌리가 없거나 World 밖이면
    // 0 벡터, cm). Sparks에는 아래 setter와 함께 쓰기 가능한 계산 속성 Location으로 보인다
    // (Docs/Design/ScriptRuntime 53장 b-D3).
    ROCKS_FUNCTION(Pure, ScriptGetter = "Location") Vec3d ActorLocation() const noexcept;

    // 뿌리 SceneComponent를 월드 위치(cm)로 옮긴다(UE AActor::SetActorLocation — sweep 없음).
    // 회전과 scale은 그대로다. 오류: World 밖 InvalidArgument, 뿌리가 없음 NotFound, 그 밖은
    // SceneComponent::SetWorldLocationAndRotation과 같다(비유한 값·Mobility 위반). 실패하면
    // 그대로다.
    //
    // 사용 예:
    //   (void)actor.SetActorLocation(actor.ActorLocation() + Vec3d(0.0, 0.0, 100.0));   // 1 m 위로
    ROCKS_FUNCTION(ScriptSetter = "Location")
    Result<void> SetActorLocation(const Vec3d& location) noexcept;

    // 뿌리 SceneComponent의 월드 회전(도)이다(UE AActor::GetActorRotation). 뿌리가 없거나 World
    // 밖이면 0이다. 저장 값은 quaternion이라 Pitch는 −90–90, Yaw·Roll은 −180–180으로 정규화된
    // 값이 나온다. Sparks 계산 속성 Rotation이다.
    ROCKS_FUNCTION(Pure, ScriptGetter = "Rotation") Rotator<double> ActorRotation() const noexcept;

    // 뿌리 SceneComponent의 월드 회전(도)을 정한다(UE AActor::SetActorRotation). 위치와 scale은
    // 그대로다. 오류는 SetActorLocation과 같다.
    ROCKS_FUNCTION(ScriptSetter = "Rotation")
    Result<void> SetActorRotation(const Rotator<double>& rotation) noexcept;

    // 뿌리 SceneComponent의 월드 축(단위 벡터)이다(UE GetActorForwardVector·RightVector·UpVector —
    // 앞 +X, 오른쪽 +Y, 위 +Z). 뿌리가 없으면 월드 축이다(UE와 같다 — 방향으로 바로 쓸 수 있다).
    //
    // 사용 예(Sparks):
    //   Location += GetForwardVector() * (Speed * dt);
    ROCKS_FUNCTION(ScriptCallable, Pure, ScriptName = "GetForwardVector")
    Vec3d ActorForwardVector() const noexcept;
    ROCKS_FUNCTION(ScriptCallable, Pure, ScriptName = "GetRightVector")
    Vec3d ActorRightVector() const noexcept;
    ROCKS_FUNCTION(ScriptCallable, Pure, ScriptName = "GetUpVector")
    Vec3d ActorUpVector() const noexcept;

    // 이 Actor의 Component 중 type(또는 파생)인 첫 번째다(UE AActor::FindComponentByClass). 파괴
    // 대기 Component는 뺀다. 없거나 World 밖이면 null이다. C++에서 형식을 알면
    // World::FindComponent<T>를 쓴다.
    //
    // 사용 예(Sparks):
    //   if (let health = other.Find<Health>()) { health.Damage(10); }
    ROCKS_FUNCTION(ScriptCallable, Pure, ScriptName = "Find")
    WeakObjectRef<Component> FindComponentByClass(ClassRef<Component> type) const noexcept;

    // Actor를 location(cm)과 rotation으로 바로 옮긴다(UE AActor::TeleportTo —
    // Docs/Design/PhysicsModule 5.6절). 그 자리가 막혔으면 가까운 빈자리에 놓는다. 반환:
    // 놓았는지다. 거짓이면 놓을 자리나 루트가 없는 것이고 Actor는 그대로다. 속도는 바뀌지 않는다.
    // 검사 없이 옮기려면 루트의 SetWorldLocationAndRotation을, 옮기지 않고 물으려면
    // FindTeleportSpot을 쓴다.
    //
    // 스트리밍하는 맵의 먼 곳이면 목적지 셀이 준비된 뒤에 부른다. Sparks의 `await
    // Owner.Teleport(...)`가 그것까지 한다(ScriptStreamingBridge).
    //
    // 사용 예:
    //   const auto moved = actor.TeleportTo(exit, Quatd::Identity());
    //   if (moved && !moved.Value()) { ... }   // 출구가 막혔다
    //
    // 오류: World에 없거나 유한하지 않은 자리면 InvalidArgument, 할당 실패. 놓을 자리를 찾았는데
    // 게임 중이고 루트가 Movable이 아니어도 InvalidArgument다.
    Result<bool> TeleportTo(const Vec3d& location, const Quatd& rotation) noexcept;

    // 이 프로세스가 이 Actor를 맡는지다(Docs/Design/EngineRuntime 44.9절 — UE
    // AActor::HasAuthority). 서버와 단독 실행 World에서는 참이다. 클라이언트 World에서는 여기서
    // 만든 로컬 Actor만 참인데, 그 Actor와 Component에 복제 클래스가 섞여 있으면 거짓이다. World
    // 밖이면 참이다. Sparks 계산 속성 HasAuthority이고, 이것을 조건으로 쓴 블록이 권한 구역이
    // 된다(언어 14절).
    //
    // 사용 예(Sparks):
    //   if (Owner.HasAuthority) { Health -= amount; }
    ROCKS_FUNCTION(Pure, ScriptGetter = "HasAuthority") bool HasAuthority() const noexcept;

    // --- 복제(Docs/Design/GameNetworking 6.23절) ---
    // 바꾸는 함수는 서버에서 부른다. 서버에서 받은 Actor에 부르면 InvalidArgument이고 경고를
    // 남긴다. 서버와 클라이언트가 함께 도는 코드에서는 HasAuthority로 가른다. World 밖이면
    // SetReplicated, SetReplicateTransform, SetReplicationFilter, SetReplicationFilterData만 되고
    // 나머지는 InvalidArgument, 파괴 대기면 Destroyed다.

    // 복제 설정이다. 클래스 기본값은 생성자가 PrimaryReplication으로 정한다.
    const ActorReplication& Replication() const noexcept {
        return replication_;
    }

    // 클라이언트에 이 Actor를 만들지 정한다(UE AActor::SetReplicates). 켜면 클라이언트에 생기고
    // 끄면 없어진다. StopReplication으로 끝낸 복제도 다시 켠다. 그때는 새로 만든 Actor로 가므로,
    // 클라이언트에 남겨 둔 것이 있으면 둘이 된다. 변경을 듣는 쪽을 부르다 실패하면 값은 바뀐 채
    // 오류를 돌려준다.
    Result<void> SetReplicated(bool replicated) noexcept;

    // 서버의 위치를 클라이언트가 따라가게 할지 정한다(UE AActor::SetReplicateMovement). 끄면
    // 클라이언트는 그때의 자리를 받고 그 뒤로는 스스로 움직인다. 나중에 들어온 접속자도 지금 자리에
    // 만든다. 클라이언트에서 저마다 도는 장식이나 발사체에 쓴다.
    //
    // 바꿀 때마다 이 Actor의 모든 복제 필드가 처음부터 다시 간다. 자주 바꾸지 않는다. 짧은 동안
    // 되풀이하면 앞에 보낸 것이 확인될 때까지 이 Actor의 복제가 잠시 멈춘다. 오류는
    // SetReplicated와 같다.
    //
    // 사용 예:
    //   (void)SetReplicateTransform(false);
    Result<void> SetReplicateTransform(bool replicated) noexcept;

    // 어느 연결이 받을지 바꾼다(ActorReplication::filter). filterName은 Custom일 때 쓰는, NetHost에
    // 등록한 필터의 이름이다. 다른 filter면 주지 않는다. filterData는 그대로 둔다. 계속 받을
    // 연결에서는 끊기지 않는다. 바꾼 뒤에 부른 RPC는 새로 정한 연결에 간다. 바꾸는 순간 이미 보낸
    // 것은 거둘 수 없다. 오류는 SetReplicated와 같다.
    //
    // 사용 예(은신을 켜고 끈다):
    //   (void)SetReplicationFilter(NetFilterKind::Custom, stealthFilter_);
    //   ...
    //   (void)SetReplicationFilter(NetFilterKind::Spatial);
    Result<void> SetReplicationFilter(NetFilterKind filter, Name filterName = {}) noexcept;

    // 필터에 줄 값을 정하고 다시 묻게 한다(ActorReplication::filterData). 같은 값이어도 묻는다.
    // 값을 게임이 가진 표의 자리로 쓰면, 표를 고친 뒤 같은 값으로 불러 알린다. 부르지 않으면
    // 필터가 몇 패스 만에 묻는지(net::NetFilter::SlicePasses)만큼 늦는다. 오류는 SetReplicated와
    // 같다.
    //
    // 사용 예:
    //   (void)SetReplicationFilterData(teamNumber); // 1부터다. 0은 정하지 않은 것이다
    Result<void> SetReplicationFilterData(uint32 filterData) noexcept;

    // 복제를 끝낸다(UE AActor::TearOff). keepOnClients가 참이면 클라이언트는 지금 모습의 Actor를
    // 갖고 있고 서버는 더 보내지 않는다. 거짓이면 클라이언트에서도 지운다. 복제하지 않는 Actor면
    // 아무것도 하지 않는다. WorldSettings와 레벨 스크립트는 레벨과 함께만 없어지므로 거짓이면
    // InvalidArgument다.
    //
    // 사용 예(쓰러진 몸은 저마다 움직이게 둔다):
    //   (void)StopReplication(true);
    Result<void> StopReplication(bool keepOnClients) noexcept;

    // Component가 아닌 소유 객체를 이 Actor와 함께 복제한다(UE AActor::AddReplicatedSubObject).
    // object는 Outer 사슬에 이 Actor가 있고 복제 필드가 있는 객체다. 목록은 handle만 가지므로
    // 객체를 살려 두는 것은 게임 몫이고, 다 쓰면 뺀다. Component는 저절로 복제하므로 더하지 않는다.
    //
    // 오류: 조건에 맞지 않는 객체 InvalidArgument, 이미 더한 객체 AlreadyExists, 없는 객체
    // StaleHandle 또는 Destroyed, 스크립트 재생성이 handle을 옮기는 중 Busy, 할당 실패 OutOfMemory.
    //
    // 사용 예:
    //   auto made = objects.NewObject<Inventory>(access, type, Handle());
    //   ...
    //   auto added = AddReplicatedSubobject(inventory);
    Result<void> AddReplicatedSubobject(ObjectHandle object) noexcept;
    // 더한 객체를 뺀다. 클라이언트의 것도 없어진다. 목록에 없으면 NotFound다.
    Result<void> RemoveReplicatedSubobject(ObjectHandle object) noexcept;

    // 눈 시점(위치 cm·회전 도)이다(UE AActor::GetActorEyesViewPoint — Docs/Design/AiRuntime 9.3절).
    // 기본은 ActorLocation()과 뿌리 SceneComponent의 월드 회전(뿌리가 없으면 0)이고 참이다.
    // Pawn은 눈 위치와 view rotation, Controller는 조종 Pawn의 값으로 재정의한다. 시점이 없으면
    // (Pawn 없는 Controller) 거짓이고 출력은 그대로다. AI 시야(perception)·LineOfSightTo가 쓴다.
    //
    // 사용 예:
    //   Vec3d eye;
    //   Rotator<double> facing;
    //   if (actor.ActorEyesViewPoint(eye, facing)) { ... }
    virtual bool ActorEyesViewPoint(Vec3d& location, Rotator<double>& rotation) const noexcept;

    // 다른 Actor가 이 Actor를 겨눌 점이다(UE AActor::GetTargetLocation — 9.3절). requestedBy는
    // 묻는 쪽(없을 수 있다)이다. 기본은 ActorLocation()이다.
    virtual Vec3d TargetLocation(ObjectHandle requestedBy) const noexcept {
        (void)requestedBy;
        return ActorLocation();
    }

    // 속도(cm/s)다(UE AActor::GetVelocity — 9.3절). 기본은 뿌리 SceneComponent의
    // ComponentVelocity이고, 뿌리가 물리로 움직이면 body의 선속도다. 뿌리가 다른 것에 용접돼 있으면
    // 그 용접 루트의 속도다. 뿌리가 없으면 0이다.
    virtual Vec3d Velocity() const noexcept;

    // 이 Actor를 움직이는 경로 추종 컴포넌트(PathFollowingAgentComponent handle)다(Docs/Design/
    // AiRuntime 10.2절 AID62 — UE AController::GetPathFollowingAgent·NavLinkProxy의 찾기). 기본은
    // 자기 Component 중 첫 PathFollowingAgentComponent, 없으면 null이다. Gameplay Pawn은 자기에게
    // 없으면 Controller의 것을 돌려준다. smart link(Navigation)가 근처 agent에 알리거나 사용자
    // 이동을 끝낼 때 쓴다.
    // 예: const ObjectHandle agent = actor.PathFollowingAgent();
    virtual ObjectHandle PathFollowingAgent() const noexcept;

    // 자기 root가 other의 root에 (부모 사슬 어디서든) 붙었는지다(UE AActor::IsAttachedTo). 어느
    // 쪽이든 root가 없거나 other가 없는 Actor면 거짓이다.
    // 예: if (rider.IsAttachedTo(vehicle)) { ... }
    bool IsAttachedTo(ObjectHandle other) const noexcept;

    // other와 base 관계인지다(UE AActor::IsBasedOnActor — 기본은 IsAttachedTo). 이동의 base 무시
    // (MoveOptions::ignoreBases — Docs/Design/PhysicsModule 11.4.1절)가 두 방향으로 묻는다.
    // Gameplay Pawn은 이동 base도 본다.
    virtual bool IsBasedOnActor(ObjectHandle other) const noexcept;

    // 대표 SceneComponent다. 없으면 null handle이다.
    ObjectHandle RootComponent() const noexcept {
        return rootComponent_.Handle();
    }

    // 이 Actor가 소유한 SceneComponent를 대표로 지정한다(Registry SetReference — Marking 중이면
    // 삽입 장벽을 거친다). 다른 Actor의 Component나 SceneComponent가 아니면 InvalidArgument다.
    // null handle은 대표를 비운다. World 장부 밖 객체는 InvalidArgument다(대표를 바꿀 Registry
    // 문맥이 없다).
    Result<void> SetRootComponent(ObjectHandle component) noexcept;

#if ROCKS_WITH_EDITOR_DATA
    // 루트 컴포넌트 자리에 두는 뷰포트 아이콘이다(Docs/Design/RocksStrata 45.3절 — UE 액터 생성자의
    // EditorOnly billboard). 루트가 자기 아이콘(SceneComponent::EditorSprite)을 가지면 그것이
    // 먼저다. null이면 없다. 기본은 빈 Actor(타입이 Actor이고 루트가 SceneComponent 그대로)에만
    // Actor 그림을 준다(UE ActorFactoryEmptyActor).
    //
    // 사용 예:
    //   AssetId RootEditorSprite() const noexcept override {
    //       return editor_sprites::PlayerStart;
    //   }
    virtual AssetId RootEditorSprite() const noexcept;

    // 루트 아이콘과 함께 그릴 방향 화살표(+X)의 색이다. 없으면 화살표가 없다(기본). 루트가 자기
    // 색(SceneComponent::EditorArrowColor)을 주면 그것이 먼저다.
    virtual Optional<Color> RootEditorArrowColor() const noexcept {
        return {};
    }
#endif

    // Tick 설정이다. OnStart 시점에 한 번 등록한다(이후 변경은 SetTickEnabled만 반영).
    const TickSettings& GetTickSettings() const noexcept {
        return tickSettings_;
    }

    // Tick 실행을 켜거나 끈다(활성 상태와 별개다. 비활성 Actor는 이 값과 관계없이 Tick하지 않는다).
    // 시작 전에 끄면 시작 시 꺼진 상태로 등록된다. 등록할 hook 종류는 바꾸지 않는다.
    Result<void> SetTickEnabled(bool enabled) noexcept;

    // 게임플레이 시작에 필요한 의존(비동기 에셋 등)이 준비됐는지다. World는 Initialized Actor에
    // 대해 프레임마다 이 값을 확인하고, 참이 된 프레임에 OnStart를 부른다. 게임 스레드를 막지
    // 않도록 기다리는 대신 거짓을 반환한다. 기본은 참이다.
    virtual bool IsReadyToStart() const noexcept {
        return true;
    }

    // 레벨 스크립트(LevelScript와 그 파생)인지다(Docs/Design/LevelScript 11.1절). World가 타입을
    // 다시 읽지 않고 Level마다 0 또는 1개 규칙과 파괴 거부를 판정한다. LevelScript만 참을
    // 돌려준다(final — 다른 Actor는 재정의하지 않는다).
    virtual bool IsLevelScript() const noexcept {
        return false;
    }

    // 바라보는 회전(도)을 줄 수 있으면 out에 채우고 참이다(UE APawn::GetViewRotation의 자리 —
    // Docs/Design/EngineRuntime 26.2절). 기본은 거짓이다. Gameplay Pawn이 control rotation으로
    // 재정의하고, SpringArm의 usePawnControlRotation이 쓴다(World는 Pawn을 모른다).
    virtual bool TryGetViewRotation(Rotator<double>& out) noexcept {
        (void)out;
        return false;
    }

    // pawn(캐릭터)이 이 Actor를 밟고 설 수 있는지다(UE AActor::CanBeBaseForCharacter — 기본 참,
    // Docs/Design/EngineRuntime 35.2절). Gameplay Pawn이 root Primitive의 canCharacterStepUpOn으로
    // 재정의한다. Primitive canCharacterStepUpOn이 Owner일 때 묻는다.
    virtual bool CanBeBaseForCharacter(ObjectHandle pawn) const noexcept {
        (void)pawn;
        return true;
    }

    // 이 World에 있는 PlayerController가 조종하는 Actor인지다. 기본은 거짓이고 Pawn이 답한다. 원격
    // 플레이어의 Pawn은 그 Controller가 없는 클라이언트에서 거짓이다(UE
    // GetInstigatorController<APlayerController>).
    virtual bool HasPlayerController() const noexcept {
        return false;
    }

    // 애니메이션의 root motion을 이 Actor가 직접 가져다 쓰는지다(기본 거짓 —
    // Docs/Design/AnimationComposition 8.3.3절). 거짓이면 root motion을 재생하는 컴포넌트가 Actor의
    // root를 옮긴다. 이동 컴포넌트가 있는 Character는 참이다. 참을 돌려주는 Actor는 매 이동마다
    // FindRootMotionProvider로 찾은 컴포넌트의 AdvanceRootMotion을 불러 스스로 움직인다.
    virtual bool ConsumesRootMotion() const noexcept {
        return false;
    }

    // 초기화 hook이다. 실패를 반환하면 Spawn이 실패하고 Actor는 OnDestroy 없이 정리된다.
    virtual Result<void> OnAwake() noexcept {
        return Result<void>::Success();
    }

    virtual void OnEnable() noexcept {
    }

    virtual void OnStart() noexcept {
    }

    virtual void OnTick(const TickContext&) noexcept {
    }

    virtual void OnFixedTick(const TickContext&) noexcept {
    }

    virtual void OnLateTick(const TickContext&) noexcept {
    }

    virtual void OnDisable() noexcept {
    }

    // 막는 hit hook이다(UE NotifyHit — Docs/Design/PhysicsModule 5.4절·7.1.10절). myComponent는 이
    // Actor의 맞은(또는 움직인) 컴포넌트, otherActor·otherComponent는 상대다. selfMoved는 이
    // Actor의 컴포넌트가 움직여 생긴 hit인지다. 상대가 움직인 hit(selfMoved 거짓)는 hit의
    // normal·impactNormal이 뒤집혀 상대가 이 Actor를 미는 방향이다(UE GetReversedHit).
    // normalImpulse는 시뮬레이션 접촉의 solver 충격량(kg·cm/s — PH4c)이고 sweep 이동 hit는 0이다.
    // 파괴 대기 Actor에는 부르지 않는다.
    virtual void OnHit(ObjectHandle myComponent, ObjectHandle otherActor,
                       ObjectHandle otherComponent, bool selfMoved, const Vec3d& normalImpulse,
                       const HitResult& hit) noexcept {
        (void)myComponent;
        (void)otherActor;
        (void)otherComponent;
        (void)selfMoved;
        (void)normalImpulse;
        (void)hit;
    }

    // Actor 단위 overlap 시작·끝 hook이다(UE NotifyActorBeginOverlap·NotifyActorEndOverlap —
    // Docs/Design/PhysicsModule 5.3절·7.1.11절). 이 Actor의 컴포넌트 중 하나가 otherActor의
    // 컴포넌트와 처음 겹칠 때 시작, 마지막 겹침이 끝날 때 끝이다(같은 Actor 컴포넌트끼리는 부르지
    // 않는다). World가 Playing일 때만 부르고 파괴 대기 Actor에는 부르지 않는다.
    virtual void OnBeginOverlap(ObjectHandle otherActor) noexcept {
        (void)otherActor;
    }

    virtual void OnEndOverlap(ObjectHandle otherActor) noexcept {
        (void)otherActor;
    }

    // hit·overlap 이벤트다(UE OnActorHit·OnActorBeginOverlap·OnActorEndOverlap —
    // Docs/Design/PhysicsModule 5.5절·7.1.14절). 같은 자리의 가상 hook(OnHit·OnBeginOverlap·
    // OnEndOverlap) 바로 뒤에 발행한다(overlap 끝은 Actor마다 hook → 이벤트). 리플렉션 바인딩은
    // 저장한다.
    //
    // 사용 예:
    //   (void)door.actorOverlapBegan.TryAddLambda(
    //       [](WeakObjectRef<Actor> self, WeakObjectRef<Actor> other) noexcept { ... });
    //
    // Actor·컴포넌트 인자는 WeakObjectRef다(Sparks가 객체 인자로 받는다 — SparksBinding B14).
    ROCKS_PROPERTY(Category = "Collision", Params = "selfActor,otherActor,normalImpulse,hit")
    Event<WeakObjectRef<Actor>, WeakObjectRef<Actor>, Vec3d, const HitResult&> actorHit;
    ROCKS_PROPERTY(Category = "Collision", Params = "overlappedActor,otherActor")
    Event<WeakObjectRef<Actor>, WeakObjectRef<Actor>> actorOverlapBegan;
    ROCKS_PROPERTY(Category = "Collision", Params = "overlappedActor,otherActor")
    Event<WeakObjectRef<Actor>, WeakObjectRef<Actor>> actorOverlapEnded;

    // 마우스나 손가락이 화면에서 이 Actor를 누르고, 놓고, 가리키기 시작하고, 그만 가리킬 때의
    // hook이다(UE NotifyActorOnClicked·OnReleased·BeginCursorOver·EndCursorOver와
    // OnInputTouchBegin·End·Enter·Leave — Docs/Design/TouchInput.ko.md 5.5절). PlayerController의
    // enableClickEvents·enableMouseOverEvents·enableTouchEvents·enableTouchOverEvents가 켠다. 같은
    // Actor의 다른 컴포넌트로 옮긴 것은 들어옴·나감이 아니다. 파괴 대기 Actor에는 부르지 않는다.
    virtual void OnPointerPressed(const PointerHit& pointer) noexcept {
        (void)pointer;
    }

    virtual void OnPointerReleased(const PointerHit& pointer) noexcept {
        (void)pointer;
    }

    virtual void OnPointerEntered(const PointerHit& pointer) noexcept {
        (void)pointer;
    }

    virtual void OnPointerLeft(const PointerHit& pointer) noexcept {
        (void)pointer;
    }

    // 같은 자리의 이벤트다(hook 바로 뒤). 리플렉션 바인딩은 저장한다.
    //
    // 사용 예:
    //   (void)lever.actorPointerPressed.TryAddLambda(
    //       [](WeakObjectRef<Actor> self, const PointerHit& pointer) noexcept { ... });
    ROCKS_PROPERTY(Category = "Input", Params = "touchedActor,pointer")
    Event<WeakObjectRef<Actor>, const PointerHit&> actorPointerPressed;
    ROCKS_PROPERTY(Category = "Input", Params = "touchedActor,pointer")
    Event<WeakObjectRef<Actor>, const PointerHit&> actorPointerReleased;
    ROCKS_PROPERTY(Category = "Input", Params = "touchedActor,pointer")
    Event<WeakObjectRef<Actor>, const PointerHit&> actorPointerEntered;
    ROCKS_PROPERTY(Category = "Input", Params = "touchedActor,pointer")
    Event<WeakObjectRef<Actor>, const PointerHit&> actorPointerLeft;

    // view target hook이다(UE BecomeViewTarget·EndViewTarget — Docs/Design/EngineRuntime 37.3절).
    // playerController(CameraDirector의 소유자)의 카메라가 이 Actor를 지금 대상이나 전환 도착
    // 대상으로 삼기 시작할 때 Become, 둘 다 아니게 될 때 End를 받는다. 한 카메라에 대해 늘 짝이다
    // (World·Level이 끝나 카메라가 함께 끝날 때만 End가 없다). 파괴 대기 Actor에는 부르지 않는다.
    virtual void OnBecomeViewTarget(ObjectHandle playerController) noexcept {
        (void)playerController;
    }

    virtual void OnEndViewTarget(ObjectHandle playerController) noexcept {
        (void)playerController;
    }

    // 정리 hook이다. 다른 Actor 파괴·Spawn 요청은 허용한다(같은 프레임 정리 단계에서 처리된다).
    // reason은 정리 이유다(17.2절). OnStart를 받지 못했어도 OnAwake가 성공했으면 받는다.
    virtual void OnDestroy(EndPlayReason) noexcept {
    }

protected:
    // 재생성 뒤 반사 밖 native handle을 새 객체로 옮긴다(Component::RemapRegenerationHandles와 같은
    // 계약 — 31장 32.63절 c5d-D1·32.65절 c5d2-D1). 기본은 owner_·instigator_다(level_은 재생성되지
    // 않는다). 재정의는 자기 handle을 옮긴 뒤 Actor::RemapRegenerationHandles를 부른다. World만
    // 부른다(protected — World::RemapRegeneratedHandles).
    virtual uint32 RemapRegenerationHandles(ActorRegenerationRemap remap, void* user) noexcept;

    // 시작 전 Tick 설정을 바꾼다. 생성자나 OnAwake에서 쓴다.
    TickSettings& PrimaryTick() noexcept {
        return tickSettings_;
    }

    // 복제 설정의 클래스 기본값을 정한다(생성자 전용 — ActorReplication의 예).
    ActorReplication& PrimaryReplication() noexcept {
        return replication_;
    }

    // 공간 로드의 클래스 기본값을 정한다(생성자 전용 — Docs/Design/WorldStreaming 2.3절 표).
    // 에디터 데이터 없는 빌드에서는 아무것도 하지 않는다. 예:
    //   explicit HeightFog(Allocator& allocator) noexcept : Actor(allocator) {
    //       SetDefaultSpatiallyLoaded(false);
    //   }
    void SetDefaultSpatiallyLoaded(bool spatial) noexcept {
#if ROCKS_WITH_EDITOR_DATA
        spatiallyLoaded_ = spatial;
#else
        (void)spatial;
#endif
    }

private:
    friend class World;
    // 편입 시험이 장부 밖 그래프를 손상시킨다(Private/LevelGraphTestAccess.h — Tests/ 전용).
    friend struct detail::LevelGraphTestAccess;
    // 쿠킹 전처리가 소유 배열에서 EditorOnly 객체를 뺀다(LevelStrip.cpp — LevelPackage 6.2절).
    friend struct detail::LevelStripAccess;
    // 복제 사본의 Entity ID를 다시 매긴다(WorldEntityRemap.cpp — LevelPackage 6.10절).
    friend struct detail::EntityRemapAccess;
    // 선언이 사라진 root의 자리를 새 root에 준다(World/VanishedComponents.h).
    friend class detail::VanishedComponentRelocation;

protected:
    // --- 프레임워크 내부 hook(Docs/Design/EngineRuntime 17.8절 ERD19) ---
    // Gameplay 모듈의 프레임워크 클래스(GameDirector·GameState·PlayerState·Controller·Pawn·
    // CameraDirector)와 엔진 Actor 클래스(광원 Actor 등 — 24.2.5절)만 재정의하고 final로 닫는다.
    // 게임 코드는 OnAwake·OnDestroy를 쓴다.

    // Component OnRegister 뒤, Actor OnAwake 전(UE PreInitializeComponents). 실패는 OnAwake 실패와
    // 같다(Spawn 실패, OnDestroy 없음).
    virtual Result<void> OnFrameworkPreAwake() noexcept {
        return Result<void>::Success();
    }

    // 모든 Component OnAwake 뒤, OnEnable 전(UE PostInitializeComponents). 실패하면 Spawn이
    // 실패하고 OnAwake가 성공했으므로 정리에서 OnDestroy를 받는다.
    virtual Result<void> OnFrameworkPostAwake() noexcept {
        return Result<void>::Success();
    }

    // 정리의 OnDisable 전(UE Destroyed·EndPlay의 엔진 부분). OnAwake가 성공한 Actor만 받는다.
    virtual void OnFrameworkEndPlay(EndPlayReason) noexcept {
    }

    // 이 Actor의 Component OnRegister를 모두 부른 뒤, OnFrameworkPreAwake 전(UE
    // PostRegisterAllComponents — 17.8절). 위 셋과 달리 편집 World에서도 부른다(엔진 Actor가 World
    // 색인에 드는 자리 — 지형 TerrainProxy). 반환이 없다: 실패는 hook이 로그로 남기고 Actor는
    // 그대로다. 나중에 AddComponent로 더한 Component에는 부르지 않는다(그 Component의 OnRegister가
    // 맡는다). hook 안 파괴 요청은 OnRegister 안 파괴와 같다(깨지 않고 정리된다).
    virtual void OnFrameworkComponentsRegistered() noexcept {
    }

    // 정리에서 Component 등록 해제 전(OnDestroy 뒤 — UE UnregisterAllComponents의 Super 전 부분).
    // OnFrameworkComponentsRegistered를 받은 Actor만 받는다(편집 World도). 따로 파괴한
    // Component에는 부르지 않는다(그 Component의 OnUnregister가 맡는다).
    virtual void OnFrameworkComponentsUnregistering() noexcept {
    }

    // 편집·undo가 navmesh에 드는 필드를 바꾼 뒤 부른다(Apply = "OnNavigationValueAssigned"인 필드 —
    // 쓰기가 끝난 뒤 World::FlushDeferredEditEffects에서, 여러 필드를 바꿔도 한 번). 재정의가
    // navigation에 바뀜을 알린다. 실행 중 setter는 이것을 부르지 않고 스스로 알린다. 기본은
    // 아무것도 하지 않는다.
    virtual void OnNavigationValuesEdited() noexcept {
    }

    // navmesh에 드는 필드의 Apply다(파생 클래스가 필드에 단다). OnNavigationValuesEdited를 미룬다.
    void OnNavigationValueAssigned() noexcept;

private:
    // 뿌리 SceneComponent의 월드 회전이다. 뿌리가 없거나 World 밖이면 단위 회전이다.
    Quatd RootQuaternion() const noexcept;

    // 미룬 편집 효과(Docs/Design/WorldEditing.ko.md 3.1절 3항 — Component::DeferEditEffect와 같은
    // 규칙)다.
    void DeferEditEffect(EditEffect effect) noexcept;

    void HoldEditEffect(EditEffect effect) noexcept {
        heldEditEffects_ |= EditEffectBit(effect);
    }

    void ReleaseEditEffect(EditEffect effect) noexcept {
        heldEditEffects_ &= static_cast<uint16>(~EditEffectBit(effect));
    }

    void TakeEditEffect(EditEffect effect) noexcept {
        ReleaseEditEffect(effect);
        pendingEditEffects_ &= static_cast<uint16>(~EditEffectBit(effect));
    }

    // enabled·tickSettings setter의 Apply다(활성 전환·Tick 다시 등록을 미룬다).
    void OnEnabledAssigned() noexcept;
    void OnTickSettingsAssigned() noexcept;
    // hidden·actorEnableCollision setter의 Apply다(가시성·충돌 효과를 미룬다). initialLifeSpan은
    // 장부 사본만 맞춘다.
    void OnHiddenAssigned() noexcept;
    void OnActorEnableCollisionAssigned() noexcept;
    void OnInitialLifeSpanAssigned() noexcept;
    // owner setter의 Apply다. 소유자가 바뀌었음을 Actor 관찰자에게 알리는 곳은 여기 하나다.
    void OnOwnerAssigned() noexcept;
    // replication setter의 Apply다. 설정이 바뀌었음을 Actor 관찰자에게 알린다.
    void OnReplicationAssigned() noexcept;
    // 아직 시작하지 않은 새 Actor의 소유자와 원인을 쓴다(검사와 알림 없음 — World의 Spawn과 편입).
    void LinkOwnership(ObjectHandle owner, ObjectHandle instigator) noexcept;
#if ROCKS_WITH_EDITOR_DATA
    // 편집 경로의 상태 검사다(Docs/Design/WorldEditing.ko.md 3.1절 5항): 파괴 요청된 Actor의 편집을
    // Destroyed로 거부한다(실행 중 API와 같다).
    Result<void> BeforeEdit(const EditChange& change) noexcept;
#endif

    ROCKS_NATIVE() World* world_ = nullptr;
    // actors 포함 관계에서 유도되는 값이다(편입이 다시 채운다).
    ROCKS_NATIVE() ObjectHandle level_;
    ROCKS_PROPERTY(ReadOnly, Required, Name = "components", ScriptReadOnly)
    ObjectRefArray<Component> components_;
    // UE AActor::RootComponent처럼 영속 강한 참조다. 늘 components_ 안의 객체라 새 생존 간선을
    // 만들지 않는다. 쓰기는 Registry SetReference로만 한다(Actor·World 구현).
    ROCKS_PROPERTY(ReadOnly, Name = "rootComponent", ScriptReadOnly)
    ObjectRef<SceneComponent> rootComponent_;
    // Tick 설정이다(A5c — 생성자 값은 클래스 기본값 레코드에 들어가고, 차이 저장이 기본값과 같은
    // 값을 생략하므로 기본값 변경이 인스턴스에 반영된다. 9.1절). 편집·경로 쓰기는 setter를 지나
    // Tick을 다시 등록한다(Docs/Design/WorldEditing.ko.md 3.2절).
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnTickSettingsAssigned", Name = "tickSettings", Edit,
                   EditScope = "Archetype", Category = "Actor Tick", FlattenStruct)
    TickSettings tickSettings_;
    ROCKS_SETTER(AssignTickSettings, tickSettings_)
    // 원하는 활성 상태다. 편집·경로 쓰기는 setter를 지나 활성 전환을 미룬다(실행 중 API는
    // SetEnabled).
    ROCKS_PROPERTY(
        ReadOnly, Replicated, Notify, Apply = "OnEnabledAssigned", Name = "enabled", ScriptReadOnly,
        Edit, Category = "Activation", DisplayName = "Actor Enabled",
        Help = "Whether the actor is enabled. A disabled actor and its components do not tick.")
    bool enabled_ = true;
    ROCKS_SETTER(AssignEnabled, enabled_)
    // Actor 전체 게임 숨김이다(UE bHidden — Docs/Design/WorldSettings 3.4.1절). 편집·경로 쓰기는
    // setter를 지나 가시성 효과를 미룬다(실행 중 API는 SetActorHiddenInGame).
    ROCKS_PROPERTY(ReadOnly, Replicated, Notify, Apply = "OnHiddenAssigned", Name = "hidden",
                   ScriptReadOnly, Edit, Category = "Rendering",
                   DisplayName = "Actor Hidden In Game",
                   Help = "Hides the whole actor in game worlds. The editor still shows it.")
    bool hidden_ = false;
    ROCKS_SETTER(AssignHidden, hidden_)
    // Actor 전체 충돌 켬이다(UE bActorEnableCollision — 편집 칸은 없고 undo·prefab override가
    // 경로로 쓴다). 실행 중 API는 SetActorEnableCollision.
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnActorEnableCollisionAssigned",
                   Name = "actorEnableCollision", ScriptReadOnly)
    bool actorEnableCollision_ = true;
    ROCKS_SETTER(AssignActorEnableCollision, actorEnableCollision_)
    // 복제 설정이다(Docs/Design/GameNetworking 6.1절). 설정 자체는 복제하지 않는다. 실행 중 API는
    // SetReplicated다.
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnReplicationAssigned", Name = "replication", Edit,
                   Category = "Replication", FlattenStruct)
    ActorReplication replication_;
    ROCKS_SETTER(AssignReplication, replication_)
    // 시작할 때 거는 LifeSpan(초 — UE InitialLifeSpan, 0 이하는 없음)이다. SetLifeSpan도 쓴다.
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnInitialLifeSpanAssigned", Name = "initialLifeSpan",
                   ScriptReadOnly, Edit, Category = "Actor", DisplayName = "Initial Life Span",
                   Help = "Seconds the actor lives after it starts. Zero or less lives forever.")
    double initialLifeSpan_ = 0.0;
    ROCKS_SETTER(AssignInitialLifeSpan, initialLifeSpan_)
    // 영속 Entity ID의 저장 값이다(WorldEditing 2.1절 — ReadOnly·setter 없음, World가 Spawn 때
    // 쓴다).
    ROCKS_PROPERTY(ReadOnly, Name = "entityGuid", DisplayOnly, Category = "Actor",
                   Help = "Persistent entity ID assigned when the actor was spawned.")
    Guid entityGuid_;
    // 게임 중에 만들었을 때 World 상태와 함께 저장하는지다(Docs/Design/SaveGame.ko.md 7.1절
    // SV-D30). 저장과 되살릴 때만 읽으므로 바꾸어도 할 일이 없다.
    ROCKS_PROPERTY(Name = "savesWithWorld", ScriptWritable, Edit, Category = "Saving",
                   Help = "Saves the actor with the world state when it was spawned during play. "
                          "Actors placed in a level are saved by their save fields instead.")
    bool savesWithWorld_ = false;
    // 만드는 자리가 막혔을 때 할 일이다(Docs/Design/PhysicsModule 5.7절). Spawn이 한 번만 읽으므로
    // 바꾸어도 할 일이 없다.
    ROCKS_PROPERTY(Name = "spawnCollision", ScriptWritable, Edit, Advanced, Category = "Actor",
                   DisplayName = "Spawn Collision Handling",
                   Help = "What to do when the actor is spawned during play where something blocks "
                          "it. Actors placed in a level always keep their place.")
    SpawnCollisionMethod spawnCollision_ = SpawnCollisionMethod::AlwaysSpawn;
    // 태그다(31.4절 — 바꾸기는 AddTag·RemoveTag·SetTags, 편집·경로 쓰기는 setter).
    ROCKS_PROPERTY(ReadOnly, Notify, Name = "tags", Edit, Advanced, Category = "Actor",
                   Help = "Tags for grouping and finding actors.")
    Array<Name> tags_;
    ROCKS_SETTER(AssignTags, tags_)
#if ROCKS_WITH_EDITOR_DATA
    // 표시 이름이다(EditorOnly 필드 — 쿠킹 본문에 없다, LevelPackage 6.1절 LP-W2). 부수 효과가 없어
    // 편집 경로가 바로 쓴다(EditorOnly 필드는 Notify를 달 수 없다 — RMC2901. 편집기는 Transaction
    // 통지로 다시 그린다). Edit은 편집 명령(Outliner 이름 바꾸기 — RocksStrata 24장 STD66)이 쓰기
    // 위해서다. MaxLabelBytes 상한은 편집기 World 문서 규칙(WorldDocument::CheckEdit)이 건다.
    ROCKS_PROPERTY(EditorOnly, Edit, Name = "label", Category = "Actor",
                   Help = "Display name of the actor in the editor. It does not have to be unique.")
    String label_;
    // 레벨 폴더 id다(FolderId — label_처럼 편집 경로가 바로 쓴다. Details는 보이지 않는다).
    ROCKS_PROPERTY(EditorOnly, Edit, Name = "folderId", Category = "Actor",
                   Help = "Identity of the level folder that contains the actor.")
    Guid folderId_;
    // 월드 스트리밍 칸 셋이다(Docs/Design/WorldStreaming 2.3절 — label_처럼 편집 경로가 바로 쓴다).
    ROCKS_PROPERTY(EditorOnly, Edit, Advanced, Name = "runtimeGrid", Category = "Actor Streaming",
                   Help = "Name of the streaming grid this actor belongs to. Empty uses the main "
                          "grid of the map.")
    Name runtimeGrid_;
    ROCKS_PROPERTY(EditorOnly, Edit, Name = "spatiallyLoaded", Category = "Actor Streaming",
                   DisplayName = "Is Spatially Loaded",
                   Help = "Loads the actor only near streaming sources. When off, its location "
                          "does not matter.")
    bool spatiallyLoaded_ = true;
    ROCKS_PROPERTY(EditorOnly, Edit, Name = "worldLayers", Category = "Actor Streaming",
                   Help = "World layers this actor belongs to.")
    Array<SoftObjectRef<Object>> worldLayers_;
    // HLOD 칸 둘이다(Docs/Design/Hlod 2.3절 — label_처럼 편집 경로가 바로 쓴다).
    ROCKS_PROPERTY(EditorOnly, Edit, Name = "includeInHlod", Category = "HLOD",
                   DisplayName = "Include Actor in HLOD",
                   Help = "Shows a simplified version of the actor while its streaming cell is "
                          "not loaded.")
    bool includeInHlod_ = true;
    ROCKS_PROPERTY(EditorOnly, Edit, LazyLoad, Name = "hlodLayer", Category = "HLOD",
                   DisplayName = "HLOD Layer", EnableIf = "includeInHlod",
                   Help = "How the simplified version is made. Empty uses the default HLOD layer "
                          "of the map.")
    SoftObjectRef<Object> hlodLayer_;
#endif
    // 편집기 임시 숨김이다(44.4.2절 1 — 리플렉션 필드가 아니라 저장·복제·Details에 없다). 자리는
    // 모든 빌드에 있고 쿠킹 빌드에서는 늘 거짓이다(리플렉션 선언은 조건 블록 안에 둘 수 없다 —
    // RMC2501).
    ROCKS_NATIVE() bool temporarilyHiddenInEditor_ = false;
    // 편집기가 잠시 보이는 Actor다(42.10절 6 — World가 Spawn 때 정한다). 위와 같은 까닭으로 자리는
    // 모든 빌드에 있다.
    ROCKS_NATIVE() bool editorPreview_ = false;
    // Outliner에 보이는지다(SetListedInOutliner). 위와 같은 까닭으로 자리는 모든 빌드에 있다.
    ROCKS_NATIVE() bool listedInOutliner_ = true;
    // 미룬 편집 효과 비트다(EditEffect — World::FlushDeferredEditEffects가 꺼낸다).
    ROCKS_NATIVE() uint16 pendingEditEffects_ = 0;
    // 실행 중 API가 쥔 효과다(HoldEditEffect).
    ROCKS_NATIVE() uint16 heldEditEffects_ = 0;
    ROCKS_NATIVE() bool tickEnabled_ = true;
    // 게임 논리 참조다(17.3절). 실행 중 값이라 저장하지 않는다. 언리얼의 Owner·Instigator처럼
    // 복제한다. 실행 중 API는 SetOwner·SetInstigator다.
    ROCKS_PROPERTY(ReadOnly, Replicated, Transient, Apply = "OnOwnerAssigned", Name = "owner")
    WeakObjectRef<Actor> owner_;
    ROCKS_SETTER(AssignOwner, owner_)
    ROCKS_PROPERTY(ReadOnly, Replicated, Transient, Name = "instigator")
    WeakObjectRef<Actor> instigator_;
    ROCKS_SETTER(AssignInstigator, instigator_)
};

} // namespace rocks
