#pragma once

#include <Core/Result.h>
#include <NodeGraph/NodePropertyReader.h>

namespace rocks {

class AnimationReferenceSink;

} // namespace rocks

namespace rocks::animation_nodes {

// clip이나 blend 속성의 에셋을 알린다. 재생과 표본 노드가 함께 쓴다.
Result<void> CollectClipReference(nodegraph::NodePropertyReader& properties,
                                  AnimationReferenceSink& references) noexcept;
Result<void> CollectBlendReference(nodegraph::NodePropertyReader& properties,
                                   AnimationReferenceSink& references) noexcept;

} // namespace rocks::animation_nodes
