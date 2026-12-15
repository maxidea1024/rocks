#include <AssetRuntime/Tests/AssetTestSupport.h>
#include <Core/Memory/SystemAllocator.h>
#include <Mesh/MeshBuildSettings.h>
#include <Mesh/SkeletalMesh/Clothing/ClothConfig.generated.h>
#include <Mesh/SkeletalMesh/Clothing/ClothUnsupportedSettings.h>
#include <Mesh/SkeletalMesh/Clothing/SkeletalMeshClothingValidation.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.generated.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.h>
#include <Mesh/SkeletalMesh/SkeletalMeshValidation.h>
#include <PhysicsAssets/PhysicsAsset/PhysicsAsset.generated.h>
#include <Platform/Memory.h>
#include <TestSupport/Test.h>

// 스킨 메시 천 데이터 시험이다(Docs/Design/ClothSimulation 7.6절): UE 기본값, 정상 천(LOD 둘·map·
// tether·자기 충돌·전환 자료), 7.4절 규칙마다 모든 갈래 어기기, 비유한 float, UE 미사용 칸 판정,
// 메시 단위 규칙(이름·공유 설정·LOD 표 길이), 에디터·쿠킹 패키지 왕복(EditorOnly map 빠짐·physics
// asset 참조 보존).
using namespace rocks;
namespace skeletal_mesh_clothing_tests_file {

// 시험 메시 본 수·메시 LOD 수다.
constexpr usize SampleBoneCount = 2;
constexpr usize SampleMeshLods = 2;
// 격자 한 변 정점 수(LOD 0·1)와 격자 간격(cm)이다.
constexpr uint32 Lod0Side = 3;
constexpr uint32 Lod1Side = 2;
constexpr float GridSpacing = 10.0f;
// 시험 천이 쓰는 본(메시 본 번호)이다.
constexpr int32 SampleBone = 1;
// IEEE 754 단정밀도 quiet NaN과 +무한대 bit 모양이다.
constexpr uint32 QuietNanBits = 0x7fc00000u;
constexpr uint32 InfinityBits = 0x7f800000u;
constexpr float Nan = platform::BitCast<float>(QuietNanBits);
constexpr float Infinity = platform::BitCast<float>(InfinityBits);

// 격자 칸 하나의 index 수(삼각형 둘)다.
constexpr usize GridIndicesPerCell = 6;
// ClothConfig 리플렉션 칸 수다(UE UChaosClothConfig 칸 — 칸을 더하면 비유한값 목록도 고친다).
constexpr usize ClothConfigFieldCount = 59;

// side × side 격자(xy 평면, 법선 +z)를 채운다. 정점마다 쓰는 본 0번 하나다.
void Grid(ClothSimMesh& mesh, uint32 side) noexcept {
    for (uint32 y = 0; y < side; ++y) {
        for (uint32 x = 0; x < side; ++x) {
            (void)mesh.positions.TryPushBack(Vec3(x * GridSpacing, y * GridSpacing, 0.0f));
            (void)mesh.normals.TryPushBack(Vec3(0.0f, 0.0f, 1.0f));
            ClothVertexBones bones;
            bones.influenceCount = 1;
            bones.boneIndices[0] = 0;
            bones.boneWeights[0] = 1.0f;
            (void)mesh.boneData.TryPushBack(bones);
        }
    }

    for (uint32 y = 0; y + 1 < side; ++y) {
        for (uint32 x = 0; x + 1 < side; ++x) {
            const uint32 corner = y * side + x;
            const uint32 triangles[] = {corner,     corner + 1,        corner + side,
                                        corner + 1, corner + side + 1, corner + side};
            for (uint32 index : triangles) {
                (void)mesh.indices.TryPushBack(index);
            }
        }
    }

    mesh.maxBoneWeights = 1;
}

ClothRenderMapping Mapping(uint16 a, uint16 b, uint16 c, uint16 flag) noexcept {
    ClothRenderMapping mapping;
    mapping.positionBaryCoordsAndDist = Vec4(1.0f, 0.0f, 0.0f, 0.0f);
    mapping.normalBaryCoordsAndDist = Vec4(1.0f, 0.0f, 0.0f, 1.0f);
    mapping.tangentBaryCoordsAndDist = Vec4(0.0f, 1.0f, 0.0f, 0.0f);
    mapping.sourceIndices[0] = a;
    mapping.sourceIndices[1] = b;
    mapping.sourceIndices[2] = c;
    mapping.sourceIndices[3] = flag;
    mapping.weight = 1.0f;
    return mapping;
}

void AddMap(ClothSimMesh& mesh, Allocator& allocator, ClothWeightTarget target, float value) {
    ClothTargetWeights map(allocator);
    map.target = target;
    for (usize vertex = 0; vertex < mesh.positions.Size(); ++vertex) {
        (void)map.values.TryPushBack(value);
    }

    (void)mesh.weightMaps.TryPushBack(Move(map));
}

// 정상 천: LOD 0(정점 9 — map 둘, Euclidean tether 셋·묶음 둘, 자기 충돌 정점 셋, 아래 전환 자료)과
// LOD 1(정점 4 — 위 전환 자료, skin만 표지 매핑 하나 포함), 메시 LOD 둘 → 천 LOD 0·1.
void FillSample(ClothingData& data, Allocator& allocator) {
    ClothingLod lod0(allocator);
    Grid(lod0.simMesh, Lod0Side);
    AddMap(lod0.simMesh, allocator, ClothWeightTarget::MaxDistance, 5.0f);
    AddMap(lod0.simMesh, allocator, ClothWeightTarget::TetherStiffness, 1.0f);
    lod0.simMesh.fixedVertexCount = 3;
    const ClothTether tethers[] = {{0, 3, 10.0f}, {1, 4, 10.0f}, {0, 6, 20.0f}};
    for (const ClothTether& tether : tethers) {
        (void)lod0.simMesh.euclideanTethers.tethers.TryPushBack(tether);
    }

    (void)lod0.simMesh.euclideanTethers.batchStarts.TryPushBack(0);
    (void)lod0.simMesh.euclideanTethers.batchStarts.TryPushBack(2);
    const int32 self[] = {0, 4, 8};
    for (int32 vertex : self) {
        (void)lod0.simMesh.selfCollisionVertices.TryPushBack(vertex);
    }

    for (uint32 vertex = 0; vertex < Lod0Side * Lod0Side; ++vertex) {
        (void)lod0.transitionDownSkinData.TryPushBack(Mapping(0, 1, 2, 0));
    }

    ClothingLod lod1(allocator);
    Grid(lod1.simMesh, Lod1Side);
    (void)lod1.transitionUpSkinData.TryPushBack(Mapping(0, 1, 3, 0));
    (void)lod1.transitionUpSkinData.TryPushBack(Mapping(1, 4, 3, 0));
    (void)lod1.transitionUpSkinData.TryPushBack(Mapping(3, 4, 6, 0));
    (void)lod1.transitionUpSkinData.TryPushBack(
        Mapping(ClothRenderMappingSkinOnly, ClothRenderMappingSkinOnly, ClothRenderMappingSkinOnly,
                ClothRenderMappingSkinOnly));
    (void)data.lods.TryPushBack(Move(lod0));
    (void)data.lods.TryPushBack(Move(lod1));
    (void)data.lodMap.TryPushBack(0);
    (void)data.lodMap.TryPushBack(1);
    (void)data.usedBoneNames.TryPushBack(Name{});
    (void)data.usedBoneIndices.TryPushBack(SampleBone);
    data.referenceBoneIndex = SampleBone;
}

// 표본을 고쳐 검증하고 진단을 돌려준다(통과하면 issue None).
template <class Mutate>
MeshDiagnostic Check(Mutate mutate, usize meshLodCount = SampleMeshLods) {
    SystemAllocator allocator;
    ClothingData data(allocator);
    FillSample(data, allocator);
    mutate(data, allocator);
    MeshDiagnostic failure;
    auto result = ValidateClothingData(data, 3, SampleBoneCount, meshLodCount, &failure);
    if (result) {
        return MeshDiagnostic{};
    }

    CHECK(result.Error() == ErrorCode::CorruptData);
    CHECK(failure.code == AssetDiagnosticCode::CorruptPackage && failure.index == 3);
    return failure;
}

bool Fails(const MeshDiagnostic& failure, MeshIssue issue, uint32 lod, uint64 count) noexcept {
    return failure.issue == issue && failure.attribute == lod && failure.count == count;
}

constexpr uint32 NoLod = MeshNoAttribute;

// UE 기본값(UChaosClothConfig·UChaosClothSharedSimConfig·FClothLODDataCommon·FClothVertBoneData·
// FPointWeightMap — Docs/Design/ClothSimulation 2.4·2.5·7.2절).
TEST(SkeletalMeshClothing_DefaultsMatchUe) {
    // 칸 수가 바뀌면 비유한값 목록(SkeletalMeshClothingValidation.cpp IsClothFinite)도 고친다.
    CHECK(GeneratedType<ClothConfig>::Schema().fields.Size() == ClothConfigFieldCount);
    const ClothConfig config;
    CHECK(config.massMode == ClothMassMode::Density && config.uniformMass == 0.00015f &&
          config.totalMass == 0.5f && config.density == 0.35f &&
          config.minPerParticleMass == 0.0001f);
    CHECK(config.edgeStiffnessWeighted.low == 1.0f && config.edgeStiffnessWeighted.high == 1.0f &&
          config.bendingStiffnessWeighted.low == 1.0f &&
          config.bendingStiffnessWeighted.high == 1.0f && !config.useBendingElements &&
          config.bucklingRatio == 0.0f && config.bucklingStiffnessWeighted.low == 1.0f &&
          config.bucklingStiffnessWeighted.high == 1.0f && config.flatnessRatio.low == 0.0f &&
          config.flatnessRatio.high == 1.0f && config.areaStiffnessWeighted.low == 1.0f &&
          config.areaStiffnessWeighted.high == 1.0f && config.volumeStiffness == 0.0f);
    CHECK(config.tetherStiffness.low == 1.0f && config.tetherStiffness.high == 1.0f &&
          config.tetherScale.low == 1.0f && config.tetherScale.high == 1.0f &&
          config.useGeodesicDistance && config.shapeTargetStiffness == 0.0f);
    CHECK(config.collisionThickness == 1.0f && config.frictionCoefficient == 0.8f &&
          !config.useCcd && !config.useSelfCollisions && config.selfCollisionThickness == 2.0f &&
          config.selfCollisionFriction == 0.0f && !config.useSelfIntersections &&
          !config.useSelfCollisionSpheres && config.selfCollisionSphereRadius == 0.5f &&
          config.selfCollisionSphereStiffness == 1.0f &&
          config.selfCollisionSphereRadiusCullMultiplier == 1.0f && !config.useLegacyBackstop);
    CHECK(config.dampingCoefficient == 0.01f && config.localDampingCoefficient == 0.0f);
    CHECK(!config.usePointBasedWindModel && config.drag.low == 0.035f && config.drag.high == 1.0f &&
          !config.enableOuterDrag && config.outerDrag.low == 0.035f &&
          config.outerDrag.high == 1.0f && config.lift.low == 0.035f && config.lift.high == 1.0f &&
          !config.enableOuterLift && config.outerLift.low == 0.035f &&
          config.outerLift.high == 1.0f);
    CHECK(!config.useGravityOverride && config.gravityScale == 1.0f && config.gravity.x == 0.0f &&
          config.gravity.y == 0.0f && config.gravity.z == -980.665f);
    CHECK(config.pressure.low == 0.0f && config.pressure.high == 1.0f &&
          config.animDriveStiffness.low == 0.0f && config.animDriveStiffness.high == 1.0f &&
          config.animDriveDamping.low == 0.0f && config.animDriveDamping.high == 1.0f);
    CHECK(config.velocityScaleSpace == ClothSimulationSpace::ReferenceBoneSpace &&
          config.linearVelocityScale.x == 0.75f && config.linearVelocityScale.y == 0.75f &&
          config.linearVelocityScale.z == 0.75f && !config.enableLinearVelocityClamping &&
          config.maxLinearVelocity.x == 1000.0f && config.maxLinearVelocity.y == 1000.0f &&
          config.maxLinearVelocity.z == 1000.0f && !config.enableLinearAccelerationClamping &&
          config.maxLinearAcceleration.x == 60000.0f &&
          config.maxLinearAcceleration.y == 60000.0f && config.maxLinearAcceleration.z == 60000.0f);
    CHECK(config.angularVelocityScale == 0.75f && !config.enableAngularVelocityClamping &&
          config.maxAngularVelocity == 200.0f && !config.enableAngularAccelerationClamping &&
          config.maxAngularAcceleration == 12000.0f &&
          config.fictitiousForcesModel == ClothFictitiousForces::FullScale &&
          config.fictitiousAngularScale == 1.0f);
    CHECK(!config.useTetrahedralConstraints && !config.useThinShellVolumeConstraints);
    const ClothSharedConfig shared;
    CHECK(shared.iterationCount == 1 && shared.maxIterationCount == 10 &&
          shared.subdivisionCount == 1 && shared.useLocalSpaceSimulation &&
          !shared.useXpbdConstraints);
    SystemAllocator allocator;
    const ClothingLod lod(allocator);
    CHECK(!lod.useMultipleInfluences && lod.skinningKernelRadius == 100.0f &&
          !lod.smoothTransition && lod.weightMaps.IsEmpty() && lod.simMesh.positions.IsEmpty() &&
          lod.simMesh.maxBoneWeights == 0 && lod.simMesh.fixedVertexCount == 0);
    const ClothVertexBones bones;
    CHECK(bones.influenceCount == 0);
    for (uint32 slot = 0; slot < ClothMaxBoneInfluences; ++slot) {
        CHECK(bones.boneIndices[slot] == ClothUnusedBoneSlot && bones.boneWeights[slot] == 0.0f);
    }

    const ClothWeightMap map(allocator);
    CHECK(map.name.IsNone() && map.target == ClothWeightTarget::None && !map.enabled);
    const ClothingData data(allocator);
    CHECK(data.name.IsNone() && data.physicsAsset.Handle().IsNull() && data.lods.IsEmpty() &&
          data.lodMap.IsEmpty() && data.referenceBoneIndex == 0);
    CHECK(static_cast<uint32>(ClothWeightTarget::TetherStiffness) == 6 &&
          static_cast<uint32>(ClothWeightTarget::OuterLift) == 17 &&
          static_cast<uint32>(ClothWeightTarget::TetherEndsMask) == 201 &&
          static_cast<uint32>(ClothSimulationSpace::ReferenceBoneSpace) == 2 &&
          static_cast<uint32>(ClothFictitiousForces::FullScale) == 3 &&
          static_cast<uint32>(ClothMassMode::Density) == 2);
    SkeletalMesh mesh(allocator);
    CHECK(mesh.clothing.Size() == 0);
}

// 정상 천과 같은 천에서 LOD 표 길이를 보지 않는 경우.
TEST(SkeletalMeshClothing_AcceptsValidData) {
    CHECK(Check([](ClothingData&, Allocator&) {}).issue == MeshIssue::None);
    CHECK(Check([](ClothingData&, Allocator&) {}, ClothUncheckedLodCount).issue == MeshIssue::None);
    // 메시 LOD 하나가 천을 쓰지 않음(ClothNoLod), 전환 자료 없는 천, geodesic tether만.
    CHECK(Check([](ClothingData& data, Allocator&) {
              data.lodMap[1] = ClothNoLod;
              data.lods[0].transitionDownSkinData.Clear();
              data.lods[1].transitionUpSkinData.Clear();
              ClothTethers& euclidean = data.lods[0].simMesh.euclideanTethers;
              ClothTethers& geodesic = data.lods[0].simMesh.geodesicTethers;
              for (const ClothTether& tether : euclidean.tethers) {
                  (void)geodesic.tethers.TryPushBack(tether);
              }

              (void)geodesic.batchStarts.TryPushBack(0);
              euclidean.tethers.Clear();
              euclidean.batchStarts.Clear();
          }).issue == MeshIssue::None);
}

TEST(SkeletalMeshClothing_RejectsLodMapAndBones) {
    CHECK(Fails(Check([](ClothingData& data, Allocator&) { data.lods.Clear(); }),
                MeshIssue::ClothLodMap, NoLod, 0));
    CHECK(Fails(Check(
                    [](ClothingData& data, Allocator&) {
                        for (uint32 extra = 0; extra < SkeletalMeshMaxLods; ++extra) {
                            (void)data.lodMap.TryPushBack(0);
                        }
                    },
                    ClothUncheckedLodCount),
                MeshIssue::ClothLodMap, NoLod, 0));
    CHECK(Fails(Check([](ClothingData&, Allocator&) {}, SampleMeshLods + 1), MeshIssue::ClothLodMap,
                NoLod, 0));
    CHECK(Fails(Check([](ClothingData& data, Allocator&) { data.lodMap[1] = 2; }),
                MeshIssue::ClothLodMap, NoLod, 1));
    CHECK(Fails(Check([](ClothingData& data, Allocator&) { data.lodMap[1] = -2; }),
                MeshIssue::ClothLodMap, NoLod, 1));
    // 천 LOD 하나를 메시 LOD 둘에 묶지 않는다(ClothNoLod는 여럿이어도 된다).
    CHECK(Fails(Check([](ClothingData& data, Allocator&) { data.lodMap[1] = 0; }),
                MeshIssue::ClothLodMap, NoLod, 1));
    CHECK(Check([](ClothingData& data, Allocator&) {
              data.lodMap[0] = ClothNoLod;
              data.lodMap[1] = ClothNoLod;
          }).issue == MeshIssue::None);
    CHECK(Fails(
        Check([](ClothingData& data, Allocator&) { (void)data.usedBoneNames.TryPushBack(Name{}); }),
        MeshIssue::ClothBones, NoLod, 0));
    CHECK(Fails(Check([](ClothingData& data, Allocator&) {
                    data.usedBoneIndices[0] = static_cast<int32>(SampleBoneCount);
                }),
                MeshIssue::ClothBones, NoLod, 0));
    CHECK(Fails(Check([](ClothingData& data, Allocator&) { data.usedBoneIndices[0] = -1; }),
                MeshIssue::ClothBones, NoLod, 0));
    CHECK(Fails(Check([](ClothingData& data, Allocator&) {
                    data.referenceBoneIndex = static_cast<int32>(SampleBoneCount);
                }),
                MeshIssue::ClothBones, NoLod, 1));
    CHECK(Fails(Check([](ClothingData& data, Allocator&) { data.referenceBoneIndex = -1; }),
                MeshIssue::ClothBones, NoLod, 1));
}

TEST(SkeletalMeshClothing_RejectsSimMeshLayout) {
    CHECK(Fails(Check([](ClothingData& data, Allocator&) {
                    (void)data.lods[1].simMesh.normals.TryPopBack();
                }),
                MeshIssue::ClothSimMeshLayout, 1, 0));
    CHECK(Fails(Check([](ClothingData& data, Allocator&) {
                    (void)data.lods[0].simMesh.boneData.TryPopBack();
                }),
                MeshIssue::ClothSimMeshLayout, 0, 0));
    CHECK(Fails(Check([](ClothingData& data, Allocator&) {
                    (void)data.lods[0].simMesh.indices.TryPopBack();
                }),
                MeshIssue::ClothSimMeshLayout, 0, 0));
    CHECK(Fails(Check([](ClothingData& data, Allocator&) { data.lods[0].simMesh.indices.Clear(); }),
                MeshIssue::ClothSimMeshLayout, 0, 0));
    // 정점 둘(길이는 서로 맞음).
    CHECK(Fails(Check([](ClothingData& data, Allocator&) {
                    ClothSimMesh& mesh = data.lods[1].simMesh;
                    (void)mesh.positions.TryPopBack();
                    (void)mesh.normals.TryPopBack();
                    (void)mesh.boneData.TryPopBack();
                    (void)mesh.positions.TryPopBack();
                    (void)mesh.normals.TryPopBack();
                    (void)mesh.boneData.TryPopBack();
                }),
                MeshIssue::ClothSimMeshLayout, 1, 0));
    // 정점 수 상한(매핑 번호 uint16): 65536은 통과, 65537은 손상.
    auto grow = [](ClothSimMesh& mesh, uint32 vertices) {
        while (mesh.positions.Size() < vertices) {
            (void)mesh.positions.TryPushBack(Vec3(0.0f, 0.0f, 0.0f));
            (void)mesh.normals.TryPushBack(Vec3(0.0f, 0.0f, 1.0f));
            (void)mesh.boneData.TryPushBack(ClothVertexBones{});
        }
    };
    CHECK(Check([&](ClothingData& data, Allocator&) {
              grow(data.lods[1].simMesh, ClothMaxSimVertices);
              data.lods[1].transitionUpSkinData.Clear();
          }).issue == MeshIssue::None);
    CHECK(Fails(Check([&](ClothingData& data, Allocator&) {
                    grow(data.lods[1].simMesh, ClothMaxSimVertices + 1);
                }),
                MeshIssue::ClothSimMeshLayout, 1, 0));
    CHECK(Fails(Check([](ClothingData& data, Allocator&) {
                    data.lods[0].simMesh.maxBoneWeights = ClothMaxBoneInfluences + 1;
                }),
                MeshIssue::ClothSimMeshLayout, 0, 0));
    CHECK(Fails(
        Check([](ClothingData& data, Allocator&) { data.lods[0].simMesh.maxBoneWeights = -1; }),
        MeshIssue::ClothSimMeshLayout, 0, 0));
    CHECK(Fails(Check([](ClothingData& data, Allocator&) {
                    data.lods[0].simMesh.fixedVertexCount = Lod0Side * Lod0Side + 1;
                }),
                MeshIssue::ClothSimMeshLayout, 0, 0));
    CHECK(Fails(
        Check([](ClothingData& data, Allocator&) { data.lods[0].simMesh.fixedVertexCount = -1; }),
        MeshIssue::ClothSimMeshLayout, 0, 0));
    // 경계: 고정 정점 수 = 정점 수, 영향 12는 통과.
    CHECK(Check([](ClothingData& data, Allocator&) {
              data.lods[0].simMesh.fixedVertexCount = Lod0Side * Lod0Side;
              data.lods[0].simMesh.maxBoneWeights = ClothMaxBoneInfluences;
          }).issue == MeshIssue::None);
    CHECK(Fails(Check([](ClothingData& data, Allocator&) {
                    data.lods[0].simMesh.indices[4] = Lod0Side * Lod0Side;
                }),
                MeshIssue::ClothSimMeshIndex, 0, 4));
}

TEST(SkeletalMeshClothing_RejectsWeightMapsAndBones) {
    CHECK(Fails(Check([](ClothingData& data, Allocator&) {
                    data.lods[0].simMesh.weightMaps[0].target = ClothWeightTarget::None;
                }),
                MeshIssue::ClothWeightMap, 0, 0));
    CHECK(Fails(Check([](ClothingData& data, Allocator&) {
                    data.lods[0].simMesh.weightMaps[1].target = ClothWeightTarget::MaxDistance;
                }),
                MeshIssue::ClothWeightMap, 0, 1));
    CHECK(Fails(Check([](ClothingData& data, Allocator&) {
                    (void)data.lods[0].simMesh.weightMaps[1].values.TryPopBack();
                }),
                MeshIssue::ClothWeightMap, 0, 1));
    CHECK(Fails(Check([](ClothingData& data, Allocator&) {
                    data.lods[1].simMesh.boneData[2].influenceCount = ClothMaxBoneInfluences + 1;
                }),
                MeshIssue::ClothBoneData, 1, 2));
    CHECK(Fails(Check([](ClothingData& data, Allocator&) {
                    data.lods[1].simMesh.boneData[3].boneIndices[0] = 1;
                }),
                MeshIssue::ClothBoneData, 1, 3));
    CHECK(Fails(Check([](ClothingData& data, Allocator&) {
                    data.lods[0].simMesh.boneData[5].boneIndices[ClothMaxBoneInfluences - 1] = 0;
                }),
                MeshIssue::ClothBoneData, 0, 5));
    CHECK(Fails(Check([](ClothingData& data, Allocator&) {
                    data.lods[0].simMesh.boneData[6].boneWeights[1] = 0.5f;
                }),
                MeshIssue::ClothBoneData, 0, 6));
    // 영향 12칸 모두 사용은 통과.
    CHECK(Check([](ClothingData& data, Allocator&) {
              ClothVertexBones& bones = data.lods[0].simMesh.boneData[0];
              bones.influenceCount = ClothMaxBoneInfluences;
              for (uint32 slot = 0; slot < ClothMaxBoneInfluences; ++slot) {
                  bones.boneIndices[slot] = 0;
                  bones.boneWeights[slot] = 1.0f / ClothMaxBoneInfluences;
              }
          }).issue == MeshIssue::None);
}

TEST(SkeletalMeshClothing_RejectsTethersAndSelfCollision) {
    CHECK(Fails(Check([](ClothingData& data, Allocator&) {
                    data.lods[0].simMesh.euclideanTethers.batchStarts.Clear();
                }),
                MeshIssue::ClothTether, 0, 0));
    CHECK(Fails(Check([](ClothingData& data, Allocator&) {
                    data.lods[0].simMesh.euclideanTethers.batchStarts[0] = 1;
                }),
                MeshIssue::ClothTether, 0, 0));
    CHECK(Fails(Check([](ClothingData& data, Allocator&) {
                    data.lods[0].simMesh.euclideanTethers.batchStarts[1] = 0;
                }),
                MeshIssue::ClothTether, 0, 1));
    CHECK(Fails(Check([](ClothingData& data, Allocator&) {
                    data.lods[0].simMesh.euclideanTethers.batchStarts[1] = 3;
                }),
                MeshIssue::ClothTether, 0, 1));
    CHECK(Fails(Check([](ClothingData& data, Allocator&) {
                    (void)data.lods[1].simMesh.geodesicTethers.batchStarts.TryPushBack(0);
                }),
                MeshIssue::ClothTether, 1, 0));
    CHECK(Fails(Check([](ClothingData& data, Allocator&) {
                    data.lods[0].simMesh.euclideanTethers.tethers[2].dynamicIndex = 9;
                }),
                MeshIssue::ClothTether, 0, 2));
    CHECK(Fails(Check([](ClothingData& data, Allocator&) {
                    data.lods[0].simMesh.euclideanTethers.tethers[1].kinematicIndex = -1;
                }),
                MeshIssue::ClothTether, 0, 1));
    CHECK(Fails(Check([](ClothingData& data, Allocator&) {
                    data.lods[0].simMesh.euclideanTethers.tethers[1].dynamicIndex = 1;
                }),
                MeshIssue::ClothTether, 0, 1));
    CHECK(Fails(Check([](ClothingData& data, Allocator&) {
                    data.lods[0].simMesh.euclideanTethers.tethers[0].referenceLength = -1.0f;
                }),
                MeshIssue::ClothTether, 0, 0));
    CHECK(Check([](ClothingData& data, Allocator&) {
              data.lods[0].simMesh.euclideanTethers.tethers[0].referenceLength = 0.0f;
          }).issue == MeshIssue::None);
    // geodesic 위치는 Euclidean 수(3)를 더한다.
    CHECK(Fails(Check([](ClothingData& data, Allocator&) {
                    ClothTethers& geodesic = data.lods[0].simMesh.geodesicTethers;
                    (void)geodesic.tethers.TryPushBack(ClothTether{0, 1, 10.0f});
                    (void)geodesic.tethers.TryPushBack(ClothTether{0, 9, 10.0f});
                    (void)geodesic.batchStarts.TryPushBack(0);
                }),
                MeshIssue::ClothTether, 0, 4));
    CHECK(Fails(Check([](ClothingData& data, Allocator&) {
                    data.lods[0].simMesh.selfCollisionVertices[1] = 0;
                }),
                MeshIssue::ClothSelfCollision, 0, 1));
    CHECK(Fails(Check([](ClothingData& data, Allocator&) {
                    data.lods[0].simMesh.selfCollisionVertices[2] = 9;
                }),
                MeshIssue::ClothSelfCollision, 0, 2));
    CHECK(Fails(Check([](ClothingData& data, Allocator&) {
                    data.lods[0].simMesh.selfCollisionVertices[0] = -1;
                }),
                MeshIssue::ClothSelfCollision, 0, 0));
}

TEST(SkeletalMeshClothing_RejectsTransitions) {
    // 첫 LOD의 위 자료·마지막 LOD의 아래 자료는 얹을 이웃이 없다.
    CHECK(Fails(Check([](ClothingData& data, Allocator&) {
                    for (uint32 vertex = 0; vertex < Lod0Side * Lod0Side; ++vertex) {
                        (void)data.lods[0].transitionUpSkinData.TryPushBack(Mapping(0, 1, 2, 0));
                    }
                }),
                MeshIssue::ClothTransition, 0, 0));
    CHECK(Fails(Check([](ClothingData& data, Allocator&) {
                    for (uint32 vertex = 0; vertex < Lod1Side * Lod1Side; ++vertex) {
                        (void)data.lods[1].transitionDownSkinData.TryPushBack(Mapping(0, 1, 2, 0));
                    }
                }),
                MeshIssue::ClothTransition, 1, 0));
    CHECK(Fails(Check([](ClothingData& data, Allocator&) {
                    (void)data.lods[0].transitionDownSkinData.TryPopBack();
                }),
                MeshIssue::ClothTransition, 0, 0));
    // 아래 자료는 다음 LOD(정점 4), 위 자료는 앞 LOD(정점 9)에 얹는다.
    CHECK(Fails(Check([](ClothingData& data, Allocator&) {
                    data.lods[0].transitionDownSkinData[2].sourceIndices[1] = 4;
                }),
                MeshIssue::ClothTransition, 0, 2));
    CHECK(Check([](ClothingData& data, Allocator&) {
              data.lods[1].transitionUpSkinData[1].sourceIndices[2] = 8;
          }).issue == MeshIssue::None);
    CHECK(Fails(Check([](ClothingData& data, Allocator&) {
                    data.lods[1].transitionUpSkinData[1].sourceIndices[2] = 9;
                }),
                MeshIssue::ClothTransition, 1, 1));
}

TEST(SkeletalMeshClothing_RejectsNonFinite) {
    CHECK(Fails(Check([](ClothingData& data, Allocator&) { data.config.density = Nan; }),
                MeshIssue::ClothNonFinite, NoLod, 0));
    CHECK(Fails(Check([](ClothingData& data, Allocator&) {
                    data.config.fictitiousAngularScale = Infinity;
                }),
                MeshIssue::ClothNonFinite, NoLod, 0));
    CHECK(Fails(Check([](ClothingData& data, Allocator&) { data.config.drag.high = Nan; }),
                MeshIssue::ClothNonFinite, NoLod, 0));
    CHECK(Fails(
        Check([](ClothingData& data, Allocator&) { data.config.animDriveDamping.low = -Infinity; }),
        MeshIssue::ClothNonFinite, NoLod, 0));
    CHECK(Fails(Check([](ClothingData& data, Allocator&) { data.config.gravity.z = Nan; }),
                MeshIssue::ClothNonFinite, NoLod, 0));
    CHECK(Fails(Check([](ClothingData& data, Allocator&) {
                    data.config.maxLinearAcceleration.y = Infinity;
                }),
                MeshIssue::ClothNonFinite, NoLod, 0));
    CHECK(Fails(
        Check([](ClothingData& data, Allocator&) { data.lods[1].skinningKernelRadius = Nan; }),
        MeshIssue::ClothNonFinite, 1, 0));
    CHECK(Fails(Check([](ClothingData& data, Allocator&) {
                    data.lods[0].simMesh.positions[4].y = Infinity;
                }),
                MeshIssue::ClothNonFinite, 0, 0));
    CHECK(Fails(
        Check([](ClothingData& data, Allocator&) { data.lods[1].simMesh.normals[3].x = Nan; }),
        MeshIssue::ClothNonFinite, 1, 0));
    CHECK(Fails(Check([](ClothingData& data, Allocator&) {
                    data.lods[0].simMesh.weightMaps[1].values[8] = Nan;
                }),
                MeshIssue::ClothNonFinite, 0, 0));
    CHECK(Fails(Check([](ClothingData& data, Allocator&) {
                    data.lods[0].simMesh.boneData[0].boneWeights[0] = Infinity;
                }),
                MeshIssue::ClothNonFinite, 0, 0));
    CHECK(Fails(Check([](ClothingData& data, Allocator&) {
                    data.lods[0].simMesh.euclideanTethers.tethers[0].referenceLength = Nan;
                }),
                MeshIssue::ClothNonFinite, 0, 0));
    CHECK(Fails(Check([](ClothingData& data, Allocator&) {
                    data.lods[1].transitionUpSkinData[0].weight = Nan;
                }),
                MeshIssue::ClothNonFinite, 1, 0));
    CHECK(Fails(Check([](ClothingData& data, Allocator&) {
                    data.lods[0].transitionDownSkinData[3].tangentBaryCoordsAndDist.w = Infinity;
                }),
                MeshIssue::ClothNonFinite, 0, 0));
    // 구조 규칙이 먼저다: 구조 위반과 비유한값이 함께 있으면 구조 위반을 낸다.
    CHECK(Fails(Check([](ClothingData& data, Allocator&) {
                    data.config.density = Nan;
                    data.lods[0].simMesh.indices[0] = Lod0Side * Lod0Side;
                }),
                MeshIssue::ClothSimMeshIndex, 0, 0));
}

// UE skeletal 경로가 읽지 않는 칸(7.5절).
TEST(SkeletalMeshClothing_UnsupportedSettings) {
    ClothConfig config;
    ClothSharedConfig shared;
    CHECK(FindUnsupportedClothSettings(config, shared) == 0);
    auto bit = [](ClothUnsupportedSetting setting) noexcept {
        return static_cast<uint32>(setting);
    };
    config.volumeStiffness = 0.5f;
    CHECK(FindUnsupportedClothSettings(config, shared) ==
          bit(ClothUnsupportedSetting::VolumeStiffness));
    config.volumeStiffness = 0.0f;
    config.shapeTargetStiffness = 1.0f;
    CHECK(FindUnsupportedClothSettings(config, shared) ==
          bit(ClothUnsupportedSetting::ShapeTargetStiffness));
    config.shapeTargetStiffness = 0.0f;
    config.useTetrahedralConstraints = true;
    CHECK(FindUnsupportedClothSettings(config, shared) ==
          bit(ClothUnsupportedSetting::TetrahedralConstraints));
    config.useTetrahedralConstraints = false;
    config.useThinShellVolumeConstraints = true;
    CHECK(FindUnsupportedClothSettings(config, shared) ==
          bit(ClothUnsupportedSetting::ThinShellVolumeConstraints));
    config.useThinShellVolumeConstraints = false;
    shared.useXpbdConstraints = true;
    CHECK(FindUnsupportedClothSettings(config, shared) ==
          bit(ClothUnsupportedSetting::XpbdConstraints));
    shared.useXpbdConstraints = false;
    shared.useLocalSpaceSimulation = false;
    CHECK(FindUnsupportedClothSettings(config, shared) ==
          bit(ClothUnsupportedSetting::LocalSpaceSimulationOff));
    config.volumeStiffness = 1.0f;
    CHECK(FindUnsupportedClothSettings(config, shared) ==
          (bit(ClothUnsupportedSetting::LocalSpaceSimulationOff) |
           bit(ClothUnsupportedSetting::VolumeStiffness)));
    const char* expected[] = {"volumeStiffness",           "shapeTargetStiffness",
                              "useTetrahedralConstraints", "useThinShellVolumeConstraints",
                              "useXpbdConstraints",        "useLocalSpaceSimulation"};
    for (uint32 index = 0; index < ClothUnsupportedSettingCount; ++index) {
        const auto setting = static_cast<ClothUnsupportedSetting>(1u << index);
        CHECK(StringView(ClothUnsupportedSettingName(setting)) == StringView(expected[index]));
    }

    CHECK(StringView(ClothUnsupportedSettingName(ClothUnsupportedSetting::None)) ==
          StringView("Unknown"));
    CHECK(StringView(ClothUnsupportedSettingName(static_cast<ClothUnsupportedSetting>(3u))) ==
          StringView("Unknown"));
    CHECK(StringView(MeshIssueName(MeshIssue::ClothTransition)) == StringView("ClothTransition"));
}

// 본 둘과 원본 LOD 둘(에디터 패키지)을 가진 메시를 패키지에 만들고 천 count개를 더한다.
struct ClothMeshRig {
    asset_test::AssetEnv env;
    ObjectHandle packageHandle;
    ObjectHandle handle;
    SkeletalMesh* mesh = nullptr;

    Name Intern(StringView text) noexcept {
        return env.names.TryIntern(text).Value();
    }

    bool Make(uint64 packageId, PackageKind kind, usize count) {
        if (!env.Ready() || !RegisterMeshTypes(env.modules)) {
            return false;
        }

        ObjectRegistry& registry = *env.source;
        auto package =
            NewPackage(registry, registry.OwnerAccess(), asset_test::FixedId(packageId), kind);
        if (!package) {
            return false;
        }

        packageHandle = package.Value().Handle();
        handle = asset_test::Make<SkeletalMesh>(registry, GeneratedType<SkeletalMesh>::Id(),
                                                packageHandle, "");
        mesh = asset_test::Pointer<SkeletalMesh>(registry, handle);
        if (mesh == nullptr) {
            return false;
        }

        const char* boneNames[] = {"root", "spine"};
        for (usize bone = 0; bone < SampleBoneCount; ++bone) {
            BoneInfo info(env.allocator);
            info.name = Intern(boneNames[bone]);
            info.parentIndex = bone == 0 ? -1 : 0;
            (void)mesh->bones.bones.TryPushBack(Move(info));
            (void)mesh->bones.referencePose.TryPushBack(Transform::Identity());
        }

        for (usize lod = 0; lod < SampleMeshLods; ++lod) {
            (void)mesh->sourceLods.TryPushBack(SkeletalMeshSourceLod(env.allocator));
        }

        return asset_test::WithBorrow<SkeletalMesh>(
            registry, handle, [&](SkeletalMesh& value) noexcept {
                for (usize index = 0; index < count; ++index) {
                    auto added =
                        registry.AddElement(registry.OwnerAccess(), handle, value.clothing);
                    if (!added) {
                        return false;
                    }

                    ClothingData& data = value.clothing[added.Value()];
                    FillSample(data, env.allocator);
                    data.name = Intern(index == 0 ? StringView("Cape") : StringView("Skirt"));
                }

                return true;
            });
    }
};

// 메시 단위 규칙: 이름(None·앞 천과 같음), 공유 설정이 0번과 다름, LOD 표 길이 = 원본 LOD 수,
// 천 단위 진단의 index = 천 번호.
TEST(SkeletalMeshClothing_MeshRules) {
    ClothMeshRig rig;
    REQUIRE(rig.Make(0x5e0, PackageKind::Editor, 2));
    SkeletalMesh& mesh = *rig.mesh;
    SystemAllocator scratch;
    MeshDiagnostic failure;
    CHECK(ValidateSkeletalMesh(mesh, scratch, &failure));
    CHECK(ValidateSkeletalMeshClothing(mesh));
    const Name skirt = mesh.clothing[1].name;
    mesh.clothing[1].name = Name{};
    CHECK(!ValidateSkeletalMesh(mesh, scratch, &failure));
    CHECK(failure.issue == MeshIssue::ClothName && failure.index == 1 && failure.count == 0 &&
          failure.attribute == MeshNoAttribute &&
          failure.code == AssetDiagnosticCode::CorruptPackage);
    mesh.clothing[1].name = mesh.clothing[0].name;
    CHECK(!ValidateSkeletalMeshClothing(mesh, &failure));
    CHECK(failure.issue == MeshIssue::ClothName && failure.index == 1 && failure.count == 0);
    mesh.clothing[1].name = skirt;
    mesh.clothing[1].sharedConfig.iterationCount = 2;
    CHECK(!ValidateSkeletalMeshClothing(mesh, &failure));
    CHECK(failure.issue == MeshIssue::ClothSharedConfig && failure.index == 1);
    mesh.clothing[0].sharedConfig.iterationCount = 2;
    CHECK(ValidateSkeletalMeshClothing(mesh));
    // 원본 LOD가 셋이면 lodMap 길이 2는 손상이다.
    REQUIRE(mesh.sourceLods.TryPushBack(SkeletalMeshSourceLod(rig.env.allocator)));
    CHECK(!ValidateSkeletalMeshClothing(mesh, &failure));
    CHECK(failure.issue == MeshIssue::ClothLodMap && failure.index == 0 && failure.count == 0);
    (void)mesh.sourceLods.TryPopBack();
    // 쿠킹 LOD가 있으면 그 수가 기준이다(원본 LOD 셋이어도 쿠킹 LOD 둘이면 통과).
    REQUIRE(mesh.sourceLods.TryPushBack(SkeletalMeshSourceLod(rig.env.allocator)));
    for (usize lod = 0; lod < SampleMeshLods; ++lod) {
        REQUIRE(mesh.renderData.lods.TryPushBack(SkinnedRenderLod(rig.env.allocator)));
    }
    CHECK(ValidateSkeletalMeshClothing(mesh));
    REQUIRE(mesh.renderData.lods.TryPushBack(SkinnedRenderLod(rig.env.allocator)));
    CHECK(!ValidateSkeletalMeshClothing(mesh, &failure));
    CHECK(failure.issue == MeshIssue::ClothLodMap && failure.index == 0 && failure.count == 0);
    // 쿠킹 LOD 수가 상한을 넘으면 렌더 검증에 맡긴다(천은 길이를 보지 않는다).
    while (mesh.renderData.lods.Size() <= SkeletalMeshMaxLods) {
        REQUIRE(mesh.renderData.lods.TryPushBack(SkinnedRenderLod(rig.env.allocator)));
    }
    CHECK(ValidateSkeletalMeshClothing(mesh));
    CHECK(!ValidateSkeletalMesh(mesh, scratch, &failure));
    CHECK(failure.issue != MeshIssue::ClothLodMap);
    mesh.renderData.lods.Clear();
    (void)mesh.sourceLods.TryPopBack();
    // 천 단위 진단 index는 천 번호다.
    mesh.clothing[1].lods[0].simMesh.indices[0] = Lod0Side * Lod0Side;
    CHECK(!ValidateSkeletalMesh(mesh, scratch, &failure));
    CHECK(failure.issue == MeshIssue::ClothSimMeshIndex && failure.index == 1 &&
          failure.attribute == 0 && failure.count == 0);
}

// 천 없는 메시도 통과한다(7.6절).
TEST(SkeletalMeshClothing_NoClothingPasses) {
    ClothMeshRig rig;
    REQUIRE(rig.Make(0x5e3, PackageKind::Editor, 0));
    SystemAllocator scratch;
    CHECK(rig.mesh->clothing.IsEmpty());
    CHECK(ValidateSkeletalMeshClothing(*rig.mesh));
    CHECK(ValidateSkeletalMesh(*rig.mesh, scratch));
}

// 에디터·쿠킹 패키지 왕복: 천 값이 보존되고 physics asset 참조가 읽은 객체를 가리키며, 쿠킹에서는
// EditorOnly 칠한 map이 빠진다.
TEST(SkeletalMeshClothing_PackageRoundTrip) {
    constexpr uint64 MeshPackageId = 0x5e1;
    constexpr uint64 PhysicsPackageId = 0x5e2;
    const PackageKind kinds[] = {PackageKind::Editor, PackageKind::Cooked};
    for (PackageKind kind : kinds) {
        ClothMeshRig rig;
        REQUIRE(rig.Make(MeshPackageId, kind, 1));
        asset_test::AssetEnv& env = rig.env;
        ObjectRegistry& registry = *env.source;
        auto physicsPackage = NewPackage(registry, registry.OwnerAccess(),
                                         asset_test::FixedId(PhysicsPackageId), kind);
        REQUIRE(physicsPackage);
        const ObjectHandle physics = asset_test::Make<PhysicsAsset>(
            registry, GeneratedType<PhysicsAsset>::Id(), physicsPackage.Value().Handle(), "");
        REQUIRE(!physics.IsNull());
        REQUIRE(asset_test::WithBorrow<SkeletalMesh>(
            registry, rig.handle, [&](SkeletalMesh& value) noexcept {
                ClothingData& data = value.clothing[0];
                data.config.density = 0.5f;
                data.config.velocityScaleSpace = ClothSimulationSpace::ComponentSpace;
                data.sharedConfig.subdivisionCount = 3;
                data.lods[0].useMultipleInfluences = true;
                ClothWeightMap painted(env.allocator);
                painted.name = rig.Intern("MaxDistance");
                painted.target = ClothWeightTarget::MaxDistance;
                painted.enabled = true;
                (void)painted.values.TryPushBack(1.0f);
                (void)data.lods[0].weightMaps.TryPushBack(Move(painted));
                data.usedBoneNames[0] = rig.Intern("spine");
                return static_cast<bool>(registry.SetElementReference(registry.OwnerAccess(),
                                                                      rig.handle, value.clothing, 0,
                                                                      data.physicsAsset, physics));
            }));
        const PackageWriteOptions options =
            kind == PackageKind::Cooked ? asset_test::CookedOptions() : asset_test::EditorOptions();
        Array<uint8> physicsBytes =
            asset_test::Write(env.allocator, registry, physicsPackage.Value().Handle(), options);
        Array<uint8> meshBytes =
            asset_test::Write(env.allocator, registry, rig.packageHandle, options);
        REQUIRE(!physicsBytes.IsEmpty() && !meshBytes.IsEmpty());
        asset_test::TestResolver resolver;
        RootRef<Object> physicsRoots[1];
        ObjectHandle physicsHandles[1];
        Array<uint8> physicsFiles[1] = {Move(physicsBytes)};
        REQUIRE(asset_test::LoadAll(env, *env.target, physicsFiles, kind, nullptr, physicsRoots,
                                    physicsHandles));
        resolver.Add(asset_test::FixedId(PhysicsPackageId), physicsHandles[0]);
        Array<uint8> meshFiles[1] = {Move(meshBytes)};
        RootRef<Object> meshRoots[1];
        ObjectHandle meshHandles[1];
        REQUIRE(asset_test::LoadAll(env, *env.target, meshFiles, kind, &resolver, meshRoots,
                                    meshHandles));
        ObjectRegistry& target = *env.target;
        auto loadedMesh = target.FindObject(target.OwnerAccess(), meshHandles[0], StringView());
        auto loadedPhysics =
            target.FindObject(target.OwnerAccess(), physicsHandles[0], StringView());
        REQUIRE(loadedMesh && loadedPhysics);
        SkeletalMesh* loaded = asset_test::Pointer<SkeletalMesh>(target, loadedMesh.Value());
        REQUIRE(loaded != nullptr && loaded->clothing.Size() == 1);
        const ClothingData& data = loaded->clothing[0];
        CHECK(data.name == rig.Intern("Cape"));
        CHECK(data.physicsAsset.Handle() == loadedPhysics.Value());
        CHECK(data.config.density == 0.5f &&
              data.config.velocityScaleSpace == ClothSimulationSpace::ComponentSpace &&
              data.config.gravity.z == ClothDefaultGravityZ &&
              data.sharedConfig.subdivisionCount == 3);
        REQUIRE(data.lods.Size() == 2);
        const ClothingLod& lod0 = data.lods[0];
        CHECK(lod0.useMultipleInfluences && lod0.simMesh.positions.Size() == Lod0Side * Lod0Side &&
              lod0.simMesh.positions[4].x == GridSpacing &&
              lod0.simMesh.indices.Size() == (Lod0Side - 1) * (Lod0Side - 1) * GridIndicesPerCell &&
              lod0.simMesh.indices[4] == Lod0Side + 1);
        REQUIRE(lod0.simMesh.weightMaps.Size() == 2);
        CHECK(lod0.simMesh.weightMaps[1].target == ClothWeightTarget::TetherStiffness &&
              lod0.simMesh.weightMaps[0].values[2] == 5.0f);
        CHECK(lod0.simMesh.boneData[1].influenceCount == 1 &&
              lod0.simMesh.boneData[1].boneWeights[0] == 1.0f &&
              lod0.simMesh.boneData[1].boneIndices[1] == ClothUnusedBoneSlot);
        CHECK(lod0.simMesh.euclideanTethers.tethers.Size() == 3 &&
              lod0.simMesh.euclideanTethers.tethers[2].dynamicIndex == 6 &&
              lod0.simMesh.euclideanTethers.tethers[2].referenceLength == 20.0f &&
              lod0.simMesh.euclideanTethers.batchStarts.Size() == 2);
        CHECK(lod0.simMesh.selfCollisionVertices.Size() == 3 && lod0.simMesh.fixedVertexCount == 3);
        CHECK(lod0.transitionDownSkinData.Size() == Lod0Side * Lod0Side &&
              data.lods[1].transitionUpSkinData[3].sourceIndices[3] == ClothRenderMappingSkinOnly &&
              data.lods[1].transitionUpSkinData[0].normalBaryCoordsAndDist.w == 1.0f);
        CHECK(lod0.weightMaps.Size() == (kind == PackageKind::Editor ? 1u : 0u));
        CHECK(data.lodMap.Size() == 2 && data.lodMap[1] == 1 && data.usedBoneIndices[0] == 1 &&
              data.usedBoneNames[0] == rig.Intern("spine") && data.referenceBoneIndex == 1);
    }
}

} // namespace skeletal_mesh_clothing_tests_file
