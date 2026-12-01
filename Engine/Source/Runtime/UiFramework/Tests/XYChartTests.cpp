#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <UiCore/CacheRoot.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Charts/Sparkline.h>
#include <UiFramework/Charts/XYChart.h>
#include <UiFramework/Layout/Overlay.h>
#include <UiFramework/Text/TextLabel.h>

#include "RichTextTestSupport.h"

// 차트 요소 시험이다(Docs/Design/UiToolkit 30.6절 UW4h3): 휠 확대(커서 고정), 끌기 이동과 한도
// 당김(프레임 타이머), 범례(누름·Space), 자동 y 범위, hover 판독(오버레이만 다시 그림), 키보드(+·
// Ctrl+→·Home·→), 줄이기 상한, 빈 자료, 시리즈 종류 그리기, sparkline.

namespace rocks::ui {

namespace {

constexpr Vec2 ChartViewport{400, 240};
constexpr usize ChartSamples = 101;

struct ChartBench {
    SystemAllocator allocator;
    Application app{allocator};
    SharedPtr<Overlay> root;
    SharedPtr<XYChart> chart;
    Array<ChartPoint> points{allocator};

    bool Make(usize samples = ChartSamples, ChartSeriesKind kind = ChartSeriesKind::Line) noexcept {
        auto shaper = SharedPtr<RichTestShaper>::TryMake(allocator, allocator);
        auto host = SharedPtr<Overlay>::TryMake(allocator, allocator);
        auto made = shaper ? SharedPtr<XYChart>::TryMake(allocator, allocator, shaper.Value())
                           : Result<SharedPtr<XYChart>>::Failure(shaper.Error());
        if (!host || !made || !made.Value()->Initialize({.title = "Chart", .fontSize = 8}) ||
            !host.Value()->TryAddChild(made.Value()) || !points.TryResize(samples)) {
            return false;
        }

        root = host.Value();
        chart = made.Value();
        for (usize i = 0; i < samples; ++i) {
            const double x = static_cast<double>(i) * 100.0 / static_cast<double>(samples - 1);
            points[i] = {x, x};
        }

        auto series = chart->AddSeries("Linear", kind);
        if (!series || !chart->SetSeriesPoints(series.Value(), points.View(), 1)) {
            return false;
        }

        app.SetRoot(root);
        return Paint();
    }

    bool Paint() noexcept {
        return static_cast<bool>(app.UpdatePaintCache(Geometry::Root(ChartViewport, {}), 1));
    }

    // 그림 영역 로컬 점의 창 좌표다.
    Vec2 PlotPoint(Vec2 local) const noexcept {
        const Box2<float> plot = chart->PlotBounds();
        return chart->GetGeometry().render.Apply(plot.min + local);
    }

    bool Pointer(PointerEventType type, Vec2 at, float wheel = 0) noexcept {
        PointerEvent event{type, at};
        event.wheel = wheel;
        return static_cast<bool>(app.RoutePointer(event));
    }
};

} // namespace

// 휠 한 칸은 커서 아래 값을 고정한 채 25% 확대한다.
TEST(UiFramework_XYChartWheelZoomKeepsCursor) {
    ChartBench bench;
    REQUIRE(bench.Make());
    const double scale = bench.chart->XAxis().Scale();
    const double under = bench.chart->XAxis().FromPixel(100);
    REQUIRE(bench.Pointer(PointerEventType::Wheel, bench.PlotPoint({100, 50}), 1));
    CHECK(math::Abs(bench.chart->XAxis().Scale() - scale * 1.25) < 1e-9 * scale);
    CHECK(math::Abs(bench.chart->XAxis().FromPixel(100) - under) < 1e-9);
}

// 끌어 이동하고 놓으면 한도 밖이었던 보이는 범위가 프레임마다 당겨져 한도에 붙는다.
TEST(UiFramework_XYChartDragPanAndPull) {
    ChartBench bench;
    REQUIRE(bench.Make());
    const Vec2 from = bench.PlotPoint({300, 60});
    REQUIRE(bench.Pointer(PointerEventType::Down, from));
    REQUIRE(bench.Pointer(PointerEventType::Move, from - Vec2{280, 0}));
    const double dragged = bench.chart->XAxis().Start();
    CHECK(dragged > 50);
    REQUIRE(bench.Pointer(PointerEventType::Up, from - Vec2{280, 0}));
    double low = 0;
    double high = 0;
    bench.chart->XAxis().ScrollLimits(low, high);
    for (int i = 0; i < 64 && bench.chart->XAxis().Start() != high; ++i) {
        REQUIRE(bench.Paint());
    }

    CHECK(bench.chart->XAxis().Start() == high);
}

// 범례 항목: 누르면 숨기고, 초점을 받아 Space로 다시 보인다.
TEST(UiFramework_XYChartLegendToggles) {
    ChartBench bench;
    REQUIRE(bench.Make());
    Element* legend = bench.chart->LegendItem(0);
    REQUIRE(legend);
    const Vec2 center = legend->GetGeometry().render.Apply(legend->GetGeometry().size * 0.5f);
    REQUIRE(bench.Pointer(PointerEventType::Down, center));
    REQUIRE(bench.Pointer(PointerEventType::Up, center));
    CHECK(!bench.chart->IsSeriesVisible(0));
    REQUIRE(bench.app.SetFocus(0, *legend));
    REQUIRE(bench.app.RouteKey(0, input::InputEvent::KeyDown(input::Key::Space)));
    CHECK(bench.chart->IsSeriesVisible(0));
}

// 자동 y 범위는 보이는 값의 최소·최대 + 5%다. 줄인 점 수는 4W + 2 이하다.
TEST(UiFramework_XYChartAutoRangeAndReduction) {
    ChartBench bench;
    REQUIRE(bench.Make(100000));
    CHECK(math::Abs(bench.chart->YAxis().DataMin() + 5) < 1e-9);
    CHECK(math::Abs(bench.chart->YAxis().DataMax() - 105) < 1e-9);
    const float width = bench.chart->PlotBounds().max.x - bench.chart->PlotBounds().min.x;
    CHECK(bench.chart->ReducedPointCount(0) <= static_cast<usize>(4 * width + 2));
    CHECK(bench.chart->ReducedPointCount(0) > 0);
}

// hover 판독: 그림 영역 위 이동은 판독 커서를 두고 오버레이만 다시 그린다. 떠나면 지운다.
TEST(UiFramework_XYChartReadoutOverlay) {
    ChartBench bench;
    REQUIRE(bench.Make());
    REQUIRE(bench.Pointer(PointerEventType::Move, bench.PlotPoint({100, 50})));
    REQUIRE(bench.chart->ReadoutX());
    REQUIRE(bench.Paint());
    REQUIRE(bench.Pointer(PointerEventType::Move, bench.PlotPoint({120, 50})));
    auto cache = bench.app.UpdatePaintCache(Geometry::Root(ChartViewport, {}), 1);
    REQUIRE(cache);
    CHECK(cache.Value()->LastUpdate().paintCalls <= 2);
    CHECK(bench.chart->DefaultAccessibleText().Contains("Linear", StringComparison::CaseSensitive));
    bench.app.ClearHover(0);
    CHECK(!bench.chart->ReadoutX());
}

// 키보드: =는 ×1.25, Ctrl+→는 보이는 기간 5% 이동, Home은 맞춤, →는 판독 커서를 다음 표본으로.
TEST(UiFramework_XYChartKeyboard) {
    ChartBench bench;
    REQUIRE(bench.Make());
    REQUIRE(bench.app.SetFocus(0, *bench.chart));
    const double scale = bench.chart->XAxis().Scale();
    REQUIRE(bench.app.RouteKey(0, input::InputEvent::KeyDown(input::Key::Equals)));
    CHECK(math::Abs(bench.chart->XAxis().Scale() - scale * 1.25) < 1e-9 * scale);
    const double start = bench.chart->XAxis().Start();
    const double step =
        bench.chart->XAxis().Size() * XYChartKeyPanFraction / bench.chart->XAxis().Scale();
    REQUIRE(bench.app.RouteKey(0, input::InputEvent::KeyDown(input::Key::LeftControl)));
    REQUIRE(bench.app.RouteKey(0, input::InputEvent::KeyDown(input::Key::Right)));
    REQUIRE(bench.app.RouteKey(0, input::InputEvent::KeyUp(input::Key::LeftControl)));
    CHECK(math::Abs(bench.chart->XAxis().Start() - (start + step)) < 1e-9);
    REQUIRE(bench.app.RouteKey(0, input::InputEvent::KeyDown(input::Key::Home)));
    CHECK(bench.chart->XAxis().Scale() == scale);
    bench.chart->SetReadoutX(10.0);
    REQUIRE(bench.app.RouteKey(0, input::InputEvent::KeyDown(input::Key::Right)));
    REQUIRE(bench.chart->ReadoutX());
    CHECK(*bench.chart->ReadoutX() == 11.0);
}

// 빈 자료는 "No Data", 모든 시리즈 종류가 그려진다(선·삼각형 기록).
TEST(UiFramework_XYChartEmptyAndKinds) {
    SystemAllocator allocator;
    auto shaper = SharedPtr<RichTestShaper>::TryMake(allocator, allocator);
    REQUIRE(shaper);
    auto chart = SharedPtr<XYChart>::TryMake(allocator, allocator, shaper.Value());
    REQUIRE(chart && chart.Value()->Initialize({.title = "Empty"}));
    Application app(allocator);
    app.SetRoot(chart.Value());
    REQUIRE(app.UpdatePaintCache(Geometry::Root(ChartViewport, {}), 1));
    bool noData = false;
    for (usize i = 0; i < chart.Value()->ChildCount(); ++i) {
        const auto* label = ElementCast<TextLabel>(chart.Value()->ChildAt(i));
        noData = noData || (label && label->GetText() == "No Data" &&
                            label->GetVisibility() != Visibility::Collapsed);
    }

    CHECK(noData);
    const ChartSeriesKind kinds[] = {ChartSeriesKind::Area, ChartSeriesKind::Bars,
                                     ChartSeriesKind::Points, ChartSeriesKind::Steps};
    for (ChartSeriesKind kind : kinds) {
        ChartBench bench;
        REQUIRE(bench.Make(ChartSamples, kind));
        auto cache = bench.app.UpdatePaintCache(Geometry::Root(ChartViewport, {}), 1);
        REQUIRE(cache);
        bool mesh = false;
        bool lines = false;
        for (const PaintBox& box : cache.Value()->List().Boxes()) {
            mesh = mesh || box.kind == PaintBoxKind::Mesh;
            lines = lines || box.kind == PaintBoxKind::Lines;
        }

        CHECK(lines);
        CHECK(mesh == (kind != ChartSeriesKind::Steps));
    }
}

// sparkline: 자료에 맞춰 줄이고, 접근성 요약은 마지막·최소·최대다.
TEST(UiFramework_SparklineSummarizes) {
    SystemAllocator allocator;
    auto spark = SharedPtr<Sparkline>::TryMake(allocator, allocator);
    REQUIRE(spark);
    const ChartPoint points[] = {{0, 3}, {1, 1}, {2, 4}, {3, 1}, {4, 5}, {5, 9}};
    REQUIRE(spark.Value()->SetPoints(points, 1));
    const ChartPoint decreasing[] = {{1, 0}, {0, 0}};
    CHECK(spark.Value()->SetPoints(decreasing, 2).Error() == ErrorCode::InvalidArgument);
    Application app(allocator);
    app.SetRoot(spark.Value());
    REQUIRE(app.UpdatePaintCache(Geometry::Root(SparklineDefaultSize, {}), 1));
    CHECK(spark.Value()->ReducedPointCount() > 0);
    CHECK(spark.Value()->DefaultAccessibleText() == "last 9.00, min 1.00, max 9.00");
}

} // namespace rocks::ui
