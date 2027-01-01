#pragma once

#include "FontIssueNotes.h"

#include <Core/Memory/SharedPtr.h>
#include <UiCore/Styles/StyleBrush.h>
#include <UiCore/ThemeColors.h>
#include <UiFramework/Layout/Frame.h>

namespace rocks::ui {

class TextShaper;

} // namespace rocks::ui

namespace rocks::editor {

// 검사 결과가 있는 칸의 아이콘이다(Docs/Design/Font 17.10절). 까닭은 툴팁이다. 없으면 자리도
// 차지하지 않는다. 칸의 테두리는 FontIssueBrush가 정한다.
//
// 사용 예:
//   auto marker = SharedPtr<FontIssueMarker>::TryMake(allocator, allocator, shaper);
//   (void)marker.Value()->Show(notes);
//   (void)cell->SetStyleBrush(FontIssueBrush(ui::ThemeSlot::Panel, notes));
//
// UI 스레드 전용이다.
class FontIssueMarker final : public ui::Frame {
    ROCKS_UI_ELEMENT(FontIssueMarker, ui::Frame)

public:
    FontIssueMarker(Allocator& allocator, SharedPtr<ui::TextShaper> shaper) noexcept;

    // 지금 까닭을 보인다. 비었으면 감춘다. 오류: 툴팁·그림의 할당 실패.
    Result<void> Show(const FontIssueNotes& notes) noexcept;

    // 보이는 까닭이다(없으면 빈 문구).
    const FontIssueNotes& Shown() const noexcept {
        return shown_;
    }

private:
    Allocator& allocator_;
    SharedPtr<ui::TextShaper> shaper_;
    FontIssueNotes shown_{};
};

// fill로 칠한 칸의 바탕이다. 잘못이 있으면 붉은 테두리, 알림만 있으면 노란 테두리, 없으면 테두리가
// 없다.
ui::StyleBrush FontIssueBrush(ui::ThemeSlot fill, const FontIssueNotes& notes) noexcept;

} // namespace rocks::editor
