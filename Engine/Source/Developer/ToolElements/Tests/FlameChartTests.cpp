#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <UiCore/StyleRegistry.h>
#include <UiCore/StyleSet.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Text/TextLabel.h>
#include <ToolElements/Charts/FlameChart.h>
#include <UiFramework/Layout/Overlay.h>
#include <ToolElements/Private/Charts/FlameHighlight.h>

#include <Localization/CodeTextId.h>
#include <UiFramework/Tests/RichTextTestSupport.h>
#include <UiFramework/Tests/TextContextTestSupport.h>

// flame chart 시험이다(Docs/Design/UiToolkit 30.6절 UW4h4): UE AddEvent 규칙(최소 1 px·같은 화소
// 1 px 건너뜀·±2 px 자름·≤ 2 px 같은 색 병합·테두리 × 1.25·글자 > 8 px), 이진 탐색(보이는 구간만),
// hover 맞힘(1 px 구간 포함)·툴팁, 누름 고름·두 번 누름 맞춤·Ctrl+두 번 누름 범위, 눈금자 끌기
// 범위, 키보드(이웃 고름·Enter·F·Ctrl+C), 휠 확대, 행 모드, 세로 스크롤, 자료 검사.

namespace rocks::ui {

namespace {

constexpr Vec2 FlameViewport{600, 260};
// 시험대 차트의 글꼴 크기다.
constexpr float FlameBenchFontSize = 8;
constexpr uint32 DarkRed = 0xFF200000u;
constexpr uint32 LightGray = 0xFFF0F0F0u;
constexpr uint32 Green = 0xFF00C000u;
// 언어 전환 시험의 제목·트랙 이름이다.
constexpr TextLiteral FlameTestTitle = Loc("Tests.FlameChart.Title", "Frames");
constexpr TextLiteral FlameTestGame = Loc("Tests.FlameChart.Game", "Game");
constexpr TextLiteral FlameTestRender = Loc("Tests.FlameChart.Render", "Render");

// 화면 판독기 글자를 그 요소가 붙은 창의 언어로 푼 것이다(트리 밖이면 원문 문맥).
String ResolvedFlameSummary(const Element& element, Allocator& allocator) noexcept {
    String shown(allocator);
    if (!element.GetAccessibleText(shown)) {
        shown.Clear();
    }

    return shown;
}

// 복사 결과를 담는 가짜 클립보드다(함수 포인터라 캡처가 없다).
char FlameClipboard[64];
usize FlameClipboardSize = 0;

Result<void> WriteFlameClipboard(StringView text) noexcept {
    FlameClipboardSize =
        text.ByteCount() < sizeof(FlameClipboard) ? text.ByteCount() : sizeof(FlameClipboard);
    for (usize i = 0; i < FlameClipboardSize; ++i) {
        FlameClipboard[i] = text.Data()[i];
    }

    return Result<void>::Success();
}

struct FlameBench {
    SystemAllocator allocator;
    Application app{allocator};
    SharedPtr<FlameChart> chart;
    // 차트의 셰이퍼다(글꼴 언어 변경 시험이 세대를 올린다).
    SharedPtr<RichTestShaper> fonts;
    // 깊이 0: F(화면 밖 왼쪽) A(빈 구간) B(A 화소 직후 1 px) C(넓음) D·E(이어진 1 px 같은 색)
    // G(오른쪽 끝 넘음). 깊이 1: H(C 아래).
    FlameEvent depth0[7] = {{-100, -50, Green, 0},   {10, 10, Green, 0}, {10.4, 11, Green, 0},
                            {20, 30, DarkRed, 0},    {40, 41, Green, 0}, {41, 42, Green, 0},
                            {590, 700, LightGray, 0}};
    FlameEvent depth1[1] = {{22, 28, Green, 0}};
    Span<const FlameEvent> depths[2] = {Span<const FlameEvent>(depth0),
                                        Span<const FlameEvent>(depth1)};

    bool Make(FlameLayout layout = FlameLayout::Normal) noexcept {
        auto shaper = SharedPtr<RichTestShaper>::TryMake(allocator, allocator);
        auto host = SharedPtr<Overlay>::TryMake(allocator, allocator);
        auto made = shaper ? SharedPtr<FlameChart>::TryMake(allocator, allocator, shaper.Value(),
                                                            Platform{nullptr, WriteFlameClipboard})
                           : Result<SharedPtr<FlameChart>>::Failure(shaper.Error());
        fonts = shaper ? shaper.Value() : SharedPtr<RichTestShaper>{};
        const StringView names[] = {"Sim"};
        if (!host || !made ||
            !made.Value()->Initialize({.title = Text::FromValue("Frame"),
                                       .fontSize = FlameBenchFontSize,
                                       .layout = layout}) ||
            !made.Value()->SetNames(names) || !host.Value()->TryAddChild(made.Value())) {
            return false;
        }

        chart = made.Value();
        auto track = chart->AddTrack(Text::FromValue("Game"));
        if (!track || !chart->SetTrack(track.Value(), depths, 1)) {
            return false;
        }

        app.SetRoot(host.Value());
        if (!Paint()) {
            return false;
        }

        // 1 px = 1초, 시작 0으로 둔다.
        if (!chart->TimeAxis().SetView(0, 1)) {
            return false;
        }

        chart->Refresh();
        return Paint();
    }

    bool Paint() noexcept {
        return static_cast<bool>(app.UpdatePaintCache(Geometry::Root(FlameViewport, {}), 1));
    }

    // 트랙·깊이 행 가운데의 창 좌표다(x는 그림 영역 로컬 px).
    Vec2 At(float x, usize depth) const noexcept {
        const float y = chart->RowTop(0, depth) + chart->RowHeight() * 0.5f;
        return chart->GetGeometry().render.Apply({x, y});
    }

    bool Pointer(PointerEventType type, Vec2 at, uint8 clicks = 1, float wheel = 0) noexcept {
        PointerEvent event{type, at};
        event.clickCount = clicks;
        event.wheel = wheel;
        return static_cast<bool>(app.RoutePointer(event));
    }

    bool Key(input::Key key, bool down = true) noexcept {
        return static_cast<bool>(app.RouteKey(0, down ? input::InputEvent::KeyDown(key)
                                                      : input::InputEvent::KeyUp(key)));
    }
};

} // namespace

// UE AddEvent 규칙: 빈 구간 1 px, 같은 화소 직후 1 px 건너뜀, > 2 px는 테두리(× 1.25)·안쪽, ≤ 2 px
// 같은 색은 병합, 오른쪽은 W + 2로 자름, 화면 밖 왼쪽은 이진 탐색으로 보지 않는다.
TEST(ToolElements_FlameChartFollowsUeDrawRules) {
    FlameBench bench;
    REQUIRE(bench.Make());
    const auto boxes = bench.chart->DrawnBoxes();
    // 깊이 0 상자 여섯 다음 깊이 1(H, 6 px)의 테두리·안쪽 둘이다.
    REQUIRE(boxes.Size() == 8);
    CHECK(boxes[0].kind == FlameBoxKind::Merged && boxes[0].x == 10 && boxes[0].width == 1);
    CHECK(boxes[1].kind == FlameBoxKind::Border && boxes[1].x == 20 && boxes[1].width == 10);
    CHECK(boxes[2].kind == FlameBoxKind::Inside && boxes[2].x == 21 && boxes[2].width == 8);
    CHECK(math::Abs(boxes[1].color.r - boxes[2].color.r * FlameBorderBrightness) < 1e-6f);
    CHECK(boxes[3].kind == FlameBoxKind::Merged && boxes[3].x == 40 && boxes[3].width == 2);
    CHECK(boxes[4].kind == FlameBoxKind::Border && boxes[4].x == 590 && boxes[4].width == 12);
    CHECK(bench.chart->VisitedEventCount() == 7);
    // 폭 > 8 px 구간(C·G)에 글자다.
    CHECK(bench.chart->DrawnTextCount() == 2);
    // 깊이 1(H, 6 px)은 글자 없이 테두리·안쪽이다.
    CHECK(boxes[6].depth == 1 && boxes[6].kind == FlameBoxKind::Border);
    CHECK(bench.chart->EventCount() == 8);
}

// 상자 글자는 묶지 않은 값 레이블이지만 글꼴 언어가 바뀌면(셰이퍼 세대) 같은 이름도 새 글리프로
// 다시 셰이핑한다(Docs/Design/Localization 9.3절 LZ3f4 — 넓어진 글자라 상자 C에 들어가는 글자 수가
// 줄어도 글자는 남는다). 잘린 글자는 다시 지을 때마다 전체 이름부터 다시 재므로 셰이핑 횟수는
// 보지 않는다.
TEST(ToolElements_FlameChartTextFollowsTheFontLanguage) {
    FlameBench bench;
    REQUIRE(bench.Make());
    constexpr float size = FlameBenchFontSize;
    REQUIRE(bench.chart->DrawnTextCount() == 2);
    for (usize i = 0; i < bench.chart->DrawnTextCount(); ++i) {
        const TextLabel* text = bench.chart->DrawnText(i);
        REQUIRE(text && !text->ShapedClusters().IsEmpty());
        CHECK(text->ShapedClusters()[0].advance == size * DefaultTestAdvanceScale);
    }

    SwitchTestFontLanguage(bench.app, *bench.fonts);
    REQUIRE(bench.Paint());
    REQUIRE(bench.chart->DrawnTextCount() == 2);
    for (usize i = 0; i < bench.chart->DrawnTextCount(); ++i) {
        const TextLabel* text = bench.chart->DrawnText(i);
        REQUIRE(text && !text->ShapedClusters().IsEmpty());
        CHECK(text->ShapedClusters()[0].advance == size * SwitchedTestAdvanceScale);
    }
}

// 맞힘: 1 px로 그린 빈 구간도 그 화소에서 맞고, 다른 깊이는 그 행이다. hover는 툴팁을 바꾼다.
TEST(ToolElements_FlameChartHitTestAndToolTip) {
    FlameBench bench;
    REQUIRE(bench.Make());
    const Optional<FlameSelection> empty = bench.chart->HitTest(bench.At(10.5f, 0));
    REQUIRE(empty);
    CHECK(empty->index == 1 && empty->depth == 0);
    const Optional<FlameSelection> lower = bench.chart->HitTest(bench.At(25, 1));
    REQUIRE(lower);
    CHECK(lower->depth == 1 && lower->index == 0);
    CHECK(!bench.chart->HitTest(bench.At(100, 0)));
    const uint64 revision = bench.chart->ToolTipRevision();
    REQUIRE(bench.Pointer(PointerEventType::Move, bench.At(25, 0)));
    CHECK(bench.chart->ToolTipRevision() != revision);
    CHECK(static_cast<bool>(bench.chart->MakeToolTip()));
}

// 누름 고름(콜백), 두 번 누름 맞춤, Ctrl+두 번 누름 범위, 눈금자 끌기 범위.
TEST(ToolElements_FlameChartSelectionAndRanges) {
    FlameBench bench;
    REQUIRE(bench.Make());
    usize selections = 0;
    bench.chart->SetOnSelected(FlameChart::SelectedHandler::CreateLambda(
        [&](const FlameSelection&) noexcept { ++selections; }));
    double rangeStart = -1;
    double rangeEnd = -1;
    bench.chart->SetOnRangeSelected(
        FlameChart::RangeHandler::CreateLambda([&](double start, double end) noexcept {
            rangeStart = start;
            rangeEnd = end;
        }));
    REQUIRE(bench.Pointer(PointerEventType::Down, bench.At(25, 0)));
    REQUIRE(bench.Pointer(PointerEventType::Up, bench.At(25, 0)));
    REQUIRE(bench.chart->Selected());
    CHECK(bench.chart->Selected()->index == 3 && selections == 1);

    REQUIRE(bench.Pointer(PointerEventType::Down, bench.At(25, 0), 2));
    REQUIRE(bench.Pointer(PointerEventType::Up, bench.At(25, 0)));
    REQUIRE(bench.Paint());
    CHECK(bench.chart->TimeAxis().Start() < 20 && bench.chart->TimeAxis().End() > 30);
    CHECK(bench.chart->TimeAxis().Scale() > 10);

    REQUIRE(bench.chart->TimeAxis().SetView(0, 1));
    bench.chart->Refresh();
    REQUIRE(bench.Paint());
    REQUIRE(bench.Key(input::Key::LeftControl));
    REQUIRE(bench.Pointer(PointerEventType::Down, bench.At(25, 0), 2));
    REQUIRE(bench.Pointer(PointerEventType::Up, bench.At(25, 0)));
    REQUIRE(bench.Key(input::Key::LeftControl, false));
    CHECK(rangeStart == 20 && rangeEnd == 30);

    // 눈금자 위 끌기는 시간 범위를 고른다.
    const Vec2 ruler = bench.chart->GetGeometry().render.Apply({100, 4});
    REQUIRE(bench.Pointer(PointerEventType::Down, ruler));
    REQUIRE(bench.Pointer(PointerEventType::Move, ruler + Vec2{50, 0}));
    REQUIRE(bench.Pointer(PointerEventType::Up, ruler + Vec2{50, 0}));
    CHECK(rangeStart == 100 && rangeEnd == 150);
}

// 키보드: →는 같은 깊이 다음 구간, ↓는 아래 깊이에서 가운데를 품는 구간, Enter는 그 범위, F는 맞춤,
// Ctrl+C는 이름·길이 복사.
TEST(ToolElements_FlameChartKeyboard) {
    FlameBench bench;
    REQUIRE(bench.Make());
    REQUIRE(bench.chart->SetSelected(FlameSelection{0, 0, 3}));
    REQUIRE(bench.app.SetFocus(0, *bench.chart));
    REQUIRE(bench.Key(input::Key::Right));
    CHECK(bench.chart->Selected()->index == 4);
    REQUIRE(bench.Key(input::Key::Left));
    REQUIRE(bench.Key(input::Key::Down));
    CHECK(bench.chart->Selected()->depth == 1 && bench.chart->Selected()->index == 0);
    REQUIRE(bench.Key(input::Key::Enter));
    double start = 0;
    double end = 0;
    REQUIRE(bench.chart->SelectedRange(start, end));
    CHECK(start == 22 && end == 28);
    REQUIRE(bench.Key(input::Key::F));
    CHECK(bench.chart->TimeAxis().Start() < 22 && bench.chart->TimeAxis().Start() > 21);
    REQUIRE(bench.Key(input::Key::LeftControl));
    REQUIRE(bench.Key(input::Key::C));
    REQUIRE(bench.Key(input::Key::LeftControl, false));
    CHECK(StringView(FlameClipboard, FlameClipboardSize)
              .StartsWith("Sim (", StringComparison::CaseSensitive));
}

// 휠 확대는 커서 시각을 고정한다. Compact 행은 낮고 글자가 없다. 깊이가 많으면 Shift+휠로 세로
// 스크롤한다(한도 안).
TEST(ToolElements_FlameChartZoomLayoutScroll) {
    FlameBench bench;
    REQUIRE(bench.Make());
    const double under = bench.chart->TimeAxis().FromPixel(200);
    REQUIRE(bench.Pointer(PointerEventType::Wheel, bench.At(200, 0), 1, 1));
    CHECK(math::Abs(bench.chart->TimeAxis().FromPixel(200) - under) < 1e-9);

    FlameBench compact;
    REQUIRE(compact.Make(FlameLayout::Compact));
    CHECK(compact.chart->RowHeight() == FlameCompactRowHeight);
    CHECK(compact.chart->DrawnTextCount() == 0);

    FlameEvent deep[40][1];
    Span<const FlameEvent> spans[40];
    for (usize i = 0; i < 40; ++i) {
        deep[i][0] = {0, 10, Green, 0};
        spans[i] = Span<const FlameEvent>(deep[i]);
    }

    REQUIRE(bench.chart->SetTrack(0, spans, 2));
    REQUIRE(bench.Paint());
    const float top = bench.chart->RowTop(0, 0);
    REQUIRE(bench.Key(input::Key::LeftShift));
    REQUIRE(bench.Pointer(PointerEventType::Wheel, bench.At(100, 0), 1, -1));
    REQUIRE(bench.Key(input::Key::LeftShift, false));
    REQUIRE(bench.Paint());
    CHECK(bench.chart->RowTop(0, 0) < top);
}

// 자료 검사: 시작이 줄어들거나 끝이 시작보다 앞이면 거부하고 앞 자료를 둔다.
TEST(ToolElements_FlameChartValidates) {
    FlameBench bench;
    REQUIRE(bench.Make());
    const FlameEvent unsorted[] = {{5, 6, Green, 0}, {1, 2, Green, 0}};
    const Span<const FlameEvent> bad[] = {Span<const FlameEvent>(unsorted)};
    CHECK(bench.chart->SetTrack(0, bad, 3).Error() == ErrorCode::InvalidArgument);
    const FlameEvent reversed[] = {{5, 4, Green, 0}};
    const Span<const FlameEvent> worse[] = {Span<const FlameEvent>(reversed)};
    CHECK(bench.chart->SetTrack(0, worse, 4).Error() == ErrorCode::InvalidArgument);
    CHECK(bench.chart->EventCount() == 8);
    CHECK(ResolvedFlameSummary(*bench.chart, bench.allocator)
              .View()
              .Contains("1 track, 8 events", StringComparison::CaseSensitive));
    // 고른 구간은 요약 뒤에 이름이 붙는다.
    REQUIRE(bench.chart->SetSelected(FlameSelection{0, 0, 3}));
    CHECK(ResolvedFlameSummary(*bench.chart, bench.allocator)
              .View()
              .Contains("8 events; selected Sim", StringComparison::CaseSensitive));
}

// UE SelectUp·DownTimingEvent: ↓는 겹치는 자식 중 가장 긴 구간, ↑는 겹치는 첫 구간, 겹치는 구간이
// 없으면 그대로다. 고름이 없으면 화살표를 처리하지 않는다(초점 이동에 넘긴다).
TEST(ToolElements_FlameChartUpDownFollowUe) {
    FlameBench bench;
    FlameEvent parents[2] = {{0, 10, Green, 0}, {12, 13, Green, 0}};
    FlameEvent children[3] = {{0, 2, Green, 0}, {3, 9, Green, 0}, {9.5, 10, Green, 0}};
    bench.depths[0] = Span<const FlameEvent>(parents);
    bench.depths[1] = Span<const FlameEvent>(children);
    REQUIRE(bench.Make());
    REQUIRE(bench.app.SetFocus(0, *bench.chart));
    const input::InputEvent right = input::InputEvent::KeyDown(input::Key::Right);
    CHECK(!bench.chart->OnKeyEvent(KeyEvent{.input = right}).IsHandled());
    REQUIRE(bench.chart->SetSelected(FlameSelection{0, 0, 0}));
    REQUIRE(bench.Key(input::Key::Down));
    CHECK(bench.chart->Selected()->depth == 1 && bench.chart->Selected()->index == 1);
    REQUIRE(bench.chart->SetSelected(FlameSelection{0, 1, 2}));
    REQUIRE(bench.Key(input::Key::Up));
    CHECK(bench.chart->Selected()->depth == 0 && bench.chart->Selected()->index == 0);
    // [12, 13] 아래에는 겹치는 자식이 없다 — 가까운 구간으로 건너뛰지 않는다.
    REQUIRE(bench.chart->SetSelected(FlameSelection{0, 0, 1}));
    REQUIRE(bench.Key(input::Key::Down));
    CHECK(bench.chart->Selected()->depth == 0 && bench.chart->Selected()->index == 1);
}

// 고름·범위는 오버레이(FlameHighlight)만 다시 그린다. 자료를 바꾸면 옛 hover 툴팁을 지운다.
TEST(ToolElements_FlameChartHighlightOverlayAndHoverReset) {
    FlameBench bench;
    REQUIRE(bench.Make());
    auto* highlight =
        ElementCast<FlameHighlight>(bench.chart->ChildAt(bench.chart->ChildCount() - 1));
    REQUIRE(highlight);
    REQUIRE(bench.chart->SetSelected(FlameSelection{0, 0, 3}));
    auto cache = bench.app.UpdatePaintCache(Geometry::Root(FlameViewport, {}), 1);
    REQUIRE(cache);
    CHECK(cache.Value()->LastUpdate().paintCalls <= 2);
    REQUIRE(highlight->Outline().HasValue());
    CHECK(math::Abs(highlight->Outline()->min.x - 20) < 1e-3f);
    REQUIRE(bench.Pointer(PointerEventType::Move, bench.At(25, 0)));
    const uint64 revision = bench.chart->ToolTipRevision();
    REQUIRE(bench.chart->SetTrack(0, bench.depths, 2));
    CHECK(bench.chart->ToolTipRevision() != revision);
    CHECK(!bench.chart->Selected().HasValue() && !highlight->Outline().HasValue());
}

// 병합 상자: 맞춤 상태에서 같은 색 1 px 구간(D·E)은 Merged 상자로 그린다.
TEST(ToolElements_FlameChartMergedBoxKind) {
    FlameBench bench;
    REQUIRE(bench.Make());
    usize merged = 0;
    for (const FlameDrawBox& drawn : bench.chart->DrawnBoxes()) {
        merged += drawn.kind == FlameBoxKind::Merged ? 1 : 0;
    }

    CHECK(merged >= 1);
}

// 불꽃 글자 들여쓰기는 활성 "Chart" 항목을 따른다(Docs/Design/UiToolkit 42.7절 UWS4c).
TEST(ToolElements_FlameChartTextIndentFollowsTheme) {
    FlameBench bench;
    auto registry = CreateStandardStyleRegistry(bench.allocator);
    REQUIRE(registry);
    StyleSet* core = registry.Value()->FindSet(CoreStyleName).Get();
    REQUIRE(core && core->Find<ChartStyle>(ChartStyleName));
    bench.app.SetStyleRegistry(registry.Value());
    REQUIRE(bench.app.SetAppStyle(CoreStyleName));
    REQUIRE(bench.Make());
    const auto indent = [&bench]() noexcept {
        return bench.chart->Title()->GetGeometry().render.Apply({}).x -
               bench.chart->GetGeometry().render.Apply({}).x;
    };
    CHECK(indent() == DefaultChartStyle().flameTextIndent);
    // 첫 상자 글자(C — 상자 왼쪽 20, 폭 10, 글자 폭 4)는 다시 계산된 들여쓰기를 쓴다. 기본 들여쓰기
    // 2면 글자 둘("Si"), 4면 하나("S")가 들어간다(폭 − 들여쓰기로 자른다).
    REQUIRE(DefaultChartStyle().flameTextIndent == 2.0f);
    REQUIRE(bench.chart->DrawnTextCount() > 0);
    CHECK(bench.chart->DrawnTextX(0) == 20 + DefaultChartStyle().flameTextIndent);
    CHECK(bench.chart->DrawnTextClusterCount(0) == 2);
    ChartStyle wide = *core->Find<ChartStyle>(ChartStyleName);
    wide.flameTextIndent = 4;
    REQUIRE(core->Set<ChartStyle>(ChartStyleName, wide));
    REQUIRE(bench.Paint());
    CHECK(indent() == 4.0f);
    REQUIRE(bench.chart->DrawnTextCount() > 0);
    CHECK(bench.chart->DrawnTextX(0) == 24.0f);
    CHECK(bench.chart->DrawnTextClusterCount(0) == 1);
}

// 제목·트랙 이름(트리 밖 레이블)이 붙은 창의 언어를 따르고, 붙은 뒤 더한 트랙도 바로 그 언어다.
// 접근성 요약은 트랙·구간 수 plural이다. 빈 트랙 이름은 InvalidArgument다(Docs/Design/
// Localization 9.2d절 LZ2d4).
TEST(ToolElements_FlameChartNamesFollowTheHostLanguage) {
    // 공급자는 Application보다 오래 산다(먼저 선언).
    SystemAllocator providerAllocator;
    SwitchingTextContextProvider provider(providerAllocator);
    SystemAllocator allocator;
    auto shaper = SharedPtr<RichTestShaper>::TryMake(allocator, allocator);
    REQUIRE(shaper);
    auto chart = SharedPtr<FlameChart>::TryMake(allocator, allocator, shaper.Value(),
                                                Platform{nullptr, WriteFlameClipboard});
    REQUIRE(chart && chart.Value()->Initialize({.title = FlameTestTitle, .fontSize = 8}));
    REQUIRE(chart.Value()->AddTrack(FlameTestGame));
    CHECK(chart.Value()->AddTrack(Text::FromValue("")).Error() == ErrorCode::InvalidArgument);
    Application app(allocator);
    app.SetTextContextProvider(&provider);
    app.SetRoot(chart.Value());
    REQUIRE(app.UpdatePaintCache(Geometry::Root(FlameViewport, {}), 1));
    CHECK(chart.Value()->Title()->GetText() == "Frames");
    CHECK(chart.Value()->TrackLabel(0)->GetText() == "Game");
    CHECK(ResolvedFlameSummary(*chart.Value(), allocator).View() == "Frames: 1 track, 0 events");
    const CatalogEntry entries[] = {{CodeKeyTextId(FlameTestTitle.Key()),
                                     CodeTextSourceRevision(FlameTestTitle.Source()), "Bilder"},
                                    {CodeKeyTextId(FlameTestGame.Key()),
                                     CodeTextSourceRevision(FlameTestGame.Source()), "Spiel"},
                                    {CodeKeyTextId(FlameTestRender.Key()),
                                     CodeTextSourceRevision(FlameTestRender.Source()),
                                     "Darstellung"}};
    provider.Set(MakeTestTextContext("de", Span<const CatalogEntry>(entries)));
    app.BeginFrame(FrameTime{});
    REQUIRE(app.UpdatePaintCache(Geometry::Root(FlameViewport, {}), 1));
    CHECK(chart.Value()->Title()->GetText() == "Bilder");
    CHECK(chart.Value()->TrackLabel(0)->GetText() == "Spiel");
    // 붙은 차트에 더한 트랙은 더할 때 그 창의 문맥으로 푼다(그리기 전에 다시 풀 필요 없음).
    REQUIRE(chart.Value()->AddTrack(FlameTestRender));
    CHECK(chart.Value()->TrackLabel(1)->GetText() == "Darstellung");
    REQUIRE(app.UpdatePaintCache(Geometry::Root(FlameViewport, {}), 1));
    CHECK(ResolvedFlameSummary(*chart.Value(), allocator).View() == "Bilder: 2 tracks, 0 events");
    app.Shutdown();
    // 제목 없는 차트(트리 밖 — 원문 문맥)의 요약은 제목 뺀 서식이다.
    auto untitled = SharedPtr<FlameChart>::TryMake(allocator, allocator, shaper.Value(),
                                                   Platform{nullptr, WriteFlameClipboard});
    REQUIRE(untitled && untitled.Value()->Initialize({.fontSize = 8}));
    REQUIRE(untitled.Value()->AddTrack(FlameTestGame));
    CHECK(ResolvedFlameSummary(*untitled.Value(), allocator).View() == "1 track, 0 events");
}

} // namespace rocks::ui
