#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <UiCore/PaintList.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Colors/ColorSpectrum.h>
#include <UiFramework/Colors/ColorSquare.h>
#include <UiFramework/Colors/ColorWheel.h>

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

    // 잠근 capture의 이동(창이 잰 이동량)이다.
    Result<bool> MoveBy(Vec2 at, Vec2 delta) noexcept {
        PointerEvent moved{.type = PointerEventType::Move, .position = at};
        moved.hasDelta = true;
        moved.delta = delta;
        return app.RoutePointer(moved);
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

bool Near(float a, float b, float tolerance = 1e-3f) noexcept {
    return math::Abs(a - b) <= tolerance;
}

} // namespace

TEST(UiFramework_ColorWheelMapsPressesToHueAndSaturation) {
    SystemAllocator allocator;
    AreaBench<ColorWheel> bench(allocator);
    REQUIRE(bench.Build(allocator));
    REQUIRE(bench.area->SetSelectedColor({0, 0.5f, 0.5f, 0.25f}));
    // 가운데는 S = 0, V·A는 그대로다.
    REQUIRE(bench.Pointer(PointerEventType::Down, {100, 100}));
    CHECK(bench.begins == 1 && Near(bench.last.g, 0) && bench.last.b == 0.5f &&
          bench.last.a == 0.25f);
    CHECK(bench.probe->locks == 1);
    (void)bench.Pointer(PointerEventType::Up, {100, 100});
    CHECK(bench.ends == 1 && bench.probe->unlocks == 1);
    // 오른쪽 끝은 H = 0·S = 1, 아래(화면 y 아래)는 H = 90이다.
    REQUIRE(bench.Pointer(PointerEventType::Down, {199, 100}));
    CHECK(Near(bench.last.r, 0) && Near(bench.last.g, 0.99f, 0.01f));
    (void)bench.Pointer(PointerEventType::Up, {199, 100});
    REQUIRE(bench.Pointer(PointerEventType::Down, {100, 150}));
    CHECK(Near(bench.last.r, 90) && Near(bench.last.g, 0.5f, 0.01f));
    // 놓으면 커서는 선택자 자리(가운데에서 아래로 반지름 절반)다.
    (void)bench.Pointer(PointerEventType::Up, {100, 150});
    CHECK(Near(bench.probe->releasedAt.x, 100, 0.5f) && Near(bench.probe->releasedAt.y, 150, 0.5f));
    // 원 밖(구석) 누름은 처리하지 않는다.
    const int begins = bench.begins;
    REQUIRE(bench.Pointer(PointerEventType::Down, {2, 2}));
    CHECK(bench.begins == begins && !bench.area->IsDragging());
    bench.app.Shutdown();
}

TEST(UiFramework_ColorWheelDragsRelativelyWithScaleAndCtrl) {
    SystemAllocator allocator;
    AreaBench<ColorWheel> bench(allocator);
    REQUIRE(bench.Build(allocator));
    REQUIRE(bench.Pointer(PointerEventType::Down, {100, 100}));
    // 이동량 40 × 0.35 = 14 → 반지름 100에서 S = 0.14(H = 0).
    REQUIRE(bench.MoveBy({100, 100}, {40, 0}));
    CHECK(Near(bench.last.g, 0.14f) && Near(bench.last.r, 0));
    // Ctrl은 × 0.1 더: 40 × 0.035 = 1.4 → S = 0.154.
    REQUIRE(bench.app.RouteKey(0, input::InputEvent::KeyDown(input::Key::LeftControl)));
    REQUIRE(bench.MoveBy({100, 100}, {40, 0}));
    CHECK(Near(bench.last.g, 0.154f));
    REQUIRE(bench.app.RouteKey(0, input::InputEvent::KeyUp(input::Key::LeftControl)));
    // 원으로 자른다.
    REQUIRE(bench.MoveBy({100, 100}, {2000, 0}));
    CHECK(Near(bench.last.g, 1.0f));
    (void)bench.Pointer(PointerEventType::Up, {100, 100});
    bench.app.Shutdown();
}

TEST(UiFramework_ColorWheelStepsWithKeys) {
    SystemAllocator allocator;
    AreaBench<ColorWheel> bench(allocator);
    REQUIRE(bench.Build(allocator));
    REQUIRE(bench.area->SetSelectedColor({10, 0.5f, 1, 1}));
    REQUIRE(bench.app.SetFocus(0, bench.area, FocusCause::Navigation));
    REQUIRE(bench.Key(input::Key::Right));
    CHECK(Near(bench.last.r, 11));
    REQUIRE(bench.Key(input::Key::Up));
    CHECK(Near(bench.last.g, 0.51f));
    // Shift × 10, 색상은 감긴다.
    REQUIRE(bench.app.RouteKey(0, input::InputEvent::KeyDown(input::Key::LeftShift)));
    REQUIRE(bench.Key(input::Key::Left));
    REQUIRE(bench.Key(input::Key::Left));
    CHECK(Near(bench.last.r, 351));
    (void)bench.app.RouteKey(0, input::InputEvent::KeyUp(input::Key::LeftShift));
    // 초점은 그대로다(방향키가 초점 이동이 아니다).
    CHECK(bench.app.GetFocus(0).Get() == bench.area.Get());
    bench.app.Shutdown();
}

TEST(UiFramework_ColorSpectrumMapsRowsAndHidesUnreachableColors) {
    SystemAllocator allocator;
    AreaBench<ColorSpectrum> bench(allocator);
    REQUIRE(bench.Build(allocator));
    // 위 끝 = 흰색(S 0), 가운데 = 순색, 아래 = 검정(V 0).
    REQUIRE(bench.Pointer(PointerEventType::Down, {64, 0}));
    CHECK(Near(bench.last.r, 90) && Near(bench.last.g, 0) && Near(bench.last.b, 1));
    (void)bench.Pointer(PointerEventType::Up, {64, 0});
    REQUIRE(bench.Pointer(PointerEventType::Down, {128, 128}));
    CHECK(Near(bench.last.r, 180) && Near(bench.last.g, 1) && Near(bench.last.b, 1));
    (void)bench.Pointer(PointerEventType::Up, {128, 128});
    REQUIRE(bench.Pointer(PointerEventType::Down, {0.5f, 255.5f}));
    CHECK(Near(bench.last.g, 1) && Near(bench.last.b, 0, 0.01f));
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

TEST(UiFramework_ColorSquareMapsSaturationValueAndHue) {
    SystemAllocator allocator;
    AreaBench<ColorSquare> bench(allocator);
    REQUIRE(bench.Build(allocator));
    CHECK(bench.area->ComputeDesiredSize(1) == Vec2(248, 200));
    REQUIRE(bench.area->SetSelectedColor({30, 0, 0, 1}));
    // 사각형: 가로 = S, 위 = V 1.
    REQUIRE(bench.Pointer(PointerEventType::Down, {150, 50}));
    CHECK(Near(bench.last.g, 0.75f) && Near(bench.last.b, 0.75f) && Near(bench.last.r, 30));
    (void)bench.Pointer(PointerEventType::Up, {150, 50});
    // 막대: 위 = 0°, 절반 = 180°, 아래 끝은 359.999(0으로 감기지 않는다).
    REQUIRE(bench.Pointer(PointerEventType::Down, {234, 100}));
    CHECK(Near(bench.last.r, 180) && Near(bench.last.g, 0.75f));
    REQUIRE(bench.MoveBy({234, 100}, {0, 5000}));
    CHECK(Near(bench.last.r, HueSliderEnd));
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
    CHECK(Near(bench.last.g, 0.51f) && Near(bench.last.b, 0.49f) && Near(bench.last.r, 101));
    bench.app.Shutdown();
}

} // namespace rocks::ui
