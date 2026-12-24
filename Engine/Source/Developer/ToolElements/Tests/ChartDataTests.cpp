#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <ToolElements/Charts/ChartReducer.h>
#include <ToolElements/Charts/ChartSeries.h>
#include <ToolElements/Charts/ChartTicks.h>
#include <ToolElements/Charts/Histogram.h>

// 차트 자료 부품 시험이다(Docs/Design/UiToolkit 30.6절 UW4h2): 축(좌표 왕복·커서 고정 확대·배율
// 한도·이동 한도·당김·맞춤), 눈금(시간 눈금자 UE 값·좋은 수·글자), 줄이기(열 순서·같은 점·상한
// 4W + 2·끊김·화면 밖 자름·점 격자·막대 병합·계단·영역), 시리즈 검사, 히스토그램.

namespace rocks::ui {

namespace {

ChartAxis MakeAxis(ChartAxisKind kind, float size, double start, double scale) noexcept {
    ChartAxis axis(kind);
    axis.SetSize(size);
    (void)axis.SetView(start, scale);
    return axis;
}

bool ChartNear(double a, double b, double tolerance = 1e-9) noexcept {
    return math::Abs(a - b) <= tolerance * math::Max(1.0, math::Abs(b));
}

} // namespace

// 좌표 왕복(큰 시간 값), 커서 고정 확대(25%/칸), 배율 한도, 이동, 맞춤.
TEST(ToolElements_ChartAxisZoomAndPan) {
    ChartAxis time = MakeAxis(ChartAxisKind::Time, 800, 1.0e6, 1.0e6);
    CHECK(ChartNear(time.FromPixel(time.ToPixel(1.0e6 + 0.123456)), 1.0e6 + 0.123456, 1e-12));
    const double under = time.FromPixel(200);
    REQUIRE(time.ZoomAt(1, 200));
    CHECK(ChartNear(time.Scale(), 1.25e6) && ChartNear(time.FromPixel(200), under, 1e-12));
    REQUIRE(time.ZoomAt(-2, 200));
    CHECK(ChartNear(time.Scale(), 1.25e6 / 1.25 / 1.25));
    CHECK(!time.ZoomTo(1.0e20, 0) || time.Scale() == ChartTimeMaxScale);
    CHECK(time.Scale() == ChartTimeMaxScale);
    CHECK(time.SetView(0, 0).Error() == ErrorCode::InvalidArgument);

    ChartAxis value = MakeAxis(ChartAxisKind::Value, 100, 0, 1);
    value.Pan(10);
    CHECK(value.Start() == 10);
    REQUIRE(value.SetDataRange(0, 50));
    value.Fit();
    CHECK(value.Scale() == 2 && value.Start() == 0 && value.End() == 50);
    REQUIRE(value.ZoomBy(2));
    CHECK(value.Scale() == 4 && ChartNear(value.FromPixel(50), 25));
    CHECK(value.SetDataRange(2, 1).Error() == ErrorCode::InvalidArgument);
}

// 이동 한도: 값 축은 뷰 크기 15%(자료가 짧으면 [Max − Size, Min]), 시간 축은 뷰 기간 25%·75%.
// 넘으면 0.5로 당기고 허용치 안이면 붙인다.
TEST(ToolElements_ChartAxisScrollLimits) {
    ChartAxis value = MakeAxis(ChartAxisKind::Value, 100, 0, 1);
    REQUIRE(value.SetDataRange(0, 1000));
    double low = 0;
    double high = 0;
    value.ScrollLimits(low, high);
    CHECK(low == -15 && high == 915);
    REQUIRE(value.SetDataRange(0, 50));
    value.ScrollLimits(low, high);
    CHECK(low == -50 && high == 0);
    REQUIRE(value.SetView(-100, 1));
    REQUIRE(value.PullTowardLimits());
    CHECK(value.Start() == -75);
    for (int i = 0; i < 20 && value.PullTowardLimits(); ++i) {
    }

    CHECK(value.Start() == -50);
    CHECK(!value.PullTowardLimits());

    ChartAxis time = MakeAxis(ChartAxisKind::Time, 100, 0, 10);
    REQUIRE(time.SetDataRange(0, 100));
    time.ScrollLimits(low, high);
    CHECK(low == -2.5 && high == 92.5);
}

// 시간 눈금자(UE): 작은 5 px(높이 5·4 번갈아), 큰 100 px(높이 11), 전역 격자 오프셋, 정밀도 = 큰
// 눈금 기간/10. 좋은 수 눈금은 1·2·5 × 10ⁿ, 40 px 이상.
TEST(ToolElements_ChartTicks) {
    SystemAllocator allocator;
    Array<ChartTick> ticks(allocator);
    REQUIRE(TimeTicks(MakeAxis(ChartAxisKind::Time, 100, 0, 1), ticks));
    usize minors = 0;
    usize majors = 0;
    for (const ChartTick& tick : ticks) {
        minors += tick.major ? 0 : 1;
        majors += tick.major ? 1 : 0;
    }

    CHECK(minors == 20 && majors == 2);
    CHECK(ticks[0].height == ChartTimeMinorHeight && ticks[1].height == ChartTimeMinorHeight - 1);
    REQUIRE(TimeTicks(MakeAxis(ChartAxisKind::Time, 100, 0.012, 1000), ticks));
    CHECK(ticks[0].pixel == -2);
    CHECK(ChartNear(TimeTickPrecision(MakeAxis(ChartAxisKind::Time, 100, 0, 1000)), 0.01));

    auto step = NiceTicks(MakeAxis(ChartAxisKind::Value, 400, 0, 2), ticks);
    REQUIRE(step);
    CHECK(step.Value() == 20 && ticks.Size() == 11 && ticks[1].value == 20);
    step = NiceTicks(MakeAxis(ChartAxisKind::Value, 400, 0.3, 400), ticks);
    REQUIRE(step);
    CHECK(ChartNear(step.Value(), 0.1) && ChartNear(ticks[0].value, 0.3));
}

// 눈금 글자: 시간은 값 크기로 단위·정밀도로 자리, 값은 유효 숫자 3자리(SI 접두어 선택, 간격 자리).
TEST(ToolElements_ChartFormatting) {
    SystemAllocator allocator;
    String text(allocator);
    REQUIRE(FormatChartTime(0.0125, 1.0e-4, text));
    CHECK(text.View() == "12.5 ms");
    text.Clear();
    REQUIRE(FormatChartTime(2, 0.5, text));
    CHECK(text.View() == "2.0 s");
    text.Clear();
    REQUIRE(FormatChartValue(1234.6, 0, false, text));
    CHECK(text.View() == "1235");
    text.Clear();
    REQUIRE(FormatChartValue(0.0123, 0, false, text));
    CHECK(text.View() == "0.0123");
    text.Clear();
    REQUIRE(FormatChartValue(1250000, 0, true, text));
    CHECK(text.View() == "1.25 M");
    text.Clear();
    REQUIRE(FormatChartValue(20, 0.5, false, text));
    CHECK(text.View() == "20.0");
    CHECK(FormatChartTime(1, 0, text).Error() == ErrorCode::InvalidArgument);
    // 아주 크거나 작은 값은 지수 표기다(고정 소수가 uint64를 넘거나 경계 밖).
    text.Clear();
    REQUIRE(FormatChartValue(1.234e19, 0, false, text));
    CHECK(text.View() == "1.23e+19");
    text.Clear();
    REQUIRE(FormatChartValue(-2.5e-7, 0, false, text));
    CHECK(text.View() == "-2.50e-7");
    text.Clear();
    REQUIRE(FormatChartValue(9.996e15, 0, false, text));
    CHECK(text.View() == "1.00e+16");
    text.Clear();
    REQUIRE(FormatChartTime(1.0e19, 1, text));
    CHECK(text.View() == "1.00e+19 s");
}

// 꺾은선 줄이기: 열마다 최대 → 최소 → 마지막을 내보내고 다음 열로 잇는다(UE FlushConnectedLine).
TEST(ToolElements_ChartReduceLineColumns) {
    SystemAllocator allocator;
    const ChartAxis x = MakeAxis(ChartAxisKind::Value, 10, 0, 1);
    const ChartAxis y = MakeAxis(ChartAxisKind::Value, 100, 0, 1);
    const ChartPoint points[] = {{0.0, 10}, {0.2, 50}, {0.4, 30}, {1.0, 20}, {2.0, 20}};
    ChartPolyline line(allocator);
    REQUIRE(ReduceLine(points, x, y, line));
    const Vec2 expected[] = {{0, 90}, {0, 50}, {0, 70}, {1, 80}, {2, 80}};
    REQUIRE(line.points.Size() == 5 && line.starts.Size() == 1);
    for (usize i = 0; i < 5; ++i) {
        CHECK(line.points[i] == expected[i]);
    }

    // y NaN은 끊김이다.
    const ChartPoint broken[] = {
        {0, 10}, {1, 20}, {2, platform::PlatformMath::QuietNaN<double>()}, {3, 30}, {4, 40}};
    REQUIRE(ReduceLine(broken, x, y, line));
    CHECK(line.starts.Size() == 2 && line.starts[1] == 2);
}

// 줄이지 않는 선은 표본을 반올림 없이 그대로 둔다. 끊김과 화면 밖 자름은 줄인 선과 같다.
TEST(ToolElements_ChartPlaceLineKeepsFractions) {
    SystemAllocator allocator;
    const ChartAxis x = MakeAxis(ChartAxisKind::Value, 10, 0, 1);
    const ChartAxis y = MakeAxis(ChartAxisKind::Value, 100, 0, 1);
    const ChartPoint points[] = {{0.25, 10.5}, {0.5, 50.25}, {1.75, 20}};
    ChartPolyline line(allocator);
    REQUIRE(PlaceLine(points, x, y, line));
    const Vec2 expected[] = {{0.25f, 89.5f}, {0.5f, 49.75f}, {1.75f, 80}};
    REQUIRE(line.points.Size() == 3 && line.starts.Size() == 1);
    for (usize i = 0; i < 3; ++i) {
        CHECK(line.points[i] == expected[i]);
    }

    const ChartPoint broken[] = {
        {0, 10}, {1, 20}, {2, platform::PlatformMath::QuietNaN<double>()}, {3, 30}, {4, 40}};
    REQUIRE(PlaceLine(broken, x, y, line));
    CHECK(line.starts.Size() == 2 && line.starts[1] == 2 && line.points.Size() == 4);

    const ChartPoint far[] = {{-1000, 0}, {5, 50}, {5000, 0}, {6000, 0}};
    REQUIRE(PlaceLine(far, x, y, line));
    REQUIRE(line.points.Size() == 3);
    CHECK(line.points[0].x == -ChartOffscreenMargin);
    CHECK(line.points[2].x == 10 + ChartOffscreenMargin);
}

// 상한 4W + 2, 왼쪽 밖 끝점 자름(여유 경계 교점), 오른쪽 밖은 한 점 뒤 멈춤.
TEST(ToolElements_ChartReduceLineBoundsAndClipping) {
    SystemAllocator allocator;
    const ChartAxis x = MakeAxis(ChartAxisKind::Value, 100, 0, 1);
    const ChartAxis y = MakeAxis(ChartAxisKind::Value, 100, 0, 1);
    Array<ChartPoint> dense(allocator);
    REQUIRE(dense.TryResize(10000));
    uint32 seed = 12345;
    for (usize i = 0; i < dense.Size(); ++i) {
        seed = seed * 1103515245u + 12345u;
        dense[i] = {static_cast<double>(i) / 100.0, static_cast<double>(seed % 100)};
    }

    ChartPolyline line(allocator);
    REQUIRE(ReduceLine(dense.View(), x, y, line));
    CHECK(line.points.Size() <= 4 * 100 + 2);

    const ChartPoint far[] = {{-1000, 0}, {10, 100}, {20, 100}, {5000, 0}, {6000, 0}};
    REQUIRE(ReduceLine(far, x, y, line));
    REQUIRE(line.points.Size() >= 3);
    CHECK(line.points[0].x == -ChartOffscreenMargin);
    CHECK(line.points[line.points.Size() - 1].x == 100 + ChartOffscreenMargin);
}

// 점(격자마다 하나), 막대(1 px 같은 열·같은 쪽 병합), 계단, 영역 삼각형.
TEST(ToolElements_ChartReducePointsBarsStepsArea) {
    SystemAllocator allocator;
    const ChartAxis x = MakeAxis(ChartAxisKind::Value, 100, 0, 1);
    const ChartAxis y = MakeAxis(ChartAxisKind::Value, 100, 0, 1);
    const ChartPoint points[] = {{10.0, 50}, {10.4, 50.4}, {30, 20}};
    Array<Vec2> dots(allocator);
    REQUIRE(ReducePoints(points, x, y, dots));
    CHECK(dots.Size() == 2);

    const ChartPoint bars[] = {{10.0, 30}, {10.2, 60}, {50, 10}};
    Array<ChartBar> boxes(allocator);
    REQUIRE(ReduceBars(bars, 0.1, 0, x, y, boxes));
    REQUIRE(boxes.Size() == 2);
    CHECK(boxes[0].width == 1 && boxes[0].y == 40);
    CHECK(ReduceBars(bars, -1, 0, x, y, boxes).Error() == ErrorCode::InvalidArgument);

    const ChartPoint steps[] = {{0, 10}, {5, 20}};
    ChartPolyline line(allocator);
    REQUIRE(ReduceSteps(steps, x, y, line));
    REQUIRE(line.points.Size() == 3);
    CHECK(line.points[1] == Vec2(5, 90) && line.points[2] == Vec2(5, 80));

    ChartPolyline area(allocator);
    REQUIRE(area.starts.TryPushBack(0));
    REQUIRE(area.points.TryPushBack({0, 50}));
    REQUIRE(area.points.TryPushBack({10, 40}));
    REQUIRE(area.points.TryPushBack({10, 60}));
    Array<Vec2> triangles(allocator);
    REQUIRE(BuildAreaTriangles(area, 100, triangles));
    CHECK(triangles.Size() == 6 && triangles[2] == Vec2(10, 100));
}

// 시리즈: 줄어드는 x·무한 y는 거부하고 앞 자료를 둔다. NaN y는 끊김으로 받는다.
TEST(ToolElements_ChartSeriesValidates) {
    SystemAllocator allocator;
    ChartSeries series(allocator);
    REQUIRE(series.SetName("s"));
    const ChartPoint good[] = {{0, 1}, {1, platform::PlatformMath::QuietNaN<double>()}, {1, 5}};
    REQUIRE(series.SetPoints(good, 1));
    const ChartPoint bad[] = {{2, 1}, {1, 1}};
    CHECK(series.SetPoints(bad, 2).Error() == ErrorCode::InvalidArgument);
    const ChartPoint infinite[] = {{0, platform::PlatformMath::Infinity<double>()}};
    CHECK(series.SetPoints(infinite, 3).Error() == ErrorCode::InvalidArgument);
    CHECK(series.Revision() == 1 && series.Points().Size() == 3);
    double min = 0;
    double max = 0;
    REQUIRE(series.ValueRange(min, max));
    CHECK(min == 1 && max == 5);
}

// 히스토그램: 칸 수·칸 폭, 최대값은 마지막 칸, 비유한은 세지 않는다.
TEST(ToolElements_ChartHistogram) {
    SystemAllocator allocator;
    const double values[] = {0, 1, 2, 3, 4, platform::PlatformMath::QuietNaN<double>()};
    Array<ChartPoint> bins(allocator);
    auto made = BuildHistogram(values, {.count = 2}, bins);
    REQUIRE(made);
    CHECK(made.Value().binWidth == 2 && made.Value().skipped == 1);
    REQUIRE(bins.Size() == 2);
    CHECK(bins[0].y == 2 && bins[1].y == 3 && bins[1].x == 2);
    made = BuildHistogram(values, {.width = 1}, bins);
    REQUIRE(made);
    CHECK(bins.Size() == 5 && bins[4].y == 1);
    CHECK(BuildHistogram(values, {}, bins).Error() == ErrorCode::InvalidArgument);
    CHECK(BuildHistogram(values, {.count = 2, .width = 1}, bins).Error() ==
          ErrorCode::InvalidArgument);
    // 범위를 정하면 범위 밖 값은 세지 않고 skipped에 든다(최대는 마지막 칸).
    const double spread[] = {-1, 0, 0.5, 1, 2, platform::PlatformMath::QuietNaN<double>()};
    made = BuildHistogram(spread, {.count = 2, .min = 0.0, .max = 1.0}, bins);
    REQUIRE(made);
    CHECK(made.Value().skipped == 3 && made.Value().binWidth == 0.5);
    REQUIRE(bins.Size() == 2);
    CHECK(bins[0].x == 0 && bins[0].y == 1 && bins[1].y == 2);
    CHECK(BuildHistogram(spread, {.count = 2, .min = 0.0}, bins).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(BuildHistogram(spread, {.count = 2, .min = 1.0, .max = 1.0}, bins).Error() ==
          ErrorCode::InvalidArgument);
}

} // namespace rocks::ui
