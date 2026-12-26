#include <Base/Compiler.h>
#include <Gameplay/Ai/CrowdFollowingComponent.generated.h>
#include <Gameplay/Ai/CrowdFollowingComponent.h>
#include <Gameplay/Ai/PathFollowingComponent.generated.h>
#include <Gameplay/Ai/PathFollowingComponent.h>
#include <Gameplay/Camera/CameraShakeSourceComponent.generated.h>
#include <Gameplay/Camera/CameraShakeSourceComponent.h>
#include <Gameplay/Components/CharacterMovementComponent.generated.h>
#include <Gameplay/Components/CharacterMovementComponent.h>
#include <Gameplay/Components/FloatingPawnMovement.generated.h>
#include <Gameplay/Components/FloatingPawnMovement.h>
#include <Gameplay/Components/PawnMovementComponent.generated.h>
#include <Gameplay/LocalPlayer.h>
#include <TestSupport/Test.h>
#include <World/Movement/MovementComponent.generated.h>
#include <World/Movement/NavMovementComponent.generated.h>
#include <World/Movement/PathFollowingAgentComponent.generated.h>
#include <World/Tests/ComponentEditRig.h>
#include <World/Tests/ComponentEditTestSupport.h>

// Gameplay 컴포넌트의 필드 편집 시험이다(Docs/Design/EngineRuntime 35.17절 — CR8): 필드마다 setter,
// 범위 맞춤.
#if ROCKS_WITH_EDITOR_DATA
using namespace rocks;
namespace gameplay_field_edit_tests_file {

using namespace component_edit_test_support;

namespace {

// Tick이나 다음 시작이 읽는 필드다.
constexpr const char* FieldsWithoutApply[] = {"constrainToPlane_",
                                              "planeConstraintNormal_",
                                              "planeConstraintOrigin_",
                                              "planeConstraintAxis_",
                                              "snapToPlaneAtStart_",
                                              "velocity_",
                                              "autoRegisterUpdatedComponent_",
                                              "autoUpdateTickRegistration_",
                                              "tickBeforeOwner_",
                                              "autoRegisterPhysicsVolumeUpdates_",
                                              "componentShouldUpdatePhysicsVolume_",
                                              "navMovementProperties_",
                                              "navAgentProperties_",
                                              "maxSpeed_",
                                              "acceleration_",
                                              "deceleration_",
                                              "turningBoost_",
                                              "attenuation_",
                                              "innerAttenuationRadius_",
                                              "outerAttenuationRadius_",
                                              "cameraShake_",
                                              "autoStart_",
                                              "minAgentRadiusPct_",
                                              "minAgentHalfHeightPct_",
                                              "moveToGoalOnLastSegment_",
                                              "moveToGoalClampedToNavigation_",
                                              "pathPointAcceptanceRadius_",
                                              "navLinkAcceptanceRadius_",
                                              "affectFallingVelocity_",
                                              "rotateToVelocity_",
                                              "replanOnResume_"};

} // namespace

TEST(GameplayFieldEdit_EveryEditFieldHasASetter) {
    ComponentEditRig rig;
    REQUIRE(rig.ready && RegisterGameplayTypes(rig.modules));
    CHECK(BrokenEditFields<FloatingPawnMovement>(rig, FieldsWithoutApply) == 0);
    CHECK(BrokenEditFields<CharacterMovementComponent>(rig, FieldsWithoutApply) == 0);
    CHECK(BrokenEditFields<CameraShakeSourceComponent>(rig, FieldsWithoutApply) == 0);
    CHECK(BrokenEditFields<PathFollowingComponent>(rig, FieldsWithoutApply) == 0);
    CHECK(BrokenEditFields<CrowdFollowingComponent>(rig, FieldsWithoutApply) == 0);
}

TEST(GameplayFieldEdit_MovementClamps) {
    ComponentEditRig rig;
    REQUIRE(rig.ready && RegisterGameplayTypes(rig.modules));
    REQUIRE(rig.Add<FloatingPawnMovement>());
    CHECK(Settles<FloatingPawnMovement>(
        rig, "maxSpeed", -10.0, 0.0,
        [](const FloatingPawnMovement& value) noexcept { return value.MaxSpeed(); }));
    CHECK(Settles<NavMovementComponent>(rig, "navAgentProperties.radius", -3.0f,
                                        NavAgentProperties::UnknownSize,
                                        [](const NavMovementComponent& value) noexcept {
                                            return value.StoredNavAgentProperties().radius;
                                        }));

    REQUIRE(rig.Add<CharacterMovementComponent>());
    using Movement = CharacterMovementComponent;
    REQUIRE(rig.Edit("settings.maxWalkSpeed", -5.0));
    REQUIRE(rig.Edit("settings.walkableFloorZ", 3.0));
    REQUIRE(rig.Edit("settings.maxSimulationIterations", 100000));
    CHECK(rig.Of<Movement>([](Movement& value) noexcept {
        const CharacterMovementSettings settings = value.Settings();
        // 실행 중 setter가 받는 값이다.
        return settings.maxWalkSpeed == 0.0 && settings.walkableFloorZ == 1.0 &&
               settings.maxSimulationIterations == Movement::MaxSimulationIterationsLimit &&
               value.SetSettings(settings).IsOk();
    }));
}

// 단축 setter도 settings의 변경으로 알린다.
TEST(GameplayFieldEdit_MovementShortcutsNotify) {
    ComponentEditRig rig;
    REQUIRE(rig.ready && RegisterGameplayTypes(rig.modules));
    REQUIRE(rig.Add<CharacterMovementComponent>());
    ObjectRegistry& objects = rig.world->Objects();
    const ObjectAccessContext access = rig.world->Access();
    uint32 notified = 0;
    auto watch = objects.TrySubscribeAll(
        access, rig.component,
        FieldChangeDelegate::CreateLambda([&](ObjectHandle, Guid) noexcept { ++notified; }));
    REQUIRE(watch);
    CHECK(rig.Of<CharacterMovementComponent>([](CharacterMovementComponent& value) noexcept {
        value.SetOrientRotationToMovement(!value.Settings().orientRotationToMovement);
        return value.SetMaxWalkSpeed(321.0).IsOk() && value.SetJumpZVelocity(123.0).IsOk() &&
               value.SetWalkableFloorAngle(30.0).IsOk() && value.SetMaxWalkSpeed(321.0).IsOk();
    }));
    CHECK(notified == 4);
    CHECK(objects.Unsubscribe(access, watch.Value()));
}

} // namespace gameplay_field_edit_tests_file
#endif
