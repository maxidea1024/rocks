#pragma once

#include <Core/Delegate.h>
#include <Core/Math/Vector2.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Localization/Text.h>
#include <UiCore/VectorImageKey.h>

namespace rocks::ui {

class Button;
class TextShaper;

} // namespace rocks::ui

namespace rocks::editor {

// 값 칸 작은 아이콘 단추의 아이콘 크기다(격자 행 단추와 같다 — PropertyGrid 행 아이콘).
inline constexpr Vec2 InspectorValueIconSize{16, 16};

// 값 칸 옆에 두는 작은 아이콘 단추다(UE PropertyCustomizationHelpers의 MakeClearButton,
// MakeUseSelectedButton, MakeBrowseButton). SimpleButton 모양이고 아이콘은 전경색이다. shaper는
// 툴팁 글자용이다. 켜고 끄기는 부르는 쪽이 한다. 오류: 할당, 스타일, 툴팁의 실패.
//
// 사용 예:
//   auto clear = MakeValueIconButton(allocator, args.ui.shaper, ui::icons::CloseSmall,
//                                    Text(ClearToolTip),
//                                    Delegate<void()>::CreateLambda([this]() noexcept { Clear();
//                                    }));
ROCKS_INSPECTOR_API Result<SharedPtr<ui::Button>>
MakeValueIconButton(Allocator& allocator, const SharedPtr<ui::TextShaper>& shaper,
                    ui::VectorImageKey icon, const Text& toolTip,
                    Delegate<void()>&& onClicked) noexcept;

} // namespace rocks::editor
