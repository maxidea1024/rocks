#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Object/AssetId.h>
#include <PlantGraph/Parameters/PlantGraphParameter.h>
#include <PlantGraph/Parameters/PlantParameterOverride.h>

namespace rocks::plant {

enum class PlantInstanceIssue : uint8 {
    None,
    // 적은 뒤에 그래프에서 형식이 바뀌었다. 그래프의 기본값을 쓴다.
    TypeChanged,
    // 그래프의 범위 밖이다. 범위의 끝을 쓴다.
    OutOfRange
};

// 인스턴스에서 parameter가 지금 갖는 값이다. 계산이 쓰는 것(PlantResolvedDocument)과 같다.
struct PlantInstanceValue {
    double number = 0.0;
    AssetId object{};
    // 인스턴스가 적은 것이 있는지다.
    bool isSet = false;
    PlantInstanceIssue issue = PlantInstanceIssue::None;
};

PlantInstanceValue ReadPlantInstanceValue(const PlantGraphParameter& parameter,
                                          Span<const PlantParameterOverride> overrides) noexcept;

// 값이 숫자 범위를 갖는 형식인지다.
constexpr bool HasPlantRange(PlantParameterType type) noexcept {
    return type == PlantParameterType::Number || type == PlantParameterType::Integer;
}

} // namespace rocks::plant
