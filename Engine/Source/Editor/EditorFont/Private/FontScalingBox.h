#pragma once

#include "CompositeFontPanelContext.h"
#include "FontIssueNotes.h"

#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <UiFramework/Layout/StackPanel.h>

namespace rocks::ui {

class Frame;
class NumericEntryBox;

} // namespace rocks::ui

namespace rocks::editor {

class FontIssueMarker;

// typeface의 배율 칸이다(Docs/Design/Font 17.5절 — UE SFontScalingFactorEditor). 이름표와 숫자
// 칸이고, 끌어서 바꾸는 동안은 실행 취소 하나다. 0 이하는 앞 값으로 되돌린다.
//
// UI 스레드 전용이다.
class FontScalingBox final : public ui::StackPanel {
    ROCKS_UI_ELEMENT(FontScalingBox, ui::StackPanel)

public:
    FontScalingBox(Allocator& allocator, SharedPtr<CompositeFontPanelContext> context) noexcept;

    Result<void> Initialize() noexcept;

    // family의 배율을 보인다. 끄는 중이면 숫자를 건드리지 않는다. 오류: 글자의 할당 실패.
    Result<void> Sync(const FontFamilyView& family, const FontIssueNotes& notes) noexcept;

    ui::NumericEntryBox* Number() const noexcept {
        return number_.Get();
    }

    FontIssueMarker* Marker() const noexcept {
        return marker_.Get();
    }

private:
    void Commit(double value) noexcept;

    Allocator& allocator_;
    SharedPtr<CompositeFontPanelContext> context_;
    FontFamilyRef family_{};
    float scaling_ = 1.0f;
    SharedPtr<FontIssueMarker> marker_;
    SharedPtr<ui::Frame> frame_;
    SharedPtr<ui::NumericEntryBox> number_;
    bool bound_ = false;
};

} // namespace rocks::editor
