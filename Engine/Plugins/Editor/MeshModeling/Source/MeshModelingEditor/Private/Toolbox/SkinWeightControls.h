#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Inspector/InspectorLayoutBuilder.h>
#include <Localization/Loc.h>

namespace rocks::ui {

class Button;
class SegmentedControl;
class SpinBox;

} // namespace rocks::ui

namespace rocks::editor {

// 막대의 칸 하나다.
struct SkinWeightChoice {
    uint64 value = 0;
    TextLiteral text;
};

// 숫자 칸의 범위다. 끌기의 범위도 같다.
struct SkinWeightRange {
    double minimum = 0.0;
    double maximum = 1.0;
    bool isInteger = false;
};

// Edit Skin Weights 패널의 부품을 만든다(UE FSkinWeightDetailCustomization이 쓰는
// SSegmentedControl, SButton, SSpinBox). 오류: 할당 실패, 요소 만들기의 오류.

// 막대다. toolTip은 칸마다 같다. 칸은 네 개까지다.
Result<SharedPtr<ui::SegmentedControl>>
MakeSkinWeightBar(Allocator& allocator, const InspectorRowUi& rowUi,
                  Span<const SkinWeightChoice> choices, TextLiteral toolTip, uint64 value,
                  Delegate<void(uint64)>&& onChosen) noexcept;
// 글이 가운데에 오는 단추다.
Result<SharedPtr<ui::Button>> MakeSkinWeightButton(Allocator& allocator,
                                                   const InspectorRowUi& rowUi, TextLiteral label,
                                                   TextLiteral toolTip,
                                                   Delegate<void()>&& onClicked) noexcept;
// 숫자 칸이다. toolTip이 비면 도움말이 없다.
Result<SharedPtr<ui::SpinBox>> MakeSkinWeightNumber(Allocator& allocator,
                                                    const InspectorRowUi& rowUi,
                                                    const SkinWeightRange& range, double value,
                                                    const Text& toolTip) noexcept;

} // namespace rocks::editor
