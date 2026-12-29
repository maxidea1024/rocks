#pragma once

#include <Core/Result.h>
#include <MeshTools/SkinnedMeshBuilder.h>

namespace rocks::skin_copy {

// from의 모든 값을 out에 복사한다. out은 새로 만든 것이어야 한다(배열이 비어 있다). 오류: 할당
// 실패(out은 버린다).
Result<void> CopySkinnedMeshBuild(const SkinnedMeshBuildResult& from,
                                  SkinnedMeshBuildResult& out) noexcept;

} // namespace rocks::skin_copy
