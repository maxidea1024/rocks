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
class SubobjectSceneComponent : public SceneComponent {
    ROCKS_GENERATED_BODY()

public:
    using SceneComponent::SceneComponent;

    ROCKS_PROPERTY() int32 setting = 0;
};

ROCKS_CLASS()
class SubobjectLogicComponent : public Component {
    ROCKS_GENERATED_BODY()

public:
    using Component::Component;

    ROCKS_PROPERTY() int32 level = 0;
};

ROCKS_CLASS()
class SubobjectActor : public Actor {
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

// 상속 subobject 형 교체(SubobjectClass — Docs/Design/Prefab 16.40절 PF1f) 시험의 교체 형이다:
// SubobjectSceneComponent에 필드 shine을 더한다.
ROCKS_CLASS()
class SubobjectFancySceneComponent final : public SubobjectSceneComponent {
    ROCKS_GENERATED_BODY()

public:
    using SubobjectSceneComponent::SubobjectSceneComponent;

    ROCKS_PROPERTY() int32 shine = 0;
};

// 저장 필드를 더하지 않는 교체 형이다(기본값 레코드 byte는 SubobjectLogicComponent와 같고 지문만
// 항목 형으로 달라진다 — 16.40절 SC7).
ROCKS_CLASS()
class SubobjectQuietLogicComponent final : public SubobjectLogicComponent {
    ROCKS_GENERATED_BODY()

public:
    using SubobjectLogicComponent::SubobjectLogicComponent;
};

// SubobjectActor의 root(Root 항목)·part를 SubobjectFancySceneComponent로, logic을
// SubobjectQuietLogicComponent로 바꾼 Actor다(UE SetDefaultSubobjectClass 대응). 펼친 표
// 모양(root → part → logic)은 그대로다. hook은 base hook(part.setting = DefaultPartSetting) 뒤에
// 돌아 With<U>로 part.setting을 SettingScale배로, root·part의 shine을 DefaultShine으로 둔다.
// Sparks 클래스가 상속한다(재생성 시험 — ScriptWorldSubobjectClassTests.cpp).
ROCKS_CLASS(ScriptExtensible,
            SubobjectClass(root = "::rocks::world_fixture::SubobjectFancySceneComponent",
                           part = "::rocks::world_fixture::SubobjectFancySceneComponent",
                           logic = "::rocks::world_fixture::SubobjectQuietLogicComponent"))
class SubobjectSwapActor : public SubobjectActor {
    ROCKS_GENERATED_BODY()

public:
    using SubobjectActor::SubobjectActor;

    // 파생 hook이 교체 형 필드 shine에 주는 값이다.
    static constexpr int32 DefaultShine = 11;
    // 파생 hook이 base hook이 쓴 part.setting에 곱하는 수다(hook 순서 확인).
    static constexpr int32 SettingScale = 10;

    // SubobjectFixture.cpp.
    ROCKS_WORLDTESTFIXTURES_API static Result<void>
    InitSubobjectDefaults(SubobjectDefaultsContext& context) noexcept;
};

// 교체 없이 part를 With<SubobjectFancySceneComponent>로 고르는 Actor다(실제 생성 형이 U의 파생이
// 아니라 InvalidArgument — SpawnActor가 실패한다).
ROCKS_CLASS()
class SubobjectUnswappedActor final : public SubobjectActor {
    ROCKS_GENERATED_BODY()

public:
    using SubobjectActor::SubobjectActor;

    // SubobjectFixture.cpp.
    ROCKS_WORLDTESTFIXTURES_API static Result<void>
    InitSubobjectDefaults(SubobjectDefaultsContext& context) noexcept;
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
