#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Localization/Text.h>

namespace rocks::ui {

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

} // namespace rocks::editor
