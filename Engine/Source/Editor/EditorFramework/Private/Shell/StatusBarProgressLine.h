#pragma once

#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Localization/Text.h>

namespace rocks::ui {
class Element;
class ProgressBar;
class TextLabel;
class TextShaper;
} // namespace rocks::ui

namespace rocks::editor {

// 끝낸 비율을 "25%"처럼 보이는 글이다. 끝나기 전에 100%로 보이지 않게 내린다. 진행 창과 상태
// 표시줄이 함께 쓴다.
Text ProgressPercentText(float fraction) noexcept;

// 상태 표시줄의 작업 한 줄이다(UE SStatusBarProgressWidget): 글 아래에 막대가 있고 오른쪽 가운데에
// 퍼센트가 있다. 진행 영역과 그 펼침 목록이 함께 쓴다. UI 스레드에서만 쓴다.
//
// 사용 예:
//   StatusBarProgressLine line;
//   if (line.Build(allocator, shaper, 8.0f)) {
//       line.Show(task.message, task.marquee, task.fraction);
//       box->TryAddChild(line.Root());
//   }
class StatusBarProgressLine {
public:
    // 부품을 만든다. barHeight는 막대 높이다. 오류: barHeight가 양수가 아니거나 shaper가 없으면
    // InvalidArgument, 할당·레이블 오류.
    Result<void> Build(Allocator& allocator, const SharedPtr<ui::TextShaper>& shaper,
                       float barHeight) noexcept;

    // 값을 보인다. marquee면 비율을 모르는 작업이라 퍼센트를 접는다. 글 묶기 실패는 Warning이고 앞
    // 글자를 둔다.
    void Show(const Text& text, bool marquee, float fraction) noexcept;

    // Build 전이면 빈 포인터다.
    const SharedPtr<ui::Element>& Root() const noexcept {
        return root_;
    }

    // 보이는 글자와 막대 값이다(self-test — Build 전이면 빈 값과 0).
    StringView ShownText() const noexcept;
    float BarValue() const noexcept;
    bool IsMarquee() const noexcept {
        return marquee_;
    }

private:
    SharedPtr<ui::TextShaper> shaper_;
    SharedPtr<ui::Element> root_;
    SharedPtr<ui::TextLabel> label_;
    SharedPtr<ui::TextLabel> percent_;
    SharedPtr<ui::ProgressBar> bar_;
    bool marquee_ = false;
};

} // namespace rocks::editor
