#pragma once

#include <Core/Text/StringView.h>

// 엔진 스크립트 라이브러리(모듈·함수·동적 입력)가 쓰는 enum 타입 이름이다
// (Docs/Design/Plume/06-ScriptGraphAndCompile/06.12.15-ParticleSpawnModules.ko.md 라이브러리 enum —
// PUD98). UE Niagara 콘텐츠 enum(UserDefinedEnum 자산)과 모듈이 쓰는 C++ enum에 대응한다. 값은 UE
// 표의 차례 번호(0부터)이고 값 이름은 UE 표시 문자열의 PascalCase다(UE 이름 대응은 문서 표).
// 등록은 엔진 타입 등록(RegisterPlumeEngineTypes — PlumeEngineTypes.h)이 함께 하고, 등록표가
// 이름을 처음 찾을 때도 저절로 된다.
//
// 사용 예:
//   auto mode = PlumeTypeRegistry::Find(PlumeRandomnessModeTypeName);
//   // mode.Value()의 값 목록: SimulationDefaults 0, Deterministic 1, NonDeterministic 2
namespace rocks {

// UE ENiagaraCoordinateSpace: Simulation, World, Local.
inline constexpr StringView PlumeCoordinateSpaceTypeName = "PlumeCoordinateSpace";
// UE ENiagaraRandomnessMode: SimulationDefaults, Deterministic, NonDeterministic.
inline constexpr StringView PlumeRandomnessModeTypeName = "PlumeRandomnessMode";
// UE ENiagaraRandomnessEvaluation: SpawnOnly, EveryFrame.
inline constexpr StringView PlumeRandomnessEvaluationTypeName = "PlumeRandomnessEvaluation";
// UE ENiagara_LifetimeMode: DirectSet, Random.
inline constexpr StringView PlumeLifetimeModeTypeName = "PlumeLifetimeMode";
// UE ENiagara_PositionInitializationMode: Unset, DirectSet, SimulationPosition.
inline constexpr StringView PlumePositionInitializationModeTypeName =
    "PlumePositionInitializationMode";
// UE ENiagara_MassInitializationMode: Unset, DirectSet, Random.
inline constexpr StringView PlumeMassInitializationModeTypeName = "PlumeMassInitializationMode";
// UE ENiagara_ColorInitializationMode: Unset, DirectSet, RandomRange, RandomHueSaturationValue.
inline constexpr StringView PlumeColorInitializationModeTypeName = "PlumeColorInitializationMode";
// UE ENiagaraChannelCorrelation: LinkRgba, LinkRgbLinkA, RandomIndividualChannels.
inline constexpr StringView PlumeChannelCorrelationTypeName = "PlumeChannelCorrelation";
// UE ENiagara_SizeScaleMode: Unset, Uniform, RandomUniform, NonUniform, RandomNonUniform.
inline constexpr StringView PlumeSizeScaleModeTypeName = "PlumeSizeScaleMode";
// UE ENiagara_UVFlippingMode: Unset, RandomX, RandomY, RandomXY, Custom.
inline constexpr StringView PlumeUvFlippingModeTypeName = "PlumeUvFlippingMode";
// UE ENiagara_SpriteRotationMode: Unset, Random, DirectAngle, DirectNormalizedAngle.
inline constexpr StringView PlumeSpriteRotationModeTypeName = "PlumeSpriteRotationMode";
// UE ENiagara_UnsetDirectSet: Unset, DirectSet.
inline constexpr StringView PlumeUnsetDirectSetTypeName = "PlumeUnsetDirectSet";
// UE ENiagara_UnsetDirectSetRandom: Unset, DirectSet, Random.
inline constexpr StringView PlumeUnsetDirectSetRandomTypeName = "PlumeUnsetDirectSetRandom";
// UE ENiagara_AngleInput: Degrees, NormalizedAngle, Radians.
inline constexpr StringView PlumeAngleInputTypeName = "PlumeAngleInput";
// UE ENiagara_VelocityMode: Linear, FromPoint, InCone.
inline constexpr StringView PlumeVelocityModeTypeName = "PlumeVelocityMode";
// UE ENiagara_RotationMode: Default, AxisAngle, YawPitchRoll, Quaternion, Matrix, None.
inline constexpr StringView PlumeRotationModeTypeName = "PlumeRotationMode";
// UE ENiagara_ScaleMode: Default, None.
inline constexpr StringView PlumeScaleModeTypeName = "PlumeScaleMode";
// UE ENiagara_OffsetMode: Default, None.
inline constexpr StringView PlumeOffsetModeTypeName = "PlumeOffsetMode";
// UE ENiagara_TransformType: Default, CustomMatrix.
inline constexpr StringView PlumeTransformTypeTypeName = "PlumeTransformType";
// UE ENiagara_TransformOrder: ScaleRotateOffset, ScaleOffsetRotate.
inline constexpr StringView PlumeTransformOrderTypeName = "PlumeTransformOrder";
// UE ENiagara_LocationShapes: Sphere, Cylinder, BoxPlane, Torus, RingDisc, Cone.
inline constexpr StringView PlumeLocationShapesTypeName = "PlumeLocationShapes";
// UE ENiagaraSphereDistributionMode: Random, Direct, Uniform.
inline constexpr StringView PlumeSphereDistributionModeTypeName = "PlumeSphereDistributionMode";
// UE ENiagaraExpansionMode: Inside, Centered, Outside.
inline constexpr StringView PlumeExpansionModeTypeName = "PlumeExpansionMode";
// UE ENiagara_CylinderMode: Random, Direct.
inline constexpr StringView PlumeCylinderModeTypeName = "PlumeCylinderMode";
// UE ENiagara_ConeMode: SphericalCone, SphericalWedge.
inline constexpr StringView PlumeConeModeTypeName = "PlumeConeMode";
// UE ENiagara_BoxPlaneMode: Box, Plane.
inline constexpr StringView PlumeBoxPlaneModeTypeName = "PlumeBoxPlaneMode";
// UE ENiagaraRingDiscMode: Circle, Hexagon.
inline constexpr StringView PlumeRingDiscModeTypeName = "PlumeRingDiscMode";
// UE ENiagaraShapeTorusMode: Torus, TorusKnot.
inline constexpr StringView PlumeShapeTorusModeTypeName = "PlumeShapeTorusMode";
// UE ENiagaraTorusDistributionMode: Random, Direct.
inline constexpr StringView PlumeTorusDistributionModeTypeName = "PlumeTorusDistributionMode";
// UE ENiagara_AttributeSamplingApplyOutput: Apply, Output.
inline constexpr StringView PlumeAttributeSamplingApplyOutputTypeName =
    "PlumeAttributeSamplingApplyOutput";
// UE ENiagaraHSVToRGBInputSelector: Hsv, HueSaturationValueAlpha(HSVToRGB 2.0 입력 고르기 —
// 06.12.17절 PU4f2d2).
inline constexpr StringView PlumeHsvToRgbInputTypeName = "PlumeHsvToRgbInput";
// UE ENiagara_ScaleSpriteSize: Uniform, UniformCurve, NonUniform, NonUniformCurve(Scale Sprite Size
// 1.1 모드 — 06.12.21절 PU4f4a).
inline constexpr StringView PlumeScaleSpriteSizeTypeName = "PlumeScaleSpriteSize";
// UE ENiagara_SubUVLookupModeV2: Linear, Curve, Random, InfiniteLoop, DirectIndex(SubUV Animation
// V2 모드 — 06.12.22절 PU4f4b).
inline constexpr StringView PlumeSubUvLookupModeV2TypeName = "PlumeSubUvLookupModeV2";
// UE ENiagara_AutomaticManual: Automatic, Manual(SubUV 설정 출처 — 06.12.22절 PU4f4b).
inline constexpr StringView PlumeAutomaticManualTypeName = "PlumeAutomaticManual";
// UE ENiagaraMeshOrSprite: Sprite, Mesh(렌더러 종류 — 06.12.22절 PU4f4b).
inline constexpr StringView PlumeMeshOrSpriteTypeName = "PlumeMeshOrSprite";
// UE ENiagara_FPSPlayrate: LoopsPerSecond, FramesPerSecond(SubUV 재생 단위 — 06.12.22절 PU4f4b).
inline constexpr StringView PlumeFpsPlayrateTypeName = "PlumeFpsPlayrate";
// UE ENiagara_WrapClamp: Clamp, Wrap(범위 경계 — 06.12.22절 PU4f4b).
inline constexpr StringView PlumeWrapClampTypeName = "PlumeWrapClamp";
// UE ENiagaraEmitterLifeCycleMode: System, Self(Emitter State 수명 주기 출처 — 06.12.24절 PU4f5c).
inline constexpr StringView PlumeEmitterLifeCycleModeTypeName = "PlumeEmitterLifeCycleMode";
// UE ENiagaraEmitterScalabilityMode_Limited: System, Self(규모 판정 출처 — 06.12.24절).
inline constexpr StringView PlumeEmitterScalabilityModeLimitedTypeName =
    "PlumeEmitterScalabilityModeLimited";
// UE ENiagaraInactiveMode: CompleteLetParticlesFinishThenKillEmitter,
// KillEmitterAndParticlesDieImmediately, ContinueEmitterDeactivatesButDoesntDieUntilSystemDoes
// (Emitter State Inactive Response — 06.12.24절).
inline constexpr StringView PlumeInactiveModeTypeName = "PlumeInactiveMode";
// UE ENiagara_EmitterStateOptions: Infinite, Once, Multiple(Loop Behavior — 06.12.24절).
inline constexpr StringView PlumeEmitterStateOptionsTypeName = "PlumeEmitterStateOptions";
// UE ENiagara_InfiniteLoopDuration: Fixed, Infinite(Emitter State Loop Duration Mode — 06.12.24절).
inline constexpr StringView PlumeInfiniteLoopDurationTypeName = "PlumeInfiniteLoopDuration";
// UE ENiagaraSystemInactiveMode: CompleteLetEmittersFinishThenKillTheSystem,
// KillSystemAndEmittersDieImmediately(System State Inactive Response — 06.12.25절).
inline constexpr StringView PlumeSystemInactiveModeTypeName = "PlumeSystemInactiveMode";
// UE ENiagaraOrientationAxis: XAxis, YAxis, ZAxis(DebugDraw 지속 원기둥 축 — Docs/Design/Plume/
// 09-DataPorts/09.19-Pu8g2DebugDrawPort.ko.md 9.19.9절).
inline constexpr StringView PlumeOrientationAxisTypeName = "PlumeOrientationAxis";
// 정적·스켈레탈 메시 모듈 enum이다(Docs/Design/Plume/09-DataPorts/
// 09.20.10-Pu8g3EditorTestsDecisions.ko.md 9.20.12절 — 엔진 원본 StaticMeshLocation 등).
// UE ENiagara_StaticSamplingMode: Triangles, Sockets, Vertices.
inline constexpr StringView PlumeStaticMeshSamplingModeTypeName = "PlumeStaticMeshSamplingMode";
// UE ENiagara_StaticSocketMode: Random (All Sockets), Random (Filtered Sockets), Direct (All
// Sockets), Direct (Filtered Sockets).
inline constexpr StringView PlumeStaticMeshSocketModeTypeName = "PlumeStaticMeshSocketMode";
// UE ENiagara_StaticTriangleMode: Random (All Triangles), Random (Section Filter), Direct (All
// Triangles), Direct (Section Filter).
inline constexpr StringView PlumeStaticMeshTriangleModeTypeName = "PlumeStaticMeshTriangleMode";
// UE ENiagara_StaticVertexMode: Random Vertex, Direct Vertex.
inline constexpr StringView PlumeStaticMeshVertexModeTypeName = "PlumeStaticMeshVertexMode";
// UE ENiagaraSkelMeshPositionSamplingMode: Apply (Rigid), Apply (Soft), Output(SkeletalMesh 포트도
// 쓴다 — PU8g4).
inline constexpr StringView PlumeSkeletalMeshPositionSamplingModeTypeName =
    "PlumeSkeletalMeshPositionSamplingMode";
// UE ENiagaraSkelMeshTransforms: Simulation, World, Local, Sampled Mesh, Mesh Particle.
inline constexpr StringView PlumeSkeletalMeshTransformsTypeName = "PlumeSkeletalMeshTransforms";
// 9.21.11절 PU8g4e가 더한 SkeletalMesh 모듈 enum이다(값은 UE 표 차례).
// UE ENiagaraBoneSamplingMode: Random (Filtered Bones), Random (Unfiltered Bones), Random (All
// Bones), Direct (Filtered Bones), Direct (Unfiltered Bones), Direct (All Bones).
inline constexpr StringView PlumeBoneSamplingModeTypeName = "PlumeBoneSamplingMode";
// UE ENiagaraBoneSocketSamplingMode: Random (Filtered Bone or Sockets), Direct (Filtered Bone or
// Sockets).
inline constexpr StringView PlumeBoneSocketSamplingModeTypeName = "PlumeBoneSocketSamplingMode";
// UE ENiagaraMeshTransforms: Simulation, World, Local, Mesh.
inline constexpr StringView PlumeMeshTransformsTypeName = "PlumeMeshTransforms";
// UE ENiagaraSkelSamplingModeFull: Skeleton (Bones), Skeleton (Sockets), Skeleton (Bones and
// Sockets), Surface (Triangles), Surface (Vertices).
inline constexpr StringView PlumeSkeletalMeshSamplingModeFullTypeName =
    "PlumeSkeletalMeshSamplingModeFull";
// UE ENiagaraSocketSamplingMode: Random (Filtered Sockets), Direct (Filtered Sockets).
inline constexpr StringView PlumeSocketSamplingModeTypeName = "PlumeSocketSamplingMode";
// UE ENiagaraTriangleSamplingMode: Random (All Triangles), Random (Sampling Regions), Direct (All
// Triangles), Direct (Sampling Regions).
inline constexpr StringView PlumeTriangleSamplingModeTypeName = "PlumeTriangleSamplingMode";
// UE ENiagaraVertexSamplingMode: Random (All Vertices), Random (Sampling Regions), Direct (All
// Vertices), Direct (Sampling Regions).
inline constexpr StringView PlumeVertexSamplingModeTypeName = "PlumeVertexSamplingMode";
// UE ENiagaraSkeletalSpawning: Bones, Sockets, Bones and Sockets.
inline constexpr StringView PlumeSkeletalSpawningTypeName = "PlumeSkeletalSpawning";
// UE ENiagaraMeshSamplingMode: Random, Direct.
inline constexpr StringView PlumeMeshSamplingModeTypeName = "PlumeMeshSamplingMode";
// UE ENiagaraMeshSurfaceSamplingMode: Triangles, Vertices.
inline constexpr StringView PlumeMeshSurfaceSamplingModeTypeName = "PlumeMeshSurfaceSamplingMode";

} // namespace rocks
