#pragma once

#include "PlantNodeWorks.h"

#include <PlantGraph/Nodes/PlantMeshBuilderSettings.h>
#include <PlantGraphTools/Graph/PlantBodyAssets.h>

// Mesh Builder와 그 설정 노드의 계산이다(Docs/Design/Foliage 17장). 노드 종류
// 표(PlantNodeType.cpp)가 읽는다.
namespace rocks::plant {

// Displacement 핀의 차례다.
inline constexpr uint32 MeshBuilderDisplacementPin = 6;

// 뼈대에 줄기 메시를 입힌다. 첫 입력이 뼈대이고 나머지는 설정 묶음이다.
class PlantMeshBuilderWork final : public PlantNodeWork {
public:
    explicit PlantMeshBuilderWork(Allocator& allocator) noexcept : settings_(allocator) {
    }

    // Displacement 핀에 이은 것이 있으면 노드에 적은 그림은 읽지 않는다.
    Result<void> Load(const PlantSettingsSource& source) noexcept;
    Result<PlantValue> Run(PlantNodeCall& call) const noexcept override;

    ContentHash OutsideHash() const noexcept override {
        return assets_.heights ? assets_.heights->Hash() : ContentHash{};
    }

private:
    PlantMeshBuilderSettings settings_;
    PlantBodyAssets assets_;
};

// 설정 노드의 값을 Mesh Builder의 설정에 덮는다(PlantBodyLayer::ApplyTo).
Result<void> ApplyPlantLayer(const PlantMeshDetailSettings& from,
                             PlantMeshBuilderSettings& to) noexcept;
Result<void> ApplyPlantLayer(const PlantBranchRadiusSettings& from,
                             PlantMeshBuilderSettings& to) noexcept;
Result<void> ApplyPlantLayer(const PlantShapingSettings& from,
                             PlantMeshBuilderSettings& to) noexcept;
Result<void> ApplyPlantLayer(const PlantProfileDetailSettings& from,
                             PlantMeshBuilderSettings& to) noexcept;

} // namespace rocks::plant
