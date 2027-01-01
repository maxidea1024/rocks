#pragma once

#include <Core/Containers/Span.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class World;

} // namespace rocks

namespace rocks::editor {

// 컴포넌트를 트리 행에 놓을 때의 판정이다(Docs/Design/RocksStrata 47.6.1절 10 — UE
// SSubobject_RowWidget::OnDragEnter). 앞의 둘만 놓을 수 있다.
enum class ComponentAttachAction : uint8 {
    // 놓은 컴포넌트에 붙인다.
    Attach,
    // 놓은 곳이 지금 부모다 — 떼어 루트 아래로 옮긴다.
    Detach,
    // 끄는 것이나 놓는 곳이 같은 Actor의 살아 있는 컴포넌트가 아니다.
    Invalid,
    // 끄는 것이 SceneComponent가 아니다.
    NotSceneComponent,
    // 끄는 것이 클래스가 선언한 컴포넌트이거나 루트다.
    ClassComponent,
    // 여럿 가운데 옮길 수 없는 것이 있다.
    SomeNotMovable,
    Self,
    // 놓는 곳이 끄는 것의 자손이다.
    Descendant,
    TargetNotSceneComponent,
    // 이미 루트에 붙어 있고 루트에 놓았다.
    AlreadyAttached,
    // 게임 컴포넌트를 에디터 전용 컴포넌트 아래에 놓았다.
    EditorOnlyTarget,
    // Static을 Static이 아닌 것 아래에 놓았다.
    StaticOnMovable,
    // Stationary를 Movable 아래에 놓았다.
    StationaryOnMovable,
    // 레벨에 놓은 prefab 인스턴스의 컴포넌트다(IsPlacedPrefabObject).
    PlacedPrefab
};

// 판정 결과다.
struct ComponentAttachVerdict {
    ComponentAttachAction action = ComponentAttachAction::Invalid;
    // 판정의 주인공이다(거부면 그 이유가 된 끄는 컴포넌트, 아니면 끄는 첫 컴포넌트).
    ObjectHandle component{};
    // 놓은 컴포넌트다(Actor 행에 놓았으면 그 루트).
    ObjectHandle target{};

    bool IsAllowed() const noexcept {
        return action == ComponentAttachAction::Attach || action == ComponentAttachAction::Detach;
    }
};

// component가 클래스가 선언한 것이 아니고 루트도 아닌지다 — 지우고 옮겨 붙일 수 있다(UE Instance
// Component). 이 World의 살아 있는 컴포넌트가 아니면 거짓이다. 게임 스레드 전용이다.
ROCKS_EDITORBACKEND_API bool IsAddedComponent(World& world, ObjectHandle component) noexcept;

// dragged를 target(컴포넌트, 또는 Actor면 그 루트)에 놓아도 되는지다. World를 바꾸지 않는다. 고른
// 것 가운데 조상이 함께 있으면 자식은 조상을 따라가므로 자식의 자리 판정은 하지 않는다. 일부만 이미
// target의 자식이면 나머지를 붙인다(Attach).
//
// 사용 예:
//   const ComponentAttachVerdict verdict = CheckAttachComponents(world, dragged, row);
//   if (!verdict.IsAllowed()) { /* verdict.action의 글을 보인다 */ }
//
// 게임 스레드 전용이다.
ROCKS_EDITORBACKEND_API ComponentAttachVerdict
CheckAttachComponents(World& world, Span<const ObjectHandle> dragged, ObjectHandle target) noexcept;

// component의 부착 조상이 components에 들어 있는지다. 게임 스레드 전용이다.
ROCKS_EDITORBACKEND_API bool HasAttachAncestorIn(World& world, ObjectHandle component,
                                                 Span<const ObjectHandle> components) noexcept;

} // namespace rocks::editor
