#include <EditorViewport/EditorViewportWorldView.h>

#include <EnginePlume/PlumeWorldSubsystem.h>
#include <TestSupport/Test.h>
#include <World/World.h>

#include "PreviewTestHost.h"

// 편집 viewport의 시점을 World에 알리는 함수 시험이다(Docs/Design/RocksStrata 37.21절 STD414):
// 원근과 직교의 자리와 회전, 크기, 지우기, 효과를 돌리지 않는 World.
namespace editor_viewport_world_view_tests_file {

using namespace rocks;
using editor::EditorViewportCamera;
using editor::EditorViewportType;
using editor::ForgetEditorViewportView;
using editor::ShareEditorViewportView;
using editor_viewport_test::PreviewHost;

TEST(EditorViewport_SharesViewWithEffects) {
    PreviewHost host;
    REQUIRE(host.registered);
    const WorldSubsystemType subsystems[] = {PlumeWorldSubsystem::Type()};
    host.subsystems = Span<const WorldSubsystemType>(subsystems);
    auto world = host.MakeWorld("Effects");
    REQUIRE(world);
    const auto* plume = world.Value()->GetSubsystem<PlumeWorldSubsystem>();
    REQUIRE(plume != nullptr);
    CHECK(plume->EditorView() == nullptr);

    EditorViewportCamera camera;
    camera.perspective.location = Vec3d(10.0, 20.0, 30.0);
    camera.perspective.rotation = Rotator<double>(-5.0, 40.0, 0.0);
    camera.fovDegrees = 75.0;
    ShareEditorViewportView(*world.Value(), camera, IntVec2(800, 600));
    REQUIRE(plume->EditorView() != nullptr);
    CHECK(plume->EditorView()->location == Vec3d(10.0, 20.0, 30.0));
    CHECK(plume->EditorView()->rotation == Rotator<double>(-5.0, 40.0, 0.0));
    CHECK(plume->EditorView()->fov == 75.0);
    CHECK(plume->EditorView()->viewportSize == Vec2(800.0f, 600.0f));

    // 직교 보기는 보는 자리와 고정된 회전이다.
    camera.type = EditorViewportType::Top;
    camera.ortho.location = Vec3d(1.0, 2.0, 3.0);
    ShareEditorViewportView(*world.Value(), camera, IntVec2(320, 200));
    REQUIRE(plume->EditorView() != nullptr);
    CHECK(plume->EditorView()->location == Vec3d(1.0, 2.0, 3.0));
    CHECK(plume->EditorView()->rotation == camera.ViewRotation());
    CHECK(plume->EditorView()->viewportSize == Vec2(320.0f, 200.0f));

    ForgetEditorViewportView(*world.Value());
    CHECK(plume->EditorView() == nullptr);
}

TEST(EditorViewport_SharesNothingWithoutEffects) {
    PreviewHost host;
    REQUIRE(host.registered);
    auto world = host.MakeWorld("Plain");
    REQUIRE(world);
    ShareEditorViewportView(*world.Value(), EditorViewportCamera(), IntVec2(800, 600));
    ForgetEditorViewportView(*world.Value());
    CHECK(world.Value()->GetSubsystem<PlumeWorldSubsystem>() == nullptr);
}

} // namespace editor_viewport_world_view_tests_file
