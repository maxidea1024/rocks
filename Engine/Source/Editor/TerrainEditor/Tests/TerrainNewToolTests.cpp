// 새 지형 도구 시험이다(Docs/Design/Terrain 7.9.8절 — 에디터 데이터 빌드): 테두리 잡기, 변과 모서리
// 끌기(반대쪽은 제자리, 상한, 하한), 취소와 undo, gizmo 끌기, 미리보기 선.
#include <Base/Compiler.h>
#include <Base/InitializerList.h>

#if ROCKS_WITH_EDITOR_DATA
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorFramework/Rendering/SceneViewElements.h>
#include <EditorViewport/EditorViewportCamera.h>
#include <EditorViewport/EditorViewportGizmoTarget.h>
#include <EditorViewport/EditorViewportInteraction.h>
#include <EditorViewport/EditorViewportProjection.h>
#include <TerrainEditor/Tools/TerrainToolDocument.h>
#include <TerrainEditor/Tools/TerrainToolSettings.generated.h>
#include <TestSupport/Test.h>
#include <World/World.h>

#include "../Private/Tools/TerrainNewPreview.h"
#include "../Private/Tools/TerrainNewTool.h"
#include "TerrainEditorServiceTestSupport.h"

namespace rocks::test::terrain_editor::new_tool_tests_file {

using namespace service_support;
using editor::EditorViewportCamera;
using editor::EditorViewportGizmoDelta;
using editor::EditorViewportGizmoPart;
using editor::EditorViewportProjection;

namespace {

constexpr IntVec2 NewTestPixels{800, 600};
// 한 픽셀이 100 cm인 위에서 본 화면이다. component 하나(63 quad × 100 cm)가 63픽셀이다.
constexpr double NewTestUnitsPerPixel = 100.0;
constexpr double NewTestCell = 6300.0;
constexpr IntVec2 NewTestCount{4, 3};
constexpr double NewTestTolerance = 1e-6;

bool NearlyEqual(double left, double right) noexcept {
    return math::Abs(left - right) <= NewTestTolerance * (1.0 + math::Abs(right));
}

// 위에서 내려다보는 화면과 4 × 3 새 지형이다.
struct NewToolScene {
    explicit NewToolScene(AssetEnv& env) noexcept : document(env.allocator), tool(document) {
        EditorViewportCamera camera;
        camera.type = editor::EditorViewportType::Top;
        camera.orthoZoom = NewTestUnitsPerPixel * editor::EditorViewportOrthoZoomDivisor;
        projection = EditorViewportProjection::Make(camera, NewTestPixels);
        const auto fill = [](TerrainToolSettings& settings) noexcept {
            settings.componentCount = NewTestCount;
        };
        ready = projection && RegisterWorldTypes(env.modules).IsOk() &&
                ServiceRegisterTerrainTypes(env.modules) &&
                document.Start(env.types, &env.names, TerrainToolDocument::Fill::CreateLambda(fill))
                    .IsOk();
    }

    TerrainNewPlacement Placement() noexcept {
        TerrainNewPlacement placement;
        auto borrow = document.Read();
        CHECK(borrow);
        if (borrow) {
            if (auto settings = borrow.Value().Get()) {
                const TerrainToolSettings& value = *settings.Value();
                placement = {.componentCount = value.componentCount,
                             .location = value.location,
                             .rotation = value.rotation,
                             .scale = value.scale};
            }
        }

        return placement;
    }

    // 원점에서 component 단위로 (x, y) 떨어진 자리의 픽셀이다.
    Vec2d Pixel(double x, double y) noexcept {
        const Optional<Vec2d> pixel =
            projection->WorldToPixel(Vec3d(x * NewTestCell, y * NewTestCell, 0.0));
        CHECK(pixel);
        return pixel ? *pixel : Vec2d();
    }

    TerrainToolDocument document;
    TerrainNewTool tool;
    Optional<EditorViewportProjection> projection;
    bool ready = false;
};

} // namespace

TEST(TerrainNewTool_FindGrab) {
    AssetEnv env;
    REQUIRE(env.Ready());
    NewToolScene scene(env);
    REQUIRE(scene.ready);
    const auto grab = [&](double x, double y) noexcept {
        return scene.tool.FindGrab(*scene.projection, scene.Pixel(x, y));
    };

    CHECK(grab(0.0, 0.0).IsNone());
    // 바깥 칸의 1/3 안이 잡힌다.
    CHECK(grab(1.75, 0.0).x == 1 && grab(1.75, 0.0).y == 0);
    CHECK(grab(1.6, 0.0).IsNone());
    CHECK(grab(-1.75, 0.0).x == -1);
    CHECK(grab(0.0, 1.25).y == 1 && grab(0.0, -1.25).y == -1);
    // 모서리는 두 변이다.
    CHECK(grab(1.9, -1.4).x == 1 && grab(1.9, -1.4).y == -1);
    // 변 밖은 여덟 픽셀(여기서 0.127칸)까지다.
    CHECK(grab(2.1, 0.0).x == 1);
    CHECK(grab(2.2, 0.0).IsNone());
    // 변의 연장선 위는 미리보기 밖이다.
    CHECK(grab(1.75, 5.0).IsNone());
}

TEST(TerrainNewTool_DragEdgeKeepsOpposite) {
    AssetEnv env;
    REQUIRE(env.Ready());
    NewToolScene scene(env);
    REQUIRE(scene.ready);

    REQUIRE(scene.tool.Press(*scene.projection, scene.Pixel(1.9, 0.0)));
    CHECK(scene.tool.IsDragging());
    scene.tool.Drag(*scene.projection, scene.Pixel(3.0, 0.3));
    scene.tool.Drag(*scene.projection, scene.Pixel(4.0, 0.3));
    scene.tool.Release();
    CHECK(!scene.tool.IsDragging());
    TerrainNewPlacement now = scene.Placement();
    CHECK(now.componentCount == IntVec2(6, 3));
    // 왼쪽 변(−2칸)이 제자리다: 가운데가 한 칸 옮겨 간다.
    CHECK(NearlyEqual(now.location.x, NewTestCell) && NearlyEqual(now.location.y, 0.0));
    CHECK(scene.document.History().UndoCount() == 1);
    REQUIRE(scene.document.History().Undo());
    now = scene.Placement();
    CHECK(now.componentCount == NewTestCount && NearlyEqual(now.location.x, 0.0));

    // 작은 쪽 모서리는 두 축을 함께 바꾸고, 반대쪽으로 넘어가도 한 칸은 남는다.
    REQUIRE(scene.tool.Press(*scene.projection, scene.Pixel(-1.9, -1.4)));
    scene.tool.Drag(*scene.projection, scene.Pixel(3.5, -2.5));
    scene.tool.Release();
    now = scene.Placement();
    CHECK(now.componentCount == IntVec2(1, 4));
    CHECK(NearlyEqual(now.location.x, 1.5 * NewTestCell));
    CHECK(NearlyEqual(now.location.y, -0.5 * NewTestCell));
}

// 변이나 모서리 하나를 두 칸 밖으로 끌고, 반대쪽 모서리가 제자리인지 본다.
void CheckGrabbedSide(NewToolScene& scene, int32 x, int32 y) noexcept {
    const TerrainNewPlacement before = scene.Placement();
    const Transform frame = TerrainNewPreview::Frame(before);
    const double cell = 63.0;
    const double halfX = 0.5 * before.componentCount.x;
    const double halfY = 0.5 * before.componentCount.y;
    const auto pixel = [&](double atX, double atY) noexcept {
        const Optional<Vec2d> found = scene.projection->WorldToPixel(
            frame.TransformPoint(Vec3d(atX * cell, atY * cell, 0.0)));
        CHECK(found);
        return found ? *found : Vec2d();
    };

    REQUIRE(scene.tool.Press(*scene.projection, pixel(x * (halfX - 0.1), y * (halfY - 0.1))));
    scene.tool.Drag(*scene.projection, pixel(x * (halfX + 1.9), y * (halfY + 1.9)));
    scene.tool.Release();
    const TerrainNewPlacement after = scene.Placement();
    CHECK(after.componentCount == IntVec2(before.componentCount.x + (x != 0 ? 2 : 0),
                                          before.componentCount.y + (y != 0 ? 2 : 0)));
    const Vec3d still = frame.TransformPoint(Vec3d(-x * halfX * cell, -y * halfY * cell, 0.0));
    const Vec3d now = TerrainNewPreview::Frame(after).TransformPoint(Vec3d(
        -0.5 * x * after.componentCount.x * cell, -0.5 * y * after.componentCount.y * cell, 0.0));
    CHECK(math::Abs(still.x - now.x) < 1e-3 && math::Abs(still.y - now.y) < 1e-3);
    REQUIRE(scene.document.History().Undo());
}

TEST(TerrainNewTool_DragEverySide) {
    AssetEnv env;
    REQUIRE(env.Ready());
    NewToolScene scene(env);
    REQUIRE(scene.ready);

    // 곧은 것, 돌린 것, 음수이고 서로 다른 크기를 차례로 본다.
    const TerrainNewPlacement placements[] = {{.componentCount = NewTestCount,
                                               .location = Vec3d(),
                                               .rotation = 0.0,
                                               .scale = Vec3d(100.0, 100.0, 100.0)},
                                              {.componentCount = NewTestCount,
                                               .location = Vec3d(300.0, -200.0, 50.0),
                                               .rotation = 30.0,
                                               .scale = Vec3d(100.0, 100.0, 100.0)},
                                              {.componentCount = NewTestCount,
                                               .location = Vec3d(),
                                               .rotation = -120.0,
                                               .scale = Vec3d(-80.0, 60.0, 100.0)}};
    for (const TerrainNewPlacement& placement : placements) {
        REQUIRE(scene.document.SetPlacement(placement));
        for (int32 y = -1; y <= 1; ++y) {
            for (int32 x = -1; x <= 1; ++x) {
                if (x != 0 || y != 0) {
                    CheckGrabbedSide(scene, x, y);
                }
            }
        }
    }
}

TEST(TerrainNewTool_ClickFarAwayKeepsCount) {
    AssetEnv env;
    REQUIRE(env.Ready());
    NewToolScene scene(env);
    REQUIRE(scene.ready);
    REQUIRE(scene.document.SetPlacement({.componentCount = IntVec2(8, 8),
                                         .location = {},
                                         .rotation = 0.0,
                                         .scale = Vec3d(100.0, 100.0, 100.0)}));
    const usize undos = scene.document.History().UndoCount();

    // component 하나가 10픽셀이다. 잡히는 여덟 픽셀이 반 칸보다 넓다.
    EditorViewportCamera camera;
    camera.type = editor::EditorViewportType::Top;
    camera.orthoZoom = NewTestCell / 10.0 * editor::EditorViewportOrthoZoomDivisor;
    scene.projection = EditorViewportProjection::Make(camera, NewTestPixels);
    REQUIRE(scene.projection);
    for (const double at : {3.3, 4.7}) {
        REQUIRE(scene.tool.Press(*scene.projection, scene.Pixel(at, 0.0)));
        scene.tool.Drag(*scene.projection, scene.Pixel(at, 0.0));
        scene.tool.Release();
        CHECK(scene.Placement().componentCount == IntVec2(8, 8));
        CHECK(scene.document.History().UndoCount() == undos);
        // 한 칸만큼 끌면 한 칸 바뀐다.
        REQUIRE(scene.tool.Press(*scene.projection, scene.Pixel(at, 0.0)));
        scene.tool.Drag(*scene.projection, scene.Pixel(at + 1.0, 0.0));
        CHECK(scene.Placement().componentCount == IntVec2(9, 8));
        scene.tool.Cancel();
    }
}

TEST(TerrainNewTool_DragInPerspective) {
    AssetEnv env;
    REQUIRE(env.Ready());
    NewToolScene scene(env);
    REQUIRE(scene.ready);
    EditorViewportCamera camera;
    camera.type = editor::EditorViewportType::Perspective;
    camera.perspective.location = Vec3d(-30000.0, 0.0, 25000.0);
    camera.perspective.rotation = Rotator<double>(-40.0, 0.0, 0.0);
    scene.projection = EditorViewportProjection::Make(camera, NewTestPixels);
    REQUIRE(scene.projection);
    CheckGrabbedSide(scene, 1, 0);
    CheckGrabbedSide(scene, -1, 0);
    CheckGrabbedSide(scene, 0, 1);

    // 지평선 위로 끌면 앞 값을 지킨다.
    REQUIRE(scene.tool.Press(*scene.projection, scene.Pixel(1.9, 0.0)));
    scene.tool.Drag(*scene.projection, scene.Pixel(3.0, 0.0));
    const IntVec2 count = scene.Placement().componentCount;
    scene.tool.Drag(*scene.projection, Vec2d(0.5 * NewTestPixels.x, -5000.0));
    CHECK(scene.Placement().componentCount == count);
    scene.tool.Cancel();
}

TEST(TerrainNewTool_DragStopsAtLimit) {
    AssetEnv env;
    REQUIRE(env.Ready());
    NewToolScene scene(env);
    REQUIRE(scene.ready);

    REQUIRE(scene.tool.Press(*scene.projection, scene.Pixel(1.9, 0.0)));
    scene.tool.Drag(*scene.projection, scene.Pixel(5000.0, 0.0));
    const int32 most = TerrainSizing::MaxComponentCount(63);
    CHECK(scene.Placement().componentCount == IntVec2(most, 3));
    // 끝에서 돌아오면 포인터 자리로 바로 돌아온다.
    scene.tool.Drag(*scene.projection, scene.Pixel(2.0, 0.0));
    CHECK(scene.Placement().componentCount == NewTestCount);
    scene.tool.Cancel();
    CHECK(scene.document.History().UndoCount() == 0);
}

TEST(TerrainNewTool_CancelRestores) {
    AssetEnv env;
    REQUIRE(env.Ready());
    NewToolScene scene(env);
    REQUIRE(scene.ready);

    REQUIRE(scene.tool.Press(*scene.projection, scene.Pixel(1.9, 0.0)));
    scene.tool.Drag(*scene.projection, scene.Pixel(4.0, 0.0));
    CHECK(scene.Placement().componentCount.x == 6);
    scene.tool.Cancel();
    CHECK(!scene.tool.IsDragging());
    CHECK(scene.Placement().componentCount == NewTestCount);
    CHECK(NearlyEqual(scene.Placement().location.x, 0.0));
    CHECK(scene.document.History().UndoCount() == 0);
    // 잡지 못한 누름은 시작하지 않는다.
    CHECK(!scene.tool.Press(*scene.projection, scene.Pixel(0.0, 0.0)));
}

TEST(TerrainNewTool_Gizmo) {
    AssetEnv env;
    REQUIRE(env.Ready());
    NewToolScene scene(env);
    REQUIRE(scene.ready);
    TerrainNewTool& tool = scene.tool;

    // 지형은 기울이지 않는다.
    CHECK(!tool.AllowsPart(EditorViewportGizmoPart::RotateX));
    CHECK(!tool.AllowsPart(EditorViewportGizmoPart::RotateY));
    CHECK(tool.AllowsPart(EditorViewportGizmoPart::RotateZ));
    CHECK(tool.AllowsPart(EditorViewportGizmoPart::TranslateZ));

    REQUIRE(tool.Begin(EditorViewportGizmoPart::TranslateX, {}));
    EditorViewportGizmoDelta moved;
    moved.translation = Vec3d(500.0, 0.0, 250.0);
    CHECK(tool.Apply(moved));
    tool.End();
    CHECK(NearlyEqual(scene.Placement().location.x, 500.0));
    CHECK(NearlyEqual(scene.Placement().location.z, 250.0));

    REQUIRE(tool.Begin(EditorViewportGizmoPart::RotateZ, {}));
    EditorViewportGizmoDelta turned;
    turned.rotation = Rotator<double>(0.0, 30.0, 0.0).ToQuaternion();
    CHECK(tool.Apply(turned));
    tool.End();
    CHECK(math::Abs(scene.Placement().rotation - 30.0) < 1e-3);

    // 한 축만 끌어도 X와 Y가 같이 커진다. 0이 되는 걸음은 쓰지 않는다.
    REQUIRE(tool.Begin(EditorViewportGizmoPart::ScaleX, {}));
    EditorViewportGizmoDelta scaled;
    scaled.scale = Vec3d(2.0, 1.0, 1.0);
    CHECK(tool.Apply(scaled));
    scaled.scale = Vec3d(0.0, 1.0, 1.0);
    CHECK(tool.Apply(scaled));
    tool.End();
    CHECK(NearlyEqual(scene.Placement().scale.x, 200.0));
    CHECK(NearlyEqual(scene.Placement().scale.y, 200.0));
    CHECK(NearlyEqual(scene.Placement().scale.z, 100.0));
    CHECK(scene.document.History().UndoCount() == 3);
}

TEST(TerrainNewTool_PreviewLines) {
    AssetEnv env;
    REQUIRE(env.Ready());
    NewToolScene scene(env);
    REQUIRE(scene.ready);

    // 한 quad가 한 픽셀이면 quad 선이 없다: 바깥 변과 component 경계만이라 수가 적다.
    editor::SceneViewElements far(env.allocator);
    REQUIRE(scene.tool.AppendElements(*scene.projection, false, far));
    const usize farLines = far.Lines(render::RenderDepthGroup::World).Size() +
                           far.Lines(render::RenderDepthGroup::Foreground).Size();
    CHECK(farLines > 0 && farLines < 100);

    // 가까이 보면 quad 선이 더해진다.
    EditorViewportCamera camera;
    camera.type = editor::EditorViewportType::Top;
    camera.orthoZoom = 10.0 * editor::EditorViewportOrthoZoomDivisor;
    const auto close = EditorViewportProjection::Make(camera, NewTestPixels);
    REQUIRE(close);
    editor::SceneViewElements near(env.allocator);
    REQUIRE(scene.tool.AppendElements(*close, false, near));
    // quad 선만 장면에 가려진다.
    CHECK(far.Lines(render::RenderDepthGroup::World).IsEmpty());
    CHECK(!near.Lines(render::RenderDepthGroup::World).IsEmpty());
    const usize nearLines = near.Lines(render::RenderDepthGroup::World).Size() +
                            near.Lines(render::RenderDepthGroup::Foreground).Size();
    CHECK(nearLines > farLines);
}

} // namespace rocks::test::terrain_editor::new_tool_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
