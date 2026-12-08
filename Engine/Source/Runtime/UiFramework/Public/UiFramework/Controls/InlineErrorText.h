#pragma once

#include <UiCore/Element.h>
#include <UiFramework/Controls/ErrorReporter.h>

namespace rocks::ui {

class Frame;
class RolloutBox;
class TextLabel;
class TextShaper;

// 오류 글자 상자 값이다(UE SErrorText — SErrorText.cpp: 바탕 ErrorReporting.Box, 기본 색
// ErrorReporting.BackgroundColor (0.35, 0, 0)·경고 WarningBackgroundColor (0.828, 0.364, 0.003)
// (StarshipCoreStyle.cpp 262–266행), 여백 (3, 0), 처음 오류 때 0.15초 세로 펼침). 바탕 모서리는
// TextBlockHighlightShape 9분할(3/8)을 둥근 상자로 근사한다. 여백·반경은 테마 키
// "ErrorText.Padding"·"ErrorText.CornerRadius"(Docs/Design/UiToolkit 42장)다.
inline constexpr LinearColor ErrorTextBackground{0.35f, 0.0f, 0.0f, 1.0f};
inline constexpr LinearColor WarningTextBackground{0.828f, 0.364f, 0.003f, 1.0f};
inline constexpr double ErrorRolloutSeconds = 0.15;

// 오류 글자 상자다(Docs/Design/UiToolkit 31.3절 — UE SErrorText): 둥근 바탕 + 흰 글자. 오류가
// 없으면 Collapsed이고, 오류가 생기면 SetShownVisibility로 정한 보이기(기본 Visible)로 돌아오며 빈
// → 있음일 때만 0.15초 세로로 펼친다(RolloutBox — 주입 시계). ErrorReporter를
// 구현한다(EditableTextBox·제안 상자가 주입받는다).
//
// 사용 예:
//   auto error = SharedPtr<InlineErrorText>::TryMake(allocator, allocator, shaper);
//   (void)error.Value()->Initialize();
//   (void)error.Value()->SetError(Loc("Asset.NameRequired", "Name is required"));
class ROCKS_UIFRAMEWORK_API InlineErrorText final : public Element, public ErrorReporter {
    ROCKS_UI_ELEMENT(InlineErrorText, Element)

public:
    InlineErrorText(Allocator& allocator, SharedPtr<TextShaper> shaper) noexcept;
    ~InlineErrorText() noexcept override;

    // 한 번만 부른다(AlreadyExists). 셰이퍼가 없거나 글꼴 크기가 음수·비유한이면 InvalidArgument다.
    // fontSize 0은 NormalFontSize다.
    Result<void> Initialize(float fontSize = 0) noexcept;
    // ErrorReporter: 오류 문구를 레이블에 묶어 보인다(언어가 바뀌면 다시 푼다 — Docs/Design/
    // Localization 9.2b절 LZ2b4a). 빈 문구(Text::IsEmpty)는 오류를 지운다. Initialize 전이면
    // NotReady, 셰이핑 실패는 그 오류다(앞 오류를 둔다).
    Result<void> SetError(const Text& message) noexcept override;
    bool HasError() const noexcept override;
    // 지금 오류 문구다(없으면 빈 Text).
    const Text& Error() const noexcept;
    // 오류가 있을 때의 보이기다(UE CustomVisibility — 기본 Visible). Collapsed를 주면 오류가 있어도
    // 숨는다.
    void SetShownVisibility(Visibility visibility) noexcept;
    void SetBackgroundColor(LinearColor color) noexcept;
    // 글자 자동 줄바꿈(배치 폭에서)이다(UE AutoWrapText).
    Result<void> SetAutoWrap(bool enabled) noexcept;
    // 펼침 상자다(시험 — 배율·애니메이션 확인).
    RolloutBox* Rollout() const noexcept;

    Vec2 ComputeDesiredSize(float) const noexcept override;
    Result<void> Arrange(const Geometry& geometry) noexcept override;
    AccessibleRole GetAccessibleRole() const noexcept override;
    Text DefaultAccessibleText() const noexcept override;

protected:
    void ApplyStyles(const UiHostServices& host) noexcept override;

private:
    Result<void> ApplyBackground() noexcept;

    Allocator& allocator_;
    SharedPtr<TextShaper> shaper_;
    SharedPtr<RolloutBox> rollout_;
    SharedPtr<Frame> frame_;
    SharedPtr<TextLabel> label_;
    Text error_;
    float fontSize_ = 0;
    Visibility shown_ = Visibility::Visible;
    LinearColor background_ = ErrorTextBackground;
    float cornerRadius_ = DefaultMetricValue(ErrorTextCornerRadiusMetric);
};

} // namespace rocks::ui
