#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <NodeGraph/GraphDocument.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectRegistry.h>
#include <PlantGraph/Parameters/PlantGraphParameter.h>
#include <PlantGraph/Parameters/PlantParameterOverride.h>
#include <PlantGraphTools/Graph/PlantGraphNodeRegistry.h>
#include <PlantGraphTools/Graph/PlantGraphProblem.h>

namespace rocks::plant {

// document의 사본에 parameters의 값을 넣어 out에 둔다. 계약은 PlantResolvedDocument::Build와 같고,
// 실패하면 out은 그대로다. 에셋을 열지 않으므로 그래프를 빌린 동안 불러도 된다.
Result<void> ApplyPlantParameters(const PlantGraphNodeRegistry& nodes, ObjectRegistry& objects,
                                  const ObjectAccessContext& access,
                                  const nodegraph::GraphDocument& document,
                                  Span<const PlantGraphParameter> parameters,
                                  Span<const PlantParameterOverride> overrides,
                                  Array<PlantGraphProblem>& problems,
                                  nodegraph::GraphDocument& out) noexcept;

} // namespace rocks::plant
