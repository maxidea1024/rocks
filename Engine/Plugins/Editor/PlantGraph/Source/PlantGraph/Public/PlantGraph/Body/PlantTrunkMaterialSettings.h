#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Meta/Annotations.h>
#include <PlantGraph/Body/PlantMaterialLayer.h>
#include <PlantGraph/Body/PlantMaterialMode.h>
#include <PlantGraph/Body/PlantMaterialSpread.h>

namespace rocks::plant {

// 줄기 메시의 머티리얼을 가지마다 정하는 설정이다(Docs/Design/Foliage 17.7절 — UE
// FPVMaterialSettings).
ROCKS_STRUCT()
struct ROCKS_PLANTGRAPH_API PlantTrunkMaterialSettings {
    ROCKS_GENERATED_BODY()

    // 머티리얼이 빈 항목 하나로 시작한다. 메모리가 모자라면 없다.
    explicit PlantTrunkMaterialSettings(Allocator& allocator) noexcept;

    bool HasDefaultLayer() const noexcept {
        return !layers.IsEmpty();
    }

    // other의 값을 모두 복사한다. 오류: 할당 실패.
    Result<void> TryCopyFrom(const PlantTrunkMaterialSettings& other) noexcept;

    // 리플렉션 검증 hook이다. 오류: 비유한 값이나 범위를 벗어난 값 InvalidArgument.
    static Result<void> Validate(const PlantTrunkMaterialSettings& settings) noexcept;

    ROCKS_PROPERTY(Edit, Category = "Materials", DisplayName = "Based On",
                   Help = "What decides the material of a branch.")
    PlantMaterialMode mode = PlantMaterialMode::Generation;
    ROCKS_PROPERTY(Edit, Category = "Materials",
                   Help = "Clamp uses the last material for all later generations. Fit spreads "
                          "the materials over all generations.")
    PlantMaterialSpread spread = PlantMaterialSpread::Clamp;
    ROCKS_PROPERTY(Edit, Category = "Materials", Min = 0, Max = 100, SliderMax = 10,
                   Help = "Skips this many materials from the start of the list.")
    int32 generationOffset = 0;
    ROCKS_PROPERTY(Edit, Category = "Materials",
                   Help = "Materials, starting with the trunk. Each becomes a slot of the mesh.")
    Array<PlantMaterialLayer> layers;
};

} // namespace rocks::plant
