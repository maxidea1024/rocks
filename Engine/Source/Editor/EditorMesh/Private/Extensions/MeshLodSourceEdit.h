#pragma once

#include <Base/Types.h>
#include <Core/Result.h>

namespace rocks {

class MeshSource;

} // namespace rocks

namespace rocks::editor {

class EditDocument;
class EditorAssetSession;
class MeshEditTarget;

// 확장이 스킨 메시의 LOD 원본을 읽고 쓰는 길이다(Docs/Design/MeshModeling 3.3절). 소유 스레드
// 전용이다.

// 고칠 수 있는 문서이고 LOD lod에 원본이 있는가다. 메시를 읽지 못하면 거짓이다.
bool CanEditLodSource(const MeshEditTarget& target, uint32 lod) noexcept;

// 메시의 LOD 수다(원본이 없는 LOD도 센다). 메시를 읽지 못하면 0이다.
uint32 CountSourceLods(const MeshEditTarget& target) noexcept;

// LOD lod의 원본을 source에 읽는다. 오류: 없는 LOD이거나 원본이 없음 NotFound, 메시와 패키지
// 읽기의 오류.
Result<void> ReadLodSource(const MeshEditTarget& target, uint32 lod, MeshSource& source) noexcept;

// 열린 Transaction 안에서 LOD lod의 원본을 source로 바꾼다. 떨어진 천은 Warning으로 남긴다.
// 실패하면 에셋은 그대로이고 까닭은 Error로 남긴다. document는 target을 Set한 문서다.
//
// 사용 예:
//   auto token = history.BeginToken("Apply Mesh");
//   if (auto done = WriteLodSource(target, document, assets, lod, source); !done) { ... }
//   (void)token.Value().End();
//
// 오류: 읽기 전용 PermissionDenied, 에셋 문서가 아님 NotReady, 열린 Transaction이 없음 NotFound,
// 원본이 없는 LOD InvalidArgument, 그 밖은 StageMeshSource와 EditSkeletalMeshLodSource의 오류.
Result<void> WriteLodSource(MeshEditTarget& target, EditDocument& document,
                            EditorAssetSession& assets, uint32 lod,
                            const MeshSource& source) noexcept;

} // namespace rocks::editor
