#pragma once

#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Mesh/SkeletalMesh/SkeletalMeshReductionSettings.h>
#include <MeshTools/SkinnedMeshBuilder.h>

// 스킨 메시 LOD 축소다(Docs/Design/MeshAnimationAssets 6.8.1절, UE FQuadricSkeletalMeshReduction).
namespace rocks {

// 축소의 결과 bit가 바뀌면 올린다(쿠킹 키가 쓴다).
inline constexpr uint32 SkinnedMeshReductionVersion = 4;

// 줄이지 않는 하한이다(UE — SkeletalMeshReductionPlugin.cpp SimplifyMesh).
inline constexpr uint32 SkinnedMeshReductionMinTriangles = 4;
inline constexpr uint32 SkinnedMeshReductionMinVertices = 6;

// ReduceSkinnedMeshLod의 입력이다. 포인터·span이 가리키는 것은 함수가 끝날 때까지 살아 있어야 한다.
struct SkinnedMeshReductionInput {
    // 줄일 빌드 결과다(필수).
    const SkinnedMeshBuildResult* base = nullptr;
    SkeletalMeshReductionSettings settings;
    // 가장 큰 영향이 이 본(메시 본 번호)이거나 이 섹션에 든 정점을 늦게 없앤다. 나머지의 오차가
    // priorityWeight(cm)에 이를 때까지 그 정점들을 그대로 둔다. 둘 다에 드는 정점은 그 두 배까지다.
    // priorityWeight가 0 이하면 효과가 없다. base에 없는 번호는 건너뛴다.
    Span<const uint16> priorityBones{};
    Span<const uint32> prioritySections{};
    float priorityWeight = 1.0f;
    // 섹션마다 하나다. 0이 아니면 그 섹션의 삼각형을 먼저 뺀다. 비어 있으면 모두 쓴다.
    Span<const uint8> droppedSections{};
    // 임시 배열의 할당기다. null이면 out의 할당기다.
    Allocator* scratch = nullptr;
};

// 빌드 결과 base를 settings만큼 줄인 LOD를 out에 만든다.
//
// - 목표는 terminationCriterion이 고른다. 기준이 둘인 값(TrianglesOrVertices 따위)은 먼저 닿는
//   쪽에서 멈춘다(정적 메시의 Any는 둘 다 맞출 때까지 줄인다).
// - 위치·법선·tangent·색·UV·본 영향의 오차를 함께 재서 가장 덜 달라지는 모서리부터 없앤다. 머티리얼
//   경계는 늘 지킨다.
// - 남은 정점의 영향·가중치 프로필·morph 값은 그 정점이 온 base 정점의 것이다. 새로 섞지 않는다.
//   영향은 maxBonesPerVertex(1–8로 자른다)까지 남긴다. remapMorphTargets가 거짓이면 morph target이
//   없다.
// - 섹션은 base와 수·차례·머티리얼이 같다. 삼각형이 모두 없어진 섹션은 삼각형 0으로 남는다.
// - 필요 본과 inverse-bind는 base의 것이다. 본을 빼려면 이어서 RemoveSkinnedMeshBones를 부른다.
// - out.mesh.maxDeviation에 base와 달라진 정도(cm)를 쓴다.
// - 목표가 지금 수 이상이거나 줄인 결과가 삼각형 0이면 모양은 base의 사본이고 maxDeviation은 0이다.
//   이때도 droppedSections·maxBonesPerVertex·remapMorphTargets는 적용한다.
//
// bounds는 남은 위치로 다시 구한다. 빌드 입력의 bounds 확장은 넣지 않는다. 경고는 비운다.
//
// 인자: out은 base와 다른 객체다. 성공하면 통째로 바뀐다.
// 스레드: 서로 다른 out으로 여러 스레드가 함께 불러도 된다. 같은 입력이면 결과가 bit까지 같다.
// 오류: base가 null이거나 배열 크기·index·가중치 합이 맞지 않음, 유한하지 않은 값,
// droppedSections의 크기가 섹션 수와 다르면 InvalidArgument다. 할당 실패는 그 오류다. 실패하면
// out은 그대로다.
//
// 사용 예:
//   SkinnedMeshReductionInput input;
//   input.base = &lod0;
//   input.settings.percentTriangles = 0.5f;
//   SkinnedMeshBuildResult lod1(allocator);
//   if (auto reduced = ReduceSkinnedMeshLod(input, lod1); !reduced) { return reduced; }
ROCKS_MESHTOOLS_API Result<void> ReduceSkinnedMeshLod(const SkinnedMeshReductionInput& input,
                                                      SkinnedMeshBuildResult& out) noexcept;

} // namespace rocks
