#pragma once

#include <Base/Compiler.h>
#include <Core/Containers/Array.h>
#include <Core/Text/String.h>
#include <Meta/Annotations.h>
#include <Object/ObjectRefs.h>
#include <World/Actor.h>
#include <World/Component.h>
#include <World/SceneComponent.h>
#include <World/WorldTypes.h>
#include <WorldTestFixtures/CommandShapeFixture.h>

// 자식 Actor 템플릿 시험 대상이다(Docs/Design/EngineRuntime 47.12절). 템플릿이 담는 값, 담지 않는
// 값(실행 상태, 편집기 전용)과 담지 못하는 값(객체 참조)을 모두 가진다.
namespace rocks::world_fixture {

ROCKS_STRUCT()
struct TemplateBarrel {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit) float length = 1.0f;
    ROCKS_PROPERTY(Edit) int32 count = 1;
};

ROCKS_CLASS()
class TemplatePartComponent final : public Component {
    ROCKS_GENERATED_BODY()

public:
    explicit TemplatePartComponent(Allocator& allocator) noexcept
        : Component(allocator), barrels(allocator) {
    }

    ROCKS_PROPERTY(Edit) Array<TemplateBarrel> barrels;
};

// 기반 클래스의 값은 클래스를 바꿔도 남는다.
ROCKS_CLASS()
class TemplateBaseActor : public Actor {
    ROCKS_GENERATED_BODY()

public:
    explicit TemplateBaseActor(Allocator& allocator) noexcept : Actor(allocator) {
        PrimaryTick().priority = 3;
    }

    ROCKS_PROPERTY(Edit) int32 power = 5;
};

ROCKS_CLASS()
class TemplateTurretActor final : public TemplateBaseActor {
    ROCKS_GENERATED_BODY()

public:
    explicit TemplateTurretActor(Allocator& allocator) noexcept
        : TemplateBaseActor(allocator), title(allocator), icon(allocator), farIcon(allocator) {
    }

    ObjectHandle Root() const noexcept {
        return root.Handle();
    }

    ObjectHandle Part() const noexcept {
        return part.Handle();
    }

    ROCKS_PROPERTY(Edit) String title;
    ROCKS_PROPERTY(Edit) TemplateBarrel barrel;
    ROCKS_PROPERTY(Edit) SoftObjectRef<CommandShapeKind> icon;
    ROCKS_PROPERTY(Edit, LazyLoad) SoftObjectRef<CommandShapeKind> farIcon;
    ROCKS_PROPERTY(Edit) WeakObjectRef<Actor> target;
    ROCKS_PROPERTY(Transient) int32 heat = 0;

protected:
    ROCKS_PROPERTY(Subobject, Root) ObjectRef<SceneComponent> root;
    ROCKS_PROPERTY(Subobject) ObjectRef<TemplatePartComponent> part;
};

// 터릿의 필드를 갖지 않는 다른 클래스다.
ROCKS_CLASS()
class TemplateLampActor final : public TemplateBaseActor {
    ROCKS_GENERATED_BODY()

public:
    using TemplateBaseActor::TemplateBaseActor;
};

} // namespace rocks::world_fixture
