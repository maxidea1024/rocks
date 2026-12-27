#pragma once

#include <Core/Result.h>
#include <Meta/Annotations.h>
#include <Object/ObjectRefs.h>
#include <World/Actor.h>
#include <World/Component.h>
#include <World/SceneComponent.h>

namespace rocks::world_fixture {

// 세부 패널 버튼 줄 fixture다(Docs/Design/ScriptRuntime/55-EI13.ko.md "EI13b3 상세"): 필드가 있는
// 범주(Preview)와 하위 묶음(Preview|Build), 버튼만 있는 범주(Tools)와 하위 묶음(Tools|Extra), 범주
// 없는 버튼(타입 이름 범주), 숨긴 범주(Secret)의 버튼, 그 아래 다시 보이게 한
// 묶음(Secret|Shown)의 버튼, 실패하는 버튼.
//
// 컴포넌트가 상속한 필드의 범주도 숨긴다. 남는 맨 위 범주는 이 클래스가 선언한 것뿐이다.
ROCKS_CLASS(HideCategories = "Secret;Activation;Replication;Tags;Component;Component Tick",
            ShowCategories = "Secret|Shown")
class InspectorButtonComponent : public Component {
    ROCKS_GENERATED_BODY()

public:
    using Component::Component;

    ROCKS_PROPERTY(Edit, Category = "Preview") int32 presses = 0;
    ROCKS_PROPERTY(Edit, Category = "Preview|Limits") int32 limit = 5;
    ROCKS_PROPERTY(Edit, Category = "Preview|Build") int32 builds = 0;

    ROCKS_FUNCTION(EditorButton, Category = "Preview", DisplayPriority = 1)
    void CountUp() noexcept {
        presses += 1;
    }

    ROCKS_FUNCTION(EditorButton, DisplayName = "Count Down", Category = "Preview",
                   Help = "Lowers the count by one.", DisplayPriority = 2)
    void Lower() noexcept {
        presses -= 1;
    }

    ROCKS_FUNCTION(EditorButton, Category = "Preview|Build")
    virtual void Build() noexcept {
        builds += 1;
    }

    ROCKS_FUNCTION(EditorButton, Category = "Tools") void RunTool() noexcept {
        presses += 100;
    }

    // 값을 바꾼 뒤 실패한다(누르기가 되돌린다).
    ROCKS_FUNCTION(EditorButton, Category = "Tools|Extra") Result<void> Reject() noexcept {
        presses = -1;
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    ROCKS_FUNCTION(EditorButton) void Clear() noexcept {
        presses = 0;
    }

    ROCKS_FUNCTION(EditorButton, Category = "Secret") void Reveal() noexcept {
        presses = 1000;
    }

    ROCKS_FUNCTION(EditorButton, Category = "Secret|Shown") void Peek() noexcept {
        presses += 1;
    }
};

// 물려받은 버튼을 재정의하고 자기 버튼을 더하는 파생이다.
ROCKS_CLASS()
class InspectorButtonChildComponent final : public InspectorButtonComponent {
    ROCKS_GENERATED_BODY()

public:
    using InspectorButtonComponent::InspectorButtonComponent;

    void Build() noexcept override {
        builds += 10;
    }

    ROCKS_FUNCTION(EditorButton, Category = "Child") void ChildOnly() noexcept {
        builds += 100;
    }
};

// 선언 컴포넌트의 버튼이 부르는 객체를 보는 Actor다. 같은 범주(Preview)에 Actor와 컴포넌트의 버튼이
// 함께 있다.
ROCKS_CLASS()
class InspectorButtonActor final : public Actor {
    ROCKS_GENERATED_BODY()

public:
    using Actor::Actor;

    ROCKS_PROPERTY(Edit, Category = "Preview") int32 actorPresses = 0;

    ROCKS_FUNCTION(EditorButton, Category = "Preview") void PressActor() noexcept {
        actorPresses += 1;
    }

    ObjectHandle Part() const noexcept {
        return part.Handle();
    }

protected:
    ROCKS_PROPERTY(Subobject, Root) ObjectRef<SceneComponent> root;
    ROCKS_PROPERTY(Subobject) ObjectRef<InspectorButtonComponent> part;
};

} // namespace rocks::world_fixture
