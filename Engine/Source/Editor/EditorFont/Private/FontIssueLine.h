#pragma once

#include "FontIssueNotes.h"

#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <UiFramework/Layout/StackPanel.h>

namespace rocks::ui {

class TextLabel;
class TextShaper;

} // namespace rocks::ui

namespace rocks::editor {

class FontIssueMarker;

// 까닭을 아이콘과 글로 보이는 한 줄이다(Docs/Design/Font 17.10절). 칸이 없는 검사 결과에 쓴다. 긴
// 글은 줄을 바꾼다. 까닭이 없으면 자리도 차지하지 않는다.
//
// 사용 예:
//   auto line = SharedPtr<FontIssueLine>::TryMake(allocator, allocator, shaper);
//   if (auto built = line.Value()->Initialize(); !built) { return built; }
//   (void)line.Value()->Show(notes);
//
// UI 스레드 전용이다.
class FontIssueLine final : public ui::StackPanel {
    ROCKS_UI_ELEMENT(FontIssueLine, ui::StackPanel)

public:
    FontIssueLine(Allocator& allocator, SharedPtr<ui::TextShaper> shaper) noexcept;

    // 한 번만 부른다. 오류: 두 번 AlreadyExists, 글자 만들기와 할당의 실패.
    Result<void> Initialize() noexcept;
    // 지금 까닭을 보인다. 오류: Initialize 전 NotReady, 글자 만들기와 할당의 실패.
    Result<void> Show(const FontIssueNotes& notes) noexcept;

    // 보이는 까닭이다(없으면 빈 문구). Initialize 뒤에 부른다.
    const FontIssueNotes& Shown() const noexcept;

private:
    Allocator& allocator_;
    SharedPtr<ui::TextShaper> shaper_;
    SharedPtr<FontIssueMarker> marker_{};
    SharedPtr<ui::TextLabel> text_{};
};

} // namespace rocks::editor
