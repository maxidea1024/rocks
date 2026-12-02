#pragma once

#include <UiCore/Element.h>
#include <UiFramework/Controls/NoticeKind.h>

namespace rocks::ui {

class Frame;
class TextLabel;
class TextShaper;

// 알림 상자 값이다(UE SWarningOrErrorBox — SWarningOrErrorBox.cpp: 여백 16, 아이콘 24, 아이콘 뒤
// 16, 글자 Colors.White 자동 줄바꿈, 테두리 RoundedWarning·RoundedError = 투명 바탕 둥근 4 외곽선 1
// (StarshipStyle.cpp 527–528행)).
inline constexpr float NoticeBoxPadding = 16;
inline constexpr float NoticeBoxIconGap = 16;
inline constexpr float NoticeBoxCornerRadius = 4;
inline constexpr float NoticeBoxOutline = 1;

// 알림 상자다(Docs/Design/UiToolkit 31.3절 — UE SWarningOrErrorBox): 종류 색 외곽선 둥근 상자 안에
// 아이콘(Warning·Error·Info, 24 — 종류 색) · 메시지(흰 글자, 자동 줄바꿈 기본) · 오른쪽 내용 칸
// 하나(선택 — 버튼 등, 세로 가운데). Info는 Rocks 추가(Primary 색)다.
//
// 사용 예:
//   auto notice = SharedPtr<NoticeBox>::TryMake(allocator, allocator, shaper);
//   (void)notice.Value()->Initialize({.kind = NoticeKind::Warning, .message = "Unsaved changes"});
class ROCKS_TOOLELEMENTS_API NoticeBox final : public Element {
    ROCKS_UI_ELEMENT(NoticeBox, Element)

public:
    struct Args {
        NoticeKind kind = NoticeKind::Warning;
        StringView message{};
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
    Result<void> SetMessage(StringView message) noexcept;
    StringView Message() const noexcept;
    Result<void> SetKind(NoticeKind kind) noexcept;
    NoticeKind Kind() const noexcept;
    Element* Content() const noexcept;

    Vec2 ComputeDesiredSize(float) const noexcept override;
    Result<void> Arrange(const Geometry& geometry) noexcept override;
    Result<void> OnPaint(PaintList& list, int32 layer) const noexcept override;
    AccessibleRole GetAccessibleRole() const noexcept override;
    StringView DefaultAccessibleText() const noexcept override;

private:
    Result<void> ApplyKind() noexcept;
    float ContentWidth() const noexcept;

    Allocator& allocator_;
    SharedPtr<TextShaper> shaper_;
    SharedPtr<Frame> icon_;
    SharedPtr<TextLabel> label_;
    SharedPtr<Element> content_;
    NoticeKind kind_ = NoticeKind::Warning;
    float fontSize_ = 0;
};

} // namespace rocks::ui
