#pragma once

#include <Base/Compiler.h>
#include <Meta/Annotations.h>
#include <Object/Event.h>
#include <Object/SoftObjectRef.h>
#include <World/Actor.h>
#include <World/Component.h>

// 프리팹 원형 시험 대상이다(Docs/Design/Prefab/08-Pf2ArchetypeData.ko.md 11.4·11.8절):
// - PrefabTransientComponent·PrefabDeprecatedActor: 원형에 저장할 수 없는 노드(Transient·Deprecated
//   클래스) — 인코딩이 조용히 빼지 않고 거부한다.
// - PrefabCacheActor: 복제 제외(DuplicateTransient) 필드 — 원형 본문에는 남고 spawn이 건너뛴다.
// - PrefabSoftActor: 쓰임마다 다른 Soft 필드(plain·LazyLoad·EditorOnly·Required) — 저장 의존 분류.
// - PrefabEventComponent: 이벤트 필드와 바인딩 대상 함수 — 원형 밖 이벤트 바인딩 거부.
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

} // namespace rocks::world_fixture
