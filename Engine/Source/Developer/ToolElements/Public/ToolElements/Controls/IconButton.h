#pragma once

#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Localization/Text.h>
#include <UiCore/VectorImageKey.h>

namespace rocks::ui {

class Button;
class TextShaper;

// 줄 안에 놓는 테두리 없는 아이콘 단추를 만든다(UE SimpleButton —
// PropertyCustomizationHelpers::MakeAddButton 등). toolTip은 접근성 이름도 된다. allocator는
// 단추보다 오래 산다. 오류: null shaper·빈 toolTip InvalidArgument, 할당·부품 만들기 실패.
//
// 사용 예:
//   auto add = MakeIconButton(allocator, shaper, icons::PlusCircle, Loc("MyTool.Add", "Add"),
//                             Delegate<void()>::CreateLambda([this]() noexcept { Add(); }));
ROCKS_TOOLELEMENTS_API Result<SharedPtr<Button>>
MakeIconButton(Allocator& allocator, const SharedPtr<TextShaper>& shaper, VectorImageKey icon,
               const Text& toolTip, Delegate<void()>&& onClicked) noexcept;

} // namespace rocks::ui
