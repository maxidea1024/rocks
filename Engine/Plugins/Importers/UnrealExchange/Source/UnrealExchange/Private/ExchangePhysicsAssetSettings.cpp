#include <UnrealExchange/ExchangePhysicsAssetSettings.h>

#include "ExchangeMeshSettingTables.h"

// 물리 에셋 설정 번역 표다(Docs/Design/UnrealExchange 22.2절 2번). Rocks 필드가 없는 칸의 기본값은
// UE 생성자 값의 덤프 표기(float %.9g)다.

namespace rocks {

namespace exchange_physics_asset_settings {

using namespace exchange_detail;
using Kind = ExchangeSettingKind;

// 행 번호 = 배열 번호다(ExchangePhysicsAssetSettingRow).
constexpr ExchangeSettingRow AssetRows[] = {
    // 0–2: 코드가 읽는다.
    Row("SkeletalBodySetups", Kind::Ignore),
    Row("ConstraintSetup", Kind::Ignore),
    Row("bNotForDedicatedServer", Kind::Ignore),
    // 3–11: 에디터 값이거나 다른 값에서 다시 만든다(물리 모듈 9.3절 "버리는 UE 값").
    Row("SolverSettings", Kind::Ignore),
    Row("SolverIterations", Kind::Ignore),
    Row("SolverType", Kind::Ignore),
    Row("BoundsBodies", Kind::Ignore),
    Row("PreviewSkeletalMesh", Kind::Ignore),
    Row("PhysicalAnimationProfiles", Kind::Ignore),
    Row("ConstraintProfiles", Kind::Ignore),
    Row("EditorBodyFlags", Kind::Ignore),
    Row("ThumbnailInfo", Kind::Ignore),
    // 12: Rocks 필드가 없다.
    UnsupportedRow("AssetUserData", "[]"),
};

static_assert(sizeof(AssetRows) / sizeof(AssetRows[0]) == ExchangePhysicsAssetSettingRowCount,
              "physics asset setting rows must match ExchangePhysicsAssetSettingRowCount");

constexpr ExchangeSettingRow BodyRows[] = {
    // 코드가 읽는다.
    Row("BoneName", Kind::Ignore),
    Row("PhysicsType", Kind::Ignore),
    Row("CollisionReponse", Kind::Ignore),
    Row("bConsiderForBounds", Kind::Ignore),
    Row("bSkipScaleFromAnimation", Kind::Ignore),
    Row("AggGeom", Kind::Ignore),
    Row("PhysMaterial", Kind::Ignore),
    Row("DefaultInstance", Kind::Ignore),
    Row("PhysicalAnimationData", Kind::Ignore),
    // 뼈 body는 단순 형상만 쓰므로 삼각형 충돌·쿠킹 칸은 뜻이 없고, 나머지는 에디터 값이다.
    Row("CollisionTraceFlag", Kind::Ignore),
    Row("bMeshCollideAll", Kind::Ignore),
    Row("bDoubleSidedGeometry", Kind::Ignore),
    Row("bGenerateNonMirroredCollision", Kind::Ignore),
    Row("bSharedCookedData", Kind::Ignore),
    Row("bGenerateMirroredCollision", Kind::Ignore),
    Row("bSupportUVsAndFaceRemap", Kind::Ignore),
    Row("bSupportFaceRemapOnMeshBVH", Kind::Ignore),
    Row("bSupportVertexRemap", Kind::Ignore),
    Row("bNeverNeedsCookedCollisionData", Kind::Ignore),
    Row("BuildScale3D", Kind::Ignore),
    Row("CurrentPhysicalAnimationProfile", Kind::Ignore),
    // 메시가 아닌 body setup의 경사 값은 Rocks에 자리가 없다(body 값의 override는 옮긴다).
    UnsupportedRow(
        "WalkableSlopeOverride",
        R"({"WalkableSlopeBehavior": "WalkableSlope_Default", "WalkableSlopeAngle": 0})"),
};

// UE EWalkableSlopeBehavior 값 이름 → Rocks WalkableSlopeBehavior.
constexpr ExchangeSettingRow SlopeBehaviors[] = {
    EnumValue("WalkableSlope_Default", "Default"),
    EnumValue("WalkableSlope_Increase", "Increase"),
    EnumValue("WalkableSlope_Decrease", "Decrease"),
    EnumValue("WalkableSlope_Unwalkable", "Unwalkable"),
};

constexpr ExchangeSettingRow SlopeMembers[] = {
    ExchangeSettingRow{"WalkableSlopeBehavior", Kind::EnumMap, 0, SlopeBehaviors,
                       sizeof(SlopeBehaviors) / sizeof(SlopeBehaviors[0]), StringView(),
                       "behavior"},
    Renamed("WalkableSlopeAngle", "angleDegrees"),
};

// UE FBodyInstance → BodySettings(물리 모듈 CollisionData 6절).
constexpr ExchangeSettingRow BodyInstanceRows[] = {
    Renamed("PositionSolverIterationCount", "positionIterations"),
    Renamed("VelocitySolverIterationCount", "velocityIterations"),
    Row("DOFMode"),
    Renamed("bUseCCD", "continuousCollision"),
    Row("bNotifyRigidBodyCollision"),
    Row("bSmoothEdgeCollisions"),
    Row("bLockTranslation"),
    Row("bLockRotation"),
    Row("bLockXTranslation"),
    Row("bLockYTranslation"),
    Row("bLockZTranslation"),
    Row("bLockXRotation"),
    Row("bLockYRotation"),
    Row("bLockZRotation"),
    Row("bOverrideMaxAngularVelocity"),
    Renamed("bOverrideWalkableSlopeOnInstance", "overrideWalkableSlope"),
    Renamed("bOverrideIterationCounts", "overrideSolverIterations"),
    Row("MassInKgOverride"),
    Row("LinearDamping"),
    Row("AngularDamping"),
    Row("CustomDOFPlaneNormal"),
    Renamed("COMNudge", "centerOfMassOffset"),
    Row("MassScale"),
    Row("InertiaTensorScale"),
    ExchangeSettingRow{"WalkableSlopeOverride", Kind::Struct, 0, SlopeMembers,
                       sizeof(SlopeMembers) / sizeof(SlopeMembers[0]), StringView(),
                       "walkableSlope"},
    Row("MaxAngularVelocity"),
    Row("bSimulatePhysics"),
    Row("bOverrideMass"),
    Row("bEnableGravity"),
    Renamed("bGyroscopicTorqueEnabled", "gyroscopicTorque"),
    Row("bAutoWeld"),
    Row("bStartAwake"),
    Row("bGenerateWakeEvents"),
    Row("bUpdateMassWhenScaleChanges"),
    // 코드가 읽는다.
    Row("ObjectType", Kind::Ignore),
    Row("CollisionEnabled", Kind::Ignore),
    Row("CollisionResponses", Kind::Ignore),
    Row("PhysMaterialOverride", Kind::Ignore),
    // 뼈 body의 충돌 profile과 섞는 양은 실행 때 컴포넌트 값이 정한다.
    Row("CollisionProfileName", Kind::Ignore),
    Row("PhysicsBlendWeight", Kind::Ignore),
    // Rocks 필드가 없다(Chaos solver 값).
    UnsupportedRow("ProjectionSolverIterationCount", "1"),
    UnsupportedRow("SleepFamily", R"("Normal")"),
    UnsupportedRow("bUseMACD", "false"),
    UnsupportedRow("bAllowPartialIslandSleep", "true"),
    UnsupportedRow("bIgnoreAnalyticCollisions", "false"),
    UnsupportedRow("bOverrideMaxDepenetrationVelocity", "false"),
    UnsupportedRow("MaxDepenetrationVelocity", "0"),
    UnsupportedRow("bInterpolateWhenSubStepping", "true"),
    UnsupportedRow("bInertiaConditioning", "true"),
    UnsupportedRow("bOneWayInteraction", "false"),
    UnsupportedRow("bOverrideSolverAsyncDeltaTime", "false"),
    UnsupportedRow("SolverAsyncDeltaTime", "0.0166666675"),
    UnsupportedRow("GravityGroupIndex", "0"),
    UnsupportedRow("CustomSleepThresholdMultiplier", "1"),
    UnsupportedRow("StabilizationThresholdMultiplier", "1"),
    UnsupportedRow("bUpdateKinematicFromSimulation", "false"),
};

constexpr ExchangeSettingRow ConstraintRows[] = {
    Row("DefaultInstance", Kind::Ignore),
    Row("ProfileHandles", Kind::Ignore),
};

constexpr ExchangeSettingRow ConstraintInstanceRows[] = {
    Row("JointName", Kind::Ignore),
    Row("ConstraintBone1", Kind::Ignore),
    Row("ConstraintBone2", Kind::Ignore),
    Row("Pos1", Kind::Ignore),
    Row("PriAxis1", Kind::Ignore),
    Row("SecAxis1", Kind::Ignore),
    Row("Pos2", Kind::Ignore),
    Row("PriAxis2", Kind::Ignore),
    Row("SecAxis2", Kind::Ignore),
    Row("bScaleLinearLimits", Kind::Ignore),
    // UE physics asset 런타임이 쓰지 않는다(에디터가 frame에 굽는다 — 물리 모듈 9.3절).
    Row("AngularRotationOffset", Kind::Ignore),
};

constexpr ExchangeSettingRow LinearLimitMembers[] = {
    Row("Stiffness", Kind::Ignore),       Row("Damping", Kind::Ignore),
    Row("Restitution", Kind::Ignore),     UnsupportedRow("ContactDistance", "5"),
    Row("bSoftConstraint", Kind::Ignore), Row("Limit", Kind::Ignore),
    Row("XMotion", Kind::Ignore),         Row("YMotion", Kind::Ignore),
    Row("ZMotion", Kind::Ignore),
};

constexpr ExchangeSettingRow ConeLimitMembers[] = {
    Row("Stiffness", Kind::Ignore),          Row("Damping", Kind::Ignore),
    Row("Restitution", Kind::Ignore),        UnsupportedRow("ContactDistance", "1"),
    Row("bSoftConstraint", Kind::Ignore),    Row("Swing1LimitDegrees", Kind::Ignore),
    Row("Swing2LimitDegrees", Kind::Ignore), Row("Swing1Motion", Kind::Ignore),
    Row("Swing2Motion", Kind::Ignore),
};

constexpr ExchangeSettingRow TwistLimitMembers[] = {
    Row("Stiffness", Kind::Ignore),       Row("Damping", Kind::Ignore),
    Row("Restitution", Kind::Ignore),     UnsupportedRow("ContactDistance", "1"),
    Row("bSoftConstraint", Kind::Ignore), Row("TwistLimitDegrees", Kind::Ignore),
    Row("TwistMotion", Kind::Ignore),
};

constexpr ExchangeSettingRow AngularDriveMembers[] = {
    Row("TwistDrive", Kind::Ignore),
    Row("SwingDrive", Kind::Ignore),
    Row("SlerpDrive", Kind::Ignore),
    Row("OrientationTarget", Kind::Ignore),
    Row("AngularVelocityTarget", Kind::Ignore),
    Row("AngularDriveMode", Kind::Ignore),
    Row("bAccelerationMode", Kind::Ignore),
    UnsupportedRow("LimitViolationResponse", R"("None")"),
};

// UE FConstraintProfileProperties. 옮기지 않는 값은 물리 모듈 PMD26이다.
constexpr ExchangeSettingRow ConstraintProfileRows[] = {
    StructRow("LinearLimit", Kind::Struct, LinearLimitMembers),
    StructRow("ConeLimit", Kind::Struct, ConeLimitMembers),
    StructRow("TwistLimit", Kind::Struct, TwistLimitMembers),
    Row("LinearDrive", Kind::Ignore),
    StructRow("AngularDrive", Kind::Struct, AngularDriveMembers),
    Row("bDisableCollision", Kind::Ignore),
    Row("bLinearBreakable", Kind::Ignore),
    Row("LinearBreakThreshold", Kind::Ignore),
    Row("bAngularBreakable", Kind::Ignore),
    Row("AngularBreakThreshold", Kind::Ignore),
    UnsupportedRow("ProjectionLinearTolerance", "5"),
    UnsupportedRow("ProjectionAngularTolerance", "180"),
    UnsupportedRow("ProjectionLinearAlpha", "1"),
    UnsupportedRow("ProjectionAngularAlpha", "0"),
    UnsupportedRow("ShockPropagationAlpha", "0.300000012"),
    UnsupportedRow("LinearPlasticityThreshold", "0.100000001"),
    UnsupportedRow("AngularPlasticityThreshold", "10"),
    UnsupportedRow("ContactTransferScale", "0"),
    UnsupportedRow("bParentDominates", "false"),
    UnsupportedRow("bEnableShockPropagation", "false"),
    UnsupportedRow("bEnableProjection", "true"),
    UnsupportedRow("bEnableMassConditioning", "true"),
    UnsupportedRow("bUseLinearJointSolver", "true"),
    UnsupportedRow("bAngularPlasticity", "false"),
    UnsupportedRow("bLinearPlasticity", "false"),
    UnsupportedRow("LinearPlasticityType", R"("CCPT_Free")"),
};

} // namespace exchange_physics_asset_settings

Span<const ExchangeSettingRow> ExchangePhysicsAssetSettingRows() noexcept {
    return Span<const ExchangeSettingRow>(exchange_physics_asset_settings::AssetRows);
}

Span<const ExchangeSettingRow> ExchangePhysicsBodyRows() noexcept {
    return Span<const ExchangeSettingRow>(exchange_physics_asset_settings::BodyRows);
}

Span<const ExchangeSettingRow> ExchangeBodyInstanceRows() noexcept {
    return Span<const ExchangeSettingRow>(exchange_physics_asset_settings::BodyInstanceRows);
}

Span<const ExchangeSettingRow> ExchangePhysicsConstraintRows() noexcept {
    return Span<const ExchangeSettingRow>(exchange_physics_asset_settings::ConstraintRows);
}

Span<const ExchangeSettingRow> ExchangeConstraintInstanceRows() noexcept {
    return Span<const ExchangeSettingRow>(exchange_physics_asset_settings::ConstraintInstanceRows);
}

Span<const ExchangeSettingRow> ExchangeConstraintProfileRows() noexcept {
    return Span<const ExchangeSettingRow>(exchange_physics_asset_settings::ConstraintProfileRows);
}

} // namespace rocks
