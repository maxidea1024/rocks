#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <EditorFramework/Rendering/SceneViewElements.h>
#include <EditorViewport/EditorViewportCommands.h>
#include <EditorViewport/EditorViewportGizmo.h>
#include <EditorViewport/EditorViewportGizmoDrag.h>
#include <EditorViewport/EditorViewportProjection.h>
#include <TestSupport/Test.h>

// 편집 viewport 변환 gizmo 시험이다(Docs/Design/RocksStrata 42.8절 7): 투영 왕복(원근·직교), 화면
// 일정 크기(거리 두 배여도 축 끝 잡기가 같은 픽셀), 잡기(축 끝·평면 손잡이·고리·arcball은
// 다른 것이 없을 때만), 그리기(Foreground 삼각형·끄는 중 한 부위), 끌기 수학(축 이동은 축 위만·
// 평면 이동·잡은 고리 점이 커서를 따라감·크기 비 — UE FromStart·Directional), 보기 따라 축 숨김.

using namespace rocks;

namespace editor_viewport_gizmo_tests_file {

using editor::AppendEditorViewportGizmo;
using editor::EditorViewportCamera;
using editor::EditorViewportGizmoDelta;
using editor::EditorViewportGizmoDrag;
using editor::EditorViewportGizmoMode;
using editor::EditorViewportGizmoPart;
using editor::EditorViewportGizmoSizeCoefficient;
using editor::EditorViewportGizmoState;
using editor::EditorViewportProjection;
using editor::EditorViewportType;
using editor::HitTestEditorViewportGizmo;
using editor::SceneViewElements;

namespace {

constexpr IntVec2 GizmoTestSize{800, 600};
// 픽셀 비교 허용치다(투영 왕복은 double 계산이라 작다).
constexpr double GizmoPixelTolerance = 1.0e-6;
// 끌기 값 비교 허용치다(cm·라디안·비).
constexpr double GizmoValueTolerance = 1.0e-6;
// 이동 축 손잡이 가운데(gizmo 단위 — 축 시작 20 + 길이 49 + 화살표 절반 10)다.
constexpr double GizmoTranslateHandleUnits = 79.0;
// 회전 고리 반지름(gizmo 단위)이다.
constexpr double GizmoRingUnits = 70.0;
// 평면 손잡이 가운데(gizmo 단위 — 두 축 50 자리)다.
constexpr double GizmoPlanarUnits = 50.0;
// 크기 끌기 나눗수(픽셀 — UE AxisOffsetFromCenter 20 + AxisLength 62 × 1.5)다.
constexpr double GizmoScaleDivisor = 20.0 + 62.0 * 1.5;

EditorViewportGizmoState MakeGizmoState(EditorViewportGizmoMode mode,
                                        const Vec3d& origin = Vec3d::Zero()) noexcept {
    EditorViewportGizmoState state;
    state.mode = mode;
    state.frame.origin = origin;
    return state;
}

// origin에서 direction으로 units(gizmo 단위) 떨어진 점의 픽셀이다(DPI 1).
Vec2d GizmoPixelAt(const EditorViewportProjection& projection, const Vec3d& origin,
                   const Vec3d& direction, double units) noexcept {
    const double unitWorld = projection.WorldPerPixel(origin) * EditorViewportGizmoSizeCoefficient;
    return projection.WorldToPixel(origin + direction * (units * unitWorld)).ValueOr(Vec2d());
}

bool NearPixel(const Vec2d& left, const Vec2d& right, double tolerance) noexcept {
    return math::Abs(left.x - right.x) <= tolerance && math::Abs(left.y - right.y) <= tolerance;
}

double PixelLength(const Vec2d& value) noexcept {
    return math::Sqrt(value.x * value.x + value.y * value.y);
}

} // namespace

TEST(EditorViewport_GizmoProjectionRoundTrip) {
    // 원근: 픽셀 광선 위 점은 같은 픽셀로 돌아온다.
    EditorViewportCamera camera;
    auto perspective = EditorViewportProjection::Make(camera, GizmoTestSize);
    REQUIRE(perspective);
    const Vec2d pixels[] = {Vec2d(400.0, 300.0), Vec2d(10.0, 20.0), Vec2d(790.0, 580.0)};
    for (const Vec2d& pixel : pixels) {
        const Ray<double> ray = perspective->PixelToRay(pixel);
        const Optional<Vec2d> back = perspective->WorldToPixel(ray.origin + ray.direction * 750.0);
        REQUIRE(back);
        CHECK(NearPixel(*back, pixel, GizmoPixelTolerance));
    }

    // 원근 가운데 광선은 카메라 앞이다. 눈 뒤 점은 픽셀이 없다.
    const Ray<double> center = perspective->PixelToRay(Vec2d(400.0, 300.0));
    CHECK(math::Abs(Dot(center.direction, perspective->Axes().forward) - 1.0) <= 1.0e-9);
    CHECK(!perspective->WorldToPixel(camera.perspective.location - perspective->Axes().forward));

    // 직교 Top: 같은 픽셀 광선은 나란하고 world 길이는 OrthoUnitsPerPixel이다.
    camera.type = EditorViewportType::Top;
    auto ortho = EditorViewportProjection::Make(camera, GizmoTestSize);
    REQUIRE(ortho);
    CHECK(!ortho->IsPerspective());
    CHECK(math::Abs(ortho->WorldPerPixel(Vec3d::Zero()) - camera.OrthoUnitsPerPixel()) <= 1.0e-12);
    for (const Vec2d& pixel : pixels) {
        const Ray<double> ray = ortho->PixelToRay(pixel);
        CHECK(math::Abs(Dot(ray.direction, ortho->Axes().forward) - 1.0) <= 1.0e-9);
        const Optional<Vec2d> back = ortho->WorldToPixel(ray.origin + ray.direction * 5000.0);
        REQUIRE(back);
        CHECK(NearPixel(*back, pixel, 1.0e-4));
    }

    // 크기 0·화각 밖은 투영이 없다.
    CHECK(!EditorViewportProjection::Make(EditorViewportCamera(), IntVec2{0, 600}));
    EditorViewportCamera wide;
    wide.fovDegrees = 180.0;
    CHECK(!EditorViewportProjection::Make(wide, GizmoTestSize));
}

TEST(EditorViewport_ProjectionMatrixMatchesPixels) {
    EditorViewportCamera camera;
    camera.perspective.location = Vec3d(120.0, -340.0, 560.0);
    const auto matches = [](const EditorViewportProjection& projection) noexcept {
        const Mat4d matrix = projection.ViewProjection();
        const Vec2d pixels[] = {Vec2d(400.0, 300.0), Vec2d(10.0, 20.0), Vec2d(790.0, 580.0)};
        for (const Vec2d& pixel : pixels) {
            const Ray<double> ray = projection.PixelToRay(pixel);
            const Vec4d clip =
                matrix.TransformVector4(Vec4d::Point(ray.origin + ray.direction * 750.0));
            if (!(clip.w > 0.0)) {
                return false;
            }

            const Vec2d back((clip.x / clip.w + 1.0) * 0.5 * GizmoTestSize.x,
                             (1.0 - clip.y / clip.w) * 0.5 * GizmoTestSize.y);
            if (!NearPixel(back, pixel, 1.0e-4)) {
                return false;
            }
        }

        return true;
    };
    auto perspective = EditorViewportProjection::Make(camera, GizmoTestSize);
    REQUIRE(perspective);
    CHECK(matches(*perspective));

    // 원근의 w는 앞 거리다. 눈 뒤 점은 음수다.
    const Vec3d ahead = camera.perspective.location + perspective->Axes().forward * 200.0;
    const Vec3d behind = camera.perspective.location - perspective->Axes().forward * 200.0;
    const Mat4d matrix = perspective->ViewProjection();
    CHECK(math::Abs(matrix.TransformVector4(Vec4d::Point(ahead)).w - 200.0) <= 1.0e-9);
    CHECK(math::Abs(matrix.TransformVector4(Vec4d::Point(behind)).w + 200.0) <= 1.0e-9);

    // 직교는 보기 종류마다 같은 픽셀이다.
    for (const editor::EditorViewportTypeCommand& command : editor::EditorViewportTypeCommands) {
        camera.type = command.type;
        auto projection = EditorViewportProjection::Make(camera, GizmoTestSize);
        REQUIRE(projection);
        CHECK(matches(*projection));
    }
}

TEST(EditorViewport_GizmoConstantScreenSize) {
    // 카메라 거리가 두 배여도 이동 X 손잡이까지 화면 길이가 같다(42.8절 1 — 화면 일정).
    EditorViewportCamera camera;
    auto projection = EditorViewportProjection::Make(camera, GizmoTestSize);
    REQUIRE(projection);
    const Vec3d forward = projection->Axes().forward;
    const Vec3d near = camera.perspective.location + forward * 500.0;
    const Vec3d far = camera.perspective.location + forward * 1000.0;
    double lengths[2] = {};
    const Vec3d origins[2] = {near, far};
    for (usize index = 0; index < 2; ++index) {
        const EditorViewportGizmoState state =
            MakeGizmoState(EditorViewportGizmoMode::Translate, origins[index]);
        const Vec2d originPixel = *projection->WorldToPixel(origins[index]);
        const Vec2d handle =
            GizmoPixelAt(*projection, origins[index], Vec3d::UnitX(), GizmoTranslateHandleUnits);
        CHECK(HitTestEditorViewportGizmo(*projection, state, handle) ==
              EditorViewportGizmoPart::TranslateX);
        lengths[index] = PixelLength(handle - originPixel);
    }

    CHECK(lengths[0] > 100.0);
    CHECK(math::Abs(lengths[0] - lengths[1]) <= 0.5);
}

TEST(EditorViewport_GizmoHitTest) {
    const EditorViewportCamera camera;
    auto projection = EditorViewportProjection::Make(camera, GizmoTestSize);
    REQUIRE(projection);
    const Vec3d origin = Vec3d::Zero();

    // 이동: 축 손잡이·평면 손잡이를 잡고, 먼 곳은 아무것도 아니다.
    const EditorViewportGizmoState translate = MakeGizmoState(EditorViewportGizmoMode::Translate);
    CHECK(HitTestEditorViewportGizmo(
              *projection, translate,
              GizmoPixelAt(*projection, origin, Vec3d::UnitX(), GizmoTranslateHandleUnits)) ==
          EditorViewportGizmoPart::TranslateX);
    CHECK(HitTestEditorViewportGizmo(
              *projection, translate,
              GizmoPixelAt(*projection, origin, Vec3d::UnitZ(), GizmoTranslateHandleUnits)) ==
          EditorViewportGizmoPart::TranslateZ);
    CHECK(HitTestEditorViewportGizmo(
              *projection, translate,
              GizmoPixelAt(*projection, origin, Vec3d(1.0, 0.0, 1.0) * 1.0, GizmoPlanarUnits)) ==
          EditorViewportGizmoPart::TranslateXZ);
    CHECK(HitTestEditorViewportGizmo(*projection, translate, Vec2d(5.0, 5.0)) ==
          EditorViewportGizmoPart::None);

    // Select: gizmo가 없어 이동 손잡이·원점 자리도 잡지 않는다(42.8절 5 개정 9 — UE WM_None).
    const EditorViewportGizmoState select = MakeGizmoState(EditorViewportGizmoMode::Select);
    CHECK(HitTestEditorViewportGizmo(
              *projection, select,
              GizmoPixelAt(*projection, origin, Vec3d::UnitX(), GizmoTranslateHandleUnits)) ==
          EditorViewportGizmoPart::None);
    CHECK(HitTestEditorViewportGizmo(*projection, select,
                                     GizmoPixelAt(*projection, origin, Vec3d::UnitX(), 0.0)) ==
          EditorViewportGizmoPart::None);

    // 회전: 카메라 쪽 고리 점은 그 고리다(다른 고리와 만나는 축 위 점은 피해 60° 자리). 고리 안 빈
    // 곳은 arcball이다(다른 것이 없을 때만).
    const EditorViewportGizmoState rotate = MakeGizmoState(EditorViewportGizmoMode::Rotate);
    const Vec3d toEye = (camera.perspective.location - origin).TryNormalize().Value();
    REQUIRE(toEye.y > 0.0);
    const Vec3d ringFront(0.5, 0.8660254037844386, 0.0);
    CHECK(HitTestEditorViewportGizmo(
              *projection, rotate, GizmoPixelAt(*projection, origin, ringFront, GizmoRingUnits)) ==
          EditorViewportGizmoPart::RotateZ);
    const Vec2d originPixel = *projection->WorldToPixel(origin);
    // 위에서 내려다보면 X·Y 고리는 원점을 지나는 선이고 Z 고리는 원이다 — 그 사이 빈 곳이
    // arcball이다.
    EditorViewportCamera above;
    above.perspective.location = Vec3d(0.0, 0.0, 1000.0);
    above.perspective.rotation = Rotator<double>(-89.0, 0.0, 0.0);
    auto aboveProjection = EditorViewportProjection::Make(above, GizmoTestSize);
    REQUIRE(aboveProjection);
    const Vec2d aboveOrigin = *aboveProjection->WorldToPixel(origin);
    CHECK(HitTestEditorViewportGizmo(*aboveProjection, rotate, aboveOrigin + Vec2d(40.0, 40.0)) ==
          EditorViewportGizmoPart::RotateArcball);
    CHECK(HitTestEditorViewportGizmo(*projection, rotate, Vec2d(5.0, 5.0)) ==
          EditorViewportGizmoPart::None);

    // 틀이 유한하지 않거나 눈 뒤면 아무것도 잡지 않는다.
    EditorViewportGizmoState behind =
        MakeGizmoState(EditorViewportGizmoMode::Translate,
                       camera.perspective.location - projection->Axes().forward * 100.0);
    CHECK(HitTestEditorViewportGizmo(*projection, behind, originPixel) ==
          EditorViewportGizmoPart::None);
}

TEST(EditorViewport_GizmoDrawsForegroundTriangles) {
    SystemAllocator allocator;
    const EditorViewportCamera camera;
    auto projection = EditorViewportProjection::Make(camera, GizmoTestSize);
    REQUIRE(projection);
    const EditorViewportGizmoMode modes[] = {EditorViewportGizmoMode::Translate,
                                             EditorViewportGizmoMode::Rotate,
                                             EditorViewportGizmoMode::Scale};
    for (const EditorViewportGizmoMode mode : modes) {
        SceneViewElements all(allocator);
        REQUIRE(AppendEditorViewportGizmo(*projection, MakeGizmoState(mode), all));
        CHECK(!all.Triangles(render::RenderDepthGroup::Foreground).IsEmpty());
        CHECK(all.Triangles(render::RenderDepthGroup::World).IsEmpty());
        CHECK(all.Lines(render::RenderDepthGroup::World).IsEmpty());

        // 끄는 중에는 잡은 부위만 그린다(42.8절 3).
        EditorViewportGizmoState dragging = MakeGizmoState(mode);
        dragging.active =
            mode == EditorViewportGizmoMode::Translate ? EditorViewportGizmoPart::TranslateX
            : mode == EditorViewportGizmoMode::Rotate  ? EditorViewportGizmoPart::RotateZ
                                                       : EditorViewportGizmoPart::ScaleX;
        SceneViewElements one(allocator);
        REQUIRE(AppendEditorViewportGizmo(*projection, dragging, one));
        const usize oneCount = one.Triangles(render::RenderDepthGroup::Foreground).Size();
        CHECK(oneCount > 0);
        CHECK(oneCount < all.Triangles(render::RenderDepthGroup::Foreground).Size());
    }

    // 눈 뒤 틀은 아무것도 더하지 않고 성공이다.
    SceneViewElements dots(allocator);
    REQUIRE(dots.AddPoint(render::RenderDepthGroup::Foreground, render::RenderSimplePoint{}));
    CHECK(!dots.IsEmpty());
    CHECK(dots.Points(render::RenderDepthGroup::Foreground).Size() == 1);
    CHECK(dots.Points(render::RenderDepthGroup::World).IsEmpty());
    dots.Clear();
    CHECK(dots.IsEmpty());

    SceneViewElements none(allocator);
    REQUIRE(AppendEditorViewportGizmo(
        *projection,
        MakeGizmoState(EditorViewportGizmoMode::Translate,
                       camera.perspective.location - projection->Axes().forward * 100.0),
        none));
    CHECK(none.IsEmpty());

    // Select 모드는 아무것도 더하지 않는다(42.8절 5 개정 9 — gizmo 없음, 원점 점도 없음).
    SceneViewElements select(allocator);
    REQUIRE(AppendEditorViewportGizmo(*projection, MakeGizmoState(EditorViewportGizmoMode::Select),
                                      select));
    CHECK(select.IsEmpty());
}

TEST(EditorViewport_GizmoDragTranslate) {
    const EditorViewportCamera camera;
    auto projection = EditorViewportProjection::Make(camera, GizmoTestSize);
    REQUIRE(projection);
    const Vec3d origin = Vec3d::Zero();
    const EditorViewportGizmoState state = MakeGizmoState(EditorViewportGizmoMode::Translate);

    // 축 이동은 축 위만 움직인다(화면 아래로 끌어도 X만 바뀐다).
    EditorViewportGizmoDrag drag;
    const Vec2d start =
        GizmoPixelAt(*projection, origin, Vec3d::UnitX(), GizmoTranslateHandleUnits);
    REQUIRE(drag.Begin(*projection, state, EditorViewportGizmoPart::TranslateX, start));
    CHECK(drag.IsActive());
    CHECK(drag.Part() == EditorViewportGizmoPart::TranslateX);
    EditorViewportGizmoDelta delta = drag.Update(start + Vec2d(40.0, 25.0));
    CHECK(delta.translation.x > 0.0);
    CHECK(delta.translation.y == 0.0);
    CHECK(delta.translation.z == 0.0);
    // 제자리로 돌아오면 변화가 없다(걸음 누적 없음).
    delta = drag.Update(start);
    CHECK(math::Abs(delta.translation.x) <= GizmoValueTolerance);
    drag.End();
    CHECK(!drag.IsActive());

    // 평면 XY 이동은 z를 두고, 끈 자리가 커서를 따라간다(위에서 내려다본 Top 직교).
    EditorViewportCamera top;
    top.type = EditorViewportType::Top;
    auto topProjection = EditorViewportProjection::Make(top, GizmoTestSize);
    REQUIRE(topProjection);
    const Vec2d planar =
        GizmoPixelAt(*topProjection, origin, Vec3d(1.0, 1.0, 0.0), GizmoPlanarUnits);
    REQUIRE(drag.Begin(*topProjection, state, EditorViewportGizmoPart::TranslateXY, planar));
    const Vec2d moved = planar + Vec2d(30.0, -12.0);
    delta = drag.Update(moved);
    CHECK(delta.translation.z == 0.0);
    const Ray<double> from = topProjection->PixelToRay(planar);
    const Ray<double> to = topProjection->PixelToRay(moved);
    const Vec3d expected = (to.origin - from.origin);
    CHECK(math::Abs(delta.translation.x - expected.x) <= 1.0e-6);
    CHECK(math::Abs(delta.translation.y - expected.y) <= 1.0e-6);
    drag.End();
}

TEST(EditorViewport_GizmoDragRotateFollowsCursor) {
    // 위에서 내려다본 원근에서 Z 고리를 잡고 끌면, 잡은 고리 점을 돌린 자리가 커서 방향이다.
    EditorViewportCamera camera;
    camera.perspective.location = Vec3d(0.0, 0.0, 1000.0);
    camera.perspective.rotation = Rotator<double>(-89.0, 0.0, 0.0);
    auto projection = EditorViewportProjection::Make(camera, GizmoTestSize);
    REQUIRE(projection);
    const Vec3d origin = Vec3d::Zero();
    const EditorViewportGizmoState state = MakeGizmoState(EditorViewportGizmoMode::Rotate);
    // 다른 고리와 만나는 축 위 점은 피한다(45°에서 135°로).
    constexpr double Diagonal = 0.7071067811865476;
    const Vec3d grabbed(Diagonal, Diagonal, 0.0);
    const Vec2d start = GizmoPixelAt(*projection, origin, grabbed, GizmoRingUnits);
    REQUIRE(HitTestEditorViewportGizmo(*projection, state, start) ==
            EditorViewportGizmoPart::RotateZ);

    EditorViewportGizmoDrag drag;
    REQUIRE(drag.Begin(*projection, state, EditorViewportGizmoPart::RotateZ, start));
    const Vec2d originPixel = *projection->WorldToPixel(origin);
    const Vec2d target =
        GizmoPixelAt(*projection, origin, Vec3d(-Diagonal, Diagonal, 0.0), GizmoRingUnits);
    const EditorViewportGizmoDelta delta = drag.Update(target);
    const Vec3d turned = delta.rotation.RotateVector(grabbed);
    CHECK(math::Abs(turned.z) <= 1.0e-6);
    const Vec2d turnedPixel = GizmoPixelAt(*projection, origin, turned, GizmoRingUnits);
    const Vec2d want = target - originPixel;
    const Vec2d got = turnedPixel - originPixel;
    CHECK(Dot(want, got) / (PixelLength(want) * PixelLength(got)) > 0.999);
    drag.End();
}

TEST(EditorViewport_GizmoDragScaleRatio) {
    // UE FromStart·Directional: 비 = 1 + 화면 방향으로 끈 거리 / (20 + 62 × 1.5)다(42.8절 4).
    const EditorViewportCamera camera;
    auto projection = EditorViewportProjection::Make(camera, GizmoTestSize);
    REQUIRE(projection);
    const Vec3d origin = Vec3d::Zero();
    const EditorViewportGizmoState state = MakeGizmoState(EditorViewportGizmoMode::Scale);
    const Vec2d originPixel = *projection->WorldToPixel(origin);

    // 균일: 방향은 화면 오른쪽 위다. 나눗수만큼 끌면 2, 반대로 절반이면 0.5, 직각이면 그대로다.
    const Vec2d upRight = Vec2d(1.0, -1.0) / math::Sqrt(2.0);
    const Vec2d downRight = Vec2d(1.0, 1.0) / math::Sqrt(2.0);
    EditorViewportGizmoDrag drag;
    const Vec2d start = originPixel + Vec2d(4.0, 3.0);
    REQUIRE(drag.Begin(*projection, state, EditorViewportGizmoPart::ScaleUniform, start));
    EditorViewportGizmoDelta delta = drag.Update(start + upRight * GizmoScaleDivisor);
    CHECK(math::Abs(delta.scale.x - 2.0) <= GizmoValueTolerance);
    CHECK(math::Abs(delta.scale.y - 2.0) <= GizmoValueTolerance);
    CHECK(math::Abs(delta.scale.z - 2.0) <= GizmoValueTolerance);
    CHECK(delta.translation == Vec3d::Zero());
    delta = drag.Update(start - upRight * (GizmoScaleDivisor * 0.5));
    CHECK(math::Abs(delta.scale.x - 0.5) <= GizmoValueTolerance);
    delta = drag.Update(start + downRight * 40.0);
    CHECK(math::Abs(delta.scale.x - 1.0) <= GizmoValueTolerance);
    // 제자리로 돌아오면 변화가 없다(걸음 누적 없음).
    delta = drag.Update(start);
    CHECK(delta.scale == Vec3d(1.0, 1.0, 1.0));
    drag.End();

    // 축: 그 축의 화면 방향으로 나눗수만큼 끌면 잡은 성분만 2다. 누른 자리는 상관없다(시작 기준).
    const Vec2d handle = GizmoPixelAt(*projection, origin, Vec3d::UnitX(), 62.0);
    const Vec2d alongX = (handle - originPixel) / PixelLength(handle - originPixel);
    REQUIRE(drag.Begin(*projection, state, EditorViewportGizmoPart::ScaleX, handle));
    delta = drag.Update(handle + alongX * GizmoScaleDivisor);
    CHECK(math::Abs(delta.scale.x - 2.0) <= GizmoValueTolerance);
    CHECK(delta.scale.y == 1.0);
    CHECK(delta.scale.z == 1.0);
    // 축에 직각으로 끈 만큼은 셈하지 않는다.
    delta = drag.Update(handle + Vec2d(-alongX.y, alongX.x) * 50.0);
    CHECK(math::Abs(delta.scale.x - 1.0) <= GizmoValueTolerance);
    drag.End();
    // 손잡이 머리가 아니라 축 몸통 가까이 눌러도 같은 거리면 같은 비다(원점 거리와 무관).
    const Vec2d nearer = GizmoPixelAt(*projection, origin, Vec3d::UnitX(), 30.0);
    REQUIRE(drag.Begin(*projection, state, EditorViewportGizmoPart::ScaleX, nearer));
    delta = drag.Update(nearer + alongX * GizmoScaleDivisor);
    CHECK(math::Abs(delta.scale.x - 2.0) <= GizmoValueTolerance);
    drag.End();

    // 평면 XY: 두 축 화면 방향 합(정규화)으로 끌면 두 성분이 함께 바뀌고 Z는 그대로다.
    const Vec2d handleY = GizmoPixelAt(*projection, origin, Vec3d::UnitY(), 62.0);
    const Vec2d alongY = (handleY - originPixel) / PixelLength(handleY - originPixel);
    const Vec2d sum = alongX + alongY;
    const Vec2d alongXY = sum / PixelLength(sum);
    const Vec2d planar = GizmoPixelAt(*projection, origin, Vec3d(1.0, 1.0, 0.0), GizmoPlanarUnits);
    REQUIRE(drag.Begin(*projection, state, EditorViewportGizmoPart::ScaleXY, planar));
    delta = drag.Update(planar + alongXY * GizmoScaleDivisor);
    CHECK(math::Abs(delta.scale.x - 2.0) <= GizmoValueTolerance);
    CHECK(math::Abs(delta.scale.y - 2.0) <= GizmoValueTolerance);
    CHECK(delta.scale.z == 1.0);
    drag.End();

    // 축이 눈과 나란하면(화면 방향 없음) 끌기를 시작하지 않는다.
    EditorViewportCamera alongView;
    alongView.perspective.location = Vec3d(-1000.0, 0.0, 0.0);
    alongView.perspective.rotation = Rotator<double>(0.0, 0.0, 0.0);
    auto axial = EditorViewportProjection::Make(alongView, GizmoTestSize);
    REQUIRE(axial);
    CHECK(
        !drag.Begin(*axial, state, EditorViewportGizmoPart::ScaleX, *axial->WorldToPixel(origin)));
    CHECK(!drag.IsActive());
}

TEST(EditorViewport_GizmoHidesAxisAlongView) {
    // X 축과 보는 방향의 cos이 0.998 이상이면 X 손잡이를 그리지 않는다(UE
    // DefaultViewDependentAxialMaxCosAngleTol). 3.1°(cos 0.99854)는 숨고 4.05°(cos 0.99750)는
    // 보인다 — 평면 손잡이는 두 각에서 같다(Y 법선 cos 0.054·0.071 모두 0.052 위).
    SystemAllocator allocator;
    const double yaws[] = {3.1, 4.05};
    usize counts[2] = {};
    for (usize index = 0; index < 2; ++index) {
        const double radians = math::DegreesToRadians(yaws[index]);
        EditorViewportCamera camera;
        camera.perspective.location = Vec3d(math::Cos(radians), math::Sin(radians), 0.0) * -1000.0;
        camera.perspective.rotation = Rotator<double>(0.0, yaws[index], 0.0);
        auto projection = EditorViewportProjection::Make(camera, GizmoTestSize);
        REQUIRE(projection);
        SceneViewElements out(allocator);
        REQUIRE(AppendEditorViewportGizmo(*projection,
                                          MakeGizmoState(EditorViewportGizmoMode::Translate), out));
        counts[index] = out.Triangles(render::RenderDepthGroup::Foreground).Size();
    }

    CHECK(counts[0] > 0);
    CHECK(counts[1] > counts[0]);
}

} // namespace editor_viewport_gizmo_tests_file
