#pragma once

#include <Meta/Annotations.h>
#include <Object/ObjectRefs.h>
#include <World/Actor.h>
#include <World/Component.h>

// 모르는 노드 타입 건너뛰기 시험 대상이다(Docs/Design/LevelPackage 2.5절 LP9): 선언 subobject
// Component의 Required 단일 참조 대상이 건너뛴 노드면 그 Component만 뺄 수 없으므로 소유 Actor를
// 건너뛴다.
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

} // namespace rocks::world_fixture
