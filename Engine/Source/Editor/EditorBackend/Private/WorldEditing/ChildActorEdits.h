#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class World;

} // namespace rocks

// ChildActorComponent가 만든 자식 Actor를 편집이 다루는 규칙이다(Docs/Design/EngineRuntime 47.8절).
// 자식은 저장하지 않고 컴포넌트가 다시 만들므로, 기록은 자식을 담지 않고 편집은 부모에게 간다.
namespace rocks::editor::detail {

// object(Actor, Component, 일반 하위 객체)가 자식 Actor의 것이면 그 자식을 만든 컴포넌트다. 아니면
// null handle이다.
ObjectHandle ChildMountOf(World& world, ObjectHandle object) noexcept;

// scene에 다른 것을 붙일 때 실제로 붙일 컴포넌트다. 자식 Actor의 것이면 가장 바깥 자식을 만든
// 컴포넌트이고, 아니면 scene이다.
ObjectHandle AttachTargetOf(World& world, ObjectHandle scene) noexcept;

// object가 자식 Actor의 것이면 Warning을 남기고 Unsupported다. 아무것도 바꾸기 전에 부른다.
// action은 로그에 넣을 영어 동사구다(예: "deleted").
Result<void> RefuseChildActorEdit(World& world, ObjectHandle object, StringView action) noexcept;

// component가 만든 자식 Actor(자식의 자식 포함)에 코드가 직접 붙인 다른 Actor를 component로 옮겨
// 붙인다. 월드 자리는 그대로다. component를 지우기 전에 부른다. 지운 자식은 undo로 돌아오지
// 않으므로 그 안의 자리를 기록할 수 없고, 옮기지 않으면 World가 기록 없이 떼어 undo가 부착을
// 되살리지 못한다. 옮기기 자체는 기록하지 않는다(자식 안의 부착은 저장되지도 않는다). 자식이 없으면
// 성공이다. 오류: SceneComponent::AttachTo의 오류, 할당 실패(일부만 옮겼을 수 있다).
Result<void> MoveGuestsToMount(World& world, ObjectHandle component, Allocator& allocator) noexcept;

} // namespace rocks::editor::detail
