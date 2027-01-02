#pragma once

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

} // namespace rocks::editor::detail
