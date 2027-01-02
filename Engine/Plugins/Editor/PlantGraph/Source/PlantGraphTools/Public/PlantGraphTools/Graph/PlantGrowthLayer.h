#pragma once

#include <Core/Result.h>
#include <PlantGraph/Growth/PlantGrowerSettings.h>
#include <PlantGraphTools/Graph/PlantPinType.h>

namespace rocks::plant {

// 설정 노드가 내는 값이다(Docs/Design/Foliage 16.7절). Grower가 자기 설정의 같은 묶음에 덮어쓴다.
// 만든 뒤 바뀌지 않아 여러 스레드가 함께 읽는다.
class PlantGrowthLayer {
public:
    virtual ~PlantGrowthLayer() noexcept = default;

    // 어느 묶음인지다. IsPlantGrowthSettingsPin이 참이다.
    virtual PlantPinType Type() const noexcept = 0;

    // settings의 묶음을 덮는다. 거는 곳이 있는 묶음은 "줄기와 같게"와 "가지와 같게"도 끈다. 오류:
    // 할당 실패.
    virtual Result<void> ApplyTo(PlantGrowerSettings& settings) const noexcept = 0;
};

} // namespace rocks::plant
