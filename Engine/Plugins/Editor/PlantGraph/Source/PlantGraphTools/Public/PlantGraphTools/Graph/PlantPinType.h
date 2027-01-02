#pragma once

#include <Base/Types.h>
#include <PlantGraph/Subgraph/PlantPinType.h>

namespace rocks::plant {

inline constexpr uint32 PlantPinTypeCount = 26;

// Grower에 거는 설정 묶음인지다.
constexpr bool IsPlantGrowthSettingsPin(PlantPinType type) noexcept {
    return type >= PlantPinType::Growth && type <= PlantPinType::LightSenescence;
}

// Mesh Builder에 거는 설정 묶음인지다.
constexpr bool IsPlantBodySettingsPin(PlantPinType type) noexcept {
    return (type >= PlantPinType::MeshDetails && type <= PlantPinType::SkeletonShaping) ||
           (type >= PlantPinType::PlantProfile && type <= PlantPinType::BarkSheet);
}

// 가지에 놓는 노드에 거는 설정 묶음인지다.
constexpr bool IsPlantDistributionPin(PlantPinType type) noexcept {
    return type >= PlantPinType::ParametricDistribution &&
           type <= PlantPinType::DistributionConditions;
}

// 식물이 아니라 설정이나 목록을 나르는지다. 그런 값은 보일 것이 없다.
constexpr bool IsPlantSettingsPin(PlantPinType type) noexcept {
    return type >= PlantPinType::Growth && type != PlantPinType::Mesh;
}

} // namespace rocks::plant
