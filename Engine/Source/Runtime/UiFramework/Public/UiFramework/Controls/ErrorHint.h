#pragma once

#include <Core/Text/String.h>
#include <UiCore/Element.h>
#include <UiFramework/Controls/ErrorReporter.h>

namespace rocks::ui {

class Frame;
class RolloutBox;
class TextShaper;

// 오류 아이콘 값이다(UE SErrorHint — SErrorHint.cpp: Icons.Error 16, 여백 (3, 0) 가운데, 빈 오류면
// Hidden(자리 유지 — 55–60행), 처음 오류 때 0.15초 펼침). 여백은 테마 키 "ErrorText.Padding"
// (ErrorTextPaddingMetric — Docs/Design/UiToolkit 42장)이다.

// 오류 아이콘이다(Docs/Design/UiToolkit 31.3절 — UE SErrorHint): 오류 아이콘(Error 색)과 툴팁(오류
// 글자). 오류가 없으면 Hidden이라 자리를 그대로 차지한다(InlineErrorText의 Collapsed와 다르다). 빈
// → 있음일 때 0.15초 세로로 펼친다(RolloutBox — 주입 시계). ErrorReporter를 구현한다.
//
// 사용 예:
//   auto hint = SharedPtr<ErrorHint>::TryMake(allocator, allocator, shaper);
//   (void)hint.Value()->Initialize();
//   (void)hint.Value()->SetError(Loc("Asset.InvalidName", "Invalid name"));
class ROCKS_UIFRAMEWORK_API ErrorHint final : public Element, public ErrorReporter {
    ROCKS_UI_ELEMENT(ErrorHint, Element)

public:
    // shaper는 툴팁 글자에 쓴다.
    ErrorHint(Allocator& allocator, SharedPtr<TextShaper> shaper) noexcept;
    ~ErrorHint() noexcept override;

    // 한 번만 부른다(AlreadyExists). 셰이퍼가 없으면 InvalidArgument다.
    Result<void> Initialize() noexcept;
    // ErrorReporter: 오류 문구를 쥔다(Docs/Design/Localization 9.2b절 LZ2b4a). 툴팁은 열 때 그 창의
    // 언어로 묶고, 접근성 글자도 질의 때 푼다. 빈 문구(Text::IsEmpty)는 오류를 지운다. Initialize
    // 전이면 NotReady다.
    Result<void> SetError(const Text& message) noexcept override;
    bool HasError() const noexcept override;
    // 지금 오류 문구다(없으면 빈 Text).
    const Text& Error() const noexcept;
    RolloutBox* Rollout() const noexcept;

    Vec2 ComputeDesiredSize(float) const noexcept override;
    Result<void> Arrange(const Geometry& geometry) noexcept override;
    AccessibleRole GetAccessibleRole() const noexcept override;
    Text DefaultAccessibleText() const noexcept override;

protected:
    void ApplyStyles(const UiHostServices& host) noexcept override;

private:
    Result<SharedPtr<Element>> MakeErrorToolTip() noexcept;

    Allocator& allocator_;
    SharedPtr<TextShaper> shaper_;
    SharedPtr<RolloutBox> rollout_;
    SharedPtr<Frame> icon_;
    Text error_;
    Vec4 padding_ = DefaultMetricValue(ErrorTextPaddingMetric);
};

} // namespace rocks::ui
