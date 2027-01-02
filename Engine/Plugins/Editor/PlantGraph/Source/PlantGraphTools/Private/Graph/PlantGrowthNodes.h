#pragma once

#include "PlantNodeWorks.h"

#include <PlantGraph/Nodes/PlantAuxinNodeSettings.h>
#include <PlantGraph/Nodes/PlantBifurcationNodeSettings.h>
#include <PlantGraph/Nodes/PlantDirectionalNodeSettings.h>
#include <PlantGraph/Nodes/PlantGrowerNodeSettings.h>
#include <PlantGraph/Nodes/PlantPhototropismNodeSettings.h>
#include <PlantGraph/Nodes/PlantPhyllotaxyNodeSettings.h>
#include <PlantGraphTools/Graph/PlantGrowthLayer.h>

// Grower와 그 설정 노드의 계산이다(Docs/Design/Foliage 16.7, 16.8절). 노드 종류
// 표(PlantNodeType.cpp)가 읽는다.
namespace rocks::plant {

// Grower의 계산이다. 입력은 뼈대와 설정 묶음들이다. 빛을 가리는 메시는 계획을 만들 때 얻어 둔다.
class PlantGrowerWork final : public PlantNodeWork {
public:
    explicit PlantGrowerWork(Allocator& allocator) noexcept
        : settings_(allocator), obstacles_(allocator) {
    }

    // 오류: 설정을 읽는 오류, 메시를 얻는 오류(source.problem에 까닭을 적는다).
    Result<void> Load(const PlantSettingsSource& source) noexcept;

    Result<PlantValue> Run(PlantNodeCall& call) const noexcept override;

    ContentHash OutsideHash() const noexcept override {
        return outsideHash_;
    }

private:
    struct Obstacle {
        SharedPtr<const PlantSourceMesh> mesh;
        Transform3d placement;
    };

    PlantGrowerNodeSettings settings_;
    SharedPtr<const PlantSourceMesh> leafMesh_;
    Array<Obstacle> obstacles_;
    ContentHash outsideHash_;
};

// 설정 노드의 값을 Grower의 설정에 덮는다(PlantGrowthLayer::ApplyTo).
Result<void> ApplyPlantLayer(const PlantGrowthSettings& from, PlantGrowerSettings& to) noexcept;
Result<void> ApplyPlantLayer(const PlantPhyllotaxyNodeSettings& from,
                             PlantGrowerSettings& to) noexcept;
Result<void> ApplyPlantLayer(const PlantBifurcationNodeSettings& from,
                             PlantGrowerSettings& to) noexcept;
Result<void> ApplyPlantLayer(const PlantAuxinNodeSettings& from, PlantGrowerSettings& to) noexcept;
Result<void> ApplyPlantLayer(const PlantPhototropismNodeSettings& from,
                             PlantGrowerSettings& to) noexcept;
Result<void> ApplyPlantLayer(const PlantDirectionalNodeSettings& from,
                             PlantGrowerSettings& to) noexcept;
Result<void> ApplyPlantLayer(const PlantGrowthGravitySettings& from,
                             PlantGrowerSettings& to) noexcept;
Result<void> ApplyPlantLayer(const PlantFoliageSettings& from, PlantGrowerSettings& to) noexcept;
Result<void> ApplyPlantLayer(const PlantAgeSenescenceSettings& from,
                             PlantGrowerSettings& to) noexcept;
Result<void> ApplyPlantLayer(const PlantLightSenescenceSettings& from,
                             PlantGrowerSettings& to) noexcept;

} // namespace rocks::plant
