#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Localization/CodeTextId.h>
#include <TestSupport/Test.h>
#include <UiCore/CacheRoot.h>
#include <UiCore/StyleRegistry.h>
#include <UiCore/StyleSet.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Application/Application.h>
#include <ToolElements/Charts/ChartTicks.h>
#include <ToolElements/Charts/Sparkline.h>
#include <ToolElements/Charts/XYChart.h>
#include <UiFramework/Layout/Overlay.h>
#include <ToolElements/Private/Charts/ChartLegendItem.h>
#include <ToolElements/Private/Charts/ChartOverlay.h>
#include <UiFramework/Text/TextLabel.h>

#include <UiFramework/Tests/RichTextTestSupport.h>
#include <UiFramework/Tests/TextContextTestSupport.h>

// 차트 요소 시험이다(Docs/Design/UiToolkit 30.6절 UW4h3): 휠 확대(커서 고정), 끌기 이동과 한도
// 당김(프레임 타이머), 범례(누름·Space), 자동 y 범위, hover 판독(오버레이만 다시 그림), 키보드(+·
// Ctrl+→·Home·→), 줄이기 상한, 빈 자료, 시리즈 종류 그리기, sparkline.

namespace rocks::ui {

namespace {

constexpr Vec2 ChartViewport{400, 240};
constexpr usize ChartSamples = 101;
// 언어 전환 시험의 제목·시리즈 이름이다.
constexpr TextLiteral ChartTestTitle = Loc("Tests.XYChart.Title", "Latency");
constexpr TextLiteral ChartTestSeries = Loc("Tests.XYChart.Series", "Frame");

// 화면 판독기 글자를 그 요소가 붙은 창의 언어로 푼 것이다(트리 밖이면 원문 문맥).
String ResolvedChartSummary(const Element& element, Allocator& allocator) noexcept {
    String shown(allocator);
    if (!element.GetAccessibleText(shown)) {
        shown.Clear();
    }

    return shown;
}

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
        if (!host || !made ||
            !made.Value()->Initialize({.title = Text::FromValue("Chart"), .fontSize = 8}) ||
            !host.Value()->TryAddChild(made.Value()) || !points.TryResize(samples)) {
            return false;
        }

        root = host.Value();
        chart = made.Value();
        for (usize i = 0; i < samples; ++i) {
            const double x = static_cast<double>(i) * 100.0 / static_cast<double>(samples - 1);
            points[i] = {x, x};
        }

        auto series = chart->AddSeries(Text::FromValue("Linear"), kind);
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
TEST(ToolElements_XYChartWheelZoomKeepsCursor) {
    ChartBench bench;
    REQUIRE(bench.Make());
    const double scale = bench.chart->XAxis().Scale();
    const double under = bench.chart->XAxis().FromPixel(100);
    REQUIRE(bench.Pointer(PointerEventType::Wheel, bench.PlotPoint({100, 50}), 1));
    CHECK(math::Abs(bench.chart->XAxis().Scale() - scale * 1.25) < 1e-9 * scale);
    CHECK(math::Abs(bench.chart->XAxis().FromPixel(100) - under) < 1e-9);
}

// 끌어 이동하고 놓으면 한도 밖이었던 보이는 범위가 프레임마다 당겨져 한도에 붙는다.
TEST(ToolElements_XYChartDragPanAndPull) {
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
TEST(ToolElements_XYChartLegendToggles) {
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
TEST(ToolElements_XYChartAutoRangeAndReduction) {
    ChartBench bench;
    REQUIRE(bench.Make(100000));
    CHECK(math::Abs(bench.chart->YAxis().DataMin() + 5) < 1e-9);
    CHECK(math::Abs(bench.chart->YAxis().DataMax() - 105) < 1e-9);
    const float width = bench.chart->PlotBounds().max.x - bench.chart->PlotBounds().min.x;
    CHECK(bench.chart->ReducedPointCount(0) <= static_cast<usize>(4 * width + 2));
    CHECK(bench.chart->ReducedPointCount(0) > 0);
}

// 고정 y 범위는 첫 배치부터 그림 영역에 맞고, 크기나 범위가 바뀌면 다시 맞춘다.
TEST(ToolElements_XYChartFixedYRange) {
    ChartBench bench;
    REQUIRE(bench.Make());
    REQUIRE(bench.chart->SetYRange(0.0, 200.0));
    REQUIRE(bench.Paint());
    const ChartAxis& axis = bench.chart->YAxis();
    CHECK(math::Abs(axis.Start()) < 1e-6 && math::Abs(axis.End() - 200) < 1e-6);
    REQUIRE(bench.app.UpdatePaintCache(Geometry::Root({400, 400}, {}), 1));
    CHECK(math::Abs(axis.Start()) < 1e-6 && math::Abs(axis.End() - 200) < 1e-6);

    // 세로로 옮긴 보기는 새 범위에서 돌아온다.
    REQUIRE(bench.Pointer(PointerEventType::Down, bench.PlotPoint({100, 50})));
    REQUIRE(bench.Pointer(PointerEventType::Move, bench.PlotPoint({100, 90})));
    REQUIRE(bench.Pointer(PointerEventType::Up, bench.PlotPoint({100, 90})));
    REQUIRE(bench.Paint());
    CHECK(math::Abs(axis.Start()) > 1);
    REQUIRE(bench.chart->SetYRange(-1.0, 1.0));
    REQUIRE(bench.Paint());
    CHECK(math::Abs(axis.Start() + 1) < 1e-6 && math::Abs(axis.End() - 1) < 1e-6);

    CHECK(bench.chart->SetYRange(0.0, {}).Error() == ErrorCode::InvalidArgument);
    CHECK(bench.chart->SetYRange(1.0, 1.0).Error() == ErrorCode::InvalidArgument);
    REQUIRE(bench.chart->SetYRange({}, {}));
    REQUIRE(bench.Paint());
    CHECK(math::Abs(axis.DataMin() + 5) < 1e-9 && math::Abs(axis.DataMax() - 105) < 1e-9);

    auto shaper = SharedPtr<RichTestShaper>::TryMake(bench.allocator, bench.allocator);
    REQUIRE(shaper);
    auto fixed = SharedPtr<XYChart>::TryMake(bench.allocator, bench.allocator, shaper.Value());
    REQUIRE(fixed && fixed.Value()->Initialize({.fontSize = 8, .yMin = 0.0, .yMax = 2.0}));
    bench.app.SetRoot(fixed.Value());
    REQUIRE(bench.Paint());
    CHECK(math::Abs(fixed.Value()->YAxis().Start()) < 1e-6 &&
          math::Abs(fixed.Value()->YAxis().End() - 2) < 1e-6);
}

// 자료가 없을 때의 글을 바꾸고, 범례를 끄면 이름은 요약에만 남는다.
TEST(ToolElements_XYChartNoDataTextAndNoLegend) {
    ChartBench bench;
    auto shaper = SharedPtr<RichTestShaper>::TryMake(bench.allocator, bench.allocator);
    REQUIRE(shaper);
    auto made = SharedPtr<XYChart>::TryMake(bench.allocator, bench.allocator, shaper.Value());
    REQUIRE(made);
    XYChart& chart = *made.Value();
    CHECK(chart.SetNoDataText(Text::FromValue("Off")).Error() == ErrorCode::NotReady);
    REQUIRE(chart.Initialize({.fontSize = 8, .showLegend = false}));
    CHECK(chart.SetNoDataText({}).Error() == ErrorCode::InvalidArgument);
    REQUIRE(chart.SetNoDataText(Text::FromValue("Recording is off")));
    REQUIRE(chart.AddSeries(Text::FromValue("Value"), ChartSeriesKind::Line));
    bench.app.SetRoot(made.Value());
    REQUIRE(bench.Paint());
    REQUIRE(chart.NoDataLabel() != nullptr);
    CHECK(chart.NoDataLabel()->GetText() == "Recording is off");
    CHECK(chart.LegendItem(0)->GetVisibility() == Visibility::Collapsed);

    const ChartPoint points[] = {{0, 0}, {1, 1}};
    REQUIRE(chart.SetSeriesPoints(0, points, 1));
    REQUIRE(bench.Paint());
    CHECK(chart.NoDataLabel() == nullptr);
    CHECK(ResolvedChartSummary(chart, bench.allocator)
              .View()
              .Contains("Value", StringComparison::CaseSensitive));
}

// hover 판독: 그림 영역 위 이동은 판독 커서를 두고 오버레이만 다시 그린다. 떠나면 지운다.
TEST(ToolElements_XYChartReadoutOverlay) {
    ChartBench bench;
    REQUIRE(bench.Make());
    REQUIRE(bench.Pointer(PointerEventType::Move, bench.PlotPoint({100, 50})));
    REQUIRE(bench.chart->ReadoutX());
    REQUIRE(bench.Paint());
    REQUIRE(bench.Pointer(PointerEventType::Move, bench.PlotPoint({120, 50})));
    auto cache = bench.app.UpdatePaintCache(Geometry::Root(ChartViewport, {}), 1);
    REQUIRE(cache);
    CHECK(cache.Value()->LastUpdate().paintCalls <= 2);
    CHECK(ResolvedChartSummary(*bench.chart, bench.allocator)
              .View()
              .Contains("Linear", StringComparison::CaseSensitive));
    bench.app.ClearHover(0);
    CHECK(!bench.chart->ReadoutX());
}

// 제목을 바꾸면 요약도 바뀐다. 판독 글자는 정한 함수가 만들고, 비우면 기본 글자로 돌아간다.
TEST(ToolElements_XYChartTitleAndReadoutFormat) {
    ChartBench bench;
    REQUIRE(bench.Make());
    const auto shows = [&](StringView text) noexcept {
        REQUIRE(bench.Paint());
        CHECK(ResolvedChartSummary(*bench.chart, bench.allocator)
                  .View()
                  .Contains(text, StringComparison::CaseSensitive));
    };
    bench.chart->SetReadoutX(10.0);
    shows("Chart: Linear");
    shows("x = 10.0\nLinear: 10.0");
    REQUIRE(bench.chart->SetTitle(ChartTestTitle));
    shows("Latency: Linear");
    // 제목을 비우면 시리즈 이름부터 읽는다.
    REQUIRE(bench.chart->SetTitle({}));
    REQUIRE(bench.Paint());
    CHECK(ResolvedChartSummary(*bench.chart, bench.allocator).View().StartsWith("Linear; "));

    const auto percent = [](double value, String& out) noexcept {
        auto added = FormatChartValue(value, 0, false, out);
        return added ? out.TryAppend(" %") : Move(added);
    };
    bench.chart->SetXReadoutFormat(ChartValueFormat::CreateLambda(percent));
    bench.chart->Series(0)->readoutFormat = ChartValueFormat::CreateLambda(percent);
    bench.chart->Refresh();
    shows("x = 10.0 %\nLinear: 10.0 %");

    // 축과 눈금 글자는 바뀌지 않는다.
    REQUIRE(bench.chart->YTickLabel(0) != nullptr);
    CHECK(!bench.chart->YTickLabel(0)->GetText().Contains("%", StringComparison::CaseSensitive));
    bench.chart->SetXReadoutFormat({});
    bench.chart->Series(0)->readoutFormat = {};
    bench.chart->Refresh();
    shows("x = 10.0\nLinear: 10.0");

    SystemAllocator allocator;
    XYChart early(allocator, {});
    CHECK(early.SetTitle(ChartTestTitle).Error() == ErrorCode::NotReady);
}

// 키보드: =는 ×1.25, Ctrl+→는 보이는 기간 5% 이동, Home은 맞춤, →는 판독 커서를 다음 표본으로.
TEST(ToolElements_XYChartKeyboard) {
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
TEST(ToolElements_XYChartEmptyAndKinds) {
    SystemAllocator allocator;
    auto shaper = SharedPtr<RichTestShaper>::TryMake(allocator, allocator);
    REQUIRE(shaper);
    auto chart = SharedPtr<XYChart>::TryMake(allocator, allocator, shaper.Value());
    REQUIRE(chart && chart.Value()->Initialize({.title = Text::FromValue("Empty")}));
    Application app(allocator);
    app.SetRoot(chart.Value());
    REQUIRE(app.UpdatePaintCache(Geometry::Root(ChartViewport, {}), 1));
    bool noData = false;
    for (usize i = 0; i < chart.Value()->ChildCount(); ++i) {
        const auto* label = ElementCast<TextLabel>(chart.Value()->ChildAt(i));
        noData = noData || (label && label->GetText() == XYChartNoDataText.Source() &&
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

// "No Data"는 창 언어를 따른다(Docs/Design/Localization 9.2c절 LZ2c3b): 언어를 바꾸면 같은 글자
// 칸이 번역으로 다시 보인다.
TEST(ToolElements_XYChartNoDataFollowsTheHostLanguage) {
    // 공급자는 Application보다 오래 산다(먼저 선언).
    SystemAllocator providerAllocator;
    SwitchingTextContextProvider provider(providerAllocator);
    SystemAllocator allocator;
    auto shaper = SharedPtr<RichTestShaper>::TryMake(allocator, allocator);
    REQUIRE(shaper);
    auto chart = SharedPtr<XYChart>::TryMake(allocator, allocator, shaper.Value());
    REQUIRE(chart && chart.Value()->Initialize({.title = Text::FromValue("Empty")}));
    Application app(allocator);
    app.SetTextContextProvider(&provider);
    app.SetRoot(chart.Value());
    REQUIRE(app.UpdatePaintCache(Geometry::Root(ChartViewport, {}), 1));
    const TextLabel* empty = nullptr;
    for (usize i = 0; i < chart.Value()->ChildCount() && !empty; ++i) {
        const auto* label = ElementCast<TextLabel>(chart.Value()->ChildAt(i));
        empty = label && label->GetText() == XYChartNoDataText.Source() ? label : nullptr;
    }

    REQUIRE(empty);
    const CatalogEntry entries[] = {{CodeKeyTextId(XYChartNoDataText.Key()),
                                     CodeTextSourceRevision(XYChartNoDataText.Source()),
                                     "Keine Daten"}};
    provider.Set(MakeTestTextContext("de", Span<const CatalogEntry>(entries)));
    app.BeginFrame(FrameTime{});
    REQUIRE(app.UpdatePaintCache(Geometry::Root(ChartViewport, {}), 1));
    CHECK(empty->GetText() == "Keine Daten");
    app.Shutdown();
}

// 제목·범례(트리 안 레이블)와 판독 줄·접근성 요약의 이름이 붙은 창의 언어를 따른다. 빈 시리즈
// 이름은 InvalidArgument다(Docs/Design/Localization 9.2d절 LZ2d4).
TEST(ToolElements_XYChartNamesFollowTheHostLanguage) {
    // 공급자는 Application보다 오래 산다(먼저 선언).
    SystemAllocator providerAllocator;
    SwitchingTextContextProvider provider(providerAllocator);
    SystemAllocator allocator;
    auto shaper = SharedPtr<RichTestShaper>::TryMake(allocator, allocator);
    REQUIRE(shaper);
    auto chart = SharedPtr<XYChart>::TryMake(allocator, allocator, shaper.Value());
    REQUIRE(chart && chart.Value()->Initialize({.title = ChartTestTitle, .fontSize = 8}));
    auto series = chart.Value()->AddSeries(ChartTestSeries, ChartSeriesKind::Line);
    REQUIRE(series);
    CHECK(chart.Value()->AddSeries(Text::FromValue(""), ChartSeriesKind::Line).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(chart.Value()->AddSeries(Text(), ChartSeriesKind::Line).Error() ==
          ErrorCode::InvalidArgument);
    const ChartPoint points[] = {{0, 1}, {1, 2}};
    REQUIRE(chart.Value()->SetSeriesPoints(series.Value(), points, 1));
    Application app(allocator);
    app.SetTextContextProvider(&provider);
    app.SetRoot(chart.Value());
    REQUIRE(app.UpdatePaintCache(Geometry::Root(ChartViewport, {}), 1));
    chart.Value()->SetReadoutX(1.0);
    const ChartOverlay* overlay = nullptr;
    const TextLabel* title = nullptr;
    for (usize i = 0; i < chart.Value()->ChildCount(); ++i) {
        Element* child = chart.Value()->ChildAt(i);
        overlay = overlay ? overlay : ElementCast<ChartOverlay>(child);
        const auto* label = ElementCast<TextLabel>(child);
        title = title ? title : (label && label->GetText() == "Latency" ? label : nullptr);
    }

    auto* legend = ElementCast<ChartLegendItem>(chart.Value()->LegendItem(0));
    REQUIRE(overlay && title && legend && legend->ChildCount() > 0);
    const auto* legendLabel = ElementCast<TextLabel>(legend->ChildAt(0));
    REQUIRE(legendLabel);
    CHECK(legendLabel->GetText() == "Frame");
    CHECK(overlay->Label()->GetText().Contains("Frame: ", StringComparison::CaseSensitive));
    CHECK(ResolvedChartSummary(*chart.Value(), allocator)
              .View()
              .Contains("Latency: Frame", StringComparison::CaseSensitive));
    const CatalogEntry entries[] = {{CodeKeyTextId(ChartTestTitle.Key()),
                                     CodeTextSourceRevision(ChartTestTitle.Source()), "Latenz"},
                                    {CodeKeyTextId(ChartTestSeries.Key()),
                                     CodeTextSourceRevision(ChartTestSeries.Source()), "Bild"}};
    provider.Set(MakeTestTextContext("de", Span<const CatalogEntry>(entries)));
    app.BeginFrame(FrameTime{});
    REQUIRE(app.UpdatePaintCache(Geometry::Root(ChartViewport, {}), 1));
    CHECK(title->GetText() == "Latenz");
    CHECK(legendLabel->GetText() == "Bild");
    // 판독 줄은 문맥 훅이 새 이름으로 다시 만든다.
    CHECK(overlay->Label()->GetText().Contains("Bild: ", StringComparison::CaseSensitive));
    CHECK(ResolvedChartSummary(*chart.Value(), allocator)
              .View()
              .Contains("Latenz: Bild", StringComparison::CaseSensitive));
    app.Shutdown();
}

// 값 레이블(눈금·판독)은 묶지 않았지만 글꼴 언어가 바뀌면(셰이퍼 세대) 같은 글자도 새 글리프로
// 다시 셰이핑한다(Docs/Design/Localization 9.3절 LZ3f4). 세대가 그대로인 다음 문구 적용은 값
// 레이블을 다시 셰이핑하지 않는다.
TEST(ToolElements_XYChartValuesFollowTheFontLanguage) {
    SystemAllocator providerAllocator;
    SwitchingTextContextProvider provider(providerAllocator);
    SystemAllocator allocator;
    auto shaper = SharedPtr<RichTestShaper>::TryMake(allocator, allocator);
    REQUIRE(shaper);
    constexpr float size = 8;
    auto chart = SharedPtr<XYChart>::TryMake(allocator, allocator, shaper.Value());
    REQUIRE(chart && chart.Value()->Initialize({.title = ChartTestTitle, .fontSize = size}));
    auto series = chart.Value()->AddSeries(ChartTestSeries, ChartSeriesKind::Line);
    REQUIRE(series);
    const ChartPoint points[] = {{0, 1}, {1, 2}};
    REQUIRE(chart.Value()->SetSeriesPoints(series.Value(), points, 1));
    Application app(allocator);
    app.SetTextContextProvider(&provider);
    app.SetRoot(chart.Value());
    const auto paint = [&]() noexcept {
        return static_cast<bool>(app.UpdatePaintCache(Geometry::Root(ChartViewport, {}), 1));
    };

    REQUIRE(paint());
    chart.Value()->SetReadoutX(1.0);
    REQUIRE(paint());
    const ChartOverlay* overlay = nullptr;
    for (usize i = 0; i < chart.Value()->ChildCount() && !overlay; ++i) {
        overlay = ElementCast<ChartOverlay>(chart.Value()->ChildAt(i));
    }

    const TextLabel* tick = chart.Value()->YTickLabel(0);
    REQUIRE(overlay && tick && !tick->ShapedClusters().IsEmpty());
    const TextLabel& readout = *overlay->Label();
    REQUIRE(!readout.ShapedClusters().IsEmpty());
    String tickText(allocator);
    String readoutText(allocator);
    REQUIRE(tickText.TryAssign(tick->GetText()) && readoutText.TryAssign(readout.GetText()));
    CHECK(tick->ShapedClusters()[0].advance == size * DefaultTestAdvanceScale);
    CHECK(readout.ShapedClusters()[0].advance == size * DefaultTestAdvanceScale);

    SwitchTestFontLanguage(app, *shaper.Value());
    REQUIRE(paint());
    CHECK(tick->GetText() == tickText.View() && readout.GetText() == readoutText.View());
    CHECK(tick->ShapedClusters()[0].advance == size * SwitchedTestAdvanceScale);
    CHECK(readout.ShapedClusters()[0].advance == size * SwitchedTestAdvanceScale);

    const uint32 after = shaper.Value()->shapeCalls;
    app.InvalidateTextShaping();
    REQUIRE(paint());
    CHECK(shaper.Value()->shapeCalls == after);
    app.Shutdown();
}

// sparkline: 자료에 맞춰 줄이고, 접근성 요약은 마지막·최소·최대다.
TEST(ToolElements_SparklineSummarizes) {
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
    CHECK(ResolvedChartSummary(*spark.Value(), allocator).View() ==
          "last 9.00, min 1.00, max 9.00");
}

// 같은 x 표본이 여럿이어도 →는 다음 x로, ←는 앞 x로 넘어간다.
TEST(ToolElements_XYChartKeyboardSkipsEqualX) {
    ChartBench bench;
    REQUIRE(bench.Make());
    const ChartPoint repeated[] = {{0, 1}, {5, 2}, {5, 3}, {9, 4}};
    REQUIRE(bench.chart->SetSeriesPoints(0, repeated, 2));
    REQUIRE(bench.Paint());
    REQUIRE(bench.app.SetFocus(0, *bench.chart));
    bench.chart->SetReadoutX(5.0);
    REQUIRE(bench.app.RouteKey(0, input::InputEvent::KeyDown(input::Key::Right)));
    REQUIRE(bench.chart->ReadoutX());
    CHECK(*bench.chart->ReadoutX() == 9.0);
    REQUIRE(bench.app.RouteKey(0, input::InputEvent::KeyDown(input::Key::Left)));
    CHECK(*bench.chart->ReadoutX() == 5.0);
    REQUIRE(bench.app.RouteKey(0, input::InputEvent::KeyDown(input::Key::Left)));
    CHECK(*bench.chart->ReadoutX() == 0.0);
}

// 끌기 중에는 한도 밖이어도 당기지 않고, 놓은 뒤에 당긴다.
TEST(ToolElements_XYChartNoPullWhileDragging) {
    ChartBench bench;
    REQUIRE(bench.Make());
    const Vec2 from = bench.PlotPoint({300, 60});
    REQUIRE(bench.Pointer(PointerEventType::Down, from));
    REQUIRE(bench.Pointer(PointerEventType::Move, from - Vec2{280, 0}));
    const double dragged = bench.chart->XAxis().Start();
    for (int i = 0; i < 8; ++i) {
        REQUIRE(bench.Paint());
    }

    CHECK(bench.chart->XAxis().Start() == dragged);
    REQUIRE(bench.Pointer(PointerEventType::Up, from - Vec2{280, 0}));
    REQUIRE(bench.Paint());
    CHECK(bench.chart->XAxis().Start() < dragged);
}

// 판독 커서가 그림 영역 밖이면 값은 두고 오버레이에 그리지 않는다. Initialize 전 SetReadoutX는
// 안전하다.
TEST(ToolElements_XYChartReadoutOutsidePlotHidden) {
    ChartBench bench;
    REQUIRE(bench.Make());
    auto* overlay = ElementCast<ChartOverlay>(bench.chart->ChildAt(bench.chart->ChildCount() - 1));
    REQUIRE(overlay);
    bench.chart->SetReadoutX(50.0);
    CHECK(overlay->Cursor().HasValue());
    bench.chart->SetReadoutX(-500.0);
    CHECK(bench.chart->ReadoutX().HasValue() && !overlay->Cursor().HasValue());
    SystemAllocator allocator;
    auto shaper = SharedPtr<RichTestShaper>::TryMake(allocator, allocator);
    REQUIRE(shaper);
    auto early = SharedPtr<XYChart>::TryMake(allocator, allocator, shaper.Value());
    REQUIRE(early);
    early.Value()->SetReadoutX(1.0);
    CHECK(early.Value()->ReadoutX().HasValue());
}

// 범례 견본은 Refresh 때 시리즈 모양(색·점선)을 다시 읽는다. 접근성 요약은 보이는 x 범위를 담는다.
TEST(ToolElements_XYChartLegendFollowsSeriesAndSummary) {
    ChartBench bench;
    REQUIRE(bench.Make());
    auto* legend = ElementCast<ChartLegendItem>(bench.chart->LegendItem(0));
    REQUIRE(legend);
    CHECK(!legend->IsDashed());
    bench.chart->Series(0)->dashLength = 4;
    bench.chart->Series(0)->color = {0, 1, 0, 1};
    bench.chart->Refresh();
    REQUIRE(bench.Paint());
    CHECK(legend->IsDashed() && legend->SwatchColor() == LinearColor(0, 1, 0, 1));
    CHECK(ResolvedChartSummary(*bench.chart, bench.allocator)
              .View()
              .Contains("; x 0", StringComparison::CaseSensitive));
}

// 아주 큰 값(눈금 글자가 지수 표기)도 줄이기를 한다. SI 접두어는 시리즈 선택이다.
TEST(ToolElements_XYChartHugeValuesStillReduce) {
    ChartBench bench;
    REQUIRE(bench.Make());
    const ChartPoint huge[] = {{0, 1.0e19}, {1, 3.0e19}, {2, 2.0e19}};
    REQUIRE(bench.chart->SetSeriesPoints(0, huge, 2));
    REQUIRE(bench.Paint());
    CHECK(bench.chart->ReducedPointCount(0) == 3);
    bench.chart->SetReadoutX(1.0);
    CHECK(ResolvedChartSummary(*bench.chart, bench.allocator)
              .View()
              .Contains("3.00e+19", StringComparison::CaseSensitive));
    // SI 접두어를 켜면 판독 값은 G 단위다(3e19 / 1e9).
    bench.chart->Series(0)->siPrefix = true;
    bench.chart->SetReadoutX(1.0);
    CHECK(ResolvedChartSummary(*bench.chart, bench.allocator)
              .View()
              .Contains(" G", StringComparison::CaseSensitive));
}

// 줄인 점이 MaxPaintLinePoints를 넘는 넓은 차트는 선 기록을 끝점을 이어 나눈다(차트가 루트라
// 창 폭 30000을 다 쓴다).
TEST(ToolElements_XYChartSplitsLongPolylines) {
    SystemAllocator allocator;
    auto shaper = SharedPtr<RichTestShaper>::TryMake(allocator, allocator);
    REQUIRE(shaper);
    auto chart = SharedPtr<XYChart>::TryMake(allocator, allocator, shaper.Value());
    REQUIRE(chart && chart.Value()->Initialize({.title = Text::FromValue("Wide"), .fontSize = 8}));
    // 톱니 자료라 화소 열마다 최대·최소·마지막 세 점이 남는다(약 3 × 30000).
    Array<ChartPoint> points(allocator);
    REQUIRE(points.TryResize(300000));
    for (usize i = 0; i < points.Size(); ++i) {
        points[i] = {static_cast<double>(i), (i % 2) == 0 ? 0.0 : 1.0 + static_cast<double>(i % 7)};
    }

    auto series = chart.Value()->AddSeries(Text::FromValue("Saw"), ChartSeriesKind::Line);
    REQUIRE(series && chart.Value()->SetSeriesPoints(series.Value(), points.View(), 1));
    Application app(allocator);
    app.SetRoot(chart.Value());
    auto cache = app.UpdatePaintCache(Geometry::Root({30000, 240}, {}), 1);
    REQUIRE(cache);
    CHECK(chart.Value()->ReducedPointCount(0) > MaxPaintLinePoints);
    usize records = 0;
    for (const PaintBox& box : cache.Value()->List().Boxes()) {
        records += box.kind == PaintBoxKind::Lines && box.pointCount > 2 ? 1 : 0;
    }

    CHECK(records >= 2);
}

// 차트 여백은 활성 "Chart" 항목을 따른다(Docs/Design/UiToolkit 42.7절 UWS4c): 바깥 칸을 바꾸면 그림
// 영역이 따르고, 범례 견본·글자 사이와 항목 사이, 판독 판 안 여백·커서와 사이가 테마 값이다.
TEST(ToolElements_ChartLayoutFollowsTheme) {
    ChartBench bench;
    auto registry = CreateStandardStyleRegistry(bench.allocator);
    REQUIRE(registry);
    StyleSet* core = registry.Value()->FindSet(CoreStyleName).Get();
    REQUIRE(core && core->Find<ChartStyle>(ChartStyleName));
    bench.app.SetStyleRegistry(registry.Value());
    REQUIRE(bench.app.SetAppStyle(CoreStyleName));
    REQUIRE(bench.Make());
    XYChart& chart = *bench.chart;
    auto second = chart.AddSeries(Text::FromValue("Second"), ChartSeriesKind::Line);
    REQUIRE(second);
    REQUIRE(chart.SetSeriesPoints(second.Value(), bench.points.View(), 1));
    REQUIRE(bench.Paint());
    const ChartStyle& look = DefaultChartStyle();
    CHECK(chart.PlotBounds().min == Vec2(look.plotMargin.x, look.plotMargin.y));
    const float legendBefore = chart.LegendItem(0)->GetDesiredSize().x;

    ChartStyle wide = *core->Find<ChartStyle>(ChartStyleName);
    wide.plotMargin = {60, 24, 8, 30};
    wide.legendSpacing += 5;
    wide.legendSwatchGap += 3;
    wide.readoutPadding = {9, 6, 9, 6};
    wide.readoutGap += 4;
    REQUIRE(core->Set<ChartStyle>(ChartStyleName, wide));
    REQUIRE(bench.Paint());
    const Box2<float> plot = chart.PlotBounds();
    CHECK(plot.min == Vec2(60, 24));
    CHECK(plot.max == Vec2(ChartViewport.x - 8, ChartViewport.y - 30));
    // 다시 계산(Rebuild) 산물: x 축 크기가 새 그림 영역 폭이다. y 축 글자 오른쪽 끝은 그림 영역
    // 왼쪽에서 axisLabelGap만큼 떨어진다.
    CHECK(chart.XAxis().Size() == plot.max.x - plot.min.x);
    const TextLabel* yLabel = chart.YTickLabel(0);
    REQUIRE(yLabel);
    const float yLabelRight = yLabel->GetGeometry().render.Apply({}).x -
                              chart.GetGeometry().render.Apply({}).x + yLabel->GetGeometry().size.x;
    CHECK(math::Abs(yLabelRight - (plot.min.x - wide.axisLabelGap)) < 1e-3f);
    // 범례: 견본·글자 사이 +3, 둘째 항목은 오른쪽 끝, 첫째는 그 왼쪽에 항목 사이만큼 떨어진다.
    Element& first = *chart.LegendItem(0);
    Element& last = *chart.LegendItem(1);
    CHECK(first.GetDesiredSize().x == legendBefore + 3);
    const Vec2 origin = chart.GetGeometry().render.Apply({});
    const float lastLeft = last.GetGeometry().render.Apply({}).x - origin.x;
    CHECK(lastLeft + last.GetGeometry().size.x == plot.max.x);
    CHECK(first.GetGeometry().render.Apply({}).x - origin.x + first.GetGeometry().size.x ==
          lastLeft - wide.legendSpacing);
    // 판독 판: 그림 영역 위에서 readoutGap, 글자는 판 안 여백만큼 안쪽이다.
    chart.SetReadoutX(10.0);
    REQUIRE(bench.Paint());
    auto* overlay = ElementCast<ChartOverlay>(chart.ChildAt(chart.ChildCount() - 1));
    REQUIRE(overlay && overlay->Label());
    const Box2<float> panel = overlay->PanelBounds();
    CHECK(panel.min.y == plot.min.y + wide.readoutGap);
    const Vec2 text = overlay->Label()->GetGeometry().render.Apply({}) - origin;
    CHECK(text == panel.min + Vec2(9, 6));
}

} // namespace rocks::ui
