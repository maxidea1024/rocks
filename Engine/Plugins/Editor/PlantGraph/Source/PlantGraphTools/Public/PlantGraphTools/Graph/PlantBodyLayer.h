#pragma once

#include <Core/Result.h>
#include <PlantGraph/Nodes/PlantMeshBuilderSettings.h>
#include <PlantGraphTools/Graph/PlantBodyAssets.h>
#include <PlantGraphTools/Graph/PlantPinType.h>

namespace rocks::plant {

// Mesh Builder의 설정 노드가 내는 값이다(Docs/Design/Foliage 17.3절). Mesh Builder가 자기 설정의
// 같은 묶음에 덮어쓴다. 만든 뒤 바뀌지 않아 여러 스레드가 함께 읽는다.
class PlantBodyLayer {
public:
    virtual ~PlantBodyLayer() noexcept = default;

    // 어느 묶음인지다. IsPlantBodySettingsPin이 참이다.
    virtual PlantPinType Type() const noexcept = 0;

    // settings의 묶음을 덮고, 묶음이 가리키는 에셋이 있으면 assets도 바꾼다. 오류: 할당 실패.
    virtual Result<void> ApplyTo(PlantMeshBuilderSettings& settings,
                                 PlantBodyAssets& assets) const noexcept = 0;
};

} // namespace rocks::plant
