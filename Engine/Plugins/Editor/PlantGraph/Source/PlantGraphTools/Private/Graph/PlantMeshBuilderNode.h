#pragma once

#include "PlantNodeWorks.h"

#include <PlantGraph/Nodes/PlantMeshBuilderSettings.h>

// Mesh Builder와 그 설정 노드의 계산이다(Docs/Design/Foliage 17장). 노드 종류
// 표(PlantNodeType.cpp)가 읽는다.
namespace rocks::plant {

// 뼈대에 줄기 메시를 입힌다. 첫 입력이 뼈대이고 나머지는 설정 묶음이다.
Result<PlantValue> RunMeshBuilder(const PlantMeshBuilderSettings& settings,
                                  PlantNodeCall& call) noexcept;

// 설정 노드의 값을 Mesh Builder의 설정에 덮는다(PlantBodyLayer::ApplyTo).
Result<void> ApplyPlantLayer(const PlantMeshDetailSettings& from,
                             PlantMeshBuilderSettings& to) noexcept;
Result<void> ApplyPlantLayer(const PlantBranchRadiusSettings& from,
                             PlantMeshBuilderSettings& to) noexcept;
Result<void> ApplyPlantLayer(const PlantShapingSettings& from,
                             PlantMeshBuilderSettings& to) noexcept;

} // namespace rocks::plant
