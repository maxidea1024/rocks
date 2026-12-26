#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <DynamicMesh/DynamicMesh.h>
#include <DynamicMeshFramework/DynamicMeshBlock.h>

namespace rocks::detail {

// mesh를 byte로 써서 조각으로 나눈다. blocks의 앞 내용은 버린다. 빈 메시라도 켠 층을 담는다. 오류:
// WriteDynamicMesh와 같다. 실패하면 blocks는 그대로다.
Result<void> WriteMeshBlocks(const DynamicMesh& mesh, Array<DynamicMeshBlock>& blocks) noexcept;

// 조각을 이어 메시로 읽는다. 조각이 없으면 층도 없는 빈 메시다. 오류: ReadDynamicMesh와 같다.
// 실패하면 mesh는 그대로다.
Result<void> ReadMeshBlocks(Span<const DynamicMeshBlock> blocks, DynamicMesh& mesh) noexcept;

} // namespace rocks::detail
