#include <Core/Math/MathUtility.h>
#include <Core/Math/Rotator.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/StringBuilder.h>
#include <EditorViewport/EditorViewportGizmoGuide.h>
#include <EditorViewport/EditorViewportProjection.h>
#include <TestSupport/Test.h>

// gizmo 끌기 가이드 시험이다(Docs/Design/RocksStrata 42.8절 8): 이동 점선·시작 표시·거리 글,
// 평면·화면 이동은 글 없음, 회전 부채꼴(고리 위 점·잡은 방향에서 커서 방향까지·한 바퀴 자름)과
// 부호, 옆으로 선 고리, 크기 점선 셋(늘림·줄임·원점 지남)과 축마다 색, arcball 채움, 글 서식,
// 글 상자 자리.

using namespace rocks;

namespace editor_viewport_gizmo_guide_tests_file {

using editor::AppendEditorViewportGizmoGuideText;
using editor::EditorViewportCamera;
using editor::EditorViewportGizmoDrag;
using editor::EditorViewportGizmoGuide;
using editor::EditorViewportGizmoGuideLabel;
using editor::EditorViewportGizmoGuideValue;
using editor::EditorViewportGizmoMode;
using editor::EditorViewportGizmoPart;
using editor::EditorViewportGizmoSizeCoefficient;
using editor::EditorViewportGizmoState;
using editor::EditorViewportProjection;
using editor::EditorViewportType;
using editor::MakeEditorViewportGizmoGuide;
using editor::PlaceEditorViewportGizmoGuideLabel;

namespace {

constexpr IntVec2 GuideTestSize{800, 600};
constexpr double GuidePixelTolerance = 1.0e-4;
constexpr double GuideValueTolerance = 1.0e-6;
// 손잡이 자리(gizmo 단위)다: 이동 축 가운데, 회전 고리 반지름, 크기 머리 시작·크기.
constexpr double GuideTranslateHandleUnits = 79.0;
constexpr double GuideRingUnits = 70.0;
constexpr double GuideRingTubeUnits = 0.75;
constexpr double GuideScreenRingUnits = 82.6;
constexpr double GuideScaleHeadUnits = 82.0;
constexpr double GuideScaleHeadSizeUnits = 8.0;
// 크기 끌기 나눗수(픽셀)다.
constexpr double GuideScaleDivisor = 20.0 + 62.0 * 1.5;

// 위에서 내려다본 직교 투영이다(X·Y가 화면 축과 나란해 자리를 바로 셈한다).
Optional<EditorViewportProjection> TopProjection() noexcept {
    EditorViewportCamera camera;
    camera.type = EditorViewportType::Top;
    return EditorViewportProjection::Make(camera, GuideTestSize);
}

EditorViewportGizmoState GuideState(EditorViewportGizmoMode mode) noexcept {
    EditorViewportGizmoState state;
    state.mode = mode;
    return state;
}

// 원점에서 direction으로 units 떨어진 점의 픽셀이다(DPI 1).
Vec2d GuidePixel(const EditorViewportProjection& projection, const Vec3d& direction,
                 double units) noexcept {
    const double unitWorld =
        projection.WorldPerPixel(Vec3d::Zero()) * EditorViewportGizmoSizeCoefficient;
    return projection.WorldToPixel(direction * (units * unitWorld)).ValueOr(Vec2d());
}

bool NearPixel(const Vec2d& left, const Vec2d& right) noexcept {
    return (left - right).Length() <= GuidePixelTolerance;
}

// label 글이 expected인지다.
bool ShowsText(EditorViewportGizmoGuideValue kind, double value, StringView expected) noexcept {
    SystemAllocator allocator;
    StringBuilder<> text(allocator);
    EditorViewportGizmoGuideLabel label;
    label.kind = kind;
    label.value = value;
    return AppendEditorViewportGizmoGuideText(label, text).IsOk() && text.View() == expected;
}

} // namespace

TEST(EditorViewport_GizmoGuideTranslateAxis) {
    auto projection = TopProjection();
    REQUIRE(projection);
    EditorViewportGizmoState state = GuideState(EditorViewportGizmoMode::Translate);
    // 끌기가 없으면 가이드가 없다(이동 손잡이 hover도).
    state.hovered = EditorViewportGizmoPart::TranslateX;
    CHECK(!MakeEditorViewportGizmoGuide(*projection, state, {}));

    EditorViewportGizmoDrag drag;
    const Vec2d grabbed = GuidePixel(*projection, Vec3d::UnitX(), GuideTranslateHandleUnits);
    REQUIRE(drag.Begin(*projection, state, EditorViewportGizmoPart::TranslateX, grabbed));
    const Vec2d along =
        GuidePixel(*projection, Vec3d::UnitX(), 1.0) - GuidePixel(*projection, Vec3d::UnitX(), 0.0);
    const Vec3d moved = drag.Update(grabbed + along * 20.0).translation;
    CHECK(moved.x > 0.0);
    // 대상이 옮겨 간 뒤의 틀이다.
    state.active = EditorViewportGizmoPart::TranslateX;
    state.frame.origin = moved;
    const auto guide = MakeEditorViewportGizmoGuide(*projection, state, drag.Info());
    REQUIRE(guide);
    const Vec2d startPixel = *projection->WorldToPixel(Vec3d::Zero());
    const Vec2d nowPixel = *projection->WorldToPixel(moved);
    REQUIRE(guide->originMark);
    CHECK(NearPixel(*guide->originMark, startPixel));
    REQUIRE(guide->lineCount == 1);
    CHECK(NearPixel(guide->lines[0].start, startPixel));
    CHECK(NearPixel(guide->lines[0].end, nowPixel));
    CHECK(guide->lines[0].dash > 0.0);
    CHECK(guide->fanCount == 0);
    CHECK(guide->label.kind == EditorViewportGizmoGuideValue::Distance);
    CHECK(math::Abs(guide->label.value - moved.x) <= GuideValueTolerance);
    // 글은 축에서 떨어져 있다(축과 상자가 겹치지 않는다).
    const Vec2d direction = along / along.Length();
    const Vec2d offset = guide->label.center - nowPixel;
    CHECK(math::Abs(direction.x * offset.y - direction.y * offset.x) > 14.0);
}

TEST(EditorViewport_GizmoGuideTranslatePlaneShowsEachAxis) {
    auto projection = TopProjection();
    REQUIRE(projection);
    EditorViewportGizmoState state = GuideState(EditorViewportGizmoMode::Translate);
    const EditorViewportGizmoPart parts[] = {EditorViewportGizmoPart::TranslateXY,
                                             EditorViewportGizmoPart::TranslateScreen};
    for (const EditorViewportGizmoPart part : parts) {
        EditorViewportGizmoDrag drag;
        const Vec2d grabbed = GuidePixel(*projection, Vec3d(1.0, 1.0, 0.0), 50.0);
        REQUIRE(drag.Begin(*projection, state, part, grabbed));
        state.active = part;
        state.frame.origin = drag.Update(grabbed + Vec2d(25.0, 10.0)).translation;
        const auto guide = MakeEditorViewportGizmoGuide(*projection, state, drag.Info());
        REQUIRE(guide);
        CHECK(guide->lineCount == 1);
        CHECK(guide->originMark.HasValue());
        // 평면은 두 축, 가운데 손잡이는 세 축의 거리를 보인다(42.8절 8 STD457).
        const bool isPlane = part == EditorViewportGizmoPart::TranslateXY;
        const Vec3d moved = state.frame.origin;
        CHECK(guide->label.kind == EditorViewportGizmoGuideValue::AxisDistances);
        CHECK(guide->label.axes == (isPlane ? 0x3 : 0x7));
        CHECK(math::Abs(guide->label.distances[0] - moved.x) < GuideValueTolerance);
        CHECK(math::Abs(guide->label.distances[1] - moved.y) < GuideValueTolerance);
        CHECK(math::Abs(moved.x) > 0.0);
        // 글 상자가 잡은 손잡이를 덮지 않는다.
        CHECK((guide->label.center - guide->label.origin).Length() >
              (isPlane ? 50.0 : 12.0) * EditorViewportGizmoSizeCoefficient);
        state.frame.origin = Vec3d::Zero();
    }

    // 제자리면 점선이 없다. 화면 밖으로 멀리 간 점선은 화면 근처로 자르고 무늬 자리를 지킨다.
    EditorViewportGizmoDrag drag;
    const Vec2d center = *projection->WorldToPixel(Vec3d::Zero());
    REQUIRE(drag.Begin(*projection, state, EditorViewportGizmoPart::TranslateScreen, center));
    (void)drag.Update(center);
    auto guide = MakeEditorViewportGizmoGuide(*projection, state, drag.Info());
    REQUIRE(guide);
    CHECK(guide->lineCount == 0);
    state.frame.origin = drag.Update(center + Vec2d(1.0e6, 0.0)).translation;
    guide = MakeEditorViewportGizmoGuide(*projection, state, drag.Info());
    REQUIRE(guide);
    REQUIRE(guide->lineCount == 1);
    CHECK(guide->lines[0].dashOffset == 0.0);
    CHECK(guide->lines[0].end.x < GuideTestSize.x + 100.0);
}

TEST(EditorViewport_GizmoGuideRotateFan) {
    auto projection = TopProjection();
    REQUIRE(projection);
    EditorViewportGizmoState state = GuideState(EditorViewportGizmoMode::Rotate);
    EditorViewportGizmoDrag drag;
    const Vec2d grabbed = GuidePixel(*projection, Vec3d::UnitX(), GuideRingUnits);
    REQUIRE(drag.Begin(*projection, state, EditorViewportGizmoPart::RotateZ, grabbed));
    state.active = EditorViewportGizmoPart::RotateZ;
    // 돌기 전에는 잡은 방향 선만 있다.
    auto guide = MakeEditorViewportGizmoGuide(*projection, state, drag.Info());
    REQUIRE(guide);
    CHECK(guide->fanCount == 2);
    CHECK(guide->label.kind == EditorViewportGizmoGuideValue::Angle);
    CHECK(guide->label.value == 0.0);

    // X에서 Y로 90도다(Yaw 양 — 글도 양).
    const Vec2d target = GuidePixel(*projection, Vec3d::UnitY(), GuideRingUnits);
    (void)drag.Update(target);
    guide = MakeEditorViewportGizmoGuide(*projection, state, drag.Info());
    REQUIRE(guide);
    // 90도는 조각 16이다(각의 반올림이 하나를 더할 수 있다).
    REQUIRE(guide->fanCount >= EditorViewportGizmoGuide::FanSegments / 4 + 2);
    CHECK(guide->fanCount <= EditorViewportGizmoGuide::FanSegments / 4 + 3);
    const Vec2d center = *projection->WorldToPixel(Vec3d::Zero());
    CHECK(NearPixel(guide->fan[0], center));
    const double inner = GuideRingUnits - GuideRingTubeUnits;
    CHECK(NearPixel(guide->fan[1], GuidePixel(*projection, Vec3d::UnitX(), inner)));
    CHECK(
        NearPixel(guide->fan[guide->fanCount - 1], GuidePixel(*projection, Vec3d::UnitY(), inner)));
    CHECK(math::Abs(guide->label.value - 90.0) <= 1.0e-4);
    CHECK(guide->fanFill.a < 1.0f);
    CHECK(guide->fanOutlineThickness > 0.0);
    REQUIRE(guide->originMark);
    CHECK(NearPixel(*guide->originMark, center));
    // 커서까지 점선이다.
    REQUIRE(guide->lineCount == 1);
    CHECK(NearPixel(guide->lines[0].end, target));
    // 글은 고리 밖이다.
    CHECK((guide->label.center - center).Length() >
          GuideRingUnits * EditorViewportGizmoSizeCoefficient);

    // 한 바퀴 반을 돌려도 부채꼴은 한 바퀴고 글은 540도다.
    const Vec3d quarters[] = {Vec3d(-1.0, 0.0, 0.0), Vec3d(0.0, -1.0, 0.0), Vec3d::UnitX(),
                              Vec3d::UnitY(), Vec3d(-1.0, 0.0, 0.0)};
    for (const Vec3d& quarter : quarters) {
        (void)drag.Update(GuidePixel(*projection, quarter, GuideRingUnits));
    }

    guide = MakeEditorViewportGizmoGuide(*projection, state, drag.Info());
    REQUIRE(guide);
    CHECK(guide->fanCount == EditorViewportGizmoGuide::MaxFanPoints);
    CHECK(math::Abs(guide->label.value - 540.0) <= 1.0e-3);
}

TEST(EditorViewport_GizmoGuideRotateSigns) {
    // 화면 고리는 화면 시계 방향이 양이다(오른쪽에서 아래로).
    auto projection = TopProjection();
    REQUIRE(projection);
    EditorViewportGizmoState state = GuideState(EditorViewportGizmoMode::Rotate);
    const Vec2d center = *projection->WorldToPixel(Vec3d::Zero());
    const double radius = GuideScreenRingUnits * EditorViewportGizmoSizeCoefficient;
    EditorViewportGizmoDrag drag;
    REQUIRE(drag.Begin(*projection, state, EditorViewportGizmoPart::RotateScreen,
                       center + Vec2d(radius, 0.0)));
    (void)drag.Update(center + Vec2d(0.0, radius));
    state.active = EditorViewportGizmoPart::RotateScreen;
    auto guide = MakeEditorViewportGizmoGuide(*projection, state, drag.Info());
    REQUIRE(guide);
    CHECK(math::Abs(guide->label.value - 90.0) <= 1.0e-4);
    // 부채꼴 끝은 커서 방향이다.
    const Vec2d last = guide->fan[guide->fanCount - 1] - center;
    CHECK(math::Abs(last.x) <= 1.0e-3);
    CHECK(last.y > 0.0);
    drag.End();

    // X 고리는 앞(직교 Front·Back)에서 본다. 부호는 Rotator(Roll)의 것이다.
    EditorViewportCamera front;
    front.type = EditorViewportType::Front;
    auto side = EditorViewportProjection::Make(front, GuideTestSize);
    REQUIRE(side);
    REQUIRE(drag.Begin(*side, state, EditorViewportGizmoPart::RotateX,
                       GuidePixel(*side, Vec3d::UnitY(), GuideRingUnits)));
    const auto delta = drag.Update(GuidePixel(*side, Vec3d::UnitZ(), GuideRingUnits));
    state.active = EditorViewportGizmoPart::RotateX;
    guide = MakeEditorViewportGizmoGuide(*side, state, drag.Info());
    REQUIRE(guide);
    CHECK(math::Abs(math::Abs(guide->label.value) - 90.0) <= 1.0e-4);
    const auto rotator = Rotator<double>::TryFromQuaternion(delta.rotation);
    REQUIRE(rotator);
    CHECK(guide->label.value * rotator.Value().roll > 0.0);
}

TEST(EditorViewport_GizmoGuideEdgeOnRingHasNoCursorLine) {
    // 위에서 본 X 고리는 옆으로 서 있다(화면 접선 끌기) — 커서 점선이 없다.
    auto projection = TopProjection();
    REQUIRE(projection);
    EditorViewportGizmoState state = GuideState(EditorViewportGizmoMode::Rotate);
    EditorViewportGizmoDrag drag;
    const Vec2d grabbed = GuidePixel(*projection, Vec3d::UnitY(), GuideRingUnits * 0.5);
    REQUIRE(drag.Begin(*projection, state, EditorViewportGizmoPart::RotateX, grabbed));
    (void)drag.Update(grabbed + Vec2d(12.0, 9.0));
    state.active = EditorViewportGizmoPart::RotateX;
    const auto guide = MakeEditorViewportGizmoGuide(*projection, state, drag.Info());
    REQUIRE(guide);
    CHECK(guide->lineCount == 0);
    CHECK(guide->label.kind == EditorViewportGizmoGuideValue::Angle);
}

TEST(EditorViewport_GizmoGuideScale) {
    auto projection = TopProjection();
    REQUIRE(projection);
    EditorViewportGizmoState state = GuideState(EditorViewportGizmoMode::Scale);
    EditorViewportGizmoDrag drag;
    const Vec2d center = *projection->WorldToPixel(Vec3d::Zero());
    const Vec2d head = GuidePixel(*projection, Vec3d::UnitX(), GuideScaleHeadUnits);
    const Vec2d along = (head - center) / (head - center).Length();
    REQUIRE(drag.Begin(*projection, state, EditorViewportGizmoPart::ScaleX, head));
    state.active = EditorViewportGizmoPart::ScaleX;

    // 늘리면 원래 머리에서 지금 머리까지다.
    (void)drag.Update(head + along * 30.0);
    auto guide = MakeEditorViewportGizmoGuide(*projection, state, drag.Info());
    REQUIRE(guide);
    REQUIRE(guide->lineCount == 1);
    CHECK(NearPixel(guide->lines[0].start, head));
    CHECK(NearPixel(guide->lines[0].end, head + along * 30.0));
    CHECK(guide->label.kind == EditorViewportGizmoGuideValue::Ratio);
    CHECK(math::Abs(guide->label.value - (1.0 + 30.0 / GuideScaleDivisor)) <= GuideValueTolerance);

    // 줄이면 점선이 없다(몸통이 짧아진다).
    (void)drag.Update(head - along * 30.0);
    guide = MakeEditorViewportGizmoGuide(*projection, state, drag.Info());
    REQUIRE(guide);
    CHECK(guide->lineCount == 0);
    CHECK(guide->label.value < 1.0);

    // 원점을 지나면 원점에서 머리의 가까운 면까지다.
    (void)drag.Update(head - along * 200.0);
    guide = MakeEditorViewportGizmoGuide(*projection, state, drag.Info());
    REQUIRE(guide);
    REQUIRE(guide->lineCount == 1);
    CHECK(NearPixel(guide->lines[0].start, center));
    CHECK(NearPixel(
        guide->lines[0].end,
        head - along * (200.0 - GuideScaleHeadSizeUnits * EditorViewportGizmoSizeCoefficient)));
    drag.End();

    // 평면은 두 축이 자기 색으로 늘어나고, 두 축이 함께 쓰는 비 하나를 보인다.
    const Vec2d planar = GuidePixel(*projection, Vec3d(1.0, 1.0, 0.0), 50.0);
    REQUIRE(drag.Begin(*projection, state, EditorViewportGizmoPart::ScaleXY, planar));
    (void)drag.Update(planar + (planar - center));
    state.active = EditorViewportGizmoPart::ScaleXY;
    guide = MakeEditorViewportGizmoGuide(*projection, state, drag.Info());
    REQUIRE(guide);
    REQUIRE(guide->lineCount == 2);
    CHECK(!(guide->lines[0].color == guide->lines[1].color));
    CHECK(guide->label.kind == EditorViewportGizmoGuideValue::Ratio);
    CHECK(math::Abs(guide->label.value - drag.Info().scale.x) < GuideValueTolerance);
    drag.End();

    // 균일 크기도 비 하나다.
    REQUIRE(drag.Begin(*projection, state, EditorViewportGizmoPart::ScaleUniform, center));
    (void)drag.Update(center + Vec2d(30.0, -30.0));
    state.active = EditorViewportGizmoPart::ScaleUniform;
    guide = MakeEditorViewportGizmoGuide(*projection, state, drag.Info());
    REQUIRE(guide);
    CHECK(guide->label.kind == EditorViewportGizmoGuideValue::Ratio);
    CHECK(guide->label.value > 1.0);
}

TEST(EditorViewport_GizmoGuideArcballFill) {
    auto projection = TopProjection();
    REQUIRE(projection);
    EditorViewportGizmoState state = GuideState(EditorViewportGizmoMode::Rotate);
    state.hovered = EditorViewportGizmoPart::RotateArcball;
    const auto hover = MakeEditorViewportGizmoGuide(*projection, state, {});
    REQUIRE(hover);
    CHECK(hover->fanCount == EditorViewportGizmoGuide::MaxFanPoints);
    CHECK(hover->fanOutlineThickness == 0.0);
    CHECK(hover->lineCount == 0);
    CHECK(!hover->originMark);

    CHECK(hover->label.kind == EditorViewportGizmoGuideValue::None);

    // 끄는 동안도 같은 채움이고, 돈 각이 원 아래에 더 보인다.
    EditorViewportGizmoDrag drag;
    const Vec2d center = *projection->WorldToPixel(Vec3d::Zero());
    REQUIRE(drag.Begin(*projection, state, EditorViewportGizmoPart::RotateArcball, center));
    (void)drag.Update(center + Vec2d(20.0, 5.0));
    auto dragged = MakeEditorViewportGizmoGuide(*projection, state, drag.Info());
    REQUIRE(dragged);
    CHECK(dragged->label.kind == EditorViewportGizmoGuideValue::Angle);
    CHECK(dragged->label.value > 0.0);
    CHECK(dragged->label.center.y - center.y > GuideRingUnits * EditorViewportGizmoSizeCoefficient);
    dragged->label = {};
    CHECK(dragged == hover);
}

TEST(EditorViewport_GizmoGuideText) {
    using Value = EditorViewportGizmoGuideValue;
    CHECK(ShowsText(Value::None, 3.0, ""));
    CHECK(ShowsText(Value::Distance, 0.0, "0.0 cm"));
    CHECK(ShowsText(Value::Distance, -0.00001, "0.0 cm"));
    CHECK(ShowsText(Value::Distance, 45.25, "45.3 cm"));
    CHECK(ShowsText(Value::Distance, -45.0, "-45.0 cm"));
    CHECK(ShowsText(Value::Distance, 99.0, "99.0 cm"));
    CHECK(ShowsText(Value::Distance, 100.0, "1.00 m"));
    CHECK(ShowsText(Value::Distance, -1234.0, "-12.34 m"));
    // 반올림해 큰 단위 1이 되는 값은 큰 단위다.
    CHECK(ShowsText(Value::Distance, 99999.9, "1.00 km"));
    CHECK(ShowsText(Value::Distance, 250000.0, "2.50 km"));
    CHECK(ShowsText(Value::Distance, 0.5, "5.0 mm"));
    CHECK(ShowsText(Value::Distance, 0.002, "20.0 µm"));
    CHECK(ShowsText(Value::Angle, 45.0, "+45.0°"));
    CHECK(ShowsText(Value::Angle, -12.34, "-12.3°"));
    CHECK(ShowsText(Value::Angle, -0.01, "+0.0°"));
    CHECK(ShowsText(Value::Ratio, 1.25, "+1.25x"));
    CHECK(ShowsText(Value::Ratio, -0.5, "-0.50x"));

    // 축마다의 거리는 비트를 켠 축만, 저마다 맞는 단위로 쓴다.
    SystemAllocator allocator;
    StringBuilder<> text(allocator);
    EditorViewportGizmoGuideLabel label;
    label.kind = Value::AxisDistances;
    label.axes = 0x5;
    label.distances[0] = 30.0;
    label.distances[1] = 7.0;
    label.distances[2] = -250.0;
    REQUIRE(AppendEditorViewportGizmoGuideText(label, text));
    CHECK(text.View() == "X 30.0 cm   Z -2.50 m");
}

TEST(EditorViewport_GizmoGuideLabelStaysInView) {
    const Vec2d view(800.0, 600.0);
    const Vec2d size(80.0, 28.0);
    constexpr double Padding = 8.0;
    const Vec2d origin(400.0, 300.0);
    CHECK(PlaceEditorViewportGizmoGuideLabel(Vec2d(500.0, 200.0), origin, size, view, Padding) ==
          Vec2d(500.0, 200.0));
    // 오른쪽 밖이면 원점 쪽 선을 따라 당긴다.
    const Vec2d pulled =
        PlaceEditorViewportGizmoGuideLabel(Vec2d(1000.0, 450.0), origin, size, view, Padding);
    CHECK(math::Abs(pulled.x - 752.0) <= GuideValueTolerance);
    CHECK(math::Abs(pulled.y - 388.0) <= GuideValueTolerance);
    // 원점도 밖이면 축마다 자른다.
    const Vec2d cut = PlaceEditorViewportGizmoGuideLabel(Vec2d(900.0, -50.0), Vec2d(950.0, -80.0),
                                                         size, view, Padding);
    CHECK(cut == Vec2d(752.0, 22.0));
    // 화면이 상자보다 작으면 가운데다.
    CHECK(PlaceEditorViewportGizmoGuideLabel(Vec2d(10.0, 10.0), Vec2d(), size, Vec2d(60.0, 20.0),
                                             Padding) == Vec2d(30.0, 10.0));
}

} // namespace editor_viewport_gizmo_guide_tests_file
