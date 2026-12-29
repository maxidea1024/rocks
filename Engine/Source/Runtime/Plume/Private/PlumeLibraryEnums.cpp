#include "PlumeEngineTypeTable.h"

#include <Plume/PlumeLibraryEnums.h>

// 라이브러리 enum 값 표다(Docs/Design/Plume/06-ScriptGraphAndCompile/
// 06.12.15-ParticleSpawnModules.ko.md 라이브러리 enum). 값은 UE 표의 차례 번호다(UE
// NewEnumeratorN의 N이 아니다).
namespace rocks::detail {

namespace {

constexpr PlumeEnumValue CoordinateSpaceValues[] = {
    {"Simulation", 0},
    {"World", 1},
    {"Local", 2},
};

constexpr PlumeEnumValue RandomnessModeValues[] = {
    {"SimulationDefaults", 0},
    {"Deterministic", 1},
    {"NonDeterministic", 2},
};

constexpr PlumeEnumValue RandomnessEvaluationValues[] = {
    {"SpawnOnly", 0},
    {"EveryFrame", 1},
};

constexpr PlumeEnumValue LifetimeModeValues[] = {
    {"DirectSet", 0},
    {"Random", 1},
};

constexpr PlumeEnumValue PositionInitializationModeValues[] = {
    {"Unset", 0},
    {"DirectSet", 1},
    {"SimulationPosition", 2},
};

constexpr PlumeEnumValue MassInitializationModeValues[] = {
    {"Unset", 0},
    {"DirectSet", 1},
    {"Random", 2},
};

constexpr PlumeEnumValue ColorInitializationModeValues[] = {
    {"Unset", 0},
    {"DirectSet", 1},
    {"RandomRange", 2},
    {"RandomHueSaturationValue", 3},
};

constexpr PlumeEnumValue ChannelCorrelationValues[] = {
    {"LinkRgba", 0},
    {"LinkRgbLinkA", 1},
    {"RandomIndividualChannels", 2},
};

constexpr PlumeEnumValue SizeScaleModeValues[] = {
    {"Unset", 0}, {"Uniform", 1}, {"RandomUniform", 2}, {"NonUniform", 3}, {"RandomNonUniform", 4},
};

constexpr PlumeEnumValue UvFlippingModeValues[] = {
    {"Unset", 0}, {"RandomX", 1}, {"RandomY", 2}, {"RandomXY", 3}, {"Custom", 4},
};

constexpr PlumeEnumValue SpriteRotationModeValues[] = {
    {"Unset", 0},
    {"Random", 1},
    {"DirectAngle", 2},
    {"DirectNormalizedAngle", 3},
};

constexpr PlumeEnumValue UnsetDirectSetValues[] = {
    {"Unset", 0},
    {"DirectSet", 1},
};

constexpr PlumeEnumValue UnsetDirectSetRandomValues[] = {
    {"Unset", 0},
    {"DirectSet", 1},
    {"Random", 2},
};

constexpr PlumeEnumValue AngleInputValues[] = {
    {"Degrees", 0},
    {"NormalizedAngle", 1},
    {"Radians", 2},
};

constexpr PlumeEnumValue VelocityModeValues[] = {
    {"Linear", 0},
    {"FromPoint", 1},
    {"InCone", 2},
};

constexpr PlumeEnumValue RotationModeValues[] = {
    {"Default", 0},    {"AxisAngle", 1}, {"YawPitchRoll", 2},
    {"Quaternion", 3}, {"Matrix", 4},    {"None", 5},
};

constexpr PlumeEnumValue DefaultNoneValues[] = {
    {"Default", 0},
    {"None", 1},
};

constexpr PlumeEnumValue TransformTypeValues[] = {
    {"Default", 0},
    {"CustomMatrix", 1},
};

constexpr PlumeEnumValue TransformOrderValues[] = {
    {"ScaleRotateOffset", 0},
    {"ScaleOffsetRotate", 1},
};

constexpr PlumeEnumValue LocationShapesValues[] = {
    {"Sphere", 0}, {"Cylinder", 1}, {"BoxPlane", 2}, {"Torus", 3}, {"RingDisc", 4}, {"Cone", 5},
};

constexpr PlumeEnumValue SphereDistributionModeValues[] = {
    {"Random", 0},
    {"Direct", 1},
    {"Uniform", 2},
};

constexpr PlumeEnumValue ExpansionModeValues[] = {
    {"Inside", 0},
    {"Centered", 1},
    {"Outside", 2},
};

constexpr PlumeEnumValue RandomDirectValues[] = {
    {"Random", 0},
    {"Direct", 1},
};

constexpr PlumeEnumValue ConeModeValues[] = {
    {"SphericalCone", 0},
    {"SphericalWedge", 1},
};

constexpr PlumeEnumValue BoxPlaneModeValues[] = {
    {"Box", 0},
    {"Plane", 1},
};

constexpr PlumeEnumValue RingDiscModeValues[] = {
    {"Circle", 0},
    {"Hexagon", 1},
};

constexpr PlumeEnumValue ShapeTorusModeValues[] = {
    {"Torus", 0},
    {"TorusKnot", 1},
};

constexpr PlumeEnumValue AttributeSamplingApplyOutputValues[] = {
    {"Apply", 0},
    {"Output", 1},
};

constexpr PlumeEnumValue HsvToRgbInputValues[] = {
    {"Hsv", 0},
    {"HueSaturationValueAlpha", 1},
};

constexpr PlumeEnumValue ScaleSpriteSizeValues[] = {
    {"Uniform", 0},
    {"UniformCurve", 1},
    {"NonUniform", 2},
    {"NonUniformCurve", 3},
};

constexpr PlumeEnumValue SubUvLookupModeV2Values[] = {
    {"Linear", 0}, {"Curve", 1}, {"Random", 2}, {"InfiniteLoop", 3}, {"DirectIndex", 4},
};

constexpr PlumeEnumValue AutomaticManualValues[] = {
    {"Automatic", 0},
    {"Manual", 1},
};

constexpr PlumeEnumValue MeshOrSpriteValues[] = {
    {"Sprite", 0},
    {"Mesh", 1},
};

constexpr PlumeEnumValue FpsPlayrateValues[] = {
    {"LoopsPerSecond", 0},
    {"FramesPerSecond", 1},
};

constexpr PlumeEnumValue WrapClampValues[] = {
    {"Clamp", 0},
    {"Wrap", 1},
};

// Emitter State의 Life Cycle Mode·Scalability Mode가 함께 쓴다(06.12.24절 PU4f5c).
constexpr PlumeEnumValue SystemSelfValues[] = {
    {"System", 0},
    {"Self", 1},
};

constexpr PlumeEnumValue InactiveModeValues[] = {
    {"CompleteLetParticlesFinishThenKillEmitter", 0},
    {"KillEmitterAndParticlesDieImmediately", 1},
    {"ContinueEmitterDeactivatesButDoesntDieUntilSystemDoes", 2},
};

constexpr PlumeEnumValue EmitterStateOptionsValues[] = {
    {"Infinite", 0},
    {"Once", 1},
    {"Multiple", 2},
};

constexpr PlumeEnumValue InfiniteLoopDurationValues[] = {
    {"Fixed", 0},
    {"Infinite", 1},
};

constexpr PlumeEnumValue OrientationAxisValues[] = {
    {"XAxis", 0},
    {"YAxis", 1},
    {"ZAxis", 2},
};

constexpr PlumeEnumValue SystemInactiveModeValues[] = {
    {"CompleteLetEmittersFinishThenKillTheSystem", 0},
    {"KillSystemAndEmittersDieImmediately", 1},
};

// 9.20.12절 PU8g3d가 더한 정적·스켈레탈 메시 모듈 enum이다.
constexpr PlumeEnumValue StaticMeshSamplingModeValues[] = {
    {"Triangles", 0},
    {"Sockets", 1},
    {"Vertices", 2},
};

constexpr PlumeEnumValue StaticMeshSocketModeValues[] = {
    {"RandomAllSockets", 0},
    {"RandomFilteredSockets", 1},
    {"DirectAllSockets", 2},
    {"DirectFilteredSockets", 3},
};

constexpr PlumeEnumValue StaticMeshTriangleModeValues[] = {
    {"RandomAllTriangles", 0},
    {"RandomSectionFilter", 1},
    {"DirectAllTriangles", 2},
    {"DirectSectionFilter", 3},
};

constexpr PlumeEnumValue StaticMeshVertexModeValues[] = {
    {"RandomVertex", 0},
    {"DirectVertex", 1},
};

constexpr PlumeEnumValue SkeletalMeshPositionSamplingModeValues[] = {
    {"ApplyRigid", 0},
    {"ApplySoft", 1},
    {"Output", 2},
};

constexpr PlumeEnumValue SkeletalMeshTransformsValues[] = {
    {"Simulation", 0}, {"World", 1}, {"Local", 2}, {"SampledMesh", 3}, {"MeshParticle", 4},
};

// 9.21.11절 PU8g4e가 더한 SkeletalMesh 모듈 enum이다(PlumeMeshSamplingMode는 RandomDirectValues).
constexpr PlumeEnumValue BoneSamplingModeValues[] = {
    {"RandomFilteredBones", 0}, {"RandomUnfilteredBones", 1}, {"RandomAllBones", 2},
    {"DirectFilteredBones", 3}, {"DirectUnfilteredBones", 4}, {"DirectAllBones", 5},
};

constexpr PlumeEnumValue BoneSocketSamplingModeValues[] = {
    {"RandomFilteredBoneOrSockets", 0},
    {"DirectFilteredBoneOrSockets", 1},
};

constexpr PlumeEnumValue MeshTransformsValues[] = {
    {"Simulation", 0},
    {"World", 1},
    {"Local", 2},
    {"Mesh", 3},
};

constexpr PlumeEnumValue SkeletalMeshSamplingModeFullValues[] = {
    {"SkeletonBones", 0},    {"SkeletonSockets", 1}, {"SkeletonBonesAndSockets", 2},
    {"SurfaceTriangles", 3}, {"SurfaceVertices", 4},
};

constexpr PlumeEnumValue SocketSamplingModeValues[] = {
    {"RandomFilteredSockets", 0},
    {"DirectFilteredSockets", 1},
};

constexpr PlumeEnumValue TriangleSamplingModeValues[] = {
    {"RandomAllTriangles", 0},
    {"RandomSamplingRegions", 1},
    {"DirectAllTriangles", 2},
    {"DirectSamplingRegions", 3},
};

constexpr PlumeEnumValue VertexSamplingModeValues[] = {
    {"RandomAllVertices", 0},
    {"RandomSamplingRegions", 1},
    {"DirectAllVertices", 2},
    {"DirectSamplingRegions", 3},
};

constexpr PlumeEnumValue SkeletalSpawningValues[] = {
    {"Bones", 0},
    {"Sockets", 1},
    {"BonesAndSockets", 2},
};

constexpr PlumeEnumValue MeshSurfaceSamplingModeValues[] = {
    {"Triangles", 0},
    {"Vertices", 1},
};

const PlumeEngineEnumEntry LibraryEnums[] = {
    {PlumeCoordinateSpaceTypeName, Span<const PlumeEnumValue>(CoordinateSpaceValues)},
    {PlumeRandomnessModeTypeName, Span<const PlumeEnumValue>(RandomnessModeValues)},
    {PlumeRandomnessEvaluationTypeName, Span<const PlumeEnumValue>(RandomnessEvaluationValues)},
    {PlumeLifetimeModeTypeName, Span<const PlumeEnumValue>(LifetimeModeValues)},
    {PlumePositionInitializationModeTypeName,
     Span<const PlumeEnumValue>(PositionInitializationModeValues)},
    {PlumeMassInitializationModeTypeName, Span<const PlumeEnumValue>(MassInitializationModeValues)},
    {PlumeColorInitializationModeTypeName,
     Span<const PlumeEnumValue>(ColorInitializationModeValues)},
    {PlumeChannelCorrelationTypeName, Span<const PlumeEnumValue>(ChannelCorrelationValues)},
    {PlumeSizeScaleModeTypeName, Span<const PlumeEnumValue>(SizeScaleModeValues)},
    {PlumeUvFlippingModeTypeName, Span<const PlumeEnumValue>(UvFlippingModeValues)},
    {PlumeSpriteRotationModeTypeName, Span<const PlumeEnumValue>(SpriteRotationModeValues)},
    {PlumeUnsetDirectSetTypeName, Span<const PlumeEnumValue>(UnsetDirectSetValues)},
    {PlumeUnsetDirectSetRandomTypeName, Span<const PlumeEnumValue>(UnsetDirectSetRandomValues)},
    {PlumeAngleInputTypeName, Span<const PlumeEnumValue>(AngleInputValues)},
    {PlumeVelocityModeTypeName, Span<const PlumeEnumValue>(VelocityModeValues)},
    {PlumeRotationModeTypeName, Span<const PlumeEnumValue>(RotationModeValues)},
    {PlumeScaleModeTypeName, Span<const PlumeEnumValue>(DefaultNoneValues)},
    {PlumeOffsetModeTypeName, Span<const PlumeEnumValue>(DefaultNoneValues)},
    {PlumeTransformTypeTypeName, Span<const PlumeEnumValue>(TransformTypeValues)},
    {PlumeTransformOrderTypeName, Span<const PlumeEnumValue>(TransformOrderValues)},
    {PlumeLocationShapesTypeName, Span<const PlumeEnumValue>(LocationShapesValues)},
    {PlumeSphereDistributionModeTypeName, Span<const PlumeEnumValue>(SphereDistributionModeValues)},
    {PlumeExpansionModeTypeName, Span<const PlumeEnumValue>(ExpansionModeValues)},
    {PlumeCylinderModeTypeName, Span<const PlumeEnumValue>(RandomDirectValues)},
    {PlumeConeModeTypeName, Span<const PlumeEnumValue>(ConeModeValues)},
    {PlumeBoxPlaneModeTypeName, Span<const PlumeEnumValue>(BoxPlaneModeValues)},
    {PlumeRingDiscModeTypeName, Span<const PlumeEnumValue>(RingDiscModeValues)},
    {PlumeShapeTorusModeTypeName, Span<const PlumeEnumValue>(ShapeTorusModeValues)},
    {PlumeTorusDistributionModeTypeName, Span<const PlumeEnumValue>(RandomDirectValues)},
    {PlumeAttributeSamplingApplyOutputTypeName,
     Span<const PlumeEnumValue>(AttributeSamplingApplyOutputValues)},
    {PlumeHsvToRgbInputTypeName, Span<const PlumeEnumValue>(HsvToRgbInputValues)},
    {PlumeScaleSpriteSizeTypeName, Span<const PlumeEnumValue>(ScaleSpriteSizeValues)},
    {PlumeSubUvLookupModeV2TypeName, Span<const PlumeEnumValue>(SubUvLookupModeV2Values)},
    {PlumeAutomaticManualTypeName, Span<const PlumeEnumValue>(AutomaticManualValues)},
    {PlumeMeshOrSpriteTypeName, Span<const PlumeEnumValue>(MeshOrSpriteValues)},
    {PlumeFpsPlayrateTypeName, Span<const PlumeEnumValue>(FpsPlayrateValues)},
    {PlumeWrapClampTypeName, Span<const PlumeEnumValue>(WrapClampValues)},
    {PlumeEmitterLifeCycleModeTypeName, Span<const PlumeEnumValue>(SystemSelfValues)},
    {PlumeEmitterScalabilityModeLimitedTypeName, Span<const PlumeEnumValue>(SystemSelfValues)},
    {PlumeInactiveModeTypeName, Span<const PlumeEnumValue>(InactiveModeValues)},
    {PlumeEmitterStateOptionsTypeName, Span<const PlumeEnumValue>(EmitterStateOptionsValues)},
    {PlumeInfiniteLoopDurationTypeName, Span<const PlumeEnumValue>(InfiniteLoopDurationValues)},
    {PlumeSystemInactiveModeTypeName, Span<const PlumeEnumValue>(SystemInactiveModeValues)},
    {PlumeOrientationAxisTypeName, Span<const PlumeEnumValue>(OrientationAxisValues)},
    {PlumeStaticMeshSamplingModeTypeName, Span<const PlumeEnumValue>(StaticMeshSamplingModeValues)},
    {PlumeStaticMeshSocketModeTypeName, Span<const PlumeEnumValue>(StaticMeshSocketModeValues)},
    {PlumeStaticMeshTriangleModeTypeName, Span<const PlumeEnumValue>(StaticMeshTriangleModeValues)},
    {PlumeStaticMeshVertexModeTypeName, Span<const PlumeEnumValue>(StaticMeshVertexModeValues)},
    {PlumeSkeletalMeshPositionSamplingModeTypeName,
     Span<const PlumeEnumValue>(SkeletalMeshPositionSamplingModeValues)},
    {PlumeSkeletalMeshTransformsTypeName, Span<const PlumeEnumValue>(SkeletalMeshTransformsValues)},
    {PlumeBoneSamplingModeTypeName, Span<const PlumeEnumValue>(BoneSamplingModeValues)},
    {PlumeBoneSocketSamplingModeTypeName, Span<const PlumeEnumValue>(BoneSocketSamplingModeValues)},
    {PlumeMeshTransformsTypeName, Span<const PlumeEnumValue>(MeshTransformsValues)},
    {PlumeSkeletalMeshSamplingModeFullTypeName,
     Span<const PlumeEnumValue>(SkeletalMeshSamplingModeFullValues)},
    {PlumeSocketSamplingModeTypeName, Span<const PlumeEnumValue>(SocketSamplingModeValues)},
    {PlumeTriangleSamplingModeTypeName, Span<const PlumeEnumValue>(TriangleSamplingModeValues)},
    {PlumeVertexSamplingModeTypeName, Span<const PlumeEnumValue>(VertexSamplingModeValues)},
    {PlumeSkeletalSpawningTypeName, Span<const PlumeEnumValue>(SkeletalSpawningValues)},
    {PlumeMeshSamplingModeTypeName, Span<const PlumeEnumValue>(RandomDirectValues)},
    {PlumeMeshSurfaceSamplingModeTypeName,
     Span<const PlumeEnumValue>(MeshSurfaceSamplingModeValues)},
};

} // namespace

Span<const PlumeEngineEnumEntry> PlumeLibraryEnumEntries() noexcept {
    return Span<const PlumeEngineEnumEntry>(LibraryEnums);
}

} // namespace rocks::detail
