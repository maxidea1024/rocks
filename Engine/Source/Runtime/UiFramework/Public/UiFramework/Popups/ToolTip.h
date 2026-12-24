#pragma once

#include <UiCore/Styles/ToolTipStyle.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::ui {

class StackPanel;

// 툴팁 상자다(Docs/Design/UiToolkit 9.1절 UW4t, UE SToolTip). 스타일 바탕과 여백 안에 내용을
// 담는다. 세 가지 중 하나로 만든다(둘 이상 주면 InvalidArgument):
// - text: 글자 툴팁. 레이블에 스타일 글자색과 줄바꿈 폭을 적용한다.
// - title·shortcut·description: 제목(굵게)과 그 오른쪽 단축키 표지, 아래 설명으로 짠 툴팁. UE는
//   에디터 문서 모듈의 SDocumentationToolTip에만 있다. 셋 중 하나 이상이면 된다.
// - content: 임의 부품. 자식은 스타일 글자색을 전경색으로 물려받는다.
// 레이블은 호출자가 스타일의 font(text·title·shortcut·description)로 shaping해 넘긴다.
//
// 사용 예(Element::SetToolTipFactory 안에서):
//   auto label = shape("Save the current level", DefaultToolTipStyle().text.font);
//   auto tip = SharedPtr<ToolTip>::TryMake(allocator, allocator);
//   tip.Value()->Construct({.text = label.Value()});
//   return tip;   // 상자 하나가 툴팁 층에 놓인다
class ROCKS_UIFRAMEWORK_API ToolTip final : public Frame {
    ROCKS_UI_ELEMENT(ToolTip, Frame)

public:
    struct Args {
        SharedPtr<TextLabel> text{};
        SharedPtr<TextLabel> title{};
        SharedPtr<TextLabel> shortcut{};
        SharedPtr<TextLabel> description{};
        ElementChild content{};
        // 없으면 활성 앱 스타일 "ToolTip"을 따른다(모든 툴팁이 같은 모양 — 9.1절 UW4t 정정,
        // 42.7절 UWS2b 리뷰). 붙기 전이나 집합에 없으면 DefaultToolTipStyle()이다. 주면 그 값에
        // 고정한다(단축키 표지처럼 따로 정한 모양).
        const ToolTipStyle* style = nullptr;
        ElementArgs common{};
    };

    explicit ToolTip(Allocator& allocator) noexcept;
    Result<void> Construct(Args&& args) noexcept;

    // 바탕·여백·글자 색·줄바꿈 폭·줄 간격을 바꾼다. 정한 값은 테마가 덮지 않고, 비우면 다시 활성
    // "ToolTip"을 따른다. 여백이나 폭이 유한한 0 이상이 아니면 InvalidArgument다(앞 값을 둔다).
    Result<void> SetStyle(Optional<ToolTipStyle> style) noexcept;
    const ToolTipStyle& GetStyle() const noexcept;

    Result<void> OnPaint(PaintList& list, int32 layer) const noexcept override;
    // 자식이 물려받는 전경색은 스타일 글자색이다(바탕과 대비되는 색 — UE SBorder ForegroundColor).
    ColorRef GetForegroundColor() const noexcept override;
    AccessibleRole GetAccessibleRole() const noexcept override;

protected:
    // 스타일을 정하지 않은 툴팁은 활성 "ToolTip"을 다시 넣는다.
    void ApplyStyles(const UiHostServices& host) noexcept override;

private:
    Result<void> ApplyStyleValue(const ToolTipStyle& style) noexcept;
    Result<void> ApplyTextStyle() noexcept;
    Result<SharedPtr<Element>> BuildParts(const Args& args, const ToolTipStyle& style) noexcept;

    ToolTipStyle style_{};
    bool styleExplicit_ = false;
    // 짠 툴팁(제목·단축키·설명)의 칸이다 — 스타일 간격을 다시 넣는다. 자식이 쥔다.
    StackPanel* column_ = nullptr;
    StackPanel* header_ = nullptr;
    SharedPtr<TextLabel> text_;
    SharedPtr<TextLabel> title_;
    SharedPtr<TextLabel> description_;
    SharedPtr<TextLabel> shortcutText_;
    SharedPtr<ToolTip> shortcut_;
    // 짠 툴팁 안의 단축키 표지다(따로 뜬 툴팁으로 읽히지 않는다).
    bool chip_ = false;
    Allocator& allocator_;
};

} // namespace rocks::ui
