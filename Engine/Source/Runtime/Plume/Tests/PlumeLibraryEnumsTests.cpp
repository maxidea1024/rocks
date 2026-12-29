#include <Core/Containers/Span.h>
#include <Core/Text/StringView.h>
#include <Plume/PlumeEngineTypes.h>
#include <Plume/PlumeExecutionState.h>
#include <Plume/PlumeLibraryEnums.h>
#include <Plume/PlumeTypeRegistry.h>
#include <TestSupport/Test.h>

// 라이브러리 enum 시험이다(Docs/Design/Plume/06-ScriptGraphAndCompile/
// 06.12.15-ParticleSpawnModules.ko.md 라이브러리 enum — 값은 UE 표 차례, 이름은 PascalCase).
namespace plume_library_enums_tests_file {

using namespace rocks;

namespace {

// 문서 표를 그대로 옮긴 기대값이다(구현 표와 따로 적는다).
struct LibraryEnumExpectation {
    StringView typeName;
    Span<const StringView> valueNames;
};

constexpr StringView LibraryCoordinateSpace[] = {"Simulation", "World", "Local"};
constexpr StringView LibraryRandomnessMode[] = {"SimulationDefaults", "Deterministic",
                                                "NonDeterministic"};
constexpr StringView LibraryRandomnessEvaluation[] = {"SpawnOnly", "EveryFrame"};
constexpr StringView LibraryLifetimeMode[] = {"DirectSet", "Random"};
constexpr StringView LibraryPositionInitializationMode[] = {"Unset", "DirectSet",
                                                            "SimulationPosition"};
constexpr StringView LibraryMassInitializationMode[] = {"Unset", "DirectSet", "Random"};
constexpr StringView LibraryColorInitializationMode[] = {"Unset", "DirectSet", "RandomRange",
                                                         "RandomHueSaturationValue"};
constexpr StringView LibraryChannelCorrelation[] = {"LinkRgba", "LinkRgbLinkA",
                                                    "RandomIndividualChannels"};
constexpr StringView LibrarySizeScaleMode[] = {"Unset", "Uniform", "RandomUniform", "NonUniform",
                                               "RandomNonUniform"};
constexpr StringView LibraryUvFlippingMode[] = {"Unset", "RandomX", "RandomY", "RandomXY",
                                                "Custom"};
constexpr StringView LibrarySpriteRotationMode[] = {"Unset", "Random", "DirectAngle",
                                                    "DirectNormalizedAngle"};
constexpr StringView LibraryUnsetDirectSet[] = {"Unset", "DirectSet"};
constexpr StringView LibraryUnsetDirectSetRandom[] = {"Unset", "DirectSet", "Random"};
constexpr StringView LibraryAngleInput[] = {"Degrees", "NormalizedAngle", "Radians"};
constexpr StringView LibraryVelocityMode[] = {"Linear", "FromPoint", "InCone"};
constexpr StringView LibraryRotationMode[] = {"Default",    "AxisAngle", "YawPitchRoll",
                                              "Quaternion", "Matrix",    "None"};
constexpr StringView LibraryDefaultNone[] = {"Default", "None"};
constexpr StringView LibraryTransformType[] = {"Default", "CustomMatrix"};
constexpr StringView LibraryTransformOrder[] = {"ScaleRotateOffset", "ScaleOffsetRotate"};
constexpr StringView LibraryLocationShapes[] = {"Sphere", "Cylinder", "BoxPlane",
                                                "Torus",  "RingDisc", "Cone"};
constexpr StringView LibrarySphereDistributionMode[] = {"Random", "Direct", "Uniform"};
constexpr StringView LibraryExpansionMode[] = {"Inside", "Centered", "Outside"};
constexpr StringView LibraryRandomDirect[] = {"Random", "Direct"};
constexpr StringView LibraryConeMode[] = {"SphericalCone", "SphericalWedge"};
constexpr StringView LibraryBoxPlaneMode[] = {"Box", "Plane"};
constexpr StringView LibraryRingDiscMode[] = {"Circle", "Hexagon"};
constexpr StringView LibraryShapeTorusMode[] = {"Torus", "TorusKnot"};
constexpr StringView LibraryAttributeSamplingApplyOutput[] = {"Apply", "Output"};
// 06.12.17절 PU4f2d2가 더한 enum이다.
constexpr StringView LibraryHsvToRgbInput[] = {"Hsv", "HueSaturationValueAlpha"};
// 06.12.21절 PU4f4a가 더한 enum이다.
constexpr StringView LibraryScaleSpriteSize[] = {"Uniform", "UniformCurve", "NonUniform",
                                                 "NonUniformCurve"};
// 06.12.22절 PU4f4b가 더한 enum이다.
constexpr StringView LibrarySubUvLookupModeV2[] = {"Linear", "Curve", "Random", "InfiniteLoop",
                                                   "DirectIndex"};
constexpr StringView LibraryAutomaticManual[] = {"Automatic", "Manual"};
constexpr StringView LibraryMeshOrSprite[] = {"Sprite", "Mesh"};
constexpr StringView LibraryFpsPlayrate[] = {"LoopsPerSecond", "FramesPerSecond"};
constexpr StringView LibraryWrapClamp[] = {"Clamp", "Wrap"};
// 06.12.24절 PU4f5c가 더한 enum이다(수명 주기·규모 판정 출처는 같은 값 표).
constexpr StringView LibrarySystemSelf[] = {"System", "Self"};
constexpr StringView LibraryInactiveMode[] = {
    "CompleteLetParticlesFinishThenKillEmitter", "KillEmitterAndParticlesDieImmediately",
    "ContinueEmitterDeactivatesButDoesntDieUntilSystemDoes"};
constexpr StringView LibraryEmitterStateOptions[] = {"Infinite", "Once", "Multiple"};
constexpr StringView LibraryInfiniteLoopDuration[] = {"Fixed", "Infinite"};
// 06.12.25절 PU4f5d가 더한 enum이다.
constexpr StringView LibrarySystemInactiveMode[] = {"CompleteLetEmittersFinishThenKillTheSystem",
                                                    "KillSystemAndEmittersDieImmediately"};
// 09.19.9절 PU8g2가 더한 enum이다.
constexpr StringView LibraryOrientationAxis[] = {"XAxis", "YAxis", "ZAxis"};
// 09.20.12절 PU8g3d가 더한 enum이다.
constexpr StringView LibraryStaticMeshSamplingMode[] = {"Triangles", "Sockets", "Vertices"};
constexpr StringView LibraryStaticMeshSocketMode[] = {"RandomAllSockets", "RandomFilteredSockets",
                                                      "DirectAllSockets", "DirectFilteredSockets"};
constexpr StringView LibraryStaticMeshTriangleMode[] = {
    "RandomAllTriangles", "RandomSectionFilter", "DirectAllTriangles", "DirectSectionFilter"};
constexpr StringView LibraryStaticMeshVertexMode[] = {"RandomVertex", "DirectVertex"};
constexpr StringView LibrarySkeletalMeshPositionSamplingMode[] = {"ApplyRigid", "ApplySoft",
                                                                  "Output"};
constexpr StringView LibrarySkeletalMeshTransforms[] = {"Simulation", "World", "Local",
                                                        "SampledMesh", "MeshParticle"};
constexpr StringView LibraryBoneSamplingMode[] = {"RandomFilteredBones",   "RandomUnfilteredBones",
                                                  "RandomAllBones",        "DirectFilteredBones",
                                                  "DirectUnfilteredBones", "DirectAllBones"};
constexpr StringView LibraryBoneSocketSamplingMode[] = {"RandomFilteredBoneOrSockets",
                                                        "DirectFilteredBoneOrSockets"};
constexpr StringView LibraryMeshTransforms[] = {"Simulation", "World", "Local", "Mesh"};
constexpr StringView LibrarySkeletalMeshSamplingModeFull[] = {
    "SkeletonBones", "SkeletonSockets", "SkeletonBonesAndSockets", "SurfaceTriangles",
    "SurfaceVertices"};
constexpr StringView LibrarySocketSamplingMode[] = {"RandomFilteredSockets",
                                                    "DirectFilteredSockets"};
constexpr StringView LibraryTriangleSamplingMode[] = {
    "RandomAllTriangles", "RandomSamplingRegions", "DirectAllTriangles", "DirectSamplingRegions"};
constexpr StringView LibraryVertexSamplingMode[] = {"RandomAllVertices", "RandomSamplingRegions",
                                                    "DirectAllVertices", "DirectSamplingRegions"};
constexpr StringView LibrarySkeletalSpawning[] = {"Bones", "Sockets", "BonesAndSockets"};
constexpr StringView LibraryMeshSamplingMode[] = {"Random", "Direct"};
constexpr StringView LibraryMeshSurfaceSamplingMode[] = {"Triangles", "Vertices"};

// 문서 표의 타입 수다(06.12.15절 표 30 + 06.12.17절 1 + 06.12.21절 1 + 06.12.22절 5 + 06.12.24절
// 5 + 06.12.25절 1 + 09.19.9절 1 + 09.20.12절 6 + 09.21.11절 10).
constexpr usize LibraryEnumCount = 60;

const LibraryEnumExpectation LibraryExpected[] = {
    {"PlumeCoordinateSpace", Span<const StringView>(LibraryCoordinateSpace)},
    {"PlumeRandomnessMode", Span<const StringView>(LibraryRandomnessMode)},
    {"PlumeRandomnessEvaluation", Span<const StringView>(LibraryRandomnessEvaluation)},
    {"PlumeLifetimeMode", Span<const StringView>(LibraryLifetimeMode)},
    {"PlumePositionInitializationMode", Span<const StringView>(LibraryPositionInitializationMode)},
    {"PlumeMassInitializationMode", Span<const StringView>(LibraryMassInitializationMode)},
    {"PlumeColorInitializationMode", Span<const StringView>(LibraryColorInitializationMode)},
    {"PlumeChannelCorrelation", Span<const StringView>(LibraryChannelCorrelation)},
    {"PlumeSizeScaleMode", Span<const StringView>(LibrarySizeScaleMode)},
    {"PlumeUvFlippingMode", Span<const StringView>(LibraryUvFlippingMode)},
    {"PlumeSpriteRotationMode", Span<const StringView>(LibrarySpriteRotationMode)},
    {"PlumeUnsetDirectSet", Span<const StringView>(LibraryUnsetDirectSet)},
    {"PlumeUnsetDirectSetRandom", Span<const StringView>(LibraryUnsetDirectSetRandom)},
    {"PlumeAngleInput", Span<const StringView>(LibraryAngleInput)},
    {"PlumeVelocityMode", Span<const StringView>(LibraryVelocityMode)},
    {"PlumeRotationMode", Span<const StringView>(LibraryRotationMode)},
    {"PlumeScaleMode", Span<const StringView>(LibraryDefaultNone)},
    {"PlumeOffsetMode", Span<const StringView>(LibraryDefaultNone)},
    {"PlumeTransformType", Span<const StringView>(LibraryTransformType)},
    {"PlumeTransformOrder", Span<const StringView>(LibraryTransformOrder)},
    {"PlumeLocationShapes", Span<const StringView>(LibraryLocationShapes)},
    {"PlumeSphereDistributionMode", Span<const StringView>(LibrarySphereDistributionMode)},
    {"PlumeExpansionMode", Span<const StringView>(LibraryExpansionMode)},
    {"PlumeCylinderMode", Span<const StringView>(LibraryRandomDirect)},
    {"PlumeConeMode", Span<const StringView>(LibraryConeMode)},
    {"PlumeBoxPlaneMode", Span<const StringView>(LibraryBoxPlaneMode)},
    {"PlumeRingDiscMode", Span<const StringView>(LibraryRingDiscMode)},
    {"PlumeShapeTorusMode", Span<const StringView>(LibraryShapeTorusMode)},
    {"PlumeTorusDistributionMode", Span<const StringView>(LibraryRandomDirect)},
    {"PlumeAttributeSamplingApplyOutput",
     Span<const StringView>(LibraryAttributeSamplingApplyOutput)},
    {"PlumeHsvToRgbInput", Span<const StringView>(LibraryHsvToRgbInput)},
    {"PlumeScaleSpriteSize", Span<const StringView>(LibraryScaleSpriteSize)},
    {"PlumeSubUvLookupModeV2", Span<const StringView>(LibrarySubUvLookupModeV2)},
    {"PlumeAutomaticManual", Span<const StringView>(LibraryAutomaticManual)},
    {"PlumeMeshOrSprite", Span<const StringView>(LibraryMeshOrSprite)},
    {"PlumeFpsPlayrate", Span<const StringView>(LibraryFpsPlayrate)},
    {"PlumeWrapClamp", Span<const StringView>(LibraryWrapClamp)},
    {"PlumeEmitterLifeCycleMode", Span<const StringView>(LibrarySystemSelf)},
    {"PlumeEmitterScalabilityModeLimited", Span<const StringView>(LibrarySystemSelf)},
    {"PlumeInactiveMode", Span<const StringView>(LibraryInactiveMode)},
    {"PlumeEmitterStateOptions", Span<const StringView>(LibraryEmitterStateOptions)},
    {"PlumeInfiniteLoopDuration", Span<const StringView>(LibraryInfiniteLoopDuration)},
    {"PlumeSystemInactiveMode", Span<const StringView>(LibrarySystemInactiveMode)},
    {"PlumeOrientationAxis", Span<const StringView>(LibraryOrientationAxis)},
    {"PlumeStaticMeshSamplingMode", Span<const StringView>(LibraryStaticMeshSamplingMode)},
    {"PlumeStaticMeshSocketMode", Span<const StringView>(LibraryStaticMeshSocketMode)},
    {"PlumeStaticMeshTriangleMode", Span<const StringView>(LibraryStaticMeshTriangleMode)},
    {"PlumeStaticMeshVertexMode", Span<const StringView>(LibraryStaticMeshVertexMode)},
    {"PlumeSkeletalMeshPositionSamplingMode",
     Span<const StringView>(LibrarySkeletalMeshPositionSamplingMode)},
    {"PlumeSkeletalMeshTransforms", Span<const StringView>(LibrarySkeletalMeshTransforms)},
    {"PlumeBoneSamplingMode", Span<const StringView>(LibraryBoneSamplingMode)},
    {"PlumeBoneSocketSamplingMode", Span<const StringView>(LibraryBoneSocketSamplingMode)},
    {"PlumeMeshTransforms", Span<const StringView>(LibraryMeshTransforms)},
    {"PlumeSkeletalMeshSamplingModeFull",
     Span<const StringView>(LibrarySkeletalMeshSamplingModeFull)},
    {"PlumeSocketSamplingMode", Span<const StringView>(LibrarySocketSamplingMode)},
    {"PlumeTriangleSamplingMode", Span<const StringView>(LibraryTriangleSamplingMode)},
    {"PlumeVertexSamplingMode", Span<const StringView>(LibraryVertexSamplingMode)},
    {"PlumeSkeletalSpawning", Span<const StringView>(LibrarySkeletalSpawning)},
    {"PlumeMeshSamplingMode", Span<const StringView>(LibraryMeshSamplingMode)},
    {"PlumeMeshSurfaceSamplingMode", Span<const StringView>(LibraryMeshSurfaceSamplingMode)},
};

// 공개 이름 상수다(문서 표와 같은 차례).
const StringView LibraryNameConstants[] = {
    PlumeCoordinateSpaceTypeName,
    PlumeRandomnessModeTypeName,
    PlumeRandomnessEvaluationTypeName,
    PlumeLifetimeModeTypeName,
    PlumePositionInitializationModeTypeName,
    PlumeMassInitializationModeTypeName,
    PlumeColorInitializationModeTypeName,
    PlumeChannelCorrelationTypeName,
    PlumeSizeScaleModeTypeName,
    PlumeUvFlippingModeTypeName,
    PlumeSpriteRotationModeTypeName,
    PlumeUnsetDirectSetTypeName,
    PlumeUnsetDirectSetRandomTypeName,
    PlumeAngleInputTypeName,
    PlumeVelocityModeTypeName,
    PlumeRotationModeTypeName,
    PlumeScaleModeTypeName,
    PlumeOffsetModeTypeName,
    PlumeTransformTypeTypeName,
    PlumeTransformOrderTypeName,
    PlumeLocationShapesTypeName,
    PlumeSphereDistributionModeTypeName,
    PlumeExpansionModeTypeName,
    PlumeCylinderModeTypeName,
    PlumeConeModeTypeName,
    PlumeBoxPlaneModeTypeName,
    PlumeRingDiscModeTypeName,
    PlumeShapeTorusModeTypeName,
    PlumeTorusDistributionModeTypeName,
    PlumeAttributeSamplingApplyOutputTypeName,
    PlumeHsvToRgbInputTypeName,
    PlumeScaleSpriteSizeTypeName,
    PlumeSubUvLookupModeV2TypeName,
    PlumeAutomaticManualTypeName,
    PlumeMeshOrSpriteTypeName,
    PlumeFpsPlayrateTypeName,
    PlumeWrapClampTypeName,
    PlumeEmitterLifeCycleModeTypeName,
    PlumeEmitterScalabilityModeLimitedTypeName,
    PlumeInactiveModeTypeName,
    PlumeEmitterStateOptionsTypeName,
    PlumeInfiniteLoopDurationTypeName,
    PlumeSystemInactiveModeTypeName,
    PlumeOrientationAxisTypeName,
    PlumeStaticMeshSamplingModeTypeName,
    PlumeStaticMeshSocketModeTypeName,
    PlumeStaticMeshTriangleModeTypeName,
    PlumeStaticMeshVertexModeTypeName,
    PlumeSkeletalMeshPositionSamplingModeTypeName,
    PlumeSkeletalMeshTransformsTypeName,
    PlumeBoneSamplingModeTypeName,
    PlumeBoneSocketSamplingModeTypeName,
    PlumeMeshTransformsTypeName,
    PlumeSkeletalMeshSamplingModeFullTypeName,
    PlumeSocketSamplingModeTypeName,
    PlumeTriangleSamplingModeTypeName,
    PlumeVertexSamplingModeTypeName,
    PlumeSkeletalSpawningTypeName,
    PlumeMeshSamplingModeTypeName,
    PlumeMeshSurfaceSamplingModeTypeName,
};

} // namespace

TEST(Plume_LibraryEnumTable) {
    REQUIRE(sizeof(LibraryExpected) / sizeof(LibraryExpected[0]) == LibraryEnumCount);
    REQUIRE(sizeof(LibraryNameConstants) / sizeof(LibraryNameConstants[0]) == LibraryEnumCount);
    for (usize index = 0; index < LibraryEnumCount; ++index) {
        const LibraryEnumExpectation& expected = LibraryExpected[index];
        CHECK(LibraryNameConstants[index] == expected.typeName);
        // 등록 호출 없이 찾는다(엔진 타입은 처음 찾을 때 등록된다).
        auto type = PlumeTypeRegistry::Find(expected.typeName);
        REQUIRE(type);
        CHECK(PlumeTypeRegistry::Name(type.Value()) == expected.typeName);
        const Span<const PlumeEnumValue> values = PlumeTypeRegistry::EnumValues(type.Value());
        REQUIRE(values.Size() == expected.valueNames.Size());
        for (usize value = 0; value < values.Size(); ++value) {
            CHECK(values[value].name == expected.valueNames[value]);
            CHECK(values[value].value == static_cast<int32>(value));
            CHECK(!values[value].hidden);
            CHECK(!values[value].name.EndsWith("_MAX"));
        }
    }
}

TEST(Plume_LibraryEnumRegistrationIsIdempotent) {
    auto before = PlumeTypeRegistry::Find(PlumeVelocityModeTypeName);
    REQUIRE(before);
    REQUIRE(RegisterPlumeEngineTypes());
    REQUIRE(RegisterPlumeEngineTypes());
    auto after = PlumeTypeRegistry::Find(PlumeVelocityModeTypeName);
    REQUIRE(after);
    CHECK(before.Value() == after.Value());
    // 조회는 ASCII 대소문자를 무시한다(등록표 규칙).
    auto folded = PlumeTypeRegistry::Find("plumevelocitymode");
    REQUIRE(folded);
    CHECK(folded.Value() == after.Value());
    // 같은 이름의 다른 정의는 거부된다(엔진 표가 먼저 있다).
    const PlumeEnumValue other[] = {{"Linear", 0}};
    auto conflict = PlumeTypeRegistry::RegisterEnum(PlumeVelocityModeTypeName,
                                                    Span<const PlumeEnumValue>(other));
    REQUIRE(!conflict);
    CHECK(conflict.Error() == ErrorCode::AlreadyExists);
}

TEST(Plume_EngineTypeFindRegisters) {
    // 엔진 상수 타입·컴파일 상수 enum도 등록 호출 없이 찾는다.
    CHECK(PlumeTypeRegistry::Find(PlumeExecutionStateTypeName));
    CHECK(PlumeTypeRegistry::Find(PlumeEmitterIdTypeName));
    CHECK(PlumeTypeRegistry::Find(PlumeScriptContextTypeName));
    // 엔진 타입이 아닌 이름은 등록하지 않고 NotFound다.
    auto missing = PlumeTypeRegistry::Find("PlumeNotAnEngineType");
    REQUIRE(!missing);
    CHECK(missing.Error() == ErrorCode::NotFound);
}

} // namespace plume_library_enums_tests_file
