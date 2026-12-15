#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Mesh/SkeletalMesh/Clothing/ClothRenderMapping.h>
#include <MeshTools/Clothing/ClothMappingInput.h>

// 천 메시 대 메시 매핑이다(Docs/Design/ClothSimulation 8.6절 — UE
// ClothingMeshUtils::GenerateMeshToMeshVertData). 렌더 섹션 매핑과 LOD 전환 자료가 같은 함수다.
namespace rocks {

// 영향 다섯 매핑의 정점당 칸 수다(UE NUM_INFLUENCES_PER_VERTEX).
inline constexpr uint32 ClothMappingMultipleInfluences = 5;

// UE가 BVH 후보를 쓰기 시작하는 삼각형 수다(MinNumTrianglesForBVHCreation — 넘을 때).
inline constexpr uint32 ClothBvhTriangleThreshold = 100;

// 영향 다섯의 0 가중 고치기 문턱이다(UE KINDA_SMALL_NUMBER).
inline constexpr float ClothZeroWeightThreshold = 1.0e-4f;

// 매핑 결과 표시다.
struct ClothMappingOutcome {
    // 영향 하나에서 퇴화 원천 삼각형을 만나 0 칸을 남겼다(처리기가 Warning ClothMappingDegenerate를
    // 낸다 — 그 정점은 sim 정점 0에 붙는다).
    bool degenerate = false;
};

// input의 형식을 본다(GenerateClothMeshToMeshMappings가 먼저 부르는 검사와 같다 — 처리기는 입력
// 위반과 퇴화 원천 삼각형을 다른 진단으로 내려고 따로 부른다, ClothSimulation 8.9절 3). 원천
// index가 비었거나 대상 위치가 비면 매핑이 빈 결과라 보지 않고 성공이다.
//
// 사용 예(입력 위반과 계산 실패를 다른 진단으로):
//   if (!ValidateClothMappingInput(input)) { /* 원본 위반 */ }
//   auto mapped = GenerateClothMeshToMeshMappings(input, scratch, out);  // 실패는 퇴화·할당
//
// 오류: 대상 법선 길이 ≠ 위치 수, tangent가 비지 않았는데 길이 ≠ 위치 수, maxDistances가 비지
// 않았는데 길이 ≠ 원천 정점 수, 원천 정점 > ClothMappingMaxSourceVertices, index가 범위 밖·3의
// 배수가 아님, 위치·법선·tangent에 유한하지 않은 성분 — 모두 InvalidArgument.
ROCKS_MESHTOOLS_API Result<void> ValidateClothMappingInput(const ClothMappingInput& input) noexcept;

// input으로 매핑을 out에 쓴다(대상 정점마다 영향 하나면 1개, 다섯이면 5개 — 대상 순서). 원천
// index가 비었거나 대상 위치가 비면 빈 결과다. 식·정밀도·순서는 UE 그대로다(8.6절). scratch는 평균
// 법선·후보 목록에 쓴다.
//
// 사용 예(LOD 전환 위 자료):
//   ClothMappingInput input;
//   input.targetPositions = lod.simMesh.positions.View();
//   input.targetNormals = lod.simMesh.normals.View();
//   input.targetIndices = lod.simMesh.indices.View();
//   input.sourcePositions = previous.simMesh.positions.View();
//   input.sourceIndices = previous.simMesh.indices.View();
//   auto mapped = GenerateClothMeshToMeshMappings(input, scratch, lod.transitionUpSkinData);
//
// 오류: ValidateClothMappingInput 위반 InvalidArgument,
// 영향 다섯에서 퇴화 원천 삼각형을 만나면 InvalidArgument(UE는 매핑을 비운다 — CXD15, 처리기가
// InvalidSetting으로 알린다), 할당 실패. 실패하면 out은 부분적으로 채워질 수 있다.
ROCKS_MESHTOOLS_API Result<ClothMappingOutcome>
GenerateClothMeshToMeshMappings(const ClothMappingInput& input, Allocator& scratch,
                                Array<ClothRenderMapping>& out) noexcept;

} // namespace rocks
