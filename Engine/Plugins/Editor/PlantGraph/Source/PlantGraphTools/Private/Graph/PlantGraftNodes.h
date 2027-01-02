#pragma once

#include "PlantNodeWorks.h"

#include <PlantGraph/Nodes/PlantGraftDistributorSettings.h>
#include <PlantGraph/Nodes/PlantGraftPaletteSettings.h>

// Graft Palette와 Graft Distributor의 계산이다(Docs/Design/Foliage 17.17절). 노드 종류
// 표(PlantNodeType.cpp)가 읽는다.
namespace rocks::plant {

// 가리개가 아닌 항목의 핀이다(PlantNodeType::openInputs).
Result<uint32> OpenGraftPins(Allocator& allocator, Span<const uint8> record) noexcept;

Result<PlantValue> RunGraftPalette(const PlantGraftPaletteSettings& settings,
                                   PlantNodeCall& call) noexcept;

// Graft Distributor의 입력 핀 차례다. 그 뒤는 설정 묶음이다.
inline constexpr uint32 GraftDistributorSkeletonPin = 0;
inline constexpr uint32 GraftDistributorPalettePin = 1;

Result<PlantValue> RunGraftDistributor(const PlantGraftDistributorSettings& settings,
                                       PlantNodeCall& call) noexcept;

} // namespace rocks::plant
