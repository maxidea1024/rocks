#include "../Private/Viewport/LevelViewportFocus.h"

#include <Core/Math/MathUtility.h>
#include <TestSupport/Test.h>

// 레벨 viewport 배치 위치의 시험이다(Docs/Design/RocksStrata 37.12절 8 — UE
// GetActorPositionInFrontOfCamera): 원근은 카메라 앞 818 cm, 직교는 직교 위치다.
using namespace rocks;

namespace level_viewport_focus_tests_file {

using editor::EditorViewportCamera;
using editor::EditorViewportType;
using editor::LevelViewportPlacementDistance;
using editor::LevelViewportPlacementLocation;

TEST(LevelViewportFocus_PlacementInFrontOfPerspectiveCamera) {
    // UE 기본 원근 카메라 (0, 1024, 512), pitch -15·yaw -90: 앞은 (0, -cos15°, -sin15°)다.
    const EditorViewportCamera camera;
    const Vec3d at = LevelViewportPlacementLocation(camera);
    const double cos15 = 0.96592582628906829;
    const double sin15 = 0.25881904510252076;
    const Vec3d expected(0.0, 1024.0 - cos15 * LevelViewportPlacementDistance,
                         512.0 - sin15 * LevelViewportPlacementDistance);
    CHECK(LevelViewportPlacementDistance == 818.0);
    CHECK(math::Abs(at.x - expected.x) <= 1.0e-6);
    CHECK(math::Abs(at.y - expected.y) <= 1.0e-6);
    CHECK(math::Abs(at.z - expected.z) <= 1.0e-6);
}

TEST(LevelViewportFocus_PlacementAtOrthographicCenter) {
    // 직교는 화면 가운데(직교 위치)다 — 원근 위치는 쓰지 않는다.
    EditorViewportCamera camera;
    camera.type = EditorViewportType::Top;
    camera.ortho.location = Vec3d(250.0, -120.0, 40.0);
    CHECK(LevelViewportPlacementLocation(camera) == Vec3d(250.0, -120.0, 40.0));
}

} // namespace level_viewport_focus_tests_file
