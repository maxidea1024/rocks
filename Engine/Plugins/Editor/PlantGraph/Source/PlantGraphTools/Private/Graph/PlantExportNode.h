#pragma once

#include <Core/Result.h>
#include <PlantGraph/Nodes/PlantExportSettings.h>
#include <PlantGraphTools/Graph/PlantNodeWork.h>
#include <PlantGraphTools/Graph/PlantValue.h>

// Export 노드의 계산이다(Docs/Design/Foliage 19.2절).
namespace rocks::plant {

// 입력을 그대로 낸다. 에셋은 계산이 끝난 뒤에 쓴다.
Result<PlantValue> RunExport(const PlantExportSettings& settings, PlantNodeCall& call) noexcept;

} // namespace rocks::plant
