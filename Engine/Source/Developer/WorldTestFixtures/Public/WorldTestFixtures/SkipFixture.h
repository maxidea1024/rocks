#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/OrderedMap.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Meta/Annotations.h>
#include <Object/ObjectRefs.h>
#include <Object/SubobjectDefaultsContext.h>
#include <World/Actor.h>
#include <World/Component.h>
#include <World/SoftEntityId.h>
#include <WorldTestFixtures/SubobjectFixture.h>

// 레벨 패키지 시험 대상이다(Docs/Design/LevelPackage):
// - NeedyActor·NeedyComponent(2.5절 LP9 모르는 노드 타입 건너뛰기): 선언 subobject Component의
//   Required 단일 참조 대상이 건너뛴 노드면 그 Component만 뺄 수 없으므로 소유 Actor를 건너뛴다.
// - EntityLinksComponent(6.10절 RemapEntities): 배열·Map 값·Optional 안의 SoftEntityId 값.
// - TunableActor(4.1절 cookKey): 선언 subobject 기본값을 시험이 바꿀 수 있다(그 타입을 쓰는 레벨의
//   cookKey 유도 입력이 기본값 변화에 반응하는지 본다).
namespace rocks::world_fixture {

ROCKS_CLASS()
class NeedyComponent final : public Component {
    ROCKS_GENERATED_BODY()

public:
    using Component::Component;

    // 반드시 있어야 하는 대상이다(Required 단일 참조).
    ROCKS_PROPERTY(Required) ObjectRef<Object> needed;
};

ROCKS_CLASS()
class NeedyActor final : public Actor {
    ROCKS_GENERATED_BODY()

public:
    using Actor::Actor;

    ROCKS_PROPERTY(Subobject) ObjectRef<NeedyComponent> needy;
};

ROCKS_CLASS()
class TunableActor final : public Actor {
    ROCKS_GENERATED_BODY()

public:
    using Actor::Actor;

    // InitSubobjectDefaults가 logic.level에 주는 값을 바꾼다(시험 전용 — 한 스레드).
    ROCKS_WORLDTESTFIXTURES_API static void SetTunedLevel(int32 level) noexcept;

    // logic.level을 SetTunedLevel 값으로 둔다(SkipFixture.cpp).
    ROCKS_WORLDTESTFIXTURES_API static Result<void>
    InitSubobjectDefaults(SubobjectDefaultsContext& context) noexcept;

protected:
    ROCKS_PROPERTY(Subobject) ObjectRef<SubobjectLogicComponent> logic;
};

ROCKS_CLASS()
class EntityLinksComponent final : public Component {
    ROCKS_GENERATED_BODY()

public:
    explicit EntityLinksComponent(Allocator& allocator) noexcept
        : Component(allocator), list(allocator), byKey(allocator) {
    }

    ROCKS_PROPERTY() Array<SoftEntityId> list;
    ROCKS_PROPERTY() OrderedMap<int32, SoftEntityId> byKey;
    ROCKS_PROPERTY() Optional<SoftEntityId> maybe;
};

} // namespace rocks::world_fixture
