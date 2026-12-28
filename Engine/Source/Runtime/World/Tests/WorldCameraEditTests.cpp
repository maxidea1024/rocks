#include <Base/Compiler.h>
#include <TestSupport/Test.h>
#include <World/Camera/CameraComponent.generated.h>
#include <World/Camera/CameraComponent.h>
#include <World/Camera/CinematicCameraComponent.generated.h>
#include <World/Camera/CinematicCameraComponent.h>
#include <World/Camera/SpringArmComponent.generated.h>
#include <World/Camera/SpringArmComponent.h>
#include <World/Tests/ComponentEditRig.h>
#include <World/Tests/ComponentEditTestSupport.h>
#include <World/World.h>

// 카메라와 스프링 암 필드 편집 시험이다(Docs/Design/EngineRuntime 27.9절 — CR8, ERD185): 필드마다
// setter, 범위 맞춤, 렌즈가 함께 바꾸는 필드와 undo, 편집 뒤의 팔 끝.
#if ROCKS_WITH_EDITOR_DATA
using namespace rocks;
namespace world_camera_edit_tests_file {

using namespace component_edit_test_support;

namespace {

// view를 만들 때 읽어 Apply가 없는 필드다.
constexpr const char* CameraFieldsWithoutApply[] = {"fieldOfView_",
                                                    "projection_",
                                                    "orthoWidth_",
                                                    "aspectRatio_",
                                                    "constrainAspectRatio_",
                                                    "usePawnControlRotation_",
                                                    "postProcessSettings_",
                                                    "postProcessAssets_",
                                                    "postProcessBlendWeight_",
                                                    "filmback_",
                                                    "lensSettings_",
                                                    "focusSettings_",
                                                    "cropSettings_",
                                                    "currentFocalLength_",
                                                    "currentAperture_",
                                                    "exposureMethod_",
                                                    "overrideCustomNearClippingPlane_",
                                                    "customNearClippingPlane_"};

double ArmEnd(ComponentEditTarget& target) noexcept {
    return target.Of<SpringArmComponent>(
        [](const SpringArmComponent& arm) noexcept { return arm.RelativeSocketLocation().x; });
}

} // namespace

TEST(CameraEdit_EveryEditFieldHasASetter) {
    ComponentEditRig rig;
    REQUIRE(rig.ready);
    CHECK(BrokenEditFields<CameraComponent>(rig, CameraFieldsWithoutApply) == 0);
    CHECK(BrokenEditFields<CinematicCameraComponent>(rig, CameraFieldsWithoutApply) == 0);
    CHECK(BrokenEditFields<SpringArmComponent>(rig) == 0);
}

TEST(CameraEdit_ClampsToTheUnrealRange) {
    ComponentEditRig rig;
    REQUIRE(rig.ready && rig.Add<CameraComponent>());
    using Camera = CameraComponent;
    const auto fieldOfView = [](const Camera& camera) noexcept { return camera.FieldOfView(); };
    CHECK(Settles<Camera>(rig, "fieldOfView", 500.0, Camera::MaxFieldOfView, fieldOfView));
    CHECK(Settles<Camera>(rig, "fieldOfView", 1.0, Camera::MinFieldOfView, fieldOfView));
    CHECK(Settles<Camera>(rig, "orthoWidth", -4.0, Camera::MinOrthoWidth,
                          [](const Camera& camera) noexcept { return camera.OrthoWidth(); }));
    CHECK(Settles<Camera>(rig, "aspectRatio", 0.0, Camera::MinEditedAspectRatio,
                          [](const Camera& camera) noexcept { return camera.AspectRatio(); }));
    CHECK(Settles<Camera>(
        rig, "postProcessSettings.bloomIntensity", -2.0f, 0.0f,
        [](const Camera& camera) noexcept { return camera.PostProcess().bloomIntensity; }));
    CHECK(Settles<Camera>(rig, "postProcessAssets.colorGradingIntensity", 2.5f, 1.0f,
                          [](const Camera& camera) noexcept {
                              return camera.PostProcessAssetValues().colorGradingIntensity;
                          }));
}

TEST(CinematicCameraEdit_FocalLengthStaysInsideTheLens) {
    ComponentEditRig rig;
    REQUIRE(rig.ready && rig.Add<CinematicCameraComponent>());
    using Camera = CinematicCameraComponent;
    const auto focalLength = [](const Camera& camera) noexcept {
        return camera.CurrentFocalLength();
    };
    const auto lens = [](const Camera& camera) noexcept { return camera.LensSettings(); };
    CHECK(Settles<Camera>(rig, "currentFocalLength", 5000.0, 1000.0, focalLength));
    REQUIRE(rig.Edit("currentFocalLength", 35.0));

    // 렌즈의 최소가 초점 거리를 옮기고, undo는 둘 다 되돌린다.
    EditRecorder recorder(rig);
    REQUIRE(rig.Edit("lensSettings.minFocalLength", 50.0));
    CHECK(recorder.ready && recorder.count == 4);
    CHECK(rig.Of<Camera>(focalLength) == 50.0);
    REQUIRE(recorder.Undo());
    CHECK(rig.Of<Camera>(focalLength) == 35.0);
    CHECK(rig.Of<Camera>(lens).minFocalLength == 4.0);

    // 편집한 쪽을 둔다: 최소 위의 최소는 최대를, 최소 아래의 최대는 최소를 옮긴다.
    REQUIRE(rig.Edit("lensSettings.minFocalLength", 50.0));
    REQUIRE(rig.Edit("lensSettings.maxFocalLength", 20.0));
    CHECK(rig.Of<Camera>(lens).minFocalLength == 20.0);
    CHECK(rig.Of<Camera>(lens).maxFocalLength == 20.0);
    CHECK(rig.Of<Camera>(focalLength) == 20.0);
    REQUIRE(rig.Edit("lensSettings.minFocalLength", 30.0));
    CHECK(rig.Of<Camera>(lens).maxFocalLength == 30.0);
    CHECK(rig.Of<Camera>(focalLength) == 30.0);
}

// 이미 범위 밖인 값은 다른 필드의 편집이 옮긴다. undo가 그것도 되돌린다.
TEST(CinematicCameraEdit_UndoRestoresDerivedFields) {
    ComponentEditRig rig;
    REQUIRE(rig.ready && rig.Add<CinematicCameraComponent>());
    using Camera = CinematicCameraComponent;
    const auto focalLength = [](const Camera& camera) noexcept {
        return camera.CurrentFocalLength();
    };
    FieldValue value(*rig.allocator);
    value.kind = ValueKind::Float64;
    value.float64 = 5000.0;
    PropertyPathBuffer path;
    REQUIRE(rig.PathOf("currentFocalLength", path));
    const ObjectHandle targets[] = {rig.component};
    // 전파한 값은 맞추지 않는다.
    auto spread = EditField(rig.world->Objects(), rig.world->Access(), targets, path.View(), value,
                            EditChangeKind::Committed, EditOrigin::Propagation);
    REQUIRE(spread && rig.Of<Camera>(focalLength) == 5000.0);
    EditRecorder recorder(rig);
    REQUIRE(rig.Edit("currentAperture", 4.0));
    CHECK(recorder.ready && recorder.count == 4);
    CHECK(rig.Of<Camera>(focalLength) == 1000.0);
    REQUIRE(recorder.Undo());
    CHECK(rig.Of<Camera>(focalLength) == 5000.0);
}

TEST(CinematicCameraEdit_ClampsAndLocksDerivedFields) {
    ComponentEditRig rig;
    REQUIRE(rig.ready && rig.Add<CinematicCameraComponent>());
    using Camera = CinematicCameraComponent;
    // 렌즈와 센서가 시야각과 종횡비를 정한다.
    CHECK(!rig.CanEdit("fieldOfView") && !rig.CanEdit("aspectRatio"));
    CHECK(rig.CanEdit("orthoWidth") && rig.CanEdit("filmback.sensorWidth"));
    REQUIRE(rig.Edit("filmback.sensorWidth", -3.0));
    CHECK(rig.Of<Camera>([](const Camera& camera) noexcept {
        return camera.Filmback().sensorWidth > 0.0 && camera.Filmback().sensorHeight > 1.0;
    }));
    REQUIRE(rig.Edit("lensSettings.squeezeFactor", 9.0));
    CHECK(rig.Of<Camera>([](const Camera& camera) noexcept {
        return camera.LensSettings().squeezeFactor;
    }) == 2.0);
    CHECK(Settles<Camera>(
        rig, "customNearClippingPlane", -1.0, Camera::MinCustomNearClippingPlane,
        [](const Camera& camera) noexcept { return camera.CustomNearClippingPlane(); }));
}

TEST(SpringArmEdit_MovesTheArmEnd) {
    ComponentEditRig rig;
    REQUIRE(rig.ready && rig.Add<SpringArmComponent>());
    REQUIRE(ArmEnd(rig) == -SpringArmComponent::DefaultTargetArmLength);
    EditRecorder recorder(rig);
    REQUIRE(rig.Edit("targetArmLength", 500.0) && rig.Frame());
    CHECK(ArmEnd(rig) == -500.0);
    REQUIRE(recorder.Undo() && rig.Frame());
    CHECK(ArmEnd(rig) == -SpringArmComponent::DefaultTargetArmLength);

    // 실행 중 setter의 팔 끝은 다음 Tick이 옮긴다(UE와 같다).
    REQUIRE(rig.Of<SpringArmComponent>(
        [](SpringArmComponent& arm) noexcept { return arm.SetTargetArmLength(800.0).IsOk(); }));
    REQUIRE(rig.Frame());
    CHECK(ArmEnd(rig) == -SpringArmComponent::DefaultTargetArmLength);
}

// 실행 중 API의 통지 안에서 한 편집의 효과도 남는다(Docs/Design/WorldEditing.ko.md 3.1절 3항).
TEST(SpringArmEdit_KeepsAnEditMadeInsideANotification) {
    ComponentEditRig rig;
    REQUIRE(rig.ready && rig.Add<SpringArmComponent>());
    {
        NotifiedEdit nested(rig, "enableCameraLag",
                            [&]() noexcept { return rig.Edit("targetArmLength", 500.0); });
        REQUIRE(rig.Of<SpringArmComponent>([](SpringArmComponent& arm) noexcept {
            arm.SetEnableCameraLag(!arm.HasCameraLag());
            return true;
        }));
        CHECK(nested.Edited());
    }

    CHECK(rig.world->DeferredEditEffectCount() == 1);
    REQUIRE(rig.Frame());
    CHECK(ArmEnd(rig) == -500.0);

    // API가 부르기 전에 미뤄 둔 편집도 그대로 남는다.
    REQUIRE(rig.Edit("targetArmLength", 700.0));
    REQUIRE(rig.Of<SpringArmComponent>([](SpringArmComponent& arm) noexcept {
        arm.SetEnableCameraLag(!arm.HasCameraLag());
        return true;
    }));
    REQUIRE(rig.Frame());
    CHECK(ArmEnd(rig) == -700.0);
}

TEST(SpringArmEdit_ClampsToTheUnrealRange) {
    ComponentEditRig rig;
    REQUIRE(rig.ready && rig.Add<SpringArmComponent>());
    using Arm = SpringArmComponent;
    CHECK(Settles<Arm>(rig, "probeSize", -1.0, 0.0,
                       [](const Arm& arm) noexcept { return arm.ProbeSize(); }));
    CHECK(Settles<Arm>(rig, "cameraLagSpeed", 5000.0, Arm::MaxLagSpeed,
                       [](const Arm& arm) noexcept { return arm.CameraLagSpeed(); }));
    CHECK(Settles<Arm>(rig, "cameraLagMaxTimeStep", 0.0, Arm::MinLagMaxTimeStep,
                       [](const Arm& arm) noexcept { return arm.CameraLagMaxTimeStep(); }));
    CHECK(Settles<Arm>(rig, "cameraLagMaxDistance", -2.0, 0.0,
                       [](const Arm& arm) noexcept { return arm.CameraLagMaxDistance(); }));
}

} // namespace world_camera_edit_tests_file
#endif
