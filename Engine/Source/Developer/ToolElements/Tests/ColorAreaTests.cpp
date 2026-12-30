#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <UiCore/PaintList.h>
#include <UiFramework/Application/Application.h>
#include <ToolElements/Colors/ColorSpectrum.h>
#include <ToolElements/Colors/ColorSquare.h>
#include <ToolElements/Colors/ColorWheel.h>
#include <UiFramework/Colors/ColorPickerMath.h>

// 색 영역 시험이다(Docs/Design/UiToolkit 25.4절 — UE SColorWheel·SColorSpectrum, 사각형은 Rocks
// 추가): 누름 매핑, 원 밖 누름 무시, 상대 끌기 배율·Ctrl·자르기, 커서 잠금과 놓을 때 선택자 자리,
// 키 단계, 스펙트럼 선택자 규칙, 사각형·색상 막대.

namespace rocks::ui {

namespace {

// 잠금·풀기 자리를 적는 커서 서비스다(23.5절).
class AreaCursorProbe final : public CursorService {
public:
    Result<void> LockPointer(Vec2 at) noexcept override {
        ++locks;
        lockedAt = at;
        return Result<void>::Success();
    }

    void UnlockPointer(Vec2 releaseAt) noexcept override {
        ++unlocks;
        releasedAt = releaseAt;
    }

    int locks = 0;
    int unlocks = 0;
    Vec2 lockedAt{};
    Vec2 releasedAt{};
};

// 기록한 상자를 순서대로 덮어 그린 point의 색이다(불투명한 세로 그라데이션만 — 색 영역의 바탕).
// 반투명 상자가 덮으면 비어 있다.
Optional<LinearColor> PaintedColor(Span<const PaintBox> boxes, Vec2 point) noexcept {
    Optional<LinearColor> color;
    for (const PaintBox& box : boxes) {
        const Vec2 min{box.geometry.render.tx, box.geometry.render.ty};
        const Vec2 local = point - min;
        if (box.gradientAxis != GradientAxis::Vertical || local.x < 0 || local.y < 0 ||
            local.x >= box.geometry.size.x || local.y >= box.geometry.size.y) {
            continue;
        }

        if (box.color.a != 1.0f || box.endColor.a != 1.0f) {
            return {};
        }

        color = LinearColor::Lerp(box.color, box.endColor, local.y / box.geometry.size.y);
    }

    return color;
}

template <typename Area>
struct AreaBench {
    explicit AreaBench(Allocator& allocator) noexcept : app(allocator) {
    }

    Result<void> Build(Allocator& allocator) noexcept {
        auto made = SharedPtr<Area>::TryMake(allocator, allocator);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        area = made.Value();
        area->SetOnValueChanged(
            Delegate<void(LinearColor)>::CreateLambda([this](LinearColor hsv) noexcept {
                ++changes;
                last = hsv;
            }));
        area->SetOnDragBegin(Delegate<void()>::CreateLambda([this]() noexcept { ++begins; }));
        area->SetOnDragEnd(Delegate<void()>::CreateLambda([this]() noexcept { ++ends; }));
        auto cursor = SharedPtr<AreaCursorProbe>::TryMake(allocator);
        if (!cursor) {
            return Result<void>::Failure(cursor.Error());
        }

        probe = cursor.Value();
        auto set = app.SetCursorService(probe);
        if (!set) {
            return set;
        }

        app.SetRoot(area);
        return app.PrepareLayout(Geometry::Root(area->ComputeDesiredSize(1), {}), 1);
    }

    Result<bool> Pointer(PointerEventType type, Vec2 at) noexcept {
        return app.RoutePointer({.type = type, .position = at});
    }

    Result<bool> Key(input::Key key) noexcept {
        return app.RouteKey(0, input::InputEvent::KeyDown(key));
    }

    Application app;
    SharedPtr<Area> area;
    SharedPtr<AreaCursorProbe> probe;
    int changes = 0;
    int begins = 0;
    int ends = 0;
    LinearColor last{};
};

bool AreaNear(float a, float b, float tolerance = 1e-3f) noexcept {
    return math::Abs(a - b) <= tolerance;
}

} // namespace

TEST(ToolElements_ColorWheelMapsPressesToHueAndSaturation) {
    SystemAllocator allocator;
    AreaBench<ColorWheel> bench(allocator);
    REQUIRE(bench.Build(allocator));
    REQUIRE(bench.area->SetSelectedColor({0, 0.5f, 0.5f, 0.25f}));
    // 가운데는 S = 0, V·A는 그대로다.
    REQUIRE(bench.Pointer(PointerEventType::Down, {100, 100}));
    CHECK(bench.begins == 1 && AreaNear(bench.last.g, 0) && bench.last.b == 0.5f &&
          bench.last.a == 0.25f);
    // 커서는 잠그지 않는다(25.4절 개정 2).
    CHECK(bench.probe->locks == 0);
    (void)bench.Pointer(PointerEventType::Up, {100, 100});
    CHECK(bench.ends == 1 && bench.probe->unlocks == 0);
    // 오른쪽 끝은 H = 0·S = 1, 아래(화면 y 아래)는 H = 90이다.
    REQUIRE(bench.Pointer(PointerEventType::Down, {199, 100}));
    CHECK(AreaNear(bench.last.r, 0) && AreaNear(bench.last.g, 0.99f, 0.01f));
    (void)bench.Pointer(PointerEventType::Up, {199, 100});
    REQUIRE(bench.Pointer(PointerEventType::Down, {100, 150}));
    CHECK(AreaNear(bench.last.r, 90) && AreaNear(bench.last.g, 0.5f, 0.01f));
    (void)bench.Pointer(PointerEventType::Up, {100, 150});
    // 원 밖(구석) 누름은 처리하지 않는다.
    const int begins = bench.begins;
    REQUIRE(bench.Pointer(PointerEventType::Down, {2, 2}));
    CHECK(bench.begins == begins && !bench.area->IsDragging());
    bench.app.Shutdown();
}

TEST(ToolElements_ColorWheelFollowsTheCursorAndCtrlFineTunes) {
    SystemAllocator allocator;
    AreaBench<ColorWheel> bench(allocator);
    REQUIRE(bench.Build(allocator));
    REQUIRE(bench.Pointer(PointerEventType::Down, {100, 100}));
    // 선택 점이 커서를 따라간다: 반지름 100에서 오른쪽 50 = S 0.5(H 0).
    REQUIRE(bench.Pointer(PointerEventType::Move, {150, 100}));
    CHECK(AreaNear(bench.last.g, 0.5f) && AreaNear(bench.last.r, 0));
    // Ctrl을 누른 동안은 이동량 × 0.1: 40 → 4 → S 0.54(커서는 190이어도).
    REQUIRE(bench.app.RouteKey(0, input::InputEvent::KeyDown(input::Key::LeftControl)));
    REQUIRE(bench.Pointer(PointerEventType::Move, {190, 100}));
    CHECK(AreaNear(bench.last.g, 0.54f));
    REQUIRE(bench.app.RouteKey(0, input::InputEvent::KeyUp(input::Key::LeftControl)));
    // Ctrl을 떼면 다시 커서 자리이고, 원 밖은 원으로 자른다.
    REQUIRE(bench.Pointer(PointerEventType::Move, {5000, 100}));
    CHECK(AreaNear(bench.last.g, 1.0f) && bench.probe->locks == 0);
    (void)bench.Pointer(PointerEventType::Up, {5000, 100});
    bench.app.Shutdown();
}

TEST(ToolElements_ColorWheelStepsWithKeys) {
    SystemAllocator allocator;
    AreaBench<ColorWheel> bench(allocator);
    REQUIRE(bench.Build(allocator));
    REQUIRE(bench.area->SetSelectedColor({10, 0.5f, 1, 1}));
    REQUIRE(bench.app.SetFocus(0, bench.area, FocusCause::Navigation));
    REQUIRE(bench.Key(input::Key::Right));
    CHECK(AreaNear(bench.last.r, 11));
    REQUIRE(bench.Key(input::Key::Up));
    CHECK(AreaNear(bench.last.g, 0.51f));
    // Shift × 10, 색상은 감긴다.
    REQUIRE(bench.app.RouteKey(0, input::InputEvent::KeyDown(input::Key::LeftShift)));
    REQUIRE(bench.Key(input::Key::Left));
    REQUIRE(bench.Key(input::Key::Left));
    CHECK(AreaNear(bench.last.r, 351));
    (void)bench.app.RouteKey(0, input::InputEvent::KeyUp(input::Key::LeftShift));
    // 초점은 그대로다(방향키가 초점 이동이 아니다).
    CHECK(bench.app.GetFocus(0).Get() == bench.area.Get());
    bench.app.Shutdown();
}

TEST(ToolElements_ColorSpectrumMapsRowsAndHidesUnreachableColors) {
    SystemAllocator allocator;
    AreaBench<ColorSpectrum> bench(allocator);
    REQUIRE(bench.Build(allocator));
    // 위 끝 = 흰색(S 0), 가운데 = 순색, 아래 = 검정(V 0).
    REQUIRE(bench.Pointer(PointerEventType::Down, {64, 0}));
    CHECK(AreaNear(bench.last.r, 90) && AreaNear(bench.last.g, 0) && AreaNear(bench.last.b, 1));
    (void)bench.Pointer(PointerEventType::Up, {64, 0});
    REQUIRE(bench.Pointer(PointerEventType::Down, {128, 128}));
    CHECK(AreaNear(bench.last.r, 180) && AreaNear(bench.last.g, 1) && AreaNear(bench.last.b, 1));
    (void)bench.Pointer(PointerEventType::Up, {128, 128});
    REQUIRE(bench.Pointer(PointerEventType::Down, {0.5f, 255.5f}));
    CHECK(AreaNear(bench.last.g, 1) && AreaNear(bench.last.b, 0, 0.01f));
    (void)bench.Pointer(PointerEventType::Up, {0.5f, 255.5f});
    // S < 1이면서 V < 1인 색은 선택자가 없다. V > 1(S = 1)은 순색 줄이다.
    REQUIRE(bench.area->SetSelectedColor({0, 0.5f, 0.5f, 1}));
    PaintList list(allocator);
    REQUIRE(bench.area->OnPaint(list, 0));
    const usize withoutSelector = list.Boxes().Size();
    REQUIRE(bench.area->SetSelectedColor({0, 1, 3, 1}));
    PaintList hdr(allocator);
    REQUIRE(bench.area->OnPaint(hdr, 0));
    CHECK(hdr.Boxes().Size() == withoutSelector + 1);
    bench.app.Shutdown();
}

TEST(ToolElements_ColorSpectrumClampsDragAtBothHorizontalEdges) {
    SystemAllocator allocator;
    AreaBench<ColorSpectrum> bench(allocator);
    REQUIRE(bench.Build(allocator));
    REQUIRE(bench.area->SetSelectedColor({180, 1, 1, 0.5f}));
    REQUIRE(bench.Pointer(PointerEventType::Down, {128, 128}));
    REQUIRE(bench.Pointer(PointerEventType::Move, {500, 128}));
    CHECK(AreaNear(bench.area->SelectedColor().r, HueSliderEnd));
    CHECK(bench.area->SelectedColor().a == 0.5f);

    PaintList rightPaint(allocator);
    REQUIRE(bench.area->OnPaint(rightPaint, 0));
    const PaintBox& rightSelector = rightPaint.Boxes()[rightPaint.Boxes().Size() - 1];
    const Vec2 rightCenter =
        rightSelector.geometry.render.Apply(rightSelector.geometry.size * 0.5f);
    CHECK(AreaNear(rightCenter.x, ColorSpectrumSize.x, 0.01f));

    REQUIRE(bench.Pointer(PointerEventType::Move, {255, 128}));
    CHECK(bench.area->SelectedColor().r < HueSliderEnd && bench.area->SelectedColor().r > 350);
    REQUIRE(bench.Pointer(PointerEventType::Move, {-100, 128}));
    CHECK(AreaNear(bench.area->SelectedColor().r, 0));

    PaintList leftPaint(allocator);
    REQUIRE(bench.area->OnPaint(leftPaint, 0));
    const PaintBox& leftSelector = leftPaint.Boxes()[leftPaint.Boxes().Size() - 1];
    const Vec2 leftCenter = leftSelector.geometry.render.Apply(leftSelector.geometry.size * 0.5f);
    CHECK(AreaNear(leftCenter.x, 0, 0.01f));
    REQUIRE(bench.Pointer(PointerEventType::Up, {-100, 128}));
    CHECK(!bench.area->IsDragging());
    bench.app.Shutdown();
}

// 그려진 색이 그 자리를 눌렀을 때의 선택 값과 같다(25.4절 — 부호화 값 혼합 창에서도 맞게 불투명
// 열로 그린다). 픽셀 가운데 표본을 sRGB byte로 비교한다.
template <typename Area>
void CheckPaintedColorsMatchPicks(Vec2 extent, LinearColor selected) noexcept {
    SystemAllocator allocator;
    AreaBench<Area> bench(allocator);
    REQUIRE(bench.Build(allocator));
    bench.area->SetShowSelector(false);
    REQUIRE(bench.area->SetSelectedColor(selected));
    PaintList list(allocator);
    REQUIRE(bench.area->OnPaint(list, 0));
    constexpr float Step = 19.0f;
    constexpr int32 Tolerance = 1;
    int32 worst = 0;
    bool opaque = true;
    for (float y = 0.5f; y < extent.y; y += Step) {
        for (float x = 0.5f; x < extent.x; x += Step) {
            const Optional<LinearColor> painted = PaintedColor(list.Boxes(), {x, y});
            opaque = opaque && painted.HasValue();
            REQUIRE(bench.Pointer(PointerEventType::Down, {x, y}));
            (void)bench.Pointer(PointerEventType::Up, {x, y});
            const Color picked = HsvToLinearColor(bench.area->SelectedColor()).ToSRGB();
            const Color drawn = painted ? painted.Value().ToSRGB() : Color{};
            worst = math::Max(worst, math::Abs(int32(picked.r) - int32(drawn.r)));
            worst = math::Max(worst, math::Abs(int32(picked.g) - int32(drawn.g)));
            worst = math::Max(worst, math::Abs(int32(picked.b) - int32(drawn.b)));
        }
    }

    CHECK(opaque);
    CHECK(worst <= Tolerance);
    bench.app.Shutdown();
}

TEST(ToolElements_ColorAreasPaintTheColorsTheyPick) {
    CheckPaintedColorsMatchPicks<ColorSquare>({ColorSquareSide, ColorSquareSide}, {30, 0, 0, 1});
    CheckPaintedColorsMatchPicks<ColorSquare>({ColorSquareSide, ColorSquareSide}, {220, 0, 0, 1});
    CheckPaintedColorsMatchPicks<ColorSpectrum>(ColorSpectrumSize, {0, 1, 1, 1});
}

// 열은 화면 픽셀마다 하나다: 배율 1.5면 사각형(200) 300열 + 막대 6칸이다.
TEST(ToolElements_ColorSquareColumnsFollowTheWindowScale) {
    SystemAllocator allocator;
    AreaBench<ColorSquare> bench(allocator);
    REQUIRE(bench.Build(allocator));
    bench.area->SetShowSelector(false);
    PaintList list(allocator);
    REQUIRE(bench.area->OnPaint(list, 0));
    constexpr usize BarCells = 6;
    CHECK(list.Boxes().Size() == 200 + BarCells);
    REQUIRE(bench.app.PrepareLayout(
        Geometry::Root(bench.area->ComputeDesiredSize(1), {1.5f, 0, 0, 1.5f, 0, 0}), 1.5f));
    PaintList scaled(allocator);
    REQUIRE(bench.area->OnPaint(scaled, 0));
    CHECK(scaled.Boxes().Size() == 300 + BarCells);
    bench.app.Shutdown();
}

TEST(ToolElements_ColorSquareMapsSaturationValueAndHue) {
    SystemAllocator allocator;
    AreaBench<ColorSquare> bench(allocator);
    REQUIRE(bench.Build(allocator));
    CHECK(bench.area->ComputeDesiredSize(1) == Vec2(248, 200));
    REQUIRE(bench.area->SetSelectedColor({30, 0, 0, 1}));
    // 사각형: 가로 = S, 위 = V 1.
    REQUIRE(bench.Pointer(PointerEventType::Down, {150, 50}));
    CHECK(AreaNear(bench.last.g, 0.75f) && AreaNear(bench.last.b, 0.75f) &&
          AreaNear(bench.last.r, 30));
    (void)bench.Pointer(PointerEventType::Up, {150, 50});
    // 막대: 위 = 0°, 절반 = 180°, 아래 끝은 359.999(0으로 감기지 않는다).
    REQUIRE(bench.Pointer(PointerEventType::Down, {234, 100}));
    CHECK(AreaNear(bench.last.r, 180) && AreaNear(bench.last.g, 0.75f));
    REQUIRE(bench.Pointer(PointerEventType::Move, {234, 5000}));
    CHECK(AreaNear(bench.last.r, HueSliderEnd));
    (void)bench.Pointer(PointerEventType::Up, {234, 100});
    // 간격(사각형과 막대 사이)은 누를 수 없다.
    const int begins = bench.begins;
    REQUIRE(bench.Pointer(PointerEventType::Down, {210, 100}));
    CHECK(bench.begins == begins);
    // 키: 오른쪽 = 채도 +0.01, 아래 = 명도 −0.01, PageDown = 색상 +1°.
    REQUIRE(bench.area->SetSelectedColor({100, 0.5f, 0.5f, 1}));
    REQUIRE(bench.app.SetFocus(0, bench.area, FocusCause::Navigation));
    REQUIRE(bench.Key(input::Key::Right));
    REQUIRE(bench.Key(input::Key::Down));
    REQUIRE(bench.Key(input::Key::PageDown));
    CHECK(AreaNear(bench.last.g, 0.51f) && AreaNear(bench.last.b, 0.49f) &&
          AreaNear(bench.last.r, 101));
    bench.app.Shutdown();
}

} // namespace rocks::ui
