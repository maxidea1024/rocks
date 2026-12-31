#include <AssetRuntime/AssetDiagnosticCode.h>
#include <AssetRuntime/Tests/AssetTestSupport.h>
#include <Base/Compiler.h>
#include <Base/Endian.h>
#include <Core/Memory/SystemAllocator.h>
#include <GraphicsTypes/IndexFormat.h>
#include <GraphicsTypes/VertexFormat.h>
#include <Mesh/MeshBuildSettings.h>
#include <Mesh/SkeletalMesh/Clothing/ClothConfig.generated.h>
#include <Mesh/SkeletalMesh/Clothing/ClothRenderMappingCodec.h>
#include <Mesh/SkeletalMesh/Clothing/ClothSharedConfig.generated.h>
#include <Mesh/SkeletalMesh/Clothing/ClothUnsupportedSettings.h>
#include <Mesh/SkeletalMesh/Clothing/ClothWeightedValue.generated.h>
#include <Mesh/SkeletalMesh/Clothing/SkeletalMeshClothingValidation.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.generated.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.h>
#include <Mesh/SkeletalMesh/SkeletalMeshValidation.h>
#include <Meta/EditorMetadata.h>
#include <Object/EditObjects.h>
#include <Object/PropertyPath.h>
#include <PhysicsAssets/PhysicsAsset/PhysicsAsset.generated.h>
#include <Platform/Memory.h>
#include <TestSupport/Test.h>

// 스킨 메시 천 데이터 시험이다(Docs/Design/ClothSimulation 7.6절): UE 기본값, 정상 천(LOD 둘·map·
// tether·자기 충돌·전환 자료), 7.4절 규칙마다 모든 갈래 어기기, 비유한 float, UE 미사용 칸 판정,
// 메시 단위 규칙(이름·공유 설정·LOD 표 길이), 에디터·쿠킹 패키지 왕복(EditorOnly map 빠짐·physics
// asset 참조 보존), CX1b 렌더 바인딩(7.7.7절 — 매핑 byte, 천 섹션 구조·bulk 규칙, 원본 바인딩).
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
    (void)lod1.transitionUpSkinData.TryPushBack(Mapping(0, 1, 2, ClothRenderMappingSkinOnly));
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
#if ROCKS_WITH_EDITOR_DATA
    // 정점 색은 정점 수만큼이다(없어도 된다 — 표본에는 없다).
    CHECK(Check([](ClothingData& data, Allocator&) {
              (void)data.lods[1].simMesh.colors.TryResize(Lod1Side * Lod1Side);
          }).issue == MeshIssue::None);
#endif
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
#if ROCKS_WITH_EDITOR_DATA
    CHECK(Fails(Check([](ClothingData& data, Allocator&) {
                    (void)data.lods[1].simMesh.colors.TryResize(Lod1Side * Lod1Side - 1);
                }),
                MeshIssue::ClothSimMeshLayout, 1, 0));
#endif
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
    // flag가 skin만이어도 원천 번호를 본다(얹기는 flag를 보지 않는다 — ClothSimulation 10.5.5절).
    CHECK(Fails(Check([](ClothingData& data, Allocator&) {
                    data.lods[1].transitionUpSkinData[3].sourceIndices[0] = 9;
                }),
                MeshIssue::ClothTransition, 1, 3));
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
                    const StringView names[] = {StringView("Cape"), StringView("Skirt"),
                                                StringView("Sash")};
                    data.name = Intern(names[index % 3]);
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
    // 천이 없으면 원본 바인딩도 없어야 한다(7.7.6절).
    REQUIRE(rig.mesh->sourceLods[0].clothBindings.TryPushBack(SkeletalMeshClothBinding{}));
    MeshDiagnostic failure;
    CHECK(!ValidateSkeletalMeshClothing(*rig.mesh, &failure));
    CHECK(failure.issue == MeshIssue::ClothSourceBinding && failure.index == 0 &&
          failure.count == 0 && failure.code == AssetDiagnosticCode::CorruptPackage);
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
                SkeletalMeshClothBinding binding;
                binding.section = 1;
                (void)value.sourceLods[0].clothBindings.TryPushBack(binding);
                SkinnedRenderLod streamless(env.allocator);
                SkinnedClothSection cloth;
                cloth.sectionIndex = 2;
                cloth.influenceCount = ClothRenderInfluencesMultiple;
                (void)streamless.clothSections.TryPushBack(cloth);
                (void)value.renderData.lods.TryPushBack(Move(streamless));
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
        // 천 섹션은 두 패키지에, 원본 바인딩은 에디터 패키지에만 있다.
        REQUIRE(loaded->renderData.lods.Size() == 1 &&
                loaded->renderData.lods[0].clothSections.Size() == 1);
        const SkinnedClothSection& cloth = loaded->renderData.lods[0].clothSections[0];
        CHECK(cloth.sectionIndex == 2 && cloth.dataIndex == 0 &&
              cloth.influenceCount == ClothRenderInfluencesMultiple);
        if (kind == PackageKind::Editor) {
            REQUIRE(loaded->sourceLods.Size() == SampleMeshLods &&
                    loaded->sourceLods[0].clothBindings.Size() == 1);
            CHECK(loaded->sourceLods[0].clothBindings[0].section == 1);
        } else {
            CHECK(loaded->sourceLods.IsEmpty());
        }
    }
}

// ---- CX1b 렌더 바인딩(Docs/Design/ClothSimulation 7.7절) ----

// 렌더 LOD 시험 배치의 정점·섹션이다: 섹션 0(몸 0–3), 섹션 1(천 Cape 4–7), 섹션 2(천 Skirt 8–11),
// 섹션마다 삼각형 둘.
constexpr uint32 RenderSectionCount = 3;
constexpr uint32 RenderSectionVertices = 4;
constexpr uint32 RenderSectionTriangles = 2;
constexpr uint32 RenderVertexCount = RenderSectionCount * RenderSectionVertices;
constexpr uint32 RenderIndicesPerSection = RenderSectionTriangles * 3;
constexpr uint32 RenderInfluenceSlots = 4;
constexpr uint8 RenderFullWeight = 255;
// 천 LOD 0 정점 수(Lod0Side 격자)다 — 매핑 번호 상한.
constexpr uint16 ClothLod0Vertices = Lod0Side * Lod0Side;

uint64 RenderAlign(uint64 value) noexcept {
    return (value + MeshRenderStreamAlignment - 1) & ~(MeshRenderStreamAlignment - 1);
}

uint32 RenderFormat(graphics::VertexFormat format) noexcept {
    return graphics::VertexFormatNumber(format);
}

// 정상 렌더 LOD를 lod에, 그 byte를 bytes에 채운다. 천 섹션 둘: 섹션 1 → 천 0(영향 1), 섹션 2 →
// 천 1(영향 5). 매핑은 모두 천 정점 (0, 1, 3) 삼각형이다.
void FillClothRenderLod(SkinnedRenderLod& lod, Array<uint8>& bytes) noexcept {
    uint64 offset = 0;
    auto place = [&](MeshRenderStream& stream, uint32 format, uint64 size) noexcept {
        offset = RenderAlign(offset);
        stream.vertexFormat = format;
        stream.offset = offset;
        stream.byteSize = size;
        offset += size;
    };
    const uint64 vertices = RenderVertexCount;
    lod.vertexCount = RenderVertexCount;
    lod.influencesPerVertex = RenderInfluenceSlots;
    place(lod.positions, RenderFormat(graphics::VertexFormat::Float3), vertices * 12);
    place(lod.tangentBasis, RenderFormat(graphics::VertexFormat::Byte4Snorm), vertices * 8);
    place(lod.boneIndices, RenderFormat(graphics::VertexFormat::UByte4), vertices * 4);
    place(lod.boneWeights, RenderFormat(graphics::VertexFormat::UByte4Unorm), vertices * 4);
    const uint32 influences[] = {ClothRenderInfluencesSingle, ClothRenderInfluencesMultiple};
    for (uint32 cloth = 0; cloth < 2; ++cloth) {
        SkinnedClothSection section;
        section.sectionIndex = cloth + 1;
        section.dataIndex = cloth;
        section.clothLod = 0;
        section.influenceCount = influences[cloth];
        place(section.mappings, MeshRenderStreamNone,
              uint64{RenderSectionVertices} * influences[cloth] * ClothRenderMappingBytes);
        (void)lod.clothSections.TryPushBack(section);
    }

    lod.indexFormat = graphics::IndexFormatNumber(graphics::IndexFormat::UInt16);
    place(lod.indices, MeshRenderStreamNone,
          uint64{RenderSectionCount} * RenderIndicesPerSection * sizeof(uint16));
    lod.data.bulkId = 1;
    lod.data.rawBytes = offset;
    for (uint32 index = 0; index < RenderSectionCount; ++index) {
        MeshRenderSection section;
        section.firstIndex = index * RenderIndicesPerSection;
        section.triangleCount = RenderSectionTriangles;
        section.minVertex = index * RenderSectionVertices;
        section.maxVertex = section.minVertex + RenderSectionVertices - 1;
        (void)lod.sections.TryPushBack(section);
    }

    (void)lod.boneMap.TryPushBack(0);
    (void)lod.boneMap.TryPushBack(1);
    (void)lod.requiredBones.TryPushBack(0);
    (void)bytes.TryResize(offset);
    for (uint32 vertex = 0; vertex < RenderVertexCount; ++vertex) {
        bytes[lod.boneWeights.offset + vertex * RenderInfluenceSlots] = RenderFullWeight;
    }

    const uint16 quad[] = {0, 1, 2, 0, 2, 3};
    for (uint32 index = 0; index < RenderSectionCount * RenderIndicesPerSection; ++index) {
        const auto vertex =
            static_cast<uint16>((index / RenderIndicesPerSection) * RenderSectionVertices +
                                quad[index % RenderIndicesPerSection]);
        StoreLittleEndian<uint16>(bytes.Data() + lod.indices.offset + index * sizeof(uint16),
                                  vertex);
    }

    for (const SkinnedClothSection& section : lod.clothSections) {
        for (uint64 at = 0; at < section.mappings.byteSize / ClothRenderMappingBytes; ++at) {
            WriteClothRenderMapping(Mapping(0, 1, 3, 0), bytes.Data() + section.mappings.offset +
                                                             at * ClothRenderMappingBytes);
        }
    }
}

// 천 둘(Cape·Skirt — lodMap {0, 1})이 있는 메시와 렌더 데이터 하나(LOD 0 = FillClothRenderLod)다.
struct ClothRenderRig {
    ClothRenderRig() noexcept : data(rig.env.allocator), bytes(rig.env.allocator) {
    }

    bool Make() {
        if (!rig.Make(0x5e4, PackageKind::Editor, 2)) {
            return false;
        }

        data.box = Box<double>(Vec3d(-1.0, -1.0, 0.0), Vec3d(1.0, 1.0, 0.0));
        data.sphereRadius = 1.5;
        if (!data.lods.TryPushBack(SkinnedRenderLod(rig.env.allocator))) {
            return false;
        }

        FillClothRenderLod(data.lods[0], bytes);
        return true;
    }

    SkinnedRenderLod& Lod() noexcept {
        return data.lods[0];
    }

    // cloth번 천 섹션의 at번 매핑 byte다.
    uint8* MappingBytes(uint32 cloth, uint64 at) noexcept {
        return bytes.Data() + Lod().clothSections[cloth].mappings.offset +
               at * ClothRenderMappingBytes;
    }

    const StructRefArray<ClothingData>& Clothing() const noexcept {
        return rig.mesh->clothing;
    }

    ClothMeshRig rig;
    SkeletalMeshRenderData data;
    Array<uint8> bytes;
};

// 렌더 구조 검증 실패의 issue·attribute(천 섹션 위치 — 공통 규칙은 MeshNoAttribute)·count다.
bool RenderFails(ClothRenderRig& rig, MeshIssue issue, uint32 attribute) noexcept {
    MeshDiagnostic failure;
    auto checked =
        ValidateSkeletalMeshRenderData(rig.data, SampleBoneCount, rig.Clothing(), &failure);
    return !checked && failure.code == AssetDiagnosticCode::CorruptPackage &&
           failure.issue == issue && failure.index == 0 && failure.attribute == attribute &&
           failure.count == 0;
}

bool BulkFails(ClothRenderRig& rig, MeshIssue issue, uint32 attribute, uint64 count) noexcept {
    MeshDiagnostic failure;
    auto checked =
        ValidateSkinnedRenderLodBulk(rig.Lod(), 0, rig.Clothing(), rig.bytes.View(), &failure);
    return !checked && failure.code == AssetDiagnosticCode::CorruptPackage &&
           failure.issue == issue && failure.index == 0 && failure.attribute == attribute &&
           failure.count == count;
}

TEST(SkeletalMeshClothing_RenderDefaultsAndCodec) {
    const SkinnedClothSection section;
    CHECK(section.sectionIndex == 0 && section.dataIndex == 0 && section.clothLod == 0 &&
          section.influenceCount == ClothRenderInfluencesSingle &&
          section.mappings.vertexFormat == MeshRenderStreamNone && section.mappings.byteSize == 0);
    CHECK(ClothRenderMappingBytes == 64 && ClothRenderInfluencesSingle == 1 &&
          ClothRenderInfluencesMultiple == 5);
    const SkeletalMeshClothBinding binding;
    CHECK(binding.section == 0 && binding.dataIndex == 0 && binding.clothLod == 0);

    ClothRenderMapping mapping;
    mapping.positionBaryCoordsAndDist = Vec4(0.25f, 0.5f, 0.25f, -1.5f);
    mapping.normalBaryCoordsAndDist = Vec4(0.125f, 0.75f, 0.125f, 2.0f);
    mapping.tangentBaryCoordsAndDist = Vec4(0.5f, 0.25f, 0.25f, 3.0f);
    const uint16 indices[] = {7, 0x1234, 3, 0x8000};
    for (uint32 slot = 0; slot < ClothRenderMappingIndexSlots; ++slot) {
        mapping.sourceIndices[slot] = indices[slot];
    }

    mapping.weight = 0.75f;
    uint8 bytes[ClothRenderMappingBytes];
    platform::MemorySet(bytes, 0xAB, sizeof(bytes));
    WriteClothRenderMapping(mapping, bytes);
    // 손으로 정한 위치: 위치 0, 법선 16, tangent 32, 번호 48(넷), weight 56, 채움 60.
    CHECK(LoadLittleEndian<uint32>(bytes + 0) == platform::BitCast<uint32>(0.25f));
    CHECK(LoadLittleEndian<uint32>(bytes + 12) == platform::BitCast<uint32>(-1.5f));
    CHECK(LoadLittleEndian<uint32>(bytes + 16) == platform::BitCast<uint32>(0.125f));
    CHECK(LoadLittleEndian<uint32>(bytes + 44) == platform::BitCast<uint32>(3.0f));
    CHECK(bytes[48] == 7 && bytes[49] == 0 && bytes[50] == 0x34 && bytes[51] == 0x12);
    CHECK(LoadLittleEndian<uint16>(bytes + 54) == 0x8000);
    CHECK(LoadLittleEndian<uint32>(bytes + 56) == platform::BitCast<uint32>(0.75f));
    CHECK(LoadLittleEndian<uint32>(bytes + 60) == 0 && IsClothRenderMappingPaddingZero(bytes));
    const ClothRenderMapping read = ReadClothRenderMapping(bytes);
    CHECK(read.positionBaryCoordsAndDist.w == -1.5f && read.normalBaryCoordsAndDist.y == 0.75f &&
          read.tangentBaryCoordsAndDist.x == 0.5f && read.sourceIndices[1] == 0x1234 &&
          read.sourceIndices[3] == 0x8000 && read.weight == 0.75f);
    bytes[63] = 1;
    CHECK(!IsClothRenderMappingPaddingZero(bytes));
}

// 정상: 천 섹션 둘(영향 1·5), skin만인 칸은 번호를 보지 않음, data 빈 LOD(값만 남음).
TEST(SkeletalMeshClothing_RenderAcceptsClothSections) {
    ClothRenderRig rig;
    REQUIRE(rig.Make());
    MeshDiagnostic failure;
    CHECK(ValidateSkeletalMeshRenderData(rig.data, SampleBoneCount, rig.Clothing(), &failure));
    CHECK(ValidateSkinnedRenderLodBulk(rig.Lod(), 0, rig.Clothing(), rig.bytes.View(), &failure));
    WriteClothRenderMapping(Mapping(ClothLod0Vertices, 0xFFFE, 0, ClothRenderMappingSkinOnly),
                            rig.MappingBytes(1, 3));
    CHECK(ValidateSkinnedRenderLodBulk(rig.Lod(), 0, rig.Clothing(), rig.bytes.View()));
    CHECK(rig.Clothing().Size() == 2);

    SkinnedRenderLod& lod = rig.Lod();
    lod.data = BulkDataRef{};
    lod.positions = MeshRenderStream{};
    lod.tangentBasis = MeshRenderStream{};
    lod.boneIndices = MeshRenderStream{};
    lod.boneWeights = MeshRenderStream{};
    lod.indices = MeshRenderStream{};
    lod.influencesPerVertex = 0;
    for (SkinnedClothSection& section : lod.clothSections) {
        section.mappings = MeshRenderStream{};
    }

    CHECK(ValidateSkeletalMeshRenderData(rig.data, SampleBoneCount, rig.Clothing()));
    CHECK(ValidateSkinnedRenderLodBulk(lod, 0, rig.Clothing(), {}));
}

// 7.7.4절 6: 삼각형 없는 섹션은 구간 겹침에서 빼고 본다(섹션 0을 천 섹션으로 쓰고 빈 섹션 (0, 0)을
// 더한다 — 정점 0이 겹치지만 통과).
TEST(SkeletalMeshClothing_RenderIgnoresEmptySectionOverlap) {
    ClothRenderRig rig;
    REQUIRE(rig.Make());
    rig.Lod().clothSections[0].sectionIndex = 0;
    REQUIRE(rig.Lod().sections.TryPushBack(MeshRenderSection{}));
    MeshDiagnostic failure;
    CHECK(ValidateSkeletalMeshRenderData(rig.data, SampleBoneCount, rig.Clothing(), &failure));
    CHECK(ValidateSkinnedRenderLodBulk(rig.Lod(), 0, rig.Clothing(), rig.bytes.View(), &failure));
}

// 7.7.4절 규칙마다 하나씩(진단 attribute = 천 섹션 위치).
TEST(SkeletalMeshClothing_RenderRejectsClothSections) {
    auto fails = [](auto mutate, MeshIssue issue, uint32 attribute) {
        ClothRenderRig rig;
        if (!rig.Make()) {
            return false;
        }

        mutate(rig);
        return RenderFails(rig, issue, attribute);
    };
    constexpr MeshIssue Section = MeshIssue::RenderClothSection;
    // 1. 섹션 번호 범위·엄격 증가.
    CHECK(fails([](ClothRenderRig& rig) { rig.Lod().clothSections[1].sectionIndex = 3; }, Section,
                1));
    CHECK(fails([](ClothRenderRig& rig) { rig.Lod().clothSections[1].sectionIndex = 1; }, Section,
                1));
    // 2. 삼각형 없는 섹션.
    CHECK(fails(
        [](ClothRenderRig& rig) {
            MeshRenderSection empty;
            (void)rig.Lod().sections.TryPushBack(empty);
            rig.Lod().clothSections[1].sectionIndex = RenderSectionCount;
        },
        Section, 1));
    // 3. 천 번호 범위·LOD 안 중복.
    CHECK(fails([](ClothRenderRig& rig) { rig.Lod().clothSections[1].dataIndex = 2; }, Section, 1));
    CHECK(fails([](ClothRenderRig& rig) { rig.Lod().clothSections[1].dataIndex = 0; }, Section, 1));
    // 4. lodMap 일치·천 LOD 범위·위치 수 = 법선 수.
    CHECK(fails([](ClothRenderRig& rig) { rig.Lod().clothSections[0].clothLod = 1; }, Section, 0));
    CHECK(fails([](ClothRenderRig& rig) { rig.rig.mesh->clothing[0].lodMap[0] = ClothNoLod; },
                Section, 0));
    CHECK(fails(
        [](ClothRenderRig& rig) {
            rig.rig.mesh->clothing[0].lodMap[0] = 2;
            rig.Lod().clothSections[0].clothLod = 2;
        },
        Section, 0));
    CHECK(fails(
        [](ClothRenderRig& rig) {
            (void)rig.rig.mesh->clothing[0].lods[0].simMesh.normals.TryPopBack();
        },
        Section, 0));
    // 5. 영향 수 {1, 5}.
    CHECK(fails([](ClothRenderRig& rig) { rig.Lod().clothSections[0].influenceCount = 2; }, Section,
                0));
    // 6. 정점 구간이 다른 섹션과 겹침.
    CHECK(fails([](ClothRenderRig& rig) { rig.Lod().sections[0].maxVertex = 4; }, Section, 0));
    // 천 섹션끼리 겹침(섹션 2가 정점 7부터 — 천 섹션 0의 구간 [4, 7]과 겹친다).
    CHECK(fails([](ClothRenderRig& rig) { rig.Lod().sections[2].minVertex = 7; }, Section, 0));
    // 7. 매핑 stream 크기·형식.
    CHECK(fails(
        [](ClothRenderRig& rig) {
            rig.Lod().clothSections[0].mappings.byteSize -= ClothRenderMappingBytes;
        },
        Section, 0));
    CHECK(fails(
        [](ClothRenderRig& rig) {
            rig.Lod().clothSections[1].mappings.vertexFormat =
                RenderFormat(graphics::VertexFormat::Float4);
        },
        Section, 1));
    // 배치 순서: 매핑이 index 뒤면 구간 위반이다.
    CHECK(fails(
        [](ClothRenderRig& rig) {
            SkinnedRenderLod& lod = rig.Lod();
            MeshRenderStream& mappings = lod.clothSections[1].mappings;
            mappings.offset = RenderAlign(lod.indices.offset + lod.indices.byteSize);
            lod.data.rawBytes = mappings.offset + mappings.byteSize;
        },
        MeshIssue::RenderStreamRange, MeshNoAttribute));
    // data 빈 LOD에 매핑 stream이 남음.
    CHECK(fails(
        [](ClothRenderRig& rig) {
            SkinnedRenderLod& lod = rig.Lod();
            const MeshRenderStream kept = lod.clothSections[0].mappings;
            lod.data = BulkDataRef{};
            lod.positions = MeshRenderStream{};
            lod.tangentBasis = MeshRenderStream{};
            lod.boneIndices = MeshRenderStream{};
            lod.boneWeights = MeshRenderStream{};
            lod.indices = MeshRenderStream{};
            lod.influencesPerVertex = 0;
            for (SkinnedClothSection& section : lod.clothSections) {
                section.mappings = MeshRenderStream{};
            }

            lod.clothSections[0].mappings = kept;
        },
        Section, 0));
}

// 7.7.5절 bulk: 섹션 밖 index, 천 정점 번호 범위, 비유한 float, 채움 byte.
TEST(SkeletalMeshClothing_RenderRejectsClothValues) {
    auto fails = [](auto mutate, MeshIssue issue, uint32 attribute, uint64 count) {
        ClothRenderRig rig;
        if (!rig.Make() ||
            !ValidateSkeletalMeshRenderData(rig.data, SampleBoneCount, rig.Clothing())) {
            return false;
        }

        mutate(rig);
        return BulkFails(rig, issue, attribute, count);
    };
    // 천 섹션 1(index 6–11)의 첫 index가 몸 정점을 가리킨다.
    CHECK(fails(
        [](ClothRenderRig& rig) {
            StoreLittleEndian<uint16>(rig.bytes.Data() + rig.Lod().indices.offset +
                                          RenderIndicesPerSection * sizeof(uint16),
                                      0);
        },
        MeshIssue::RenderClothSection, 0, RenderIndicesPerSection));
    auto write = [](uint32 cloth, uint64 at, const ClothRenderMapping& mapping) {
        return [=](ClothRenderRig& rig) {
            WriteClothRenderMapping(mapping, rig.MappingBytes(cloth, at));
        };
    };
    constexpr MeshIssue Value = MeshIssue::RenderClothMapping;
    CHECK(fails(write(0, 2, Mapping(ClothLod0Vertices, 1, 3, 0)), Value, 0, 2));
    CHECK(fails(write(1, 7, Mapping(0, 1, ClothLod0Vertices, 0x8000)), Value, 1, 7));
    ClothRenderMapping nan = Mapping(0, 1, 3, 0);
    nan.weight = Nan;
    CHECK(fails(write(0, 0, nan), Value, 0, 0));
    ClothRenderMapping infinite = Mapping(0, 1, 3, 0);
    infinite.tangentBaryCoordsAndDist.w = Infinity;
    CHECK(fails(write(1, 19, infinite), Value, 1, 19));
    CHECK(
        fails([](ClothRenderRig& rig) { rig.MappingBytes(0, 1)[ClothRenderMappingBytes - 1] = 1; },
              Value, 0, 1));
}

// 7.7.6절 원본 바인딩: 섹션 엄격 증가, 천 번호 범위·LOD 안 유일, clothLod = lodMap[LOD].
TEST(SkeletalMeshClothing_SourceBindings) {
    ClothMeshRig rig;
    REQUIRE(rig.Make(0x5e5, PackageKind::Editor, 2));
    SkeletalMesh& mesh = *rig.mesh;
    auto bind = [&](usize lod, uint32 section, uint32 dataIndex, uint32 clothLod) {
        SkeletalMeshClothBinding binding;
        binding.section = section;
        binding.dataIndex = dataIndex;
        binding.clothLod = clothLod;
        REQUIRE(mesh.sourceLods[lod].clothBindings.TryPushBack(binding));
    };
    bind(0, 1, 0, 0);
    bind(0, 2, 1, 0);
    bind(1, 1, 0, 1);
    CHECK(ValidateSkeletalMeshClothing(mesh));
    MeshDiagnostic failure;
    auto failsAt = [&](uint32 lod, uint64 position) {
        auto checked = ValidateSkeletalMeshClothing(mesh, &failure);
        return !checked && failure.issue == MeshIssue::ClothSourceBinding && failure.index == lod &&
               failure.attribute == MeshNoAttribute && failure.count == position &&
               failure.code == AssetDiagnosticCode::CorruptPackage;
    };
    SkeletalMeshClothBinding& second = mesh.sourceLods[0].clothBindings[1];
    second.section = 1;
    CHECK(failsAt(0, 1));
    second.section = 2;
    second.dataIndex = 2;
    CHECK(failsAt(0, 1));
    second.dataIndex = 0;
    CHECK(failsAt(0, 1));
    second.dataIndex = 1;
    CHECK(ValidateSkeletalMeshClothing(mesh));
    mesh.sourceLods[1].clothBindings[0].clothLod = 0;
    CHECK(failsAt(1, 0));
    mesh.sourceLods[1].clothBindings[0].clothLod = 1;
    mesh.clothing[0].lodMap[1] = ClothNoLod;
    CHECK(failsAt(1, 0));
}

#if ROCKS_WITH_EDITOR_DATA

// 이름이 name인 필드 스키마다(없으면 null).
const FieldSchema* ClothEditField(Span<const FieldSchema> fields, StringView name) {
    const FieldSchema* found = nullptr;
    for (const FieldSchema& schema : fields) {
        if (StringView(schema.name.Data(), schema.name.Size()) == name) {
            found = &schema;
        }
    }

    return found;
}

StringView ClothEditText(Span<const char> text) {
    return StringView(text.Data(), text.Size());
}

// 범위 값이다(Float32 칸은 float로 반올림해 저장한다 — EditorMetadata 2.3절. 숫자 struct 칸은 멤버
// 형식에 따라 다를 수 있어 두 표현을 받는다).
bool ClothEditReal(const EditNumber& number, double expected) {
    const double rounded = static_cast<double>(static_cast<float>(expected));
    return number.kind == EditNumber::Kind::Float &&
           (number.real == rounded || number.real == expected);
}

// 천 설정 편집 메타데이터가 UE UPROPERTY meta와 같다(15.2절 CX9a — 대표 칸).
TEST(SkeletalMeshClothing_EditMetadataMatchesUe) {
    const Span<const FieldSchema> fields = GeneratedType<ClothConfig>::Schema().fields;
    const FieldSchema* uniformMass = ClothEditField(fields, "uniformMass");
    REQUIRE(uniformMass != nullptr && uniformMass->editor != nullptr);
    const FieldEditorMeta& mass = *uniformMass->editor;
    CHECK(mass.exposure == EditExposure::Edit);
    CHECK(ClothEditText(mass.category) == StringView("Mass Properties"));
    CHECK(ClothEditReal(mass.min, 0.0));
    CHECK(mass.max.kind == EditNumber::Kind::None);
    CHECK(ClothEditReal(mass.sliderMin, 0.000001));
    CHECK(ClothEditReal(mass.sliderMax, 0.001));
    CHECK(ClothEditText(mass.enableIf.text) ==
          StringView("massMode == ClothMassMode::UniformMass"));
    CHECK(!mass.enableIf.ops.IsEmpty());

    // 강제 범위와 다른 끌기 범위, 가중 값(숫자 struct) 칸이다.
    const FieldSchema* tetherScale = ClothEditField(fields, "tetherScale");
    REQUIRE(tetherScale != nullptr && tetherScale->editor != nullptr);
    CHECK(ClothEditReal(tetherScale->editor->min, 0.01));
    CHECK(ClothEditReal(tetherScale->editor->max, 10.0));
    CHECK(ClothEditReal(tetherScale->editor->sliderMin, 1.0));
    CHECK(ClothEditReal(tetherScale->editor->sliderMax, 1.1));
    CHECK(ClothEditText(tetherScale->editor->category) == StringView("Long Range Attachment"));

    // 칸 안 체크 상자와 그것을 켜짐 조건으로 쓰는 칸이다.
    const FieldSchema* enableOuterDrag = ClothEditField(fields, "enableOuterDrag");
    REQUIRE(enableOuterDrag != nullptr && enableOuterDrag->editor != nullptr);
    CHECK(HasFlag(enableOuterDrag->editor->flags, FieldEditFlags::InlineToggle));
    const FieldSchema* outerDrag = ClothEditField(fields, "outerDrag");
    REQUIRE(outerDrag != nullptr && outerDrag->editor != nullptr);
    CHECK(ClothEditText(outerDrag->editor->enableIf.text) == StringView("enableOuterDrag"));
    CHECK(ClothEditText(outerDrag->editor->category) == StringView("Environmental Properties"));

    // 음수 범위다.
    const FieldSchema* pressure = ClothEditField(fields, "pressure");
    REQUIRE(pressure != nullptr && pressure->editor != nullptr);
    CHECK(ClothEditReal(pressure->editor->min, -100.0));
    CHECK(ClothEditReal(pressure->editor->max, 100.0));
    CHECK(ClothEditReal(pressure->editor->sliderMin, -10.0));
    CHECK(ClothEditReal(pressure->editor->sliderMax, 10.0));

    // Min만 있는 칸과 두 조건을 잇는 식이다.
    const FieldSchema* cull = ClothEditField(fields, "selfCollisionSphereRadiusCullMultiplier");
    REQUIRE(cull != nullptr && cull->editor != nullptr);
    CHECK(ClothEditReal(cull->editor->min, 1.0));
    CHECK(cull->editor->max.kind == EditNumber::Kind::None);
    CHECK(cull->editor->sliderMin.kind == EditNumber::Kind::None);
    CHECK(ClothEditText(cull->editor->enableIf.text) ==
          StringView("!useSelfCollisions && useSelfCollisionSpheres"));
    const FieldSchema* fictitious = ClothEditField(fields, "fictitiousAngularScale");
    REQUIRE(fictitious != nullptr && fictitious->editor != nullptr);
    CHECK(ClothEditText(fictitious->editor->enableIf.text) ==
          StringView("fictitiousForcesModel != ClothFictitiousForces::None"));
    const FieldSchema* edge = ClothEditField(fields, "edgeStiffnessWeighted");
    REQUIRE(edge != nullptr);
    CHECK(ClothEditText(edge->displayName) == StringView("Edge Stiffness"));

    // UE UPROPERTY() 칸은 편집 칸이 아니다.
    const char* hidden[] = {"minPerParticleMass", "volumeStiffness", "shapeTargetStiffness",
                            "useTetrahedralConstraints", "useThinShellVolumeConstraints"};
    for (const char* name : hidden) {
        const FieldSchema* field = ClothEditField(fields, name);
        REQUIRE(field != nullptr);
        CHECK(field->editor == nullptr || field->editor->exposure == EditExposure::None);
    }

    const Span<const FieldSchema> shared = GeneratedType<ClothSharedConfig>::Schema().fields;
    const char* sharedHidden[] = {"useLocalSpaceSimulation", "useXpbdConstraints"};
    for (const char* name : sharedHidden) {
        const FieldSchema* field = ClothEditField(shared, name);
        REQUIRE(field != nullptr);
        CHECK(field->editor == nullptr || field->editor->exposure == EditExposure::None);
    }

    const FieldSchema* iterations = ClothEditField(shared, "iterationCount");
    REQUIRE(iterations != nullptr && iterations->editor != nullptr);
    const FieldEditorMeta& iterationMeta = *iterations->editor;
    CHECK(iterationMeta.min.kind == EditNumber::Kind::Int && iterationMeta.min.integer == 1);
    CHECK(iterationMeta.max.kind == EditNumber::Kind::Int && iterationMeta.max.integer == 100);
    CHECK(iterationMeta.sliderMin.kind == EditNumber::Kind::Int &&
          iterationMeta.sliderMin.integer == 1);
    CHECK(iterationMeta.sliderMax.kind == EditNumber::Kind::Int &&
          iterationMeta.sliderMax.integer == 10);
    CHECK(ClothEditText(iterationMeta.category) == StringView("Simulation"));

    // 나머지 범주 이름이다(15.2절 — UE 범주 그대로).
    struct CategoryCase {
        const char* field;
        const char* category;
    };
    const CategoryCase categories[] = {{"edgeStiffnessWeighted", "Material Properties"},
                                       {"collisionThickness", "Collision Properties"},
                                       {"animDriveStiffness", "Animation Properties"},
                                       {"dampingCoefficient", "Environmental Properties"}};
    for (const CategoryCase& entry : categories) {
        const FieldSchema* field = ClothEditField(fields, entry.field);
        REQUIRE(field != nullptr && field->editor != nullptr);
        CHECK(ClothEditText(field->editor->category) == StringView(entry.category));
    }

    const Span<const FieldSchema> weighted = GeneratedType<ClothWeightedValue>::Schema().fields;
    const FieldSchema* low = ClothEditField(weighted, "low");
    const FieldSchema* high = ClothEditField(weighted, "high");
    REQUIRE(low != nullptr && high != nullptr);
    CHECK(ClothEditText(low->displayName) == StringView("Low Weight"));
    CHECK(ClothEditText(high->displayName) == StringView("High Weight"));
    // 기본값은 UE FChaosClothWeightedValue(Low 0, High 1)와 같다.
    CHECK(ClothWeightedValue{}.low == 0.0f && ClothWeightedValue{}.high == 1.0f);
}

// 공유 설정 편집 시험의 경로를 만든다(메시 타입 스키마로).
bool ClothSharedPath(ClothMeshRig& rig, StringView text, PropertyPathBuffer& out) {
    auto meshType = rig.env.types.Acquire(GeneratedType<SkeletalMesh>::Id());
    return meshType && ParsePropertyPath(meshType.Value(), text, out).IsOk();
}

// 천 index의 공유 설정이다.
ClothSharedConfig ClothSharedOf(ClothMeshRig& rig, usize index) {
    ClothSharedConfig value{};
    CHECK(asset_test::WithBorrow<SkeletalMesh>(*rig.env.source, rig.handle,
                                               [&](SkeletalMesh& mesh) noexcept {
                                                   value = mesh.clothing[index].sharedConfig;
                                                   return true;
                                               }));
    return value;
}

// 천마다 iterationCount를 values로 둔다(편집 밖 — 미리 어긋난 메시).
void ClothSharedDiverge(ClothMeshRig& rig, Span<const int32> values) {
    CHECK(asset_test::WithBorrow<SkeletalMesh>(
        *rig.env.source, rig.handle, [&](SkeletalMesh& mesh) noexcept {
            for (usize index = 0; index < values.Size(); ++index) {
                mesh.clothing[index].sharedConfig.iterationCount = values[index];
            }

            return true;
        }));
}

// 쓰기 콜백 문맥이다: mutate가 메시를 고친다(거짓이면 쓰기 실패).
struct ClothSharedWrite {
    ClothMeshRig& rig;
    bool (*mutate)(ClothSharedWrite& write, SkeletalMesh& mesh) noexcept = nullptr;
    usize index = 0;
    int32 value = 0;
};

EditWrite ClothSharedWriteCall(void* user, ObjectHandle, uint32) noexcept {
    auto& write = *static_cast<ClothSharedWrite*>(user);
    const bool done = asset_test::WithBorrow<SkeletalMesh>(
        *write.rig.env.source, write.rig.handle,
        [&](SkeletalMesh& mesh) noexcept { return write.mutate(write, mesh); });
    return done ? EditWrite{EditWriteState::Written, true, ErrorCode::None}
                : EditWrite{EditWriteState::NotWritten, false, ErrorCode::InvalidArgument};
}

// 항목 하나(path, kind)를 write로 편집한다.
Result<EditOutcome> ClothSharedEditOne(ClothMeshRig& rig, StringView text, EditChangeKind kind,
                                       ClothSharedWrite& write) {
    PropertyPathBuffer path;
    Result<EditOutcome> result = Result<EditOutcome>::Failure(ErrorCode::InvalidArgument);
    if (ClothSharedPath(rig, text, path)) {
        const EditItem items[] = {{path.View(), kind}};
        const ObjectHandle objects[] = {rig.handle};
        ObjectRegistry& registry = *rig.env.source;
        result = EditObjects(registry, registry.OwnerAccess(), {objects, items, EditOrigin::Tool},
                             &ClothSharedWriteCall, &write);
    }

    return result;
}

// 정수 칸 하나를 EditField로 쓴다.
EditOutcome ClothSharedEditField(ClothMeshRig& rig, StringView text, int64 value) {
    EditOutcome outcome;
    PropertyPathBuffer path;
    const bool parsed = ClothSharedPath(rig, text, path);
    CHECK(parsed);
    if (parsed) {
        ObjectRegistry& registry = *rig.env.source;
        FieldValue number(rig.env.allocator);
        number.kind = ValueKind::Int32;
        number.signedInteger = value;
        const ObjectHandle targets[] = {rig.handle};
        auto edited = EditField(registry, registry.OwnerAccess(), targets, path.View(), number,
                                EditChangeKind::Committed, EditOrigin::User);
        CHECK(edited);
        if (edited) {
            outcome = edited.Value();
        }
    }

    return outcome;
}

// 한 천의 공유 설정을 편집하면 모든 천에 퍼진다(15.3절 CX9b — UE PropagateSharedConfigs).
TEST(SkeletalMeshClothing_SharedConfigEditPropagates) {
    ClothMeshRig rig;
    REQUIRE(rig.Make(0x5e9, PackageKind::Editor, 3));
    const EditOutcome first =
        ClothSharedEditField(rig, StringView("clothing[1].sharedConfig.iterationCount"), 4);
    CHECK(first.written == 1);
    for (usize index = 0; index < 3; ++index) {
        CHECK(ClothSharedOf(rig, index).iterationCount == 4);
    }

    // 천 설정(config)은 천마다 다르므로 퍼뜨리지 않는다.
    ObjectRegistry& registry = *rig.env.source;
    PropertyPathBuffer configPath;
    REQUIRE(ClothSharedPath(rig, StringView("clothing[0].config.collisionThickness"), configPath));
    FieldValue thickness(rig.env.allocator);
    thickness.kind = ValueKind::Float32;
    thickness.float32 = 3.0f;
    const ObjectHandle targets[] = {rig.handle};
    auto configEdit = EditField(registry, registry.OwnerAccess(), targets, configPath.View(),
                                thickness, EditChangeKind::Committed, EditOrigin::User);
    REQUIRE(configEdit);
    CHECK(configEdit.Value().written == 1);
    CHECK(asset_test::WithBorrow<SkeletalMesh>(
        registry, rig.handle, [&](SkeletalMesh& mesh) noexcept {
            CHECK(mesh.clothing[0].config.collisionThickness == 3.0f);
            CHECK(mesh.clothing[1].config.collisionThickness == ClothConfig{}.collisionThickness);
            CHECK(mesh.clothing[2].config.collisionThickness == ClothConfig{}.collisionThickness);
            CHECK(ValidateSkeletalMeshClothing(mesh));
            return true;
        }));
}

// 천이 하나면 퍼뜨릴 곳이 없다(편집만 된다).
TEST(SkeletalMeshClothing_SharedConfigEditSingleCloth) {
    ClothMeshRig rig;
    REQUIRE(rig.Make(0x5ea, PackageKind::Editor, 1));
    const EditOutcome edited =
        ClothSharedEditField(rig, StringView("clothing[0].sharedConfig.subdivisionCount"), 3);
    CHECK(edited.written == 1);
    CHECK(asset_test::WithBorrow<SkeletalMesh>(
        *rig.env.source, rig.handle, [&](SkeletalMesh& mesh) noexcept {
            CHECK(mesh.clothing.Size() == 1);
            CHECK(mesh.clothing[0].sharedConfig.subdivisionCount == 3);
            return true;
        }));
}

// 원소 추가(끝·0번 넣기 — 컨테이너 명령의 clothing 경로)는 새 천이 기존 공유 설정을 받는다(UE는
// 다른 천의 값을 가져온다 — 0번에 넣어도 기존 값이 이긴다).
TEST(SkeletalMeshClothing_SharedConfigAddKeepsExisting) {
    ClothMeshRig rig;
    REQUIRE(rig.Make(0x5eb, PackageKind::Editor, 3));
    REQUIRE(ClothSharedEditField(rig, StringView("clothing[0].sharedConfig.iterationCount"), 6)
                .written == 1);
    ClothSharedWrite append{rig};
    append.mutate = [](ClothSharedWrite& write, SkeletalMesh& mesh) noexcept {
        return write.rig.env.source
            ->AddElement(write.rig.env.source->OwnerAccess(), write.rig.handle, mesh.clothing)
            .IsOk();
    };
    auto appended =
        ClothSharedEditOne(rig, StringView("clothing"), EditChangeKind::ElementAdded, append);
    REQUIRE(appended);
    CHECK(appended.Value().written == 1);
    ClothSharedWrite insert{rig};
    insert.mutate = [](ClothSharedWrite& write, SkeletalMesh& mesh) noexcept {
        return write.rig.env.source
            ->InsertElementAt(write.rig.env.source->OwnerAccess(), write.rig.handle, mesh.clothing,
                              0)
            .IsOk();
    };
    auto inserted =
        ClothSharedEditOne(rig, StringView("clothing"), EditChangeKind::ElementAdded, insert);
    REQUIRE(inserted);
    CHECK(inserted.Value().written == 1);
    for (usize index = 0; index < 5; ++index) {
        CHECK(ClothSharedOf(rig, index).iterationCount == 6);
    }
}

// asset-set 모양(clothing 경로 + Committed, 쓰기가 천 1의 값을 바꿈)과 원소 대입(clothing[1])은
// 바뀐 천의 값이 퍼진다(첫 천이 이기지 않는다).
TEST(SkeletalMeshClothing_SharedConfigWholeWritesTakeChanged) {
    ClothMeshRig rig;
    REQUIRE(rig.Make(0x5ec, PackageKind::Editor, 3));
    ClothSharedWrite subdivide{rig};
    subdivide.index = 1;
    subdivide.value = 3;
    subdivide.mutate = [](ClothSharedWrite& write, SkeletalMesh& mesh) noexcept {
        mesh.clothing[write.index].sharedConfig.subdivisionCount = write.value;
        return true;
    };
    auto whole =
        ClothSharedEditOne(rig, StringView("clothing"), EditChangeKind::Committed, subdivide);
    REQUIRE(whole);
    for (usize index = 0; index < 3; ++index) {
        CHECK(ClothSharedOf(rig, index).subdivisionCount == 3);
    }

    // 원소 대입: 천 2의 공유·천 설정을 함께 바꾼다(천 설정은 그 천만).
    ClothSharedWrite element{rig};
    element.index = 2;
    element.value = 7;
    element.mutate = [](ClothSharedWrite& write, SkeletalMesh& mesh) noexcept {
        mesh.clothing[write.index].sharedConfig.iterationCount = write.value;
        mesh.clothing[write.index].config.collisionThickness = 2.0f;
        return true;
    };
    auto assigned =
        ClothSharedEditOne(rig, StringView("clothing[2]"), EditChangeKind::Committed, element);
    REQUIRE(assigned);
    CHECK(asset_test::WithBorrow<SkeletalMesh>(
        *rig.env.source, rig.handle, [&](SkeletalMesh& mesh) noexcept {
            for (usize index = 0; index < 3; ++index) {
                CHECK(mesh.clothing[index].sharedConfig.iterationCount == 7);
                CHECK(mesh.clothing[index].sharedConfig.subdivisionCount == 3);
            }

            CHECK(mesh.clothing[2].config.collisionThickness == 2.0f);
            CHECK(mesh.clothing[0].config.collisionThickness == ClothConfig{}.collisionThickness);
            return true;
        }));
}

// 항목 둘(천 1의 iterationCount, 천 2의 subdivisionCount)이 둘 다 남는다(앞 항목의 hook이 뒤
// 항목의 쓰기를 지우지 않는다).
TEST(SkeletalMeshClothing_SharedConfigMultiItem) {
    ClothMeshRig rig;
    REQUIRE(rig.Make(0x5ed, PackageKind::Editor, 3));
    PropertyPathBuffer iterationPath;
    PropertyPathBuffer subdivisionPath;
    REQUIRE(
        ClothSharedPath(rig, StringView("clothing[1].sharedConfig.iterationCount"), iterationPath));
    REQUIRE(ClothSharedPath(rig, StringView("clothing[2].sharedConfig.subdivisionCount"),
                            subdivisionPath));
    ClothSharedWrite both{rig};
    both.mutate = [](ClothSharedWrite&, SkeletalMesh& mesh) noexcept {
        mesh.clothing[1].sharedConfig.iterationCount = 5;
        mesh.clothing[2].sharedConfig.subdivisionCount = 4;
        return true;
    };
    const EditItem items[] = {{iterationPath.View(), EditChangeKind::Committed},
                              {subdivisionPath.View(), EditChangeKind::Committed}};
    const ObjectHandle objects[] = {rig.handle};
    ObjectRegistry& registry = *rig.env.source;
    auto edited = EditObjects(registry, registry.OwnerAccess(), {objects, items, EditOrigin::User},
                              &ClothSharedWriteCall, &both);
    REQUIRE(edited);
    CHECK(edited.Value().written == 1);
    for (usize index = 0; index < 3; ++index) {
        const ClothSharedConfig shared = ClothSharedOf(rig, index);
        CHECK(shared.iterationCount == 5);
        CHECK(shared.subdivisionCount == 4);
    }
}

// 반복 수 연동이다(UE UChaosClothSharedSimConfig::PostEditChangeChainProperty).
TEST(SkeletalMeshClothing_SharedConfigIterationLink) {
    ClothMeshRig rig;
    REQUIRE(rig.Make(0x5ee, PackageKind::Editor, 2));
    const int32 initialMax = ClothSharedOf(rig, 0).maxIterationCount;
    CHECK(ClothSharedEditField(rig, StringView("clothing[1].sharedConfig.iterationCount"),
                               initialMax + 5)
              .written == 1);
    for (usize index = 0; index < 2; ++index) {
        CHECK(ClothSharedOf(rig, index).iterationCount == initialMax + 5);
        CHECK(ClothSharedOf(rig, index).maxIterationCount == initialMax + 5);
    }

    CHECK(ClothSharedEditField(rig, StringView("clothing[0].sharedConfig.maxIterationCount"), 3)
              .written == 1);
    for (usize index = 0; index < 2; ++index) {
        CHECK(ClothSharedOf(rig, index).iterationCount == 3);
        CHECK(ClothSharedOf(rig, index).maxIterationCount == 3);
    }

    // 작은 iterationCount는 maxIterationCount를 줄이지 않는다.
    CHECK(ClothSharedEditField(rig, StringView("clothing[0].sharedConfig.iterationCount"), 2)
              .written == 1);
    CHECK(ClothSharedOf(rig, 1).iterationCount == 2);
    CHECK(ClothSharedOf(rig, 1).maxIterationCount == 3);
}

// 미리 어긋난 메시에서 취소된 편집(Interactive Cancel — clothing은 강한 참조를 담아 Interactive
// 편집을 시작할 수 없으므로 hook을 직접 부른다)은 퍼뜨리지 않는다. 쓰지 않은 편집도 어긋난 값을
// 그대로 둔다.
TEST(SkeletalMeshClothing_SharedConfigCancelAndNotWritten) {
    ClothMeshRig rig;
    REQUIRE(rig.Make(0x5ef, PackageKind::Editor, 3));
    const int32 diverged[] = {2, 3, 4};
    ClothSharedDiverge(rig, diverged);
    PropertyPathBuffer path;
    REQUIRE(ClothSharedPath(rig, StringView("clothing[1].sharedConfig.iterationCount"), path));
    EditChange change;
    change.object = rig.handle;
    change.path = path.View();
    change.memberField = change.path.steps[0].fieldId;
    change.kind = EditChangeKind::Interactive;
    change.write = EditWriteState::Written;
    change.cancelled = true;
    CHECK(asset_test::WithBorrow<SkeletalMesh>(
        *rig.env.source, rig.handle, [&](SkeletalMesh& mesh) noexcept {
            const bool before = mesh.BeforeEdit(change).IsOk();
            mesh.AfterEdit(change);
            return before;
        }));
    for (usize index = 0; index < 3; ++index) {
        CHECK(ClothSharedOf(rig, index).iterationCount == diverged[index]);
    }

    ClothSharedWrite refuse{rig};
    refuse.mutate = [](ClothSharedWrite&, SkeletalMesh&) noexcept { return false; };
    auto refused = ClothSharedEditOne(rig, StringView("clothing[1].sharedConfig.iterationCount"),
                                      EditChangeKind::Committed, refuse);
    REQUIRE(refused);
    CHECK(refused.Value().failed == 1);
    for (usize index = 0; index < 3; ++index) {
        CHECK(ClothSharedOf(rig, index).iterationCount == diverged[index]);
    }
}

// 기록 관찰자는 객체마다 최상위 필드 clothing 하나만 받는다(동반 필드 없음 — Transaction이 그
// 필드 하나로 모든 천을 되돌린다).
struct ClothSharedRecorder final : EditObserver {
    uint32 afterCount = 0;
    usize companions = 0;
    usize items = 0;
    Guid firstField{};

    void OnBeforeEdit(const EditBatch&) noexcept override {
    }

    void OnAfterEdit(const EditBatch& batch) noexcept override {
        ++afterCount;
        companions += batch.companions.Size();
        items += batch.items.Size();
        if (!batch.items.IsEmpty() && !batch.items[0].path.steps.IsEmpty()) {
            firstField = batch.items[0].path.steps[0].fieldId;
        }
    }

    void OnEditCancelled(const EditBatch&) noexcept override {
    }
};

TEST(SkeletalMeshClothing_SharedConfigRecordsClothingOnly) {
    ClothMeshRig rig;
    REQUIRE(rig.Make(0x5f0, PackageKind::Editor, 3));
    ObjectRegistry& registry = *rig.env.source;
    EditObservers observers(rig.env.allocator);
    ClothSharedRecorder recorder;
    REQUIRE(observers.Add(recorder));
    registry.SetEditObservers(&observers);
    const EditOutcome edited =
        ClothSharedEditField(rig, StringView("clothing[2].sharedConfig.subdivisionCount"), 2);
    registry.SetEditObservers(nullptr);
    CHECK(edited.written == 1);
    CHECK(recorder.afterCount == 1 && recorder.items == 1 && recorder.companions == 0);
    PropertyPathBuffer clothingPath;
    REQUIRE(ClothSharedPath(rig, StringView("clothing"), clothingPath));
    CHECK(recorder.firstField == clothingPath.View().steps[0].fieldId);
    CHECK(ClothSharedOf(rig, 0).subdivisionCount == 2);
}

// hook의 멤버 표가 ClothSharedConfig의 모든 칸이다(칸을 더하면 hook 표도 고친다 — 15.3절).
TEST(SkeletalMeshClothing_SharedConfigMembersCovered) {
    CHECK(GeneratedType<ClothSharedConfig>::Schema().fields.Size() == 5);
}

#endif

} // namespace skeletal_mesh_clothing_tests_file
