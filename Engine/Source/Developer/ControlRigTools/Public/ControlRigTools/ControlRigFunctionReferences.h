#pragma once

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Core/Text/NamePool.h>
#include <NodeGraph/GraphDocument.h>

namespace rocks {

// document의 노드들이 함수를 가져오는 다른 rig 에셋의 id를 out에 넣는다. out은 먼저 비운다. id의
// 차례이고 겹치지 않는다. self는 문서가 든 rig이고 넣지 않는다.
//
// 이벤트에서 닿지 않는 노드의 것도 넣는다. 속성을 읽을 수 없는 노드는 건너뛴다. 그 노드는 컴파일이
// 진단한다. 오류: 할당 실패.
//
// 사용 예(함수까지 모두 열기):
//   Array<Guid> rigs(allocator);
//   auto collected = CollectControlRigFunctionRigs(rig.document, rig.Id().value, names, rigs);
ROCKS_CONTROLRIGTOOLS_API Result<void>
CollectControlRigFunctionRigs(const nodegraph::GraphDocument& document, Guid self, NamePool& names,
                              Array<Guid>& out) noexcept;

} // namespace rocks
