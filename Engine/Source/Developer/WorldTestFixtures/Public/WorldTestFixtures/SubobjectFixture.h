#pragma once

#include <Core/Result.h>
#include <Meta/Annotations.h>
#include <Object/ObjectRefs.h>
#include <Object/SubobjectDefaultsContext.h>
#include <World/Actor.h>
#include <World/Component.h>
#include <World/SceneComponent.h>

// World 선언 subobject 시험 대상이다(Docs/Design/Prefab 10.7절 — SpawnActor 한 트랜잭션, Component
// Outer, 부착 실행 상태, 파괴 시 필드 비우기). SubobjectActor의 펼친 표: root(Root) → part(root에
// 붙음) → logic(장면 아님). 기본값 덮기는 part.setting = DefaultPartSetting이다.
namespace rocks::world_fixture {

ROCKS_CLASS()
class SubobjectSceneComponent final : public SceneComponent {
    ROCKS_GENERATED_BODY()

public:
    using SceneComponent::SceneComponent;

    ROCKS_PROPERTY() int32 setting = 0;
};

ROCKS_CLASS()
class SubobjectLogicComponent final : public Component {
    ROCKS_GENERATED_BODY()

public:
    using Component::Component;

    ROCKS_PROPERTY() int32 level = 0;
};

ROCKS_CLASS()
class SubobjectActor final : public Actor {
    ROCKS_GENERATED_BODY()

public:
    using Actor::Actor;

    // InitSubobjectDefaults가 part에 주는 값이다.
    static constexpr int32 DefaultPartSetting = 7;

    // 시험이 선언 subobject handle을 읽는다.
    ObjectHandle Root() const noexcept {
        return root.Handle();
    }

    ObjectHandle Part() const noexcept {
        return part.Handle();
    }

    ObjectHandle Logic() const noexcept {
        return logic.Handle();
    }

    // part.setting을 DefaultPartSetting으로 둔다(SubobjectFixture.cpp).
    ROCKS_WORLDTESTFIXTURES_API static Result<void>
    InitSubobjectDefaults(SubobjectDefaultsContext& context) noexcept;

protected:
    ROCKS_PROPERTY(Subobject, Root) ObjectRef<SubobjectSceneComponent> root;
    ROCKS_PROPERTY(Subobject) ObjectRef<SubobjectSceneComponent> part;
    ROCKS_PROPERTY(Subobject) ObjectRef<SubobjectLogicComponent> logic;
};

// unique 규칙 Component다(같은 Actor에 둘이면 AlreadyExists — 런타임 규칙이라 MetaCompiler가 보지
// 않는다).
ROCKS_CLASS()
class SubobjectUniqueComponent final : public Component {
    ROCKS_GENERATED_BODY()

public:
    using Component::Component;

    ComponentTypeRules TypeRules() const noexcept override {
        ComponentTypeRules rules;
        rules.unique = true;
        return rules;
    }
};

// 선언 subobject 둘이 unique 규칙에 걸려 SpawnActor가 Commit 뒤 장부 단계에서 실패하는
// Actor다(되돌리기 시험).
ROCKS_CLASS()
class SubobjectClashActor final : public Actor {
    ROCKS_GENERATED_BODY()

public:
    using Actor::Actor;

protected:
    ROCKS_PROPERTY(Subobject, Root) ObjectRef<SubobjectSceneComponent> root;
    ROCKS_PROPERTY(Subobject) ObjectRef<SubobjectUniqueComponent> first;
    ROCKS_PROPERTY(Subobject) ObjectRef<SubobjectUniqueComponent> second;
};

// part가 Static이고 Movable root에 붙도록 선언된 Actor다(SpawnActor가 부착을 끊고 경고한다 —
// ERD59).
ROCKS_CLASS()
class SubobjectStaticPartActor final : public Actor {
    ROCKS_GENERATED_BODY()

public:
    using Actor::Actor;

    ObjectHandle Root() const noexcept {
        return root.Handle();
    }

    ObjectHandle Part() const noexcept {
        return part.Handle();
    }

    // part의 Mobility를 Static으로 둔다(SubobjectFixture.cpp).
    ROCKS_WORLDTESTFIXTURES_API static Result<void>
    InitSubobjectDefaults(SubobjectDefaultsContext& context) noexcept;

protected:
    ROCKS_PROPERTY(Subobject, Root) ObjectRef<SubobjectSceneComponent> root;
    ROCKS_PROPERTY(Subobject) ObjectRef<SubobjectSceneComponent> part;
};

// 도구 이름(LongToolName)이 Component 이름 상한(64 byte)보다 긴 Component다(AddComponent 이름
// 자르기 시험).
ROCKS_CLASS(Name = "SubobjectComponentWithAToolNameLongerThanTheSixtyFourByteNameLimit")
class SubobjectLongNamedComponent final : public Component {
    ROCKS_GENERATED_BODY()

public:
    using Component::Component;

    static constexpr const char* LongToolName =
        "SubobjectComponentWithAToolNameLongerThanTheSixtyFourByteNameLimit";
};

} // namespace rocks::world_fixture
