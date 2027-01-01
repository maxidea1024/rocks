#pragma once

#include <Core/Result.h>
#include <PlantGraph/Distribution/PlantDistributionSettings.h>
#include <PlantGraphTools/Graph/PlantPinType.h>

namespace rocks::plant {

// 분포 설정 노드가 내는 값이다(Docs/Design/Foliage 17.12절). 가지에 놓는 노드가 자기 설정의 같은
// 묶음에 덮어쓴다. 만든 뒤 바뀌지 않아 여러 스레드가 함께 읽는다.
class PlantDistributionLayer {
public:
    virtual ~PlantDistributionLayer() noexcept = default;

    // 어느 묶음인지다. IsPlantDistributionPin이 참이다.
    virtual PlantPinType Type() const noexcept = 0;

    // settings의 묶음을 덮는다. 오류: 할당 실패.
    virtual Result<void> ApplyTo(PlantDistributionSettings& settings) const noexcept = 0;
};

} // namespace rocks::plant
