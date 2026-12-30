#pragma once

#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Optional.h>
#include <UiCore/Element.h>
#include <UiCore/Styles/ChartStyle.h>
#include <UiFramework/Application/Platform.h>
#include <ToolElements/Charts/ChartAxis.h>
#include <ToolElements/Charts/ChartTick.h>
#include <ToolElements/Charts/FlameDrawBox.h>
#include <ToolElements/Charts/FlameEvent.h>
#include <ToolElements/Charts/FlameLayout.h>
#include <ToolElements/Charts/FlameSelection.h>

namespace rocks::ui {

class TextLabel;
class TextShaper;
class UiTimer;

// flame chart 배치 값이다(Docs/Design/UiToolkit 30.4절 — UE 타이밍 뷰).
inline constexpr Vec2 FlameChartDefaultSize{600, 260};
inline constexpr float FlameRulerHeight = 24;
inline constexpr float FlameTrackHeaderHeight = 16;
// 행 높이·간격(UE TimingViewLayout.h — Normal 14 + 2, Compact 4 + 1)이다.
inline constexpr float FlameNormalRowHeight = 14;
inline constexpr float FlameNormalRowGap = 2;
inline constexpr float FlameCompactRowHeight = 4;
inline constexpr float FlameCompactRowGap = 1;
// UE AddEvent 규칙 값이다(TimingViewDrawHelper.cpp 73–260).
inline constexpr float FlameOffscreenPixels = 2;
inline constexpr float FlameMergeMaxWidth = 2;
inline constexpr float FlameTextMinWidth = 8;
inline constexpr float FlameBorderBrightness = 1.25f;
inline constexpr float FlameDarkLuminance = 0.4f;
// 길이 덧붙임 문턱(폭 > 글자 수 × 4 + 32 — UE 64행)이다.
inline constexpr float FlameDurationCharWidth = 4;
inline constexpr float FlameDurationExtra = 32;

// flame chart다(Docs/Design/UiToolkit 30.4절 — UE Trace Insights 타이밍 뷰): 트랙마다 깊이별 구간
// 막대, 위 시간 눈금자, 트랙 머리(이름), 세로 스크롤, 휠·끌기·키보드 확대·이동, 구간 hover
// 툴팁(이름· 길이·시작), 누름 고름(외곽선 + 콜백), 두 번 누름 맞춤, 시간 범위 고르기(눈금자
// 끌기·Ctrl+Shift 끌기·Ctrl+두 번 누름·Enter — 띠 + 콜백), 이웃 고름(←·→·↑·↓), F 맞춤, Ctrl+C 복사.
// 구간은 빌린다 (트랙 자료 — 다시 SetTrack하기 전까지 유지). 보이는 구간은 깊이마다 이진 탐색으로
// 찾고, 그리기는 배치 때(축·자료가 바뀌었을 때)만 다시 계산한다.
//
// 사용 예:
//   auto flame = SharedPtr<FlameChart>::TryMake(allocator, allocator, shaper, platform);
//   (void)flame.Value()->Initialize({.title = Loc("Profiler.GameThread", "Game thread")});
//   (void)flame.Value()->SetNames(names);
//   auto track = flame.Value()->AddTrack(Loc("Profiler.Frame", "Frame"));
//   (void)flame.Value()->SetTrack(track.Value(), depths, ++revision);
class ROCKS_TOOLELEMENTS_API FlameChart final : public Element {
    ROCKS_UI_ELEMENT(FlameChart, Element)

public:
    struct Args {
        // 제목이다(비었으면 제목 없음). 붙은 창의 언어를 따른다.
        Text title{};
        float fontSize = 0;
        FlameLayout layout = FlameLayout::Normal;
    };
    using SelectedHandler = Delegate<void(const FlameSelection&)>;
    using RangeHandler = Delegate<void(double, double)>;

    FlameChart(Allocator& allocator, SharedPtr<TextShaper> shaper, Platform platform) noexcept;
    ~FlameChart() noexcept override;

    // 한 번만 부른다(AlreadyExists). 셰이퍼가 없거나 글꼴 크기가 음수·비유한이면 InvalidArgument다.
    Result<void> Initialize(Args&& args) noexcept;
    // 이름 표를 복사한다(구간의 nameIndex가 가리킨다). 잡은 자료의 이름(실행 중 값)이라 번역하지
    // 않는다. 메모리가 모자라면 OutOfMemory다.
    Result<void> SetNames(Span<const StringView> names) noexcept;
    // 트랙을 더하고 그 번호다. name은 트랙 머리에 보이고 붙은 창의 언어를 따른다(차트가 사본을
    // 쥔다). 오류: Initialize 전 NotReady, 빈 name(Text::IsEmpty) InvalidArgument, 할당 실패
    // OutOfMemory.
    //
    // 사용 예:
    //   auto track = flame->AddTrack(Loc("Profiler.RenderThread", "Render thread"));
    Result<usize> AddTrack(const Text& name) noexcept;
    // 트랙의 깊이별 구간을 빌린다. 깊이마다 시작이 오름차순이고 시각이 유한하며 end ≥ start여야
    // 한다 (아니면 InvalidArgument와 원인 경고 로그 — 앞 자료를 둔다). 앞쪽 최대 끝 시각 배열을
    // 만든다.
    Result<void> SetTrack(usize track, Span<const Span<const FlameEvent>> depths,
                          uint64 revision) noexcept;
    void SetLayout(FlameLayout layout) noexcept;
    void SetOnSelected(SelectedHandler&& handler) noexcept;
    void SetOnRangeSelected(RangeHandler&& handler) noexcept;
    // 축(TimeAxis)을 직접 바꾼 뒤 다시 계산한다.
    void Refresh() noexcept;
    // 전체 맞춤이다.
    void Fit() noexcept;
    // 구간에 맞춰 확대한다(앞뒤 5% 여유).
    void FitTo(double start, double end) noexcept;

    ChartAxis& TimeAxis() noexcept;
    const ChartAxis& TimeAxis() const noexcept;
    Optional<FlameSelection> Selected() const noexcept;
    Result<void> SetSelected(Optional<FlameSelection> selection) noexcept;
    // 고른 시간 범위(띠)다.
    bool SelectedRange(double& start, double& end) const noexcept;
    // 창 좌표 지점의 구간이다(UE GetEvent — 그 화소 시간 구간과 겹치는 그 깊이의 첫 구간).
    Optional<FlameSelection> HitTest(Vec2 position) const noexcept;
    const FlameEvent* Event(const FlameSelection& selection) const noexcept;
    StringView EventName(const FlameEvent& event) const noexcept;
    // 진단·시험: 그린 상자, 마지막 계산에서 본 구간 수, 그림 영역(로컬), 행의 로컬 y.
    Span<const FlameDrawBox> DrawnBoxes() const noexcept;
    usize VisitedEventCount() const noexcept;
    usize EventCount() const noexcept;
    Box2<float> PlotBounds() const noexcept;
    float RowTop(usize track, usize depth) const noexcept;
    float RowHeight() const noexcept;
    // 그린 구간 이름 글자 수(진단)다.
    usize DrawnTextCount() const noexcept;
    // 그린 구간 이름 글자의 그림 영역 로컬 x다(진단 — 범위 밖은 0).
    float DrawnTextX(usize index) const noexcept;
    // 그린 구간 이름 글자의 글자(cluster) 수다(진단 — 상자 폭 − 들여쓰기에 맞게 자른 뒤, 범위 밖은
    // 0).
    usize DrawnTextClusterCount(usize index) const noexcept;
    // 그린 구간 이름 글자의 레이블이다(진단 — 다음 화면 다시 짓기까지 유효, 범위 밖은 null).
    const TextLabel* DrawnText(usize index) const noexcept;
    // 제목 레이블(시험 — 글자 들여쓰기는 활성 "Chart" 항목, 42.7절 UWS4c)이다.
    const TextLabel* Title() const noexcept;
    // 트랙 머리 이름 레이블(시험 — 범위 밖은 null)이다.
    const TextLabel* TrackLabel(usize track) const noexcept;

    Vec2 ComputeDesiredSize(float) const noexcept override;
    Result<void> Arrange(const Geometry& geometry) noexcept override;
    Result<void> OnPaint(PaintList& list, int32 layer) const noexcept override;
    PointerReply OnPointerEvent(const PointerEvent& event) noexcept override;
    void OnPointerCaptureLost(PointerSource source, uint32 user, uint32 pointer) noexcept override;
    void OnMouseLeave(uint32 user) noexcept override;
    bool SupportsKeyboardFocus() const noexcept override;
    KeyReply OnKeyEvent(const KeyEvent& key) noexcept override;
    AccessibleRole GetAccessibleRole() const noexcept override;
    Text DefaultAccessibleText() const noexcept override;

private:
    struct Track;
    void ApplyStyles(const UiHostServices& host) noexcept override;
    // 그릴 구간 이름 글자다(풀 레이블 번호와 자리).
    struct DrawText {
        usize pool = 0;
        float x = 0;
        usize track = 0;
        usize depth = 0;
    };

    // 제목·트랙 이름 레이블은 트리 밖이라 측정 훅을 받지 않는다 — 붙은 창의 문맥으로 다시 푼다.
    void ApplyTextContext(const UiHostServices& host) noexcept override;
    // 실행 중 값(눈금자·구간 이름·길이) 레이블이다. 트리 밖에서 차트가 직접 재고 그리므로
    // 묶지 않고 셰이핑한다(언어와 무관한 값). TextLabel::ShapeValue라 같은 글자·셰이퍼 세대면
    // 건너뛰고, 글꼴 언어가 바뀌면 문구 적용 훅(ApplyTextContext)이 화면을 다시 지어 새 글리프로
    // 다시 셰이핑한다(Localization 9.3절 LZ3f4).
    Result<SharedPtr<TextLabel>> MakeValueLabel(StringView text) noexcept;
    Result<void> ShapeValueLabel(TextLabel& label, StringView text) noexcept;
    // 고정 문구(제목·트랙 이름) 레이블이다: 묶고, 붙은 창이 있으면 바로 그 문맥으로 푼다(아니면
    // 차트의 첫 문맥 훅이 푼다).
    Result<SharedPtr<TextLabel>> MakeNameLabel(const Text& text) noexcept;
    // 보이는 범위의 상자·글자를 다시 계산한다(UE AddEvent).
    Result<void> Rebuild() noexcept;
    Result<void> BuildTrack(usize trackIndex) noexcept;
    Result<void> AddEventText(const FlameEvent& event, float x1, float width, usize track,
                              usize depth, LinearColor fill) noexcept;
    Result<void> RebuildRulerLabels() noexcept;
    void UpdateDataRange() noexcept;
    void ViewChanged(bool startPull) noexcept;
    void PullStep() noexcept;
    void ClampScroll() noexcept;
    float ContentHeight() const noexcept;
    Optional<Vec2> Local(Vec2 position) const noexcept;
    bool ModifierDown(uint32 user, bool control) const noexcept;
    void Select(const FlameSelection& selection, bool notify) noexcept;
    void SelectRange(double start, double end) noexcept;
    void MoveSelection(int32 dx, int32 dy) noexcept;
    Result<SharedPtr<Element>> MakeHoverToolTip() noexcept;
    void SetHovered(Optional<FlameSelection> hovered) noexcept;
    // 고름 외곽선·범위 띠 자리를 오버레이에 넘긴다(바뀌었을 때만 다시 그린다).
    void UpdateHighlight() noexcept;

    Allocator& allocator_;
    SharedPtr<TextShaper> shaper_;
    Platform platform_;
    float fontSize_ = 0;
    bool initialized_ = false;
    FlameLayout layout_ = FlameLayout::Normal;
    ChartAxis x_{ChartAxisKind::Time};
    Array<String> names_;
    Array<UniquePtr<Track>> tracks_;
    Array<FlameDrawBox> boxes_;
    Array<DrawText> texts_;
    Array<SharedPtr<TextLabel>> textPool_;
    Array<ChartTick> ticks_;
    Array<SharedPtr<TextLabel>> rulerLabels_;
    SharedPtr<TextLabel> title_;
    // 접근성 요약에 넣을 제목 문구다.
    Text titleText_;
    SharedPtr<Element> highlight_;
    String scratch_;
    usize visited_ = 0;
    float scrollY_ = 0;
    bool viewDirty_ = true;
    bool fitted_ = false;
    bool fitPending_ = false;
    float textIndent_ = ChartStyle{}.flameTextIndent;
    Optional<FlameSelection> selected_{};
    Optional<FlameSelection> hovered_{};
    bool hasRange_ = false;
    double rangeStart_ = 0;
    double rangeEnd_ = 0;
    SelectedHandler onSelected_;
    RangeHandler onRangeSelected_;
    // 끌기 상태다: 이동 또는 범위 고르기.
    bool panning_ = false;
    bool rangeDragging_ = false;
    Vec2 dragLast_{};
    double rangeAnchor_ = 0;
    SharedPtr<UiTimer> pull_;
};

} // namespace rocks::ui
