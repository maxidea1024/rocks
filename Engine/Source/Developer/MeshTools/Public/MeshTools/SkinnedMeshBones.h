#pragma once

#include <Animation/BoneHierarchy.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Transform.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <MeshTools/SkinnedMeshBuilder.h>

// LOD에서 본을 빼는 단계다(Docs/Design/MeshAnimationAssets 6.8.2절, UE FMeshBoneReduction).
namespace rocks {

// 본 빼기의 결과 bit가 바뀌면 올린다(쿠킹 키가 쓴다).
inline constexpr uint32 SkinnedMeshBonesVersion = 2;

// RemoveSkinnedMeshBones의 입력이다. span이 가리키는 것은 함수가 끝날 때까지 살아 있어야 한다.
struct SkinnedMeshBoneRemoval {
    // 뺄 본이다. 자식도 함께 빠진다. 루트와 메시에 없는 이름은 건너뛴다.
    Span<const Name> bonesToRemove{};
    // 정점 영향이 아닌 곳에서 행렬을 읽는 본(메시 본 번호)이다. 이 본과 그 조상은 필요 본에
    // 남긴다. 그 LOD에 묶인 천이 쓴다.
    Span<const uint16> requiredByOthers{};
    // 뺀 본이 취할 pose다(본마다 부모 기준 local). 비어 있으면 기준 pose다. 비어 있지 않으면 메시
    // 본 수와 같아야 한다. 남는 본의 값은 보지 않는다.
    Span<const Transform> bakePose{};
    // 임시 배열의 할당기다. null이면 mesh의 할당기다.
    Allocator* scratch = nullptr;
};

// mesh에서 removal.bonesToRemove와 그 자식 본을 모두 뺀다. 이 LOD를 그릴 때 그 본을 계산하지 않아도
// 된다.
//
// - 뺀 본의 영향은 남은 가장 가까운 조상으로 옮긴다. 같은 본이 되면 가중치를 더한다. 가중치
// 프로필도
//   같다. bone map과 정점당 칸 수를 다시 정한다.
// - 필요 본(requiredBones)에서 뺀 본을 지운다(requiredByOthers의 본과 그 조상은 남긴다).
// - bakePose가 있으면 뺀 본에 붙은 정점을 그 pose의 자리로 옮긴다(위치·법선·tangent·쌍법선 부호 —
//   기본 가중치로 섞는다). 주먹 쥔 손처럼, 본을 계산하지 않는 먼 LOD의 모양을 정할 때 쓴다. 옮긴
//   정점이 있으면 bounds를 다시 구한다(빌드 입력의 bounds 확장은 넣지 않는다). bakePose가 없거나
//   기준 pose와 같으면 정점은 그대로다.
// - index·섹션·morph·inverse-bind는 바뀌지 않는다.
//
// 인자: bones는 mesh를 만든 메시 본 계층이다.
// 스레드: 서로 다른 mesh로 여러 스레드가 함께 불러도 된다. 같은 입력이면 결과가 bit까지 같다.
// 오류: mesh의 배열이 서로 맞지 않음, bones에 없는 본 번호, 본 수와 다르거나 유한하지 않은
// bakePose, 구운 위치가 유한하지 않음은 InvalidArgument다. 할당 실패는 그 오류다. 실패하면 mesh는
// 그대로다.
//
// 사용 예:
//   // 먼 LOD에서는 손가락 본을 계산하지 않는다.
//   SkinnedMeshBoneRemoval removal;
//   removal.bonesToRemove = lod.bonesToRemove.View();
//   if (auto removed = RemoveSkinnedMeshBones(meshBones, removal, lod2); !removed) {
//       return removed;
//   }
ROCKS_MESHTOOLS_API Result<void> RemoveSkinnedMeshBones(const BoneHierarchy& bones,
                                                        const SkinnedMeshBoneRemoval& removal,
                                                        SkinnedMeshBuildResult& mesh) noexcept;

// RemoveSkinnedMeshBones가 뺄 본의 정점을 removal.bakePose의 자리로 옮기기만 한다. 본·영향·필요
// 본은 그대로 둔다. LOD를 줄여 만들 때, 줄이는 단계가 구운 모양을 보고 정점을 고르도록 줄이기 전에
// 쓴다(UE와 같은 차례다). 그 뒤 본을 뺄 때는 bakePose를 비운다. 채우면 두 번 옮긴다.
//
// 인자·스레드·오류는 RemoveSkinnedMeshBones와 같다. bakePose가 비었거나 뺄 본이 없으면 아무것도
// 하지 않는다.
//
// 사용 예:
//   removal.bakePose = poses.PoseOf(lod);
//   if (auto baked = BakeSkinnedMeshBones(meshBones, removal, base); !baked) { return baked; }
//   if (auto reduced = ReduceSkinnedMeshLod(input, lod1); !reduced) { ... } // input.base = &base
//   removal.bakePose = {};
//   auto removed = RemoveSkinnedMeshBones(meshBones, removal, lod1);
ROCKS_MESHTOOLS_API Result<void> BakeSkinnedMeshBones(const BoneHierarchy& bones,
                                                      const SkinnedMeshBoneRemoval& removal,
                                                      SkinnedMeshBuildResult& mesh) noexcept;

} // namespace rocks
