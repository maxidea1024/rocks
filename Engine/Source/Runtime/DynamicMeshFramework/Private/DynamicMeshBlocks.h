#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <DynamicMesh/DynamicMesh.h>
#include <DynamicMeshFramework/DynamicMeshBlock.h>

namespace rocks::detail {

// 저장할 수 있는 메시 하나의 byte다. 에셋의 필드 값 한도(그래프 기본 maxValueBytes — 64 MiB)에서
// 다른 값의 자리를 남긴다. 레벨의 한도(MaxLevelValueBytes)는 더 크다.
inline constexpr usize MaxLevelMeshBytes = usize{60} * 1024 * 1024;

// mesh를 byte로 써서 조각으로 나눈다. blocks의 앞 내용은 버린다. 빈 메시라도 켠 층을 담는다. 오류:
// WriteDynamicMesh와 같다. 실패하면 blocks는 그대로다.
ROCKS_DYNAMICMESHFRAMEWORK_API Result<void>
WriteMeshBlocks(const DynamicMesh& mesh, Array<DynamicMeshBlock>& blocks) noexcept;

// 조각을 이어 메시로 읽는다. 조각이 없으면 층도 없는 빈 메시다. 오류: ReadDynamicMesh와 같다.
// 실패하면 mesh는 그대로다.
ROCKS_DYNAMICMESHFRAMEWORK_API Result<void> ReadMeshBlocks(Span<const DynamicMeshBlock> blocks,
                                                           DynamicMesh& mesh) noexcept;

} // namespace rocks::detail
