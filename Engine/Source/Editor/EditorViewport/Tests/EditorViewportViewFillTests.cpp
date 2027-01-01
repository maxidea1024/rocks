#include <Core/Math/MathUtility.h>
#include <EditorFramework/Rendering/SceneViewTarget.h>
#include <EditorViewport/EditorViewportViewFill.h>
#include <Platform/PlatformMath.h>
#include <TestSupport/Test.h>
#include <World/Camera/NearClipPlane.h>

// 편집 viewport view 채우기 시험이다(Docs/Design/RocksStrata 37.11절 4·5·7): 원근·직교 ViewDesc 값,
// 크기 0·빈 target 거절, 물리 화소 반올림, Frame Selected(원근 거리·종횡비, 직교 30r·확대 유지·
// 크기 모름·범위 자르기·최소 반경).

using namespace rocks;

namespace editor_viewport_view_fill_tests_file {

using editor::EditorViewportCamera;
using editor::EditorViewportFocusPadding;
using editor::EditorViewportType;
using editor::EditorViewportViewInput;
using editor::FillEditorViewportCamera;
using editor::FillEditorViewportView;
using editor::FrameEditorViewportBox;

namespace {

constexpr double FillTolerance = 1.0e-6;

bool Near(double a, double b, double tolerance = FillTolerance) noexcept {
    return math::Abs(a - b) <= tolerance;
}

bool NearVec(const Vec3d& a, const Vec3d& b, double tolerance = FillTolerance) noexcept {
    return Near(a.x, b.x, tolerance) && Near(a.y, b.y, tolerance) && Near(a.z, b.z, tolerance);
}

EditorViewportViewInput SampleInput() noexcept {
    EditorViewportViewInput input;
    input.id = render::ViewId{SlotHandle{1, 1}};
    input.size = IntVec2(800, 600);
    input.target = render::RenderHandle{SlotHandle{3, 2}};
    input.frameIndex = 7;
    input.cut = true;
    return input;
}

} // namespace

// 카메라만 채우면 카메라와 투영, 크기가 같고 나머지 칸은 그대로다.
TEST(EditorViewport_FillCameraOnly) {
    const EditorViewportCamera camera;
    render::ViewDesc whole;
    REQUIRE(FillEditorViewportView(camera, SampleInput(), whole));
    render::ViewDesc view;
    view.frameIndex = 5;
    CHECK(!FillEditorViewportCamera(camera, IntVec2(800, 0), view));
    CHECK(view.renderSize == IntVec2());
    REQUIRE(FillEditorViewportCamera(camera, IntVec2(800, 600), view));
    CHECK((view.cameraLocation == whole.cameraLocation &&
           view.cameraRotation == whole.cameraRotation && view.projection == whole.projection));
    CHECK((view.horizontalFov == whole.horizontalFov && view.nearPlane == whole.nearPlane));
    CHECK((view.renderSize == whole.renderSize && view.bufferSize == whole.bufferSize));
    CHECK((view.frameIndex == 5 && !view.cut && !view.editorView && !(view.id == whole.id)));
    CHECK(view.outputTargetSize == IntVec2());
}

TEST(EditorViewport_FillPerspective) {
    const EditorViewportCamera camera;
    render::ViewDesc view;
    REQUIRE(FillEditorViewportView(camera, SampleInput(), view));
    CHECK(view.id == (render::ViewId{SlotHandle{1, 1}}));
    CHECK(view.editorView);
    CHECK(view.projection == render::ViewProjection::Perspective);
    CHECK(view.cameraLocation == Vec3d(0.0, 1024.0, 512.0));
    CHECK(view.cameraRotation.pitch == -15.0);
    CHECK(view.cameraRotation.yaw == -90.0);
    CHECK(Near(view.horizontalFov, 1.5707963267948966));
    CHECK(view.nearPlane == 10.0);
    CHECK(view.renderSize == IntVec2(800, 600));
    CHECK(view.bufferSize == IntVec2(800, 600));
    CHECK(view.outputTargetSize == IntVec2(800, 600));
    CHECK(view.outputTarget.slot == (SlotHandle{3, 2}));
    CHECK(view.frameIndex == 7u);
    CHECK(view.cut);
    CHECK(view.viewMode == render::RenderViewMode::Lit);
    CHECK(!view.fixedExposure);

    // 화각을 바꾸면 라디안으로 옮긴다. 게임 view로도 채울 수 있다. 보기 모드를 싣는다.
    EditorViewportCamera narrow;
    narrow.fovDegrees = 60.0;
    narrow.nearPlane = 1.0;
    EditorViewportViewInput input = SampleInput();
    input.editorView = false;
    input.cut = false;
    input.viewMode = render::RenderViewMode::DetailLighting;
    input.visualization =
        editor::EditorViewportVisualization::Of(render::PolyteVisualization::Mask);
    input.pointerPixel = IntVec2(12, 34);
    REQUIRE(FillEditorViewportView(narrow, input, view));
    CHECK(view.nearPlane == 1.0);
    CHECK(Near(view.horizontalFov, 1.0471975511965976));
    CHECK(!view.editorView);
    CHECK(!view.cut);
    CHECK(view.viewMode == render::RenderViewMode::DetailLighting);
    CHECK(view.polyteVisualization == render::PolyteVisualization::Mask);
    CHECK(view.layeredVisualizationPixel == IntVec2(12, 34));
}

// 노출 덮어쓰기는 편집 view에만 실린다(렌더러 51.4.6절 PP1f5).
TEST(EditorViewport_FillExposure) {
    const EditorViewportCamera camera;
    render::ViewDesc view;
    EditorViewportViewInput input = SampleInput();
    input.exposure = {.fixed = true, .ev100 = 8.5f};
    REQUIRE(FillEditorViewportView(camera, input, view));
    CHECK(view.fixedExposure);
    CHECK(view.fixedExposureEv100 == 8.5f);

    // 게임 view와 게임 설정은 고정하지 않는다(앞 값이 남지 않는다).
    input.editorView = false;
    REQUIRE(FillEditorViewportView(camera, input, view));
    CHECK(!view.fixedExposure);
    input.editorView = true;
    input.exposure.fixed = false;
    view.fixedExposure = true;
    REQUIRE(FillEditorViewportView(camera, input, view));
    CHECK(!view.fixedExposure);
}

// 원근 view의 near clip은 전역 값이다(UE FEditorViewportClient::GetNearClipPlane). 앞 값은 남지
// 않는다.
TEST(EditorViewport_FillNearClipPlane) {
    const EditorViewportCamera camera;
    render::ViewDesc view;
    view.nearPlane = 3.0;
    REQUIRE(FillEditorViewportView(camera, SampleInput(), view));
    CHECK(view.nearPlane == GlobalPerspectiveNearClipPlane());
}

TEST(EditorViewport_FillOrtho) {
    EditorViewportCamera camera;
    camera.type = EditorViewportType::Top;
    render::ViewDesc view;
    REQUIRE(FillEditorViewportView(camera, SampleInput(), view));
    CHECK(view.projection == render::ViewProjection::Orthographic);
    CHECK(view.cameraRotation.pitch == -90.0);
    CHECK(view.cameraRotation.yaw == 180.0);
    // 위에서 보는 카메라를 앞(−Z) 반대로 1048576 cm 물린다 — near 0·far 2배로 앞뒤가 다 보인다.
    CHECK(NearVec(view.cameraLocation, Vec3d(0.0, 0.0, 1048576.0)));
    CHECK(view.orthoNearPlane == 0.0);
    CHECK(view.orthoFarPlane == 2097152.0);
    // 폭은 화소당 길이(10000 / 7500) × 800이다.
    CHECK(Near(view.orthoWidth, 800.0 * 10000.0 / 7500.0));

    // 직교 위치를 옮기면 물린 위치도 따라간다.
    camera.type = EditorViewportType::Left;
    camera.ortho.location = Vec3d(10.0, 20.0, 30.0);
    camera.orthoZoom = 7500.0;
    REQUIRE(FillEditorViewportView(camera, SampleInput(), view));
    CHECK(NearVec(view.cameraLocation, Vec3d(10.0, 20.0 + 1048576.0, 30.0)));
    CHECK(Near(view.orthoWidth, 800.0));
}

TEST(EditorViewport_FillRejects) {
    const EditorViewportCamera camera;
    render::ViewDesc view;
    view.frameIndex = 99;

    EditorViewportViewInput input = SampleInput();
    input.size = IntVec2(0, 600);
    CHECK(!FillEditorViewportView(camera, input, view));
    input.size = IntVec2(800, -1);
    CHECK(!FillEditorViewportView(camera, input, view));
    input = SampleInput();
    input.target = render::RenderHandle{};
    CHECK(!FillEditorViewportView(camera, input, view));
    // 거절하면 view를 건드리지 않는다.
    CHECK(view.frameIndex == 99u);
    CHECK(view.id.IsNull());
}

TEST(EditorViewport_PixelSize) {
    CHECK(editor::SceneViewPixelSize(Vec2(101.0f, 51.0f), 1.5f) == IntVec2(152, 77));
    CHECK(editor::SceneViewPixelSize(Vec2(320.0f, 240.0f), 1.0f) == IntVec2(320, 240));
    CHECK(editor::SceneViewPixelSize(Vec2(10.4f, 10.6f), 1.0f) == IntVec2(10, 11));
    CHECK(editor::SceneViewPixelSize(Vec2(320.0f, 240.0f), 0.0f) == IntVec2());
    CHECK(editor::SceneViewPixelSize(Vec2(320.0f, 240.0f), -1.0f) == IntVec2());
    CHECK(editor::SceneViewPixelSize(Vec2(320.0f, 240.0f),
                                     platform::PlatformMath::QuietNaN<float>()) == IntVec2());
    CHECK(editor::SceneViewPixelSize(Vec2(-5.0f, 240.0f), 1.0f) == IntVec2(0, 240));
    CHECK(editor::SceneViewPixelSize(Vec2(platform::PlatformMath::QuietNaN<float>(), 8.0f), 1.0f) ==
          IntVec2(0, 8));
    // int32 끝을 넘지 않는다.
    CHECK(editor::SceneViewPixelSize(Vec2(3.0e9f, 1.0f), 1.0f).x == 2147483647);
}

TEST(EditorViewport_FramePerspective) {
    const EditorViewportCamera camera;
    const Vec3d forward = camera.perspective.rotation.Vector();
    const Vec3d center(100.0, 0.0, 0.0);

    // |extent| = 50, 가로가 넓으면(4:3) 반경 × 종횡비, 화각 90°라 거리 = 반경 × 여백 1.5다(UE는
    // 반경 — 37.15절 4).
    const auto framed =
        FrameEditorViewportBox(camera, center, Vec3d(30.0, 40.0, 0.0), IntVec2(800, 600), false);
    REQUIRE(framed);
    CHECK(EditorViewportFocusPadding == 1.5);
    const double wideRadius = 50.0 * 800.0 / 600.0 * EditorViewportFocusPadding;
    CHECK(framed.Value().perspective.lookAt == center);
    CHECK(NearVec(framed.Value().perspective.location, center - forward * wideRadius));
    // 회전·직교 값은 그대로다.
    CHECK(framed.Value().perspective.rotation.yaw == -90.0);
    CHECK(framed.Value().orthoZoom == camera.orthoZoom);

    // 세로가 넓거나 크기를 모르면 반경 그대로다.
    const auto tall =
        FrameEditorViewportBox(camera, center, Vec3d(30.0, 40.0, 0.0), IntVec2(600, 800), false);
    REQUIRE(tall);
    CHECK(NearVec(tall.Value().perspective.location,
                  center - forward * (50.0 * EditorViewportFocusPadding)));
    const auto unsized =
        FrameEditorViewportBox(camera, center, Vec3d(30.0, 40.0, 0.0), IntVec2(), false);
    REQUIRE(unsized);
    CHECK(NearVec(unsized.Value().perspective.location,
                  center - forward * (50.0 * EditorViewportFocusPadding)));

    // 작은 상자는 최소 반경 10이다. 화각 60°면 거리 = 반경 / tan 30°.
    EditorViewportCamera narrow;
    narrow.fovDegrees = 60.0;
    const auto point = FrameEditorViewportBox(narrow, center, Vec3d(), IntVec2(400, 400), false);
    REQUIRE(point);
    CHECK(NearVec(point.Value().perspective.location,
                  center - forward * (10.0 / 0.57735026918962573 * EditorViewportFocusPadding)));
}

TEST(EditorViewport_FrameOrtho) {
    EditorViewportCamera camera;
    camera.type = EditorViewportType::Top;
    camera.orthoZoom = 4321.0;
    const Vec3d center(5.0, 6.0, 7.0);

    // 직교는 위치를 가운데로, 확대는 30 × 반경(종횡비와 무관)이다.
    const auto framed =
        FrameEditorViewportBox(camera, center, Vec3d(30.0, 40.0, 0.0), IntVec2(800, 600), false);
    REQUIRE(framed);
    CHECK(framed.Value().ortho.location == center);
    CHECK(framed.Value().ortho.lookAt == center);
    CHECK(Near(framed.Value().orthoZoom, 1500.0));
    CHECK(framed.Value().perspective.location == camera.perspective.location);

    // Ctrl은 확대를 그대로 둔다.
    const auto kept =
        FrameEditorViewportBox(camera, center, Vec3d(30.0, 40.0, 0.0), IntVec2(800, 600), true);
    REQUIRE(kept);
    CHECK(kept.Value().ortho.location == center);
    CHECK(kept.Value().orthoZoom == 4321.0);

    // 크기를 모르면 기본 확대, 너무 크면 끝으로 자른다, 점은 최소 반경 10(= 300)이다.
    const auto unsized =
        FrameEditorViewportBox(camera, center, Vec3d(30.0, 40.0, 0.0), IntVec2(), false);
    REQUIRE(unsized);
    CHECK(unsized.Value().orthoZoom == 10000.0);
    const auto huge =
        FrameEditorViewportBox(camera, center, Vec3d(1.0e30, 0.0, 0.0), IntVec2(800, 600), false);
    REQUIRE(huge);
    CHECK(huge.Value().orthoZoom == 1.0e25);
    const auto point = FrameEditorViewportBox(camera, center, Vec3d(), IntVec2(800, 600), false);
    REQUIRE(point);
    CHECK(Near(point.Value().orthoZoom, 300.0));
}

TEST(EditorViewport_FrameRejectsNonFinite) {
    // 중심·반 크기·화각이 유한하지 않거나 거리가 넘치면 InvalidArgument다(조용히 바꾸지 않는다).
    const double nan = platform::PlatformMath::QuietNaN<double>();
    const double infinity = platform::PlatformMath::Infinity<double>();
    const EditorViewportCamera camera;
    const auto badCenter = FrameEditorViewportBox(camera, Vec3d(nan, 0.0, 0.0),
                                                  Vec3d(1.0, 1.0, 1.0), IntVec2(8, 8), false);
    CHECK(!badCenter);
    CHECK(badCenter.Error() == ErrorCode::InvalidArgument);
    CHECK(
        !FrameEditorViewportBox(camera, Vec3d(), Vec3d(0.0, infinity, 0.0), IntVec2(8, 8), false));
    CHECK(!FrameEditorViewportBox(camera, Vec3d(), Vec3d(1.0e300, 1.0e300, 0.0), IntVec2(8, 8),
                                  false));
    EditorViewportCamera badFov;
    badFov.fovDegrees = nan;
    CHECK(!FrameEditorViewportBox(badFov, Vec3d(), Vec3d(1.0, 1.0, 1.0), IntVec2(8, 8), false));
    // 원근 거리가 double을 넘치면(화각 0에 가까움) 거부한다.
    EditorViewportCamera flat;
    flat.fovDegrees = 0.0;
    CHECK(!FrameEditorViewportBox(flat, Vec3d(), Vec3d(1.0, 1.0, 1.0), IntVec2(8, 8), false));
}

} // namespace editor_viewport_view_fill_tests_file
