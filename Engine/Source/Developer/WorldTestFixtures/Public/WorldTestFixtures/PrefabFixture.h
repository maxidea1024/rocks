#pragma once

#include <Base/Compiler.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/OrderedMap.h>
#include <Core/Optional.h>
#include <Meta/Annotations.h>
#include <Object/Event.h>
#include <Object/InstancedStruct.h>
#include <Object/ObjectRefArray.h>
#include <Object/ObjectRefs.h>
#include <Object/PropertyBag.h>
#include <Object/SoftObjectRef.h>
#include <Object/StructRefArray.h>
#include <World/Actor.h>
#include <World/Component.h>

// 프리팹 원형 시험 대상이다(Docs/Design/Prefab/08-Pf2ArchetypeData.ko.md 11.4·11.8절):
// - PrefabTransientComponent·PrefabDeprecatedActor: 원형에 저장할 수 없는 노드(Transient·Deprecated
//   클래스) — 인코딩이 조용히 빼지 않고 거부한다.
// - PrefabCacheActor: 복제 제외(DuplicateTransient) 필드 — 원형 본문에는 남고 spawn이 건너뛴다.
// - PrefabSoftActor: 쓰임마다 다른 Soft 필드(plain·LazyLoad·LazyLoad 묶음·EditorOnly·Required) —
//   저장 의존 분류.
// - PrefabEventComponent: 이벤트 필드와 바인딩 대상 함수 — 원형 밖 이벤트 바인딩 거부.
// - PrefabHookActor: 깨우기 hook을 시험이 조종한다(PF3 spawn — 건 함수를 깨울 때마다 먼저 부르고
//   failAwake면 OnAwake 실패 — hook 안 spawn·인스턴스 하나만 실패,
//   Docs/Design/Prefab/09-Pf3Spawn.ko.md 12.9절).
namespace rocks::world_fixture {

ROCKS_CLASS(Transient)
class PrefabTransientComponent final : public Component {
    ROCKS_GENERATED_BODY()

public:
    using Component::Component;

    ROCKS_PROPERTY() int32 value = 0;
};

ROCKS_CLASS(Deprecated)
class PrefabDeprecatedActor final : public Actor {
    ROCKS_GENERATED_BODY()

public:
    using Actor::Actor;
};

ROCKS_CLASS()
class PrefabCacheActor final : public Actor {
    ROCKS_GENERATED_BODY()

public:
    using Actor::Actor;

    // 복제(프리팹 spawn 포함)에서 원형 값을 쓰지 않는 필드다.
    ROCKS_PROPERTY(DuplicateTransient) int32 cached = 0;
    ROCKS_PROPERTY() int32 kept = 0;
};

ROCKS_CLASS()
class PrefabSoftActor final : public Actor {
    ROCKS_GENERATED_BODY()

public:
    explicit PrefabSoftActor(Allocator& allocator) noexcept
        : Actor(allocator), plain(allocator), lazy(allocator),
#if ROCKS_WITH_EDITOR_DATA
          editorOnly(allocator),
#endif
          required(allocator) {
    }

    // 함께 읽는 대상(Hard 의존)이다.
    ROCKS_PROPERTY() SoftObjectRef<> plain;
    // 함께 읽지 않는 대상(Soft 의존)이다.
    ROCKS_PROPERTY(LazyLoad) SoftObjectRef<> lazy;
    // 묶음 멤버도 필드의 LazyLoad를 물려받는다(Soft 의존 — 리플렉션 B9n4a).
    ROCKS_PROPERTY(LazyLoad) PropertyBag lazyBag;
#if ROCKS_WITH_EDITOR_DATA
    // 편집기만 쓰는 대상(EditorOnly 의존)이다.
    ROCKS_PROPERTY(EditorOnly) SoftObjectRef<> editorOnly;
#endif
    // 대상이 없으면 저장이 MissingDependency다.
    ROCKS_PROPERTY(Required) SoftObjectRef<> required;
};

ROCKS_CLASS()
class PrefabEventComponent final : public Component {
    ROCKS_GENERATED_BODY()

public:
    explicit PrefabEventComponent(Allocator& allocator) noexcept
        : Component(allocator), fired(allocator) {
    }

    // total에 amount를 더한다(바인딩 대상 함수).
    ROCKS_FUNCTION() void Add(int32 amount) noexcept {
        total += amount;
    }

    ROCKS_PROPERTY(Params = "amount") Event<int32> fired;
    ROCKS_PROPERTY() int32 total = 0;
};

ROCKS_CLASS()
class PrefabHookActor final : public Actor {
    ROCKS_GENERATED_BODY()

public:
    using Actor::Actor;

    // 깨울 때마다 부르는 시험 함수다(user는 건 쪽 상태).
    using AwakeHook = void (*)(PrefabHookActor& actor, void* user) noexcept;

    // hook을 건다(null이면 푼다). 시험 스레드 전용이다(PrefabFixture.cpp).
    ROCKS_WORLDTESTFIXTURES_API static void SetAwakeHook(AwakeHook hook, void* user) noexcept;

    // 건 hook을 먼저 부르고(hook이 failAwake를 켤 수 있다) failAwake면 InvalidArgument, 아니면
    // 성공한다.
    ROCKS_WORLDTESTFIXTURES_API Result<void> OnAwake() noexcept override;

    // 참이면 OnAwake가 실패한다(원형에 저장해 spawn한 Actor가 실패하게 한다).
    ROCKS_PROPERTY() bool failAwake = false;
};

// PrefabLifecycleComponent의 hook 호출 수다(모든 인스턴스 합).
struct PrefabLifecycleCounts {
    uint32 registered = 0;
    uint32 awake = 0;
    uint32 enabled = 0;
    uint32 started = 0;
    uint32 ticked = 0;
};

// 생명 hook을 세는 Component다(Docs/Design/Prefab/11-Pf5Placement.ko.md 14.9절 PF5g2 — 편집
// World에서 연 레벨의 배치 펼치기가 등록만 하고 게임 hook을 부르지 않는지). Tick을 켜 둔다(게임
// World라면 OnTick이 불린다). 계수는 시험 스레드 전용 전역이다(PrefabFixture.cpp).
ROCKS_CLASS()
class PrefabLifecycleComponent final : public Component {
    ROCKS_GENERATED_BODY()

public:
    explicit PrefabLifecycleComponent(Allocator& allocator) noexcept : Component(allocator) {
        PrimaryTick().tick = true;
    }

    // 지금까지의 호출 수다(ResetCounts로 비운다).
    ROCKS_WORLDTESTFIXTURES_API static PrefabLifecycleCounts Counts() noexcept;
    ROCKS_WORLDTESTFIXTURES_API static void ResetCounts() noexcept;

    ROCKS_WORLDTESTFIXTURES_API Result<void> OnAwake() noexcept override;
    ROCKS_WORLDTESTFIXTURES_API void OnEnable() noexcept override;
    ROCKS_WORLDTESTFIXTURES_API void OnStart() noexcept override;
    ROCKS_WORLDTESTFIXTURES_API void OnTick(const TickContext& context) noexcept override;

protected:
    ROCKS_WORLDTESTFIXTURES_API Result<void> OnRegister() noexcept override;
};

// 참조 행의 struct 자리다(struct 멤버 slot·StructRefArray 원소 slots — 15.25절).
ROCKS_STRUCT()
struct PrefabLinkSlot {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY() ObjectRef<Actor> target;
    ROCKS_PROPERTY() WeakObjectRef<Object> weak;
};

// Registry 컨테이너를 담은 struct다(여러 단계 경로의 ObjectRefArray 원소 — 15.25절).
ROCKS_STRUCT()
struct PrefabLinkGroup {
    ROCKS_GENERATED_BODY()

    explicit PrefabLinkGroup(Allocator& allocator) noexcept : members(allocator) {
    }

    ROCKS_PROPERTY() ObjectRefArray<Actor> members;
};

// 중첩 노드로 가는 참조 행(crossReferences) 시험
// 대상이다(Docs/Design/Prefab/12-Pf6NestingVariant.ko.md 15.24·15.25절 PF6c2b2): 행이 채우는 자리
// (강한 단일 strong·typed·slot.target·slots[i].target, 강한 배열 원소 crew·typedCrew·
// group.members, weak 단일 weak·typedWeak·slot.weak·slots[i].weak, weak 배열 원소 weakList)와 타입
// 진단을 내는 끝(plain·maybe·keyed·payload 안), Cooked가 건너뛰는 EditorOnly 자리(editorWeak)다.
// typed·typedCrew·typedWeak는 대상 타입이 다르면 타입 진단을 본다.
ROCKS_CLASS()
class PrefabLinkActor final : public Actor {
    ROCKS_GENERATED_BODY()

public:
    explicit PrefabLinkActor(Allocator& allocator) noexcept
        : Actor(allocator), crew(allocator), weakList(allocator), slots(allocator),
          group(allocator), typedCrew(allocator), keyed(allocator) {
    }

    ROCKS_PROPERTY() ObjectRef<Actor> strong;
    ROCKS_PROPERTY() ObjectRef<PrefabCacheActor> typed;
    ROCKS_PROPERTY() ObjectRefArray<Actor> crew;
    ROCKS_PROPERTY() WeakObjectRef<Object> weak;
    ROCKS_PROPERTY() Array<WeakObjectRef<Object>> weakList;
    ROCKS_PROPERTY() int32 plain = 0;
    ROCKS_PROPERTY() PrefabLinkSlot slot;
    ROCKS_PROPERTY() StructRefArray<PrefabLinkSlot> slots;
    ROCKS_PROPERTY() PrefabLinkGroup group;
    ROCKS_PROPERTY() ObjectRefArray<PrefabCacheActor> typedCrew;
    ROCKS_PROPERTY() WeakObjectRef<PrefabCacheActor> typedWeak;
    ROCKS_PROPERTY() Optional<int32> maybe;
    ROCKS_PROPERTY() OrderedMap<int32, WeakObjectRef<Object>> keyed;
    ROCKS_PROPERTY() InstancedStruct<> payload;
#if ROCKS_WITH_EDITOR_DATA
    ROCKS_PROPERTY(EditorOnly) WeakObjectRef<Object> editorWeak;
#endif
};

} // namespace rocks::world_fixture
