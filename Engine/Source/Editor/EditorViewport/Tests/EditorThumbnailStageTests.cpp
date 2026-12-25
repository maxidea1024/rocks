#include "../Private/EditorThumbnailStage.h"

#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <EditorFramework/Shell/AssetEditorExtension.h>
#include <EditorFramework/Thumbnails/AssetThumbnailExtension.h>
#include <EditorViewport/MeshThumbnail.h>
#include <TestSupport/Test.h>

// 썸네일 무대의 카메라와 메시 썸네일 재료 검사의 시험이다(Docs/Design/RocksStrata 52.6절 — 셸 렌더
// 없이). 그림은 self-test가 확인한다.
namespace editor_thumbnail_stage_tests_file {

using namespace rocks;
using editor::AssetThumbnailPose;
using editor::EditorThumbnailStage;
using editor::EditorViewportCamera;

constexpr double StageTolerance = 1.0e-6;
constexpr double StageHalfFovDegrees = 15.0;
constexpr double StageBoundsScale = 1.15;
constexpr double StageMinimumDistance = 48.0;

bool IsNear(const Vec3d& a, const Vec3d& b) noexcept {
    return (a - b).Length() <= StageTolerance;
}

TEST(ThumbnailCamera_LooksAtTargetFromPose) {
    const Vec3d center(10.0, 20.0, 30.0);
    const Vec3d half(50.0, 50.0, 50.0);
    const double radius = 100.0;
    const double distance =
        radius * StageBoundsScale / math::Tan(math::DegreesToRadians(StageHalfFovDegrees));

    // yaw 0은 +X를 본다 — 카메라는 대상의 -X 쪽이다.
    AssetThumbnailPose pose{.bounds = {center - half, center + half}, .radius = radius};
    EditorViewportCamera camera = editor::ThumbnailCamera(pose);
    CHECK(math::Abs(camera.fovDegrees - StageHalfFovDegrees * 2.0) <= StageTolerance);
    CHECK(IsNear(camera.perspective.location, center - Vec3d(distance, 0.0, 0.0)));
    CHECK(IsNear(camera.perspective.lookAt, center));

    // yaw -90은 -Y를 본다. pitch가 음수면 위에서 내려다본다.
    pose.yaw = -90.0;
    camera = editor::ThumbnailCamera(pose);
    CHECK(IsNear(camera.perspective.location, center + Vec3d(0.0, distance, 0.0)));
    pose.pitch = -35.0;
    camera = editor::ThumbnailCamera(pose);
    CHECK(camera.perspective.location.z > center.z);
    CHECK(math::Abs((camera.perspective.location - center).Length() - distance) <= StageTolerance);
}

TEST(ThumbnailCamera_KeepsMinimumDistance) {
    const AssetThumbnailPose pose{};
    const EditorViewportCamera camera = editor::ThumbnailCamera(pose);
    CHECK(IsNear(camera.perspective.location, Vec3d(-StageMinimumDistance, 0.0, 0.0)));
}

TEST(EditorThumbnailStage_NeedsShellScene) {
    SystemAllocator allocator;
    CHECK(EditorThumbnailStage::Make(allocator, {}).Error() == ErrorCode::NotReady);
    CHECK(editor::MakeMeshThumbnail(
              editor::AssetThumbnailArgs{.allocator = allocator, .asset = {}, .type = {}}, {})
              .Error() == ErrorCode::NotReady);
}

} // namespace editor_thumbnail_stage_tests_file
