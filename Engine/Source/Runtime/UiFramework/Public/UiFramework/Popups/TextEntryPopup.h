#pragma once

#include <Core/Delegate.h>
#include <Localization/Text.h>
#include <UiCore/Element.h>
#include <UiCore/Styles/MenuStyle.h>
#include <UiFramework/Application/Platform.h>

namespace rocks::ui {

class EditableTextBox;
class TextLabel;
class TextShaper;

// 입력 팝업 배치 값이다. 상자 최소 폭은 Rocks 값이다(UE는 10과 메뉴 폭). 바탕 여백 10(UE
// STextEntryPopup)·레이블 뒤 4는 테마 키("TextEntryPopup.Padding"·"TextEntryPopup.LabelGap" —
// Docs/Design/UiToolkit 42.7절)다.
inline constexpr float TextEntryPopupMinBoxWidth = 200.0f;

// 한 줄 글자를 받는 작은 팝업 내용이다(Docs/Design/UiToolkit 25.7절 — UE STextEntryPopup). 위에
// 레이블, 아래 편집 상자를 메뉴 바탕 위에 둔다. 메뉴 anchor의 메뉴 내용으로 열면(OpenFocused)
// 상자가 초점을 받고 전체 선택된다. Enter는 검사(verify) 뒤 확정 콜백, Esc는 메뉴 층이 닫는다(편집
// 상자의 Esc 되돌리기는 끈다 — 첫 Esc가 바로 취소). 검사가 오류 문구를 주면 상자에 오류를 보이고
// 확정하지 않는다(UE OnVerifyTextChanged + ErrorReporting). 초점 잃음은 확정하지 않는다(UE
// 호출자들이 OnEnter만 받는다). 확정 콜백 안에서 anchor를 닫아도 된다(사건 경로가 요소를 붙잡는다).
//
// 사용 예(메뉴 factory 안에서):
//   auto popup = SharedPtr<TextEntryPopup>::TryMake(allocator, allocator, shaper, platform);
//   (void)popup.Value()->Initialize({.label = Loc("Colors.Label", "Color Label"), .text = current,
//       .fontSize = 13,
//       .onCommitted = Delegate<void(StringView)>::CreateLambda([&](StringView text) noexcept {
//           (void)store.SetColorLabel(t, i, text);
//           anchor.Close();
//       })});
//   return popup;
class ROCKS_UIFRAMEWORK_API TextEntryPopup final : public Element {
    ROCKS_UI_ELEMENT(TextEntryPopup, Element)

public:
    // 검사: 받아들일 수 없으면 오류 문구(보통 Loc — 창의 언어로 보인다), 받아들이면 빈 Text다
    // (Text::IsEmpty).
    using Verifier = Delegate<Text(StringView)>;

    struct Args {
        // 위 레이블과 상자 힌트다(창의 언어를 따른다 — 비우면 없다). text는 처음 편집 글자다.
        Text label{};
        StringView text{};
        Text hint{};
        float fontSize = 0;
        Verifier verify{};
        Delegate<void(StringView)> onCommitted{};
    };

    TextEntryPopup(Allocator& allocator, SharedPtr<TextShaper> shaper, Platform platform) noexcept;
    ~TextEntryPopup() noexcept override;

    // 레이블·상자를 만든다. 한 번만 부른다(AlreadyExists). 글꼴 크기가 양의 유한수가 아니면
    // InvalidArgument, 만들기 실패는 그 오류다.
    Result<void> Initialize(Args&& args) noexcept;
    // 편집 상자다(시험 — Initialize 전에는 null).
    EditableTextBox* Box() const noexcept;
    // 지금 오류 문구다(없으면 빈 Text — 시험).
    const Text& ErrorText() const noexcept;

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const Geometry& geometry) noexcept override;
    Result<void> OnPaint(PaintList& list, int32 layer) const noexcept override;

private:
    void ApplyStyles(const UiHostServices& host) noexcept override;
    void HandleCommitted(StringView text, bool enter) noexcept;
    void ShowError(Text message) noexcept;

    Allocator& allocator_;
    SharedPtr<TextShaper> shaper_;
    Platform platform_;
    MenuStyle style_;
    // 판 여백·레이블 뒤 간격이다(테마 키 "TextEntryPopup.Padding"·"TextEntryPopup.LabelGap").
    float padding_ = DefaultMetricValue(TextEntryPopupPaddingMetric);
    float labelGap_ = DefaultMetricValue(TextEntryPopupLabelGapMetric);
    bool initialized_ = false;
    Verifier verify_;
    Delegate<void(StringView)> committed_;
    Text error_;
    SharedPtr<TextLabel> label_;
    SharedPtr<EditableTextBox> box_;
};

} // namespace rocks::ui
