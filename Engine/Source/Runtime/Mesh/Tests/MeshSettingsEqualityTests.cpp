#include <Mesh/Common/MeshReductionSettings.generated.h>
#include <Mesh/Common/MeshReductionSettings.h>
#include <Mesh/Common/VirtualGeometrySettings.generated.h>
#include <Mesh/Common/VirtualGeometrySettings.h>
#include <Mesh/SkeletalMesh/SkeletalMeshReductionSettings.generated.h>
#include <Mesh/SkeletalMesh/SkeletalMeshReductionSettings.h>
#include <TestSupport/Test.h>

// 축소·Polyte 설정의 비교 함수가 모든 필드를 보는지의 시험이다(Docs/Design/MeshEditor 18.2절 5).
using namespace rocks;
namespace mesh_settings_equality_tests_file {

// 필드 하나씩 바꾼 값은 모두 기본값과 다르고 자신과 같다.
template <class Settings, usize Count>
void CheckEveryField(void (*const (&edits)[Count])(Settings&),
                     bool (*equal)(const Settings&, const Settings&) noexcept) noexcept {
    // 필드를 더하면 비교 함수와 이 목록에도 더한다.
    CHECK(GeneratedType<Settings>::Schema().fields.Size() == Count);
    const Settings defaults;
    CHECK(equal(defaults, defaults));
    for (void (*const edit)(Settings&) : edits) {
        Settings changed;
        edit(changed);
        CHECK(!equal(changed, defaults) && !equal(defaults, changed));
        CHECK(equal(changed, changed));
    }
}

TEST(MeshSettingsEquality_Reduction) {
    using Settings = MeshReductionSettings;
    void (*const edits[])(Settings&) = {
        [](Settings& value) { value.percentTriangles = 0.5f; },
        [](Settings& value) { value.maxTriangles = 9; },
        [](Settings& value) { value.percentVertices = 0.5f; },
        [](Settings& value) { value.maxVertices = 9; },
        [](Settings& value) { value.maxDeviation = 1.0f; },
        [](Settings& value) { value.pixelError = 1.0f; },
        [](Settings& value) { value.weldingThreshold = 0.5f; },
        [](Settings& value) { value.hardAngleThreshold = 1.0f; },
        [](Settings& value) { value.baseLod = 1; },
        [](Settings& value) { value.silhouetteImportance = MeshFeatureImportance::High; },
        [](Settings& value) { value.textureImportance = MeshFeatureImportance::High; },
        [](Settings& value) { value.shadingImportance = MeshFeatureImportance::High; },
        [](Settings& value) { value.recalculateNormals = true; },
        [](Settings& value) { value.generateUniqueLightmapUVs = true; },
        [](Settings& value) { value.keepSymmetry = true; },
        [](Settings& value) { value.visibilityAided = true; },
        [](Settings& value) { value.cullOccluded = true; },
        [](Settings& value) { value.terminationCriterion = MeshReductionTermination::Any; },
        [](Settings& value) { value.visibilityAggressiveness = MeshFeatureImportance::High; },
        [](Settings& value) { value.vertexColorImportance = MeshFeatureImportance::High; }};
    CheckEveryField(edits, AreMeshReductionSettingsEqual);

    // 실수는 비트로 본다.
    Settings negative;
    negative.weldingThreshold = -0.0f;
    CHECK(!AreMeshReductionSettingsEqual(negative, Settings{}));
}

TEST(MeshSettingsEquality_SkeletalReduction) {
    using Settings = SkeletalMeshReductionSettings;
    void (*const edits[])(Settings&) = {
        [](Settings& value) {
            value.terminationCriterion = SkeletalMeshReductionTermination::Vertices;
        },
        [](Settings& value) { value.percentTriangles = 0.25f; },
        [](Settings& value) { value.percentVertices = 0.25f; },
        [](Settings& value) { value.maxTriangles = 9; },
        [](Settings& value) { value.maxVertices = 9; },
        [](Settings& value) { value.maxTrianglesFromPercent = 9; },
        [](Settings& value) { value.maxVerticesFromPercent = 9; },
        [](Settings& value) { value.maxDeviationPercent = 0.25f; },
        [](Settings& value) { value.reductionMethod = SkeletalMeshReductionMethod::MaxDeviation; },
        [](Settings& value) { value.silhouetteImportance = MeshFeatureImportance::High; },
        [](Settings& value) { value.textureImportance = MeshFeatureImportance::High; },
        [](Settings& value) { value.shadingImportance = MeshFeatureImportance::High; },
        [](Settings& value) { value.skinningImportance = MeshFeatureImportance::High; },
        [](Settings& value) { value.remapMorphTargets = true; },
        [](Settings& value) { value.recalculateNormals = false; },
        [](Settings& value) { value.weldingThreshold = 0.5f; },
        [](Settings& value) { value.normalsThreshold = 1.0f; },
        [](Settings& value) { value.maxBonesPerVertex = 8; },
        [](Settings& value) { value.enforceBoneBoundaries = true; },
        [](Settings& value) { value.mergeCoincidentVertexBones = false; },
        [](Settings& value) { value.volumeImportance = 2.0f; },
        [](Settings& value) { value.lockEdges = true; },
        [](Settings& value) { value.lockColorBoundaries = true; },
        [](Settings& value) { value.improveTrianglesForCloth = false; },
        [](Settings& value) { value.baseLod = 1; }};
    CheckEveryField(edits, AreSkeletalMeshReductionSettingsEqual);
}

TEST(MeshSettingsEquality_VirtualGeometry) {
    using Settings = VirtualGeometrySettings;
    void (*const edits[])(Settings&) = {
        [](Settings& value) { value.enabled = true; },
        [](Settings& value) { value.explicitTangents = true; },
        [](Settings& value) { value.lerpUvs = false; },
        [](Settings& value) { value.separable = true; },
        [](Settings& value) { value.voxelNdf = false; },
        [](Settings& value) { value.voxelOpacity = true; },
        [](Settings& value) {
            value.shapePreservation = VirtualGeometryShapePreservation::Voxelize;
        },
        [](Settings& value) { value.positionPrecision = 0; },
        [](Settings& value) { value.normalPrecision = 8; },
        [](Settings& value) { value.tangentPrecision = 8; },
        [](Settings& value) { value.boneWeightPrecision = 8; },
        [](Settings& value) { value.targetMinimumResidencyInKb = 64; },
        [](Settings& value) { value.keepPercentTriangles = 0.5f; },
        [](Settings& value) { value.trimRelativeError = 0.5f; },
        [](Settings& value) { value.generateFallback = VirtualGeometryFallbackMode::Enabled; },
        [](Settings& value) {
            value.fallbackTarget = VirtualGeometryFallbackTarget::RelativeError;
        },
        [](Settings& value) { value.fallbackPercentTriangles = 0.5f; },
        [](Settings& value) { value.fallbackRelativeError = 0.5f; },
        [](Settings& value) { value.maxEdgeLengthFactor = 1.0f; },
        [](Settings& value) { value.numRays = 1; },
        [](Settings& value) { value.voxelLevel = 1; },
        [](Settings& value) { value.rayBackUp = 1.0f; },
        [](Settings& value) { value.displacementUvChannel = 1; }};
    CheckEveryField(edits, AreVirtualGeometrySettingsEqual);

    Settings negative;
    negative.trimRelativeError = -0.0f;
    CHECK(!AreVirtualGeometrySettingsEqual(negative, Settings{}));
}

} // namespace mesh_settings_equality_tests_file
