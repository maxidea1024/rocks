#pragma once

#include <Core/Result.h>

namespace rocks {

class Package;
class SkeletalMesh;
struct SkinnedMeshShared;

// 메시 per-poly 충돌 원천을 사본에 채운다(Docs/Design/PhysicsModule 9.9.1절 PH9e2a). 렌더 몫을
// 읽은 뒤에 부른다(렌더 몫 손상은 그쪽이 Warning을 남기고 lods를 비운다). 메시 칸이 거짓이면 읽지
// 않는다. 읽지 못하면 perPolyDeferral에 이유를 남긴다: 렌더 LOD 없음, stream 없음, 스트리밍 bulk,
// 렌더 데이터 손상(LOD 0 bulk 값 손상은 여기서 Warning). Release에서도 읽는다.
//
// 오류: 할당 실패만(그 밖은 미룸이다).
Result<void> ReadSkinnedPerPolySource(const SkeletalMesh& mesh, const Package* package,
                                      SkinnedMeshShared& out) noexcept;

} // namespace rocks
