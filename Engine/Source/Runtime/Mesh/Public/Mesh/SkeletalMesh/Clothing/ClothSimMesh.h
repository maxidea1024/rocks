#pragma once

#include <Base/Compiler.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Color.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Mesh/SkeletalMesh/Clothing/ClothTargetWeights.h>
#include <Mesh/SkeletalMesh/Clothing/ClothTethers.h>
#include <Mesh/SkeletalMesh/Clothing/ClothVertexBones.h>
#include <Meta/Annotations.h>

// 천 LOD 하나의 시뮬레이션 메시다(Docs/Design/ClothSimulation 2.3절·7.2절, UE
// FClothPhysicalMeshData — CRC/Public/ClothPhysicalMeshData.h). 입자 = 정점이다.
namespace rocks {

// 시뮬레이션 메시 정점 수 상한이다(매핑 번호가 uint16 — UE
// FMeshToMeshVertData::SourceMeshVertIndices, E/Public/SkeletalMeshTypes.h:108). 넘는 원천은 쿠킹
// 오류다.
ROCKS_CONSTANT inline constexpr uint32 ClothMaxSimVertices = 65536;

// 위치는 메시 공간 기준 pose(cm)다. 역질량은 두지 않는다 — solver가 질량 방식으로 실행 때 계산한다
// (UE Chaos NeedsInverseMasses() false, CXD4). tether·자기 충돌 정점·고정 정점 수는 쿠킹이 계산한다
// (CX2). 검증 규칙은 ValidateClothingData(SkeletalMeshClothingValidation.h)다.
//
// 스레드: 값 타입이다(동기화 없음).
ROCKS_STRUCT()
struct ClothSimMesh {
    ROCKS_GENERATED_BODY()

    explicit ClothSimMesh(Allocator& allocator) noexcept
        : positions(allocator), normals(allocator), indices(allocator),
#if ROCKS_WITH_EDITOR_DATA
          colors(allocator),
#endif
          weightMaps(allocator), boneData(allocator), selfCollisionVertices(allocator),
          euclideanTethers(allocator), geodesicTethers(allocator) {
    }

    ROCKS_PROPERTY() Array<Vec3> positions;
    ROCKS_PROPERTY() Array<Vec3> normals;
    // 삼각형 목록이다(셋씩).
    ROCKS_PROPERTY() Array<uint32> indices;
#if ROCKS_WITH_EDITOR_DATA
    // 정점마다 원본 렌더 정점의 색(8비트 sRGB)이다(UE VertexColors). 비어 있거나 정점 수와 같다.
    // 마스크 만들기(CopyClothMaskFromVertexColor)만 쓴다.
    ROCKS_PROPERTY(EditorOnly) Array<Color> colors;
#endif
    // 대상 오름차순이다.
    ROCKS_PROPERTY() Array<ClothTargetWeights> weightMaps;
    ROCKS_PROPERTY() Array<ClothVertexBones> boneData;
    // 자기 충돌 구가 쓰는 정점 부분 집합이다(오름차순 — UE SelfCollisionVertexSet).
    ROCKS_PROPERTY() Array<int32> selfCollisionVertices;
    // 설정 useGeodesicDistance가 고른 쪽만 쿠킹이 채운다(다른 쪽은 빈다).
    ROCKS_PROPERTY() ClothTethers euclideanTethers;
    ROCKS_PROPERTY() ClothTethers geodesicTethers;
    // 원천 렌더 섹션의 정점당 영향 상한이다(UE MaxBoneWeights = 섹션 MaxBoneInfluences —
    // ClothingAssetFactory.cpp:469).
    ROCKS_PROPERTY() int32 maxBoneWeights = 0;
    // 최대 거리 map 값이 고정 문턱(1e-8 — MeshTools ClothFixedVertexThreshold, UE SMALL_NUMBER)보다
    // 작은 정점 수다. UE NumFixedVerts는 Chaos 경로에서 다시
    // 계산되지 않아 낡을 수 있으므로 Rocks 쿠킹이 늘 다시 센다.
    ROCKS_PROPERTY() int32 fixedVertexCount = 0;
};

} // namespace rocks
