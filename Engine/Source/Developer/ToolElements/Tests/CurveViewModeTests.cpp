#include "CurveViewTestBench.h"

// 곡선 화면의 보기 방식 시험이다(Docs/Design/UiToolkit 53.12.5절 규칙 4): 곡선마다의 변환, 끄는
// 동안 멈춘 값 범위, 칸, 방식을 바꿔도 남는 범위.

namespace rocks::ui {

namespace curve_view_mode_tests_file {

using namespace curve_test_support;

// 셰이핑한 글자를 "|"로 감싸 이어 적는다. 화면에 낸 눈금 글자를 본다.
class LabelRecorder final : public TextShaper {
public:
    explicit LabelRecorder(Allocator& allocator) noexcept : texts(allocator), inner_(allocator) {
    }

    Result<void> ShapeStyled(TextLabel& label, StringView resolved,
                             const FontStyle& style) noexcept override {
        return inner_.ShapeStyled(label, resolved, style);
    }

    Result<void> Shape(TextLabel& label, const Text& text, float size) noexcept override {
        TextPersistentView view;
        if (auto got = text.TryGetPersistentForm(view); !got) {
            return got;
        }

        if (!texts.TryAppend("|") || !texts.TryAppend(view.source) || !texts.TryAppend("|")) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        return inner_.Shape(label, text, size);
    }

    String texts;

private:
    RichTestShaper inner_;
};

TEST(ToolElements_CurveViewNormalizesEachCurve) {
    Bench bench;
    REQUIRE(bench.Make());
    bench.view->SetMode(CurveViewMode::Normalized);
    REQUIRE(bench.Paint());
    CHECK(bench.view->Space().Value() == Interval<double>(-0.1, 1.1));
    CHECK(bench.view->Space().Time() == Interval<double>(0, 10));

    // 한 칸이 200 / 1.2 px다. a는 0–0.5가 0–1이고, 평평한 b는 가운데다.
    const Vec2 top = bench.view->CurveSpaceOf(bench.a).ToPixel(5, 0.5);
    CHECK(Near(static_cast<double>(top.x), 200) && Near(static_cast<double>(top.y), 16.6667, 1e-3));
    const Vec2 flat = bench.view->CurveSpaceOf(bench.b).ToPixel(2, -0.5);
    CHECK(Near(static_cast<double>(flat.y), 100, 1e-3));
    const CurveKeyRef middle = bench.KeyAt(bench.first, 1);
    CHECK(bench.view->HitTest(top) == CurveHit(bench.a, middle.key));

    // 끄는 동안 값 범위는 그대로이고, 놓으면 다시 맞춘다.
    const float step = 200.0f / 12.0f;
    REQUIRE(bench.Send(PointerEventType::Down, top));
    REQUIRE(bench.Send(PointerEventType::Move, top + Vec2(0, step * 2)));
    CHECK(Near(static_cast<double>(bench.curves[0].Keys()[1].value), 0.4));
    CHECK(Near(static_cast<double>(bench.view->CurveSpaceOf(bench.a).ToPixel(5, 0.5).y),
               static_cast<double>(top.y), 1e-3));
    REQUIRE(bench.Send(PointerEventType::Up, top + Vec2(0, step * 2)));
    CHECK(Near(static_cast<double>(bench.curves[0].Keys()[1].value), 0.4));
    CHECK(Near(static_cast<double>(bench.view->CurveSpaceOf(bench.a).ToPixel(5, 0.4).y),
               static_cast<double>(top.y), 1e-3));
    CHECK(bench.log.kept == 1);
}

TEST(ToolElements_CurveViewStacksCurvesInLanes) {
    Bench bench;
    REQUIRE(bench.Make());
    CHECK(bench.view->ComputeDesiredSize(1) == CurveViewDefaultSize);
    bench.view->SetMode(CurveViewMode::Stacked);
    REQUIRE(bench.Paint());
    CHECK(bench.view->ComputeDesiredSize(1).y == CurveLaneHeight * 2 + CurveLaneGap * 3);

    // 칸은 10–95와 105–190이다.
    const Vec2 top = bench.view->CurveSpaceOf(bench.a).ToPixel(5, 0.5);
    CHECK(Near(static_cast<double>(top.y), 10, 1e-3));
    CHECK(Near(static_cast<double>(bench.view->CurveSpaceOf(bench.a).ToPixel(2, 0).y), 95, 1e-3));
    CHECK(Near(static_cast<double>(bench.view->CurveSpaceOf(bench.b).ToPixel(2, -0.5).y), 147.5,
               1e-3));
    REQUIRE(bench.Drag(top, top + Vec2(0, 17)));
    CHECK(Near(static_cast<double>(bench.curves[0].Keys()[1].value), 0.4));

    // 확대와 이동은 시간에만 듣는다.
    REQUIRE(bench.Send(PointerEventType::Wheel, {200, 100}, input::MouseButton::Left, 1));
    CHECK(Near(bench.view->Space().Time().min, 0.5) && Near(bench.view->Space().Time().max, 9.5));
    CHECK(Near(static_cast<double>(bench.view->CurveSpaceOf(bench.a).ToPixel(2, 0).y), 95, 1e-3));
    REQUIRE(bench.Drag({200, 100}, {236, 150}, input::MouseButton::Right));
    CHECK(Near(bench.view->Space().Time().min, -0.31, 1e-4));
    CHECK(Near(static_cast<double>(bench.view->CurveSpaceOf(bench.a).ToPixel(2, 0).y), 95, 1e-3));

    // 곡선을 떼면 칸을 다시 나눈다: 남은 하나가 10–190이다.
    bench.view->RemoveCurve(bench.a);
    REQUIRE(bench.Paint());
    CHECK(
        Near(static_cast<double>(bench.view->CurveSpaceOf(bench.b).ToPixel(2, -0.5).y), 100, 1e-3));
}

TEST(ToolElements_CurveViewValueLabelsStayShortAndWhole) {
    SystemAllocator allocator;
    Application app(allocator);
    EditLog log;
    TangentCurve curve(allocator);
    LoggedSource source(allocator, curve, log);
    REQUIRE(Bench::AddKey(source, 2, 0) && Bench::AddKey(source, 5, 1.0034051));
    auto shaper = SharedPtr<LabelRecorder>::TryMake(allocator, allocator);
    REQUIRE(shaper);
    auto view = SharedPtr<CurveView>::TryMake(allocator, allocator, shaper.Value());
    REQUIRE(view && view.Value()->Initialize({.fontSize = 8, .listener = &log}));
    REQUIRE(view.Value()->AddCurve(source) && view.Value()->SetView({0, 10}, {-1, 1}));
    app.SetRoot(view.Value());

    // 값 1의 선은 맨 위(y 0)라 글자가 들어갈 자리가 없다. 0.5의 선은 y 50이다.
    REQUIRE(app.UpdatePaintCache(Geometry::Root(CurveViewport, {}), 1));
    CHECK(shaper.Value()->texts.View().Contains("|0.500|"));
    CHECK(!shaper.Value()->texts.View().Contains("|1.00|"));

    // 칸의 값 범위는 범위에 맞는 자릿수까지만 낸다.
    shaper.Value()->texts.Clear();
    view.Value()->SetMode(CurveViewMode::Stacked);
    REQUIRE(app.UpdatePaintCache(Geometry::Root(CurveViewport, {}), 1));
    CHECK(shaper.Value()->texts.View().Contains("|1.00|"));
    CHECK(!shaper.Value()->texts.View().Contains("1.0034"));
}

TEST(ToolElements_CurveViewModeKeepsTheAbsoluteRange) {
    Bench bench;
    REQUIRE(bench.Make());
    bench.view->SetMode(CurveViewMode::Normalized);
    REQUIRE(bench.view->SetView({1, 9}, {0, 1}));
    bench.view->SetMode(CurveViewMode::Absolute);
    CHECK(bench.view->Space().Time() == Interval<double>(1, 9));
    CHECK(bench.view->Space().Value() == Interval<double>(-1, 1));

    // 고른 키에 맞출 때도 곡선마다의 0–1로 잰다: a의 (2, 0)–(5, 0.5)는 0–1이고 여백이 1/4이다.
    bench.view->SetMode(CurveViewMode::Normalized);
    REQUIRE(bench.view->Select(bench.KeyAt(bench.first, 0), SelectMode::Replace));
    REQUIRE(bench.view->Select(bench.KeyAt(bench.first, 1), SelectMode::Add));
    bench.view->FitSelection();
    CHECK(Near(bench.view->Space().Value().min, -0.25) &&
          Near(bench.view->Space().Value().max, 1.25));
    CHECK(Near(bench.view->Space().Time().min, 1.25) && Near(bench.view->Space().Time().max, 5.75));

    // 다른 방식에서 전체에 맞춰도 Absolute로 돌아가면 전체가 보인다.
    bench.view->SetMode(CurveViewMode::Stacked);
    bench.view->FitAll();
    CHECK(Near(bench.view->Space().Time().min, 0.5) && Near(bench.view->Space().Time().max, 9.5));
    bench.view->SetMode(CurveViewMode::Absolute);
    CHECK(Near(bench.view->Space().Value().min, -0.75) &&
          Near(bench.view->Space().Value().max, 0.75));

    // 끄는 동안 방식을 바꾸면 그 끌기는 취소된다.
    REQUIRE(bench.Paint());
    const Vec2 key = bench.view->CurveSpaceOf(bench.a).ToPixel(5, 0.5);
    REQUIRE(bench.Send(PointerEventType::Down, key));
    REQUIRE(bench.Send(PointerEventType::Move, key + Vec2(0, 30)));
    bench.view->SetMode(CurveViewMode::Normalized);
    CHECK(bench.log.dropped == 1 && Near(bench.curves[0].Keys()[1].value, 0.5));
    REQUIRE(bench.Send(PointerEventType::Up, key));
}

} // namespace curve_view_mode_tests_file

} // namespace rocks::ui
