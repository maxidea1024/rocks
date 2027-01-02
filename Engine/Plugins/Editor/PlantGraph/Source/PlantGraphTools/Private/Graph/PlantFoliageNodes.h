#pragma once

#include "PlantNodeWorks.h"

#include <PlantGraph/Nodes/PlantFoliageDistributorSettings.h>
#include <PlantGraphTools/Distribution/PlantPalette.h>

// Foliage Palette, Foliage Distributor와 분포 설정 노드의 계산이다(Docs/Design/Foliage 17.11절).
// 노드 종류 표(PlantNodeType.cpp)가 읽는다.
namespace rocks::plant {

class PlantPaletteWork final : public PlantNodeWork {
public:
    explicit PlantPaletteWork(Allocator& allocator) noexcept : palette_(allocator) {
    }

    // 오류: 설정을 읽는 오류, 메시를 얻는 오류(source.problem에 까닭을 적는다).
    Result<void> Load(const PlantSettingsSource& source) noexcept;

    Result<PlantValue> Run(PlantNodeCall& call) const noexcept override;

    ContentHash OutsideHash() const noexcept override {
        return outsideHash_;
    }

private:
    PlantPalette palette_;
    ContentHash outsideHash_;
};

// Foliage Distributor의 입력 핀 차례다. 그 뒤는 설정 묶음이다.
inline constexpr uint32 FoliageDistributorMeshPin = 0;
inline constexpr uint32 FoliageDistributorPalettePin = 1;

Result<PlantValue> RunFoliageDistributor(const PlantFoliageDistributorSettings& settings,
                                         PlantNodeCall& call) noexcept;

// 설정 노드의 값을 분포 설정에 덮는다(PlantDistributionLayer::ApplyTo).
Result<void> ApplyPlantLayer(const PlantParametricSettings& from,
                             PlantDistributionSettings& to) noexcept;
Result<void> ApplyPlantLayer(const PlantHormoneSettings& from,
                             PlantDistributionSettings& to) noexcept;
Result<void> ApplyPlantLayer(const PlantOrientationSettings& from,
                             PlantDistributionSettings& to) noexcept;
Result<void> ApplyPlantLayer(const PlantConditionSettings& from,
                             PlantDistributionSettings& to) noexcept;

} // namespace rocks::plant
