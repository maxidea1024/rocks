#pragma once

#include <Core/Containers/Span.h>
#include <Core/Hash/ContentHash.h>
#include <PlantGraph/Parameters/PlantGraphParameter.h>

// 밖으로 낸 값의 목록이 바뀌었는지 보는 지문이다(Docs/Design/Foliage 21.9절).
namespace rocks::plant {

// 보이는 줄을 정하는 것이다.
ContentHash HashPlantParameterRows(Span<const PlantGraphParameter> parameters) noexcept;

// 계산에 드는 나머지 값이다.
ContentHash HashPlantParameterNumbers(Span<const PlantGraphParameter> parameters) noexcept;

} // namespace rocks::plant
