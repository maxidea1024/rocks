#include <UnrealExchange/ExchangeClothSettings.h>

#include "ExchangeMeshSettingTables.h"

// 천 설정 번역 테이블이다(Docs/Design/UnrealExchange 20.2절 2번 — UE 5.8 ChaosClothConfig.h 선언
// 순서). _DEPRECATED 칸은 덤프가 건너뛴다(11.5절).

namespace rocks {

namespace exchange_cloth_settings {

using namespace exchange_detail;
using Kind = ExchangeSettingKind;

// UE FChaosClothWeightedValue{Low, High} → ClothWeightedValue{low, high}.
constexpr ExchangeSettingRow WeightedMembers[] = {
    Row("Low"),
    Row("High"),
};

// 값 struct 행이다(UE FChaosClothWeightedValue).
constexpr ExchangeSettingRow Weighted(StringView key) noexcept {
    return StructRow(key, Kind::Struct, WeightedMembers);
}

// enum 값 이름은 UE와 같다(EClothMassMode·EChaosSoftsSimulationSpace·
// EChaosClothingSimulationSolverFictitiousForcesModel — 접두 없음). FVector·FVector3f `{X,Y,Z}`는
// Rocks Vec3 `{x,y,z}`와 대소문자만 다르다.
constexpr ExchangeSettingRow ConfigRows[] = {
    Row("MassMode"),
    Row("UniformMass"),
    Row("TotalMass"),
    Row("Density"),
    Row("MinPerParticleMass"),
    Weighted("EdgeStiffnessWeighted"),
    Weighted("BendingStiffnessWeighted"),
    Row("bUseBendingElements"),
    Row("BucklingRatio"),
    Weighted("BucklingStiffnessWeighted"),
    Weighted("FlatnessRatio"),
    Weighted("AreaStiffnessWeighted"),
    Row("VolumeStiffness"),
    Weighted("TetherStiffness"),
    Weighted("TetherScale"),
    Row("bUseGeodesicDistance"),
    Row("ShapeTargetStiffness"),
    Row("CollisionThickness"),
    Row("FrictionCoefficient"),
    Row("bUseCCD"),
    Row("bUseSelfCollisions"),
    Row("SelfCollisionThickness"),
    Row("SelfCollisionFriction"),
    Row("bUseSelfIntersections"),
    Row("bUseSelfCollisionSpheres"),
    Row("SelfCollisionSphereRadius"),
    Row("SelfCollisionSphereStiffness"),
    Row("SelfCollisionSphereRadiusCullMultiplier"),
    Row("bUseLegacyBackstop"),
    Row("DampingCoefficient"),
    Row("LocalDampingCoefficient"),
    Row("bUsePointBasedWindModel"),
    Weighted("Drag"),
    Row("bEnableOuterDrag"),
    Weighted("OuterDrag"),
    Weighted("Lift"),
    Row("bEnableOuterLift"),
    Weighted("OuterLift"),
    Row("bUseGravityOverride"),
    Row("GravityScale"),
    Row("Gravity"),
    Weighted("Pressure"),
    Weighted("AnimDriveStiffness"),
    Weighted("AnimDriveDamping"),
    Row("VelocityScaleSpace"),
    Row("LinearVelocityScale"),
    Row("bEnableLinearVelocityClamping"),
    Row("MaxLinearVelocity"),
    Row("bEnableLinearAccelerationClamping"),
    Row("MaxLinearAcceleration"),
    Row("AngularVelocityScale"),
    Row("bEnableAngularVelocityClamping"),
    Row("MaxAngularVelocity"),
    Row("bEnableAngularAccelerationClamping"),
    Row("MaxAngularAcceleration"),
    Row("FictitiousForcesModel"),
    Row("FictitiousAngularScale"),
    Row("bUseTetrahedralConstraints"),
    Row("bUseThinShellVolumeConstraints"),
    // 숨은 칸이다(ClothSimulation 2.4절 — 쓰는 칸은 bUseCCD).
    UnsupportedRow("bUseContinuousCollisionDetection", "false"),
};

static_assert(sizeof(ConfigRows) / sizeof(ConfigRows[0]) == ExchangeClothConfigRowCount,
              "cloth config rows must match ExchangeClothConfigRowCount");

constexpr ExchangeSettingRow SharedRows[] = {
    Row("IterationCount"),           Row("MaxIterationCount"),   Row("SubdivisionCount"),
    Row("bUseLocalSpaceSimulation"), Row("bUseXPBDConstraints"),
};

static_assert(sizeof(SharedRows) / sizeof(SharedRows[0]) == ExchangeClothSharedConfigRowCount,
              "cloth shared config rows must match ExchangeClothSharedConfigRowCount");

} // namespace exchange_cloth_settings

Span<const ExchangeSettingRow> ExchangeClothConfigRows() noexcept {
    using namespace exchange_cloth_settings;
    return Span<const ExchangeSettingRow>(ConfigRows);
}

Span<const ExchangeSettingRow> ExchangeClothSharedConfigRows() noexcept {
    using namespace exchange_cloth_settings;
    return Span<const ExchangeSettingRow>(SharedRows);
}

} // namespace rocks
