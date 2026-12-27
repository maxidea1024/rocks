#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>

// LOD마다 뺄 본 목록(SkeletalMeshSourceLod::bonesToRemove)을 고치는 함수다(Docs/Design/MeshEditor
// 19.8절). 메시 편집기의 LOD Bone Reduction 메뉴가 쓴다. 실제로 빼는 것은 쿠킹이다
// (RemoveSkinnedMeshBones).
namespace rocks {

class MeshSource;
class SkeletalMesh;

// 원본 mesh의 정점이 가중치를 준 본을 used에 1로 적는다(기본 가중치와 프로필 모두). 이미 1인 것은
// 그대로라, 여러 원본에 이어서 부르면 합집합이 된다. used의 크기는 메시의 본 수다.
//
// 사용 예:
//   Array<uint8> used(allocator);
//   if (auto sized = used.TryResize(mesh.bones.bones.Size()); !sized) { return sized; }
//   if (auto marked = MarkWeightedBones(source, used); !marked) { return marked; }
//
// 오류: 본 번호가 used 밖이면 CorruptData(used의 일부를 고친 뒤일 수 있다).
ROCKS_MESHTOOLS_API Result<void> MarkWeightedBones(const MeshSource& mesh,
                                                   Array<uint8>& used) noexcept;

// 쓰이지 않는 본의 이름을 본 차례로 out에 더한다(UE BuildBonesToBeRemovedUsedBySkinWeights).
// used(MarkWeightedBones의 결과)에 적힌 본, 메시의 천이 쓰는 본, 그 본들의 모든 조상, 뿌리 본은
// 빠진다.
//
// 사용 예:
//   Array<Name> unused(allocator);
//   if (auto found = AppendUnusedBones(mesh, used.View(), unused); !found) { return found; }
//
// 오류: used의 크기가 본 수와 다르거나 부모가 자식보다 앞에 있지 않은 본이 있으면
// InvalidArgument, 할당 실패.
ROCKS_MESHTOOLS_API Result<void> AppendUnusedBones(const SkeletalMesh& mesh, Span<const uint8> used,
                                                   Array<Name>& out) noexcept;

// LOD lod의 뺄 본에 bones를 더한다. andBelow면 뒤 LOD 모두에도 더한다. 메시에 없는 이름, 뿌리 본,
// 이미 있는 이름은 건너뛴다. 바꾼 것이 있으면 참이다(EditFields 쓰기 함수 계약).
//
// 사용 예:
//   auto changed = AddBonesToRemove(mesh, picked.View(), 1, true); // LOD 1부터 모두
//
// 오류: 없는 LOD 번호면 InvalidArgument(아무것도 쓰지 않는다), 할당 실패 OutOfMemory(일부를 고친
// 뒤일 수 있다 — 부르는 쪽이 연 Transaction을 취소해 되돌린다).
ROCKS_MESHTOOLS_API Result<bool> AddBonesToRemove(SkeletalMesh& mesh, Span<const Name> bones,
                                                  uint32 lod, bool andBelow) noexcept;

} // namespace rocks
