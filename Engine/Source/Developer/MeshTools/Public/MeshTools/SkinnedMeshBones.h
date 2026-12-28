#pragma once

#include <Animation/BoneHierarchy.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <MeshTools/SkinnedMeshBuilder.h>

// LOD에서 본을 빼는 단계다(Docs/Design/MeshAnimationAssets 6.8.2절, UE FMeshBoneReduction).
namespace rocks {

// 본 빼기의 결과 bit가 바뀌면 올린다(쿠킹 키가 쓴다).
inline constexpr uint32 SkinnedMeshBonesVersion = 1;

// mesh에서 bonesToRemove와 그 자식 본을 모두 뺀다. 이 LOD를 그릴 때 그 본을 계산하지 않아도 된다.
//
// - 루트 본은 빼지 않는다(그 이름은 건너뛴다). bones에 없는 이름도 건너뛴다.
// - 뺀 본의 영향은 남은 가장 가까운 조상으로 옮긴다. 같은 본이 되면 가중치를 더한다. 가중치
// 프로필도
//   같다. bone map과 정점당 칸 수를 다시 정한다.
// - 필요 본(requiredBones)에서 뺀 본을 지운다. 다만 requiredByOthers의 본과 그 조상은 남긴다. 그
//   LOD에 묶인 천처럼 정점 영향이 아닌 곳에서 본 행렬을 읽는 것이 있을 때 쓴다.
// - 정점·index·섹션·morph·inverse-bind는 바뀌지 않는다.
//
// 인자: bones는 mesh를 만든 메시 본 계층이다. requiredByOthers는 메시 본 번호다. scratch는 임시
// 배열의 할당기다. null이면 mesh의 할당기다.
// 스레드: 서로 다른 mesh로 여러 스레드가 함께 불러도 된다. 같은 입력이면 결과가 bit까지 같다.
// 오류: mesh의 배열이 서로 맞지 않거나 bones에 없는 본 번호를 쓰면 InvalidArgument다. 할당 실패는
// 그 오류다. 실패하면 mesh는 그대로다.
//
// 사용 예:
//   // 먼 LOD에서는 손가락 본을 계산하지 않는다.
//   if (auto removed = RemoveSkinnedMeshBones(meshBones, lod.bonesToRemove.View(), {}, lod2);
//       !removed) { return removed; }
ROCKS_MESHTOOLS_API Result<void> RemoveSkinnedMeshBones(const BoneHierarchy& bones,
                                                        Span<const Name> bonesToRemove,
                                                        Span<const uint16> requiredByOthers,
                                                        SkinnedMeshBuildResult& mesh,
                                                        Allocator* scratch = nullptr) noexcept;

} // namespace rocks
