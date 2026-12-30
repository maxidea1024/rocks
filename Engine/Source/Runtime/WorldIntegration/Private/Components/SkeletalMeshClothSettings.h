#pragma once

#include <Cloth/ClothEnvironmentSettings.h>
#include <Config/CVar.h>

// 스켈레탈 메시 천 CVar다(Docs/Design/ClothSimulation 4.5절·13.3.2절). 정의·등록은
// WorldIntegrationSettings.cpp다. 천 인스턴스·컴포넌트가 읽는다(CX7b1b — use_worker_thread는
// CX7b2부터).
namespace rocks::skeletal_mesh_cloth_settings {

// UE p.ClothPhysics 기본값(1)이다.
inline constexpr bool DefaultClothEnabled = true;
// UE p.ClothPhysics.LODThreshold 기본값(−1 = 모든 LOD)이다.
inline constexpr int32 DefaultLodThreshold = -1;
// UE p.ClothPhysics.UseTaskThread 기본값(1)이다.
inline constexpr bool DefaultUseWorkerThread = true;
// UE p.ClothPhysics.WaitForParallelClothTask 기본값(0)이다.
inline constexpr bool DefaultWaitForTask = false;
// UE p.ClothPhysics.OnUpdateTransformTeleport 기본값(1)이다.
inline constexpr bool DefaultTransformTeleport = true;
// UE p.Cloth.TeleportOverride·ResetAfterTeleport·TeleportDistanceThreshold(cm)·
// TeleportRotationThreshold(도) 기본값이다.
inline constexpr bool DefaultTeleportOverride = false;
inline constexpr bool DefaultResetAfterTeleport = true;
inline constexpr float DefaultTeleportDistanceThreshold = 300.0f;
inline constexpr float DefaultTeleportRotationThreshold = 0.0f;
// UE p.Cloth.MaxDeltaTimeTeleportMultiplier 기본값이다.
inline constexpr float DefaultMaxDeltaTimeTeleportMultiplier = 1.5f;
// UE p.Cloth.MaxVelocityScale 기본값이다.
inline constexpr float DefaultMaxVelocityScale = 1.0f;
// UE p.ChaosCloth.Solver.DisableTimeDependentNumIterations 기본값(거짓)이다.
inline constexpr bool DefaultDisableTimeDependentIterations = false;
// UE p.ChaosCloth.GravityMultiplier 기본값이다.
inline constexpr float DefaultGravityMultiplier = 1.0f;
// UE p.ChaosCloth.Solver.MaxVelocity 기본값(0 = 끔)이다.
inline constexpr float DefaultMaxVelocity = 0.0f;
// UE p.ChaosCloth.LegacyDisablesAccurateWind 기본값(참)이다.
inline constexpr bool DefaultLegacyDisablesAccurateWind = true;
// UE p.Chaos.TriangleIntersections.MaxDelta 기본값이다.
inline constexpr float DefaultTriangleIntersectionMaxDelta = 0.01f;
// UE p.ChaosCloth.UseTimeStepSmoothing 기본값(참)이다.
inline constexpr bool DefaultTimeStepSmoothing = true;
// UE p.ChaosCloth.MaxLinearVelocity 외 셋 기본값(0 = 끔)이다.
inline constexpr float DefaultGlobalMaxLinearVelocity = 0.0f;
inline constexpr float DefaultGlobalMaxLinearAcceleration = 0.0f;
inline constexpr float DefaultGlobalMaxAngularVelocity = 0.0f;
inline constexpr float DefaultGlobalMaxAngularAcceleration = 0.0f;

extern CVar<bool> ClothEnabledVar;
extern CVar<int32> LodThresholdVar;
extern CVar<bool> UseWorkerThreadVar;
extern CVar<bool> WaitForTaskVar;
extern CVar<bool> TransformTeleportVar;
extern CVar<bool> TeleportOverrideVar;
extern CVar<bool> ResetAfterTeleportVar;
extern CVar<float> TeleportDistanceThresholdVar;
extern CVar<float> TeleportRotationThresholdVar;
extern CVar<float> MaxDeltaTimeTeleportMultiplierVar;
extern CVar<float> MaxVelocityScaleVar;
extern CVar<bool> DisableTimeDependentIterationsVar;
extern CVar<float> GravityMultiplierVar;
extern CVar<float> MaxVelocityVar;
extern CVar<bool> LegacyDisablesAccurateWindVar;
extern CVar<float> TriangleIntersectionMaxDeltaVar;
extern CVar<bool> TimeStepSmoothingVar;
extern CVar<float> GlobalMaxLinearVelocityVar;
extern CVar<float> GlobalMaxLinearAccelerationVar;
extern CVar<float> GlobalMaxAngularVelocityVar;
extern CVar<float> GlobalMaxAngularAccelerationVar;
extern CVar<float> EnvironmentPaddingVar;
extern CVar<float> EnvironmentThicknessVar;
extern CVar<int32> EnvironmentMaxShapesVar;

} // namespace rocks::skeletal_mesh_cloth_settings
