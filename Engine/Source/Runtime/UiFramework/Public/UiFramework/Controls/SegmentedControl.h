#pragma once

#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <UiCore/Element.h>
#include <UiCore/Styles/MetricStyles.h>
#include <UiCore/Styles/SegmentedControlStyle.h>
#include <UiFramework/Controls/CheckBox.h>
#include <UiFramework/Controls/SegmentOption.h>

namespace rocks::ui {

class Frame;
class StackPanel;
class TextLabel;
class TextShaper;
class UniformGrid;

// 세그먼트 컨트롤이다(Docs/Design/UiToolkit 31.5절 — UE SSegmentedControl<T>): 값 칸들의 균일 격자
// (줄당 칸 수 선택). 하나 고름(기본)은 누른 칸 하나, 여럿 고름은 Shift·Ctrl+누름이 더하기·빼기이고
// 그냥 누름은 그 칸 하나다. 마지막 하나는 끄지 못한다 — allowEmpty면 여럿 고름에서 수정키로 뺄 수
// 있다(UE CommitValue 499–535행). 알림은 실제로 바뀐 값만 정확한 상태로 보낸다(UE는 여럿 고름에서
// 고른 칸을 그냥 누르면 선택이 남는데도 Unchecked를 보낸다 — 개선). 컨트롤 하나가 초점을 받고 ←·→가
// 하나 고름을 옮긴다(여럿 고름이면 초점 칸만 옮기고 Space가 토글 — UE는 칸마다 초점, 개선).
// 스타일을 정하지 않으면 활성 앱 스타일 "SegmentedControl"을 따르고, 아이콘·글자 사이 간격은 테마
// 키 "SegmentedControl.IconTextSpacing"이다(Docs/Design/UiToolkit 42.7절 UWS2c2).
//
// 사용 예:
//   const SegmentOption options[] = {{.value = 0, .text = Loc("Align.Left", "Left")},
//                                    {.value = 1, .text = Loc("Align.Right", "Right")}};
//   auto segmented = SharedPtr<SegmentedControl>::TryMake(allocator, allocator, shaper);
//   (void)segmented.Value()->Initialize({.options = options, .initial = 0});
class ROCKS_UIFRAMEWORK_API SegmentedControl final : public Element {
    ROCKS_UI_ELEMENT(SegmentedControl, Element)

public:
    struct Args {
        Span<const SegmentOption> options{};
        bool multiSelect = false;
        bool allowEmpty = false;
        // 줄당 칸 수다(0이면 한 줄).
        uint32 maxSegmentsPerLine = 0;
        // 처음 고른 값들이다(비우고 allowEmpty가 아니면 첫 칸). 하나 고름이면 첫 값만 쓴다.
        Span<const uint64> initial{};
        // 0이면 스타일 글자 크기다(글자는 만들 때 이 크기로 잰다).
        float fontSize = 0;
        // 비우면 활성 앱 스타일 "SegmentedControl"을 따른다(붙기 전·없으면
        // DefaultSegmentedControlStyle). 주면 그 값에 고정한다.
        Optional<SegmentedControlStyle> style{};
    };
    using ValueHandler = Delegate<void(uint64)>;
    using ValuesHandler = Delegate<void(Span<const uint64>)>;
    using CheckedHandler = Delegate<void(uint64, CheckState)>;

    SegmentedControl(Allocator& allocator, SharedPtr<TextShaper> shaper) noexcept;
    ~SegmentedControl() noexcept override;

    // 한 번만 부른다(AlreadyExists). 셰이퍼가 없거나, 선택지가 없거나, 값이 겹치거나, 처음 값이
    // 선택지에 없거나, 글꼴 크기가 음수·비유한이면 InvalidArgument다.
    Result<void> Initialize(Args&& args) noexcept;
    // 첫 고른 값이다(없으면 비어 있다 — allowEmpty).
    Optional<uint64> Value() const noexcept;
    Span<const uint64> Values() const noexcept;
    bool HasValue(uint64 value) const noexcept;
    // 프로그램 변경이다(알리지 않는다). 선택지에 없는 값은 InvalidArgument, 빈 집합은 allowEmpty가
    // 아니면 InvalidArgument다.
    Result<void> SetValues(Span<const uint64> values) noexcept;
    // index 칸의 글자를 바꾼다(고름은 그대로 — 예: 칸 이름 뒤의 수). 오류: 범위 밖 번호, 빈 글자,
    // 글자 없이 만든 칸은 InvalidArgument, 셰이핑·할당 오류.
    //
    // 사용 예:
    //   (void)tabs->SetSegmentText(0, Text::Format(AllTabText, {{"Count", count}}));
    Result<void> SetSegmentText(usize index, const Text& text) noexcept;
    void SetOnValueChanged(ValueHandler&& handler) noexcept;
    void SetOnValuesChanged(ValuesHandler&& handler) noexcept;
    void SetOnValueChecked(CheckedHandler&& handler) noexcept;
    usize SegmentCount() const noexcept;
    // 칸 체크 상자다(시험 — 범위 밖이면 nullptr).
    CheckBox* Segment(usize index) const noexcept;
    // 키보드 초점 칸이다.
    usize FocusedSegment() const noexcept;

    Vec2 ComputeDesiredSize(float) const noexcept override;
    Result<void> Arrange(const Geometry& geometry) noexcept override;
    Result<void> OnPaint(PaintList& list, int32 layer) const noexcept override;
    Text DefaultAccessibleText() const noexcept override;
    bool SupportsKeyboardFocus() const noexcept override;
    KeyReply OnKeyEvent(const KeyEvent& key) noexcept override;
    AccessibleRole GetAccessibleRole() const noexcept override;
    AccessibleState GetAccessibleState() const noexcept override;

protected:
    // 스타일을 정하지 않았으면 활성 "SegmentedControl"을, 간격 키를 다시 넣는다.
    void ApplyStyles(const UiHostServices& host) noexcept override;

private:
    // 칸 하나다(값·툴팁 Text 복제·체크 상자 — SegmentButton). row·label은 아이콘과 글자가 다
    // 있을 때만 있다(간격 키를 다시 넣는 칸 — 자식이 쥔다).
    struct Entry {
        uint64 value = 0;
        // 툴팁을 열 때 묶고 접근성 이름으로도 쓴다(창의 언어로 푼다).
        Text toolTip;
        SharedPtr<CheckBox> button;
        // 글자가 있는 칸의 글자다(자식이 쥔다).
        TextLabel* text = nullptr;
        StackPanel* row = nullptr;
        Element* label = nullptr;
        bool visible = true;
    };

    // 바탕·칸 여백·칸 체크 스타일을 다시 넣는다(글자 크기는 만들 때 값을 둔다).
    Result<void> ApplyStyleValue(const SegmentedControlStyle& style) noexcept;
    Result<void> ApplyIconTextSpacing(float spacing) noexcept;

    Result<void> MakeSegment(const SegmentOption& option, usize index) noexcept;
    usize IndexOf(uint64 value) const noexcept;
    // 칸이 상태를 바꿨다(누름·키) — 수정키로 더하기·빼기인지 정해 값 집합을 바꾸고 알린다.
    void Commit(usize index, CheckState state, bool modifier) noexcept;
    void SyncChecks() noexcept;
    void SyncFocus() noexcept;

    Allocator& allocator_;
    SharedPtr<TextShaper> shaper_;
    SegmentedControlStyle style_;
    bool styleExplicit_ = false;
    float fontSize_ = 0;
    float iconTextSpacing_ = DefaultMetricValue(SegmentedControlIconTextSpacingMetric);
    SharedPtr<Frame> frame_;
    SharedPtr<UniformGrid> grid_;
    Array<Entry> entries_;
    Array<uint64> values_;
    bool multi_ = false;
    bool allowEmpty_ = false;
    usize focus_ = 0;
    ValueHandler onValueChanged_;
    ValuesHandler onValuesChanged_;
    CheckedHandler onValueChecked_;
};

} // namespace rocks::ui
