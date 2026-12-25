#pragma once

#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Localization/Text.h>

namespace rocks::ui {

class Button;
class Element;
class StackPanel;
class TextShaper;

} // namespace rocks::ui

namespace rocks::editor {

// 천 설정 한 줄을 rows 끝에 더한다: [이름] [값]. 이름과 값에 같은 도움말을 단다(빈 문구면 없음).
// 이름 칸은 3할, 값 칸은 7할이다(UE SClothAssetSelector의 SSplitter). fill이면 값이 칸을 채우고,
// 아니면 왼쪽에 제 크기로 선다. 오류: 할당·셰이핑의 오류.
//
// 사용 예:
//   auto added = AddClothFieldRow(*rows, allocator, shaper, Text(NameText), Text(NameToolTip),
//                                 SharedPtr<ui::Element>(box), true);
Result<void> AddClothFieldRow(ui::StackPanel& rows, Allocator& allocator,
                              const SharedPtr<ui::TextShaper>& shaper, const Text& name,
                              const Text& toolTip, const SharedPtr<ui::Element>& value,
                              bool fill = false) noexcept;

// 메뉴 안에 놓는 천 설정 판의 한 줄을 rows 끝에 더한다. AddClothFieldRow와 같지만 이름 칸이 판의
// 절반 가까이라 최소 폭에서도 이름이 잘리지 않는다.
Result<void> AddClothPanelRow(ui::StackPanel& rows, Allocator& allocator,
                              const SharedPtr<ui::TextShaper>& shaper, const Text& name,
                              const Text& toolTip, const SharedPtr<ui::Element>& value,
                              bool fill = false) noexcept;

// 메뉴 안에 놓는 천 설정 판의 최소 폭이다(UE MinDesiredWidth 300).
inline constexpr float ClothSettingsPanelMinWidth = 300.0f;

// 설정 판의 범주 글 한 줄을 rows 끝에 더한다. 오류: 할당·셰이핑의 오류.
Result<void> AddClothHeading(ui::StackPanel& rows, Allocator& allocator,
                             const SharedPtr<ui::TextShaper>& shaper, const Text& text) noexcept;

// 설정 판의 오른쪽 아래 단추를 rows 끝에 더하고 돌려준다. 오류: 할당·셰이핑의 오류.
Result<SharedPtr<ui::Button>> AddClothButton(ui::StackPanel& rows, Allocator& allocator,
                                             const SharedPtr<ui::TextShaper>& shaper,
                                             const Text& text,
                                             Delegate<void()>&& onClicked) noexcept;

} // namespace rocks::editor
