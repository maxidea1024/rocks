#pragma once

#include <Core/Delegate.h>
#include <UiWidget/Core/Widget.h>

namespace rocks::ui {

// 입력 컨트롤의 텍스트 자식을 연결하고, 받은 문구를 화면 트리의 셰이퍼로 묶을 콜백을 만든다
// (창 언어를 따른다).
Result<Delegate<Result<void>(const Text&)>>
AttachControlCaption(ObjectRegistry& objects, ObjectHandle owner, Element& control) noexcept;

} // namespace rocks::ui
