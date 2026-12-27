#pragma once

#include <Core/Result.h>
#include <NodeGraph/GraphDocument.h>

namespace rocks {

class AnimationDocumentNodeRegistry;

// 옛 버전의 노드가 있으면 out에 새 버전으로 옮긴 사본을 만들어 그것을, 없으면 document를
// 돌려준다(Docs/Design/AnimationGraph 13.10절). 결과는 document와 out보다 오래 쓰지 않는다. 옮기지
// 못한 노드는 옛 버전 그대로 남는다.
Result<const nodegraph::GraphDocument*>
MigrateAnimationDocument(const nodegraph::GraphDocument& document,
                         const AnimationDocumentNodeRegistry& nodes,
                         nodegraph::GraphDocument& out) noexcept;

} // namespace rocks
