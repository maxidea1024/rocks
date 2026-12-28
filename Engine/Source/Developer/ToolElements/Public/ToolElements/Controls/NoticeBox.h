#pragma once

#include <Localization/Text.h>
#include <UiCore/Element.h>
#include <UiCore/Styles/NoticeBoxStyle.h>
#include <UiFramework/Controls/NoticeKind.h>

namespace rocks::ui {

class Frame;
class TextLabel;
class TextShaper;

// 알림 상자다(Docs/Design/UiToolkit 31.3절 — UE SWarningOrErrorBox): 종류 색 외곽선 둥근 상자 안에
// 아이콘(Warning·Error·Info, 기본 24 — 종류 색) · 메시지(흰 글자, 자동 줄바꿈 기본) · 오른쪽 내용
// 칸 하나(선택 — 버튼 등, 세로 가운데). Info는 Rocks 추가(Primary 색)다.
// 여백·아이콘·간격·테두리·종류 색은 NoticeBoxStyle(31.10절)이다 — SetStyle로 주지 않으면 활성 앱
// 스타일 "NoticeBox"(없으면 DefaultNoticeBoxStyle)다.
//
// 사용 예:
//   auto notice = SharedPtr<NoticeBox>::TryMake(allocator, allocator, shaper);
//   (void)notice.Value()->Initialize({.kind = NoticeKind::Warning, .message = Loc("Demo.Unsaved",
//                                               "Unsaved changes")});
class ROCKS_TOOLELEMENTS_API NoticeBox final : public Element {
    ROCKS_UI_ELEMENT(NoticeBox, Element)

public:
    struct Args {
        NoticeKind kind = NoticeKind::Warning;
        // 붙은 창의 언어로 보인다. 빈 문구면 빈 글자다.
        Text message{};
        // 오른쪽 내용 칸이다(비우면 없음).
        SharedPtr<Element> content{};
        bool autoWrap = true;
        // 0이면 NormalFontSize다.
        float fontSize = 0;
    };

    NoticeBox(Allocator& allocator, SharedPtr<TextShaper> shaper) noexcept;
    ~NoticeBox() noexcept override;

    // 한 번만 부른다(AlreadyExists). 셰이퍼가 없거나 글꼴 크기가 음수·비유한이면 InvalidArgument다.
    Result<void> Initialize(Args&& args) noexcept;
    Result<void> SetMessage(const Text& message) noexcept;
    // 지금 보이는 글자다.
    StringView Message() const noexcept;
    Result<void> SetKind(NoticeKind kind) noexcept;
    NoticeKind Kind() const noexcept;
    Element* Content() const noexcept;

    Vec2 ComputeDesiredSize(float) const noexcept override;
    Result<void> Arrange(const Geometry& geometry) noexcept override;
    Result<void> OnPaint(PaintList& list, int32 layer) const noexcept override;
    AccessibleRole GetAccessibleRole() const noexcept override;
    Text DefaultAccessibleText() const noexcept override;
    // 명시 스타일이다(앱 스타일보다 앞선다). 길이가 음수·비유한이면 InvalidArgument다.
    Result<void> SetStyle(const NoticeBoxStyle& style) noexcept;
    const NoticeBoxStyle& GetStyle() const noexcept;

protected:
    void ApplyStyles(const UiHostServices& host) noexcept override;

private:
    Result<void> ApplyKind() noexcept;
    // 스타일을 바꾼다(명시 표시는 건드리지 않는다).
    Result<void> ApplyNoticeStyle(const NoticeBoxStyle& style) noexcept;
    ThemeSlot KindSlot() const noexcept;
    float ContentWidth() const noexcept;
    Vec2 IconSize() const noexcept {
        return {style_.iconSize, style_.iconSize};
    }

    Allocator& allocator_;
    SharedPtr<TextShaper> shaper_;
    SharedPtr<Frame> icon_;
    SharedPtr<TextLabel> label_;
    SharedPtr<Element> content_;
    NoticeKind kind_ = NoticeKind::Warning;
    float fontSize_ = 0;
    // 멤버 기본값이 기본 스타일이다(DefaultNoticeBoxStyle과 같다).
    NoticeBoxStyle style_{};
    bool styleExplicit_ = false;
};

} // namespace rocks::ui
