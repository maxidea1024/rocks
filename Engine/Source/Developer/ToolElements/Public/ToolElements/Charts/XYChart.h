#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Optional.h>
#include <Localization/Loc.h>
#include <UiCore/Element.h>
#include <UiCore/Styles/ChartStyle.h>
#include <ToolElements/Charts/ChartAxis.h>
#include <ToolElements/Charts/ChartBar.h>
#include <ToolElements/Charts/ChartPolyline.h>
#include <ToolElements/Charts/ChartSeries.h>
#include <ToolElements/Charts/ChartTick.h>

namespace rocks::ui {

class TextLabel;
class TextShaper;
class UiTimer;

// 차트 배치 값이다(Docs/Design/UiToolkit 30.4절). 그림 영역 바깥 칸·축 글자 간격·범례 사이는
// 활성 "Chart" 항목이다(42.7절 UWS4c — ChartStyle).
inline constexpr Vec2 XYChartDefaultSize{400, 240};
// 자동 y 범위 위아래 여백(범위 비율)이다.
inline constexpr double XYChartAutoPadding = 0.05;
// Ctrl+휠·키보드 가로 이동(UE 48 px 몫, 보이는 기간 5%)이다.
inline constexpr float XYChartWheelPanPixels = 48;
inline constexpr double XYChartKeyPanFraction = 0.05;
// 키보드 확대 배율이다(UE ×1.25).
inline constexpr double XYChartKeyZoom = 1.25;
// y 축 눈금 최소 간격 배율이다(세로 글자 줄은 가로 글자보다 짧아 x 축 간격의 3/4).
inline constexpr float XYChartYTickSpacingScale = 0.75f;
// 좋은 수 시간 눈금의 최소 간격(px)이다. "500 ms" 같은 글자가 겹치지 않는다.
inline constexpr float XYChartTimeTickSpacing = 60;
// 자료가 없을 때 그림 영역 가운데 글자다. 창 언어를 따른다.
inline constexpr TextLiteral XYChartNoDataText = Loc("ToolElements.XYChart.NoData", "No Data");

// x·y 차트다(Docs/Design/UiToolkit 30.4절): 시리즈 여럿(선·영역·막대·점·계단), 아래 x 축(시간 또는
// 값)·왼쪽 y 축(좋은 수 눈금·격자선), 범례(위 오른쪽 — 누름·Space로 숨김·보임), hover 판독(세로
// 커서 선 + 시리즈별 값 — 오버레이 자식이 그려 hover만 바뀐 프레임은 시리즈를 다시 기록하지
// 않는다), 휠·끌기·키보드 확대·이동(UE 타이밍 뷰 대응), 자동 y 범위. 줄이기는 배치 때(축·자료가
// 바뀌었을 때)만 한다.
//
// 사용 예:
//   auto chart = SharedPtr<XYChart>::TryMake(allocator, allocator, shaper);
//   (void)chart.Value()->Initialize(
//       {.xKind = ChartAxisKind::Time, .title = Loc("Profiler.FrameTime", "Frame time")});
//   auto index = chart.Value()->AddSeries(Loc("Profiler.Game", "Game"), ChartSeriesKind::Line);
//   (void)chart.Value()->SetSeriesPoints(index.Value(), samples.View(), ++revision);
class ROCKS_TOOLELEMENTS_API XYChart final : public Element {
    ROCKS_UI_ELEMENT(XYChart, Element)

public:
    struct Args {
        ChartAxisKind xKind = ChartAxisKind::Value;
        // 제목이다(비었으면 제목 없음). 붙은 창의 언어를 따른다.
        Text title{};
        float fontSize = 0;
        // 고정 y 범위다(없으면 보이는 범위의 최소·최대 + 5% — 자동).
        Optional<double> yMin{};
        Optional<double> yMax{};
        // 범례를 보일지다. 시리즈가 하나뿐인 작은 차트는 끈다. 이름은 판독 줄과 요약에 그대로
        // 나온다.
        bool showLegend = true;
        // 시간 축의 큰 눈금을 좋은 수(1·2·5 × 10ⁿ초)에 둔다. 처음부터 끝까지 한 번에 보는 짧은
        // 곡선에 쓴다. 끄면 UE 눈금자처럼 100 px마다다(값은 "358 ms"처럼 고르지 않다). 값 축은 늘
        // 좋은 수다.
        bool roundTimeTicks = false;
    };

    XYChart(Allocator& allocator, SharedPtr<TextShaper> shaper) noexcept;
    ~XYChart() noexcept override;

    // 한 번만 부른다(AlreadyExists). 셰이퍼가 없거나 글꼴 크기가 양의 유한수가 아니면(0은 기본
    // 크기), 고정 y 범위가 반쪽이거나 거꾸로면 InvalidArgument다.
    Result<void> Initialize(Args&& args) noexcept;
    // 시리즈를 더하고 그 번호다(색을 비우면 테마 Accent 순서). 범례 항목을 만든다. name은
    // 범례·판독 줄·접근성 요약에 보이고 붙은 창의 언어를 따른다(차트가 사본을 쥔다). 오류:
    // Initialize 전 NotReady, 빈 name(Text::IsEmpty) InvalidArgument, 할당 실패 OutOfMemory.
    //
    // 사용 예:
    //   auto index = chart->AddSeries(Loc("Profiler.Render", "Render"), ChartSeriesKind::Area);
    Result<usize> AddSeries(const Text& name, ChartSeriesKind kind,
                            Optional<LinearColor> color = {}) noexcept;
    usize SeriesCount() const noexcept;
    // 모양(두께·막대 폭·기준선 등)을 바꿀 시리즈다(바꾼 뒤 Refresh).
    ChartSeries* Series(usize index) noexcept;
    // 점을 빌려 준다(ChartSeries::SetPoints 규칙). 성공하면 x 자료 범위를 다시 재고 줄이기를 다시
    // 한다. 첫 자료면 전체 맞춤이다.
    Result<void> SetSeriesPoints(usize index, Span<const ChartPoint> points,
                                 uint64 revision) noexcept;
    Result<void> SetSeriesVisible(usize index, bool visible) noexcept;
    bool IsSeriesVisible(usize index) const noexcept;
    // 축·모양이 바뀐 뒤 다시 줄이고 그린다.
    void Refresh() noexcept;
    // 전체 맞춤(Home)이다. y 축도 고정 범위나 자동 범위로 돌아간다.
    void Fit() noexcept;
    // 고정 y 범위를 바꾼다. 둘 다 비우면 자동이다. 사용자가 세로로 옮기거나 확대한 보기는 새 범위로
    // 돌아간다. 오류: 한쪽만 있음, 유한하지 않음, min이 max보다 작지 않음 InvalidArgument.
    //
    // 사용 예:
    //   (void)chart->SetYRange(0.0, 1.0);
    Result<void> SetYRange(Optional<double> min, Optional<double> max) noexcept;
    // 제목을 바꾼다. 비우면 제목이 없다. 붙은 창의 언어를 따른다. 오류: Initialize 전 NotReady,
    // 셰이핑 오류.
    //
    // 사용 예:
    //   (void)chart->SetTitle(Loc("Profiler.GpuTime", "GPU time"));
    Result<void> SetTitle(const Text& title) noexcept;
    // 판독의 x 값 글자를 정한다. 비우면 축 종류의 기본 글자다. 시리즈 값은
    // ChartSeries::readoutFormat이다.
    //
    // 사용 예:
    //   chart->SetXReadoutFormat(ChartValueFormat::CreateLambda(
    //       [](double value, String& out) noexcept { return AppendHertz(value, out); }));
    void SetXReadoutFormat(ChartValueFormat&& format) noexcept;
    // 자료가 없을 때 보이는 글이다(기본 "No Data"). 곡선을 그릴 수 없는 까닭을 알릴 때 쓴다. 붙은
    // 창의 언어를 따른다. 오류: Initialize 전 NotReady, 빈 text InvalidArgument, 셰이핑 오류.
    //
    // 사용 예:
    //   (void)chart->SetNoDataText(Loc("Profiler.NotRecording", "Recording is off"));
    Result<void> SetNoDataText(const Text& text) noexcept;

    const ChartAxis& XAxis() const noexcept;
    const ChartAxis& YAxis() const noexcept;
    ChartAxis& XAxis() noexcept;
    // 자료가 없을 때 보이는 글이다. 마지막 배치에서 보일 점이 있었으면 null이다.
    const TextLabel* NoDataLabel() const noexcept;
    // 판독 커서의 x 값이다(없으면 비어 있다).
    Optional<double> ReadoutX() const noexcept;
    // 판독 커서를 값 x에 둔다(키보드·시험). 비우면 숨긴다.
    void SetReadoutX(Optional<double> x) noexcept;
    // 시험·진단: 그림 영역(로컬), y 축 눈금 글자(범위 밖은 null), 범례 항목, 시리즈의 줄인 점 수.
    Box2<float> PlotBounds() const noexcept;
    const TextLabel* YTickLabel(usize index) const noexcept;
    Element* LegendItem(usize index) const noexcept;
    usize ReducedPointCount(usize index) const noexcept;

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
    struct SeriesState;

    void ApplyStyles(const UiHostServices& host) noexcept override;
    // 제목·시리즈 이름을 붙은 창의 문맥으로 다시 풀고 바뀌었으면 요약을 새로 만든다. 눈금과
    // 판독은 다음 배치에서 다시 짓는다(새 이름·글꼴 언어 — 아래 값 레이블).
    void ApplyTextContext(const UiHostServices& host) noexcept override;
    // 실행 중 값(축 눈금·판독) 레이블이다. 묶지 않고 셰이핑한다: 언어와 무관한 값이고, 눈금
    // 레이블은 배치 중에 만들어져 그 프레임의 측정 훅을 받기 전에 그려지며, 판독은 트리 밖이다.
    // TextLabel::ShapeValue라 같은 글자·셰이퍼 세대면 건너뛰고, 글꼴 언어가 바뀌면 문구 적용
    // 훅(ApplyTextContext)이 다음 배치의 다시 짓기를 걸어 새 글리프로 셰이핑한다(Localization
    // 9.3절 LZ3f4).
    Result<SharedPtr<TextLabel>> MakeValueLabel(StringView text) noexcept;
    Result<void> ShapeValueLabel(TextLabel& label, StringView text) noexcept;
    // text를 붙은 창의 문맥으로 풀어 shown에 둔다(바뀌었으면 changed). 무효 text는 빈 글자다.
    // 해석 실패는 원문 패턴(Error 로그는 ResolveDisplayText)이고, 할당 실패는 오류다.
    Result<void> ResolveName(const Text& text, String& shown, bool& changed) noexcept;
    Result<void> ResolveNames(bool& changed) noexcept;
    // 축 크기를 그림 영역에 맞추고 자동 y 범위·눈금·글자·줄이기를 다시 한다.
    Result<void> Rebuild() noexcept;
    Result<void> RebuildTickLabels() noexcept;
    Result<void> ReduceSeries(SeriesState& state) noexcept;
    void UpdateDataRange() noexcept;
    void UpdateYRange() noexcept;
    void UpdateReadout() noexcept;
    void UpdateSummary() noexcept;
    // 보이는 범위가 바뀌었다 — 다음 배치에서 다시 줄인다. 한도 밖이면 당김 타이머를 켠다.
    void ViewChanged(bool startPull) noexcept;
    void PullStep() noexcept;
    // 창 좌표 → 그림 영역 로컬(왼쪽 위 0)이다.
    Optional<Vec2> PlotLocal(Vec2 position) const noexcept;
    bool ModifierDown(uint32 user, bool control) const noexcept;

    Allocator& allocator_;
    SharedPtr<TextShaper> shaper_;
    float fontSize_ = 0;
    bool initialized_ = false;
    ChartAxis x_;
    ChartAxis y_{ChartAxisKind::Value};
    Optional<double> fixedYMin_{};
    Optional<double> fixedYMax_{};
    bool showLegend_ = true;
    bool roundTimeTicks_ = false;
    // y 축이 고정 범위나 자동 범위를 따라가는지다. 사용자가 세로로 옮기거나 확대하면 멈춘다.
    bool followY_ = true;
    bool fitted_ = false;
    bool fitPending_ = false;
    bool viewDirty_ = true;
    ChartStyle style_{};
    Array<UniquePtr<SeriesState>> series_;
    Array<ChartTick> xTicks_;
    Array<ChartTick> yTicks_;
    double yStep_ = 0;
    Array<SharedPtr<TextLabel>> xLabels_;
    Array<SharedPtr<TextLabel>> yLabels_;
    SharedPtr<TextLabel> title_;
    // 제목 문구와 판독·요약에 쓸 푼 글자다.
    Text titleText_;
    String titleShown_;
    SharedPtr<TextLabel> empty_;
    SharedPtr<Element> overlay_;
    String summary_;
    String scratch_;
    Optional<double> readoutX_{};
    ChartValueFormat xReadoutFormat_{};
    // 끌기 이동 상태다.
    bool dragging_ = false;
    Vec2 dragLast_{};
    bool dragHorizontal_ = true;
    bool dragVertical_ = true;
    SharedPtr<UiTimer> pull_;
};

} // namespace rocks::ui
