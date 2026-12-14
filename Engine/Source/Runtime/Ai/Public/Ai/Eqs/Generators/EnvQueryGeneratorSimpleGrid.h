#pragma once

#include <Ai/DataProviders/AiDataProviderFloatValue.h>
#include <Ai/Eqs/Generators/EnvQueryGeneratorProjectedPoints.h>
#include <Base/Guid.h>
#include <Meta/Annotations.h>

namespace rocks {

// context 둘레의 2D 정사각 grid 점 생성기다(UE UEnvQueryGenerator_SimpleGrid —
// Docs/Design/AiRuntime 11.10절). 한 변의 점 수는 trunc(2 × gridSize ÷ spaceBetween) + 1이다.
//
// 사용 예:
//   grid.gridSize.defaultValue = 800.0f;
//   grid.spaceBetween.defaultValue = 200.0f;
ROCKS_CLASS()
class ROCKS_AI_API EnvQueryGeneratorSimpleGrid final : public EnvQueryGeneratorProjectedPoints {
    ROCKS_GENERATED_BODY()

public:
    explicit EnvQueryGeneratorSimpleGrid(Allocator& allocator) noexcept;

    Result<UniquePtr<EnvQueryRuntimeGenerator>>
    CreateRuntimeGenerator(EnvQueryBuildContext& context) const noexcept override;

    // 정사각의 반 변(cm)이다(UE GridSize — 편집기 이름 GridHalfSize, 기본 500).
    ROCKS_PROPERTY(Edit, Category = "Generator",
                   Help = "Half of the square's extent, like a radius.")
    AiDataProviderFloatValue gridSize;
    // 점 간격(cm)이다(UE SpaceBetween, 기본 100).
    ROCKS_PROPERTY(Edit, Category = "Generator", Help = "Distance between generated points.")
    AiDataProviderFloatValue spaceBetween;
    // grid 중심 context다(UE GenerateAround, 기본 Querier).
    ROCKS_PROPERTY(Edit, Category = "Generator", Help = "Context the grid is centered on.")
    Guid generateAround;
};

} // namespace rocks
