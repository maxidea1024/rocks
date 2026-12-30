#include <Core/Math/MathUtility.h>
#include <EditorViewport/EditorViewportCamera.h>
#include <TestSupport/Test.h>

// 편집 viewport 카메라 시험이다(Docs/Design/RocksStrata 37.11절 2·7): 기본값, 직교 여섯 방향의 축
// (UE CalcSceneView ViewRotationMatrix와 같은 앞·오른쪽·위), 원근·직교 transform 고르기, 화소당
// 길이.

using namespace rocks;

namespace editor_viewport_camera_tests_file {

using editor::EditorViewportAxes;
using editor::EditorViewportAxesOf;
using editor::EditorViewportCamera;
using editor::EditorViewportOrthoRotation;
using editor::EditorViewportType;

namespace {

constexpr double CameraTolerance = 1.0e-9;

bool NearVec(const Vec3d& a, const Vec3d& b) noexcept {
    return math::Abs(a.x - b.x) <= CameraTolerance && math::Abs(a.y - b.y) <= CameraTolerance &&
           math::Abs(a.z - b.z) <= CameraTolerance;
}

struct OrthoAxesCase {
    EditorViewportType type;
    Vec3d forward;
    Vec3d right;
    Vec3d up;
};

} // namespace

TEST(EditorViewport_CameraDefaults) {
    const EditorViewportCamera camera;
    CHECK(camera.type == EditorViewportType::Perspective);
    CHECK(camera.IsPerspective());
    CHECK(camera.perspective.location == Vec3d(0.0, 1024.0, 512.0));
    CHECK(camera.perspective.rotation.pitch == -15.0);
    CHECK(camera.perspective.rotation.yaw == -90.0);
    CHECK(camera.perspective.rotation.roll == 0.0);
    CHECK(camera.perspective.lookAt == Vec3d());
    CHECK(camera.ortho.location == Vec3d());
    CHECK(camera.fovDegrees == 90.0);
    CHECK(camera.orthoZoom == 10000.0);
    CHECK(camera.ViewLocation() == camera.perspective.location);
    CHECK(camera.ViewRotation().yaw == -90.0);
}

TEST(EditorViewport_CameraOrthoAxes) {
    // UE ViewRotationMatrix의 행(세계 축 → view 오른쪽·위·앞)을 뒤집어 읽은 값이다.
    const OrthoAxesCase cases[] = {
        {EditorViewportType::Top, Vec3d(0.0, 0.0, -1.0), Vec3d(0.0, -1.0, 0.0),
         Vec3d(-1.0, 0.0, 0.0)},
        {EditorViewportType::Bottom, Vec3d(0.0, 0.0, 1.0), Vec3d(0.0, 1.0, 0.0),
         Vec3d(-1.0, 0.0, 0.0)},
        {EditorViewportType::Left, Vec3d(0.0, -1.0, 0.0), Vec3d(1.0, 0.0, 0.0),
         Vec3d(0.0, 0.0, 1.0)},
        {EditorViewportType::Right, Vec3d(0.0, 1.0, 0.0), Vec3d(-1.0, 0.0, 0.0),
         Vec3d(0.0, 0.0, 1.0)},
        {EditorViewportType::Front, Vec3d(-1.0, 0.0, 0.0), Vec3d(0.0, -1.0, 0.0),
         Vec3d(0.0, 0.0, 1.0)},
        {EditorViewportType::Back, Vec3d(1.0, 0.0, 0.0), Vec3d(0.0, 1.0, 0.0),
         Vec3d(0.0, 0.0, 1.0)},
    };

    for (const OrthoAxesCase& entry : cases) {
        const EditorViewportAxes axes =
            EditorViewportAxesOf(EditorViewportOrthoRotation(entry.type));
        CHECK(NearVec(axes.forward, entry.forward));
        CHECK(NearVec(axes.right, entry.right));
        CHECK(NearVec(axes.up, entry.up));
        // 세 축은 앞 × 오른쪽 = 위 관계다(UE 축 규약).
        CHECK(NearVec(Cross(axes.forward, axes.right), axes.up));
    }
}

TEST(EditorViewport_CameraTransformChoice) {
    EditorViewportCamera camera;
    camera.ortho.location = Vec3d(10.0, 20.0, 30.0);
    camera.type = EditorViewportType::Top;
    CHECK(!camera.IsPerspective());
    CHECK(camera.ViewLocation() == Vec3d(10.0, 20.0, 30.0));
    CHECK(&camera.Transform() == &camera.ortho);
    CHECK(camera.ViewRotation().pitch == -90.0);
    CHECK(camera.ViewRotation().yaw == 180.0);
    // 직교 회전은 원근 회전을 따르지 않는다.
    camera.perspective.rotation = Rotator<double>(5.0, 6.0, 7.0);
    CHECK(camera.ViewRotation().pitch == -90.0);

    camera.type = EditorViewportType::Perspective;
    CHECK(&camera.Transform() == &camera.perspective);
    CHECK(camera.ViewRotation().yaw == 6.0);
    // 원근의 회전은 그대로 쓴다(직교 테이블은 Perspective에 기본 회전을 준다).
    CHECK(EditorViewportOrthoRotation(EditorViewportType::Perspective).yaw == 0.0);
}

TEST(EditorViewport_CameraUnitsPerPixel) {
    EditorViewportCamera camera;
    CHECK(math::Abs(camera.OrthoUnitsPerPixel() - 10000.0 / 7500.0) <= CameraTolerance);
    camera.orthoZoom = 7500.0;
    CHECK(camera.OrthoUnitsPerPixel() == 1.0);
    camera.orthoZoom = 250.0;
    CHECK(math::Abs(camera.OrthoUnitsPerPixel() - 1.0 / 30.0) <= CameraTolerance);
}

} // namespace editor_viewport_camera_tests_file
