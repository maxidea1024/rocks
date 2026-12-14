#pragma once

#include <Ai/DataProviders/AiDataProviderFloatValue.h>
#include <Ai/DataProviders/AiDataProviderIntValue.h>
#include <Ai/Eqs/EnvDirection.h>
#include <Ai/Eqs/Generators/EnvQueryGeneratorProjectedPoints.h>
#include <Base/Guid.h>
#include <Meta/Annotations.h>

namespace rocks {

// context 둘레 고리 여럿의 점 생성기다(UE UEnvQueryGenerator_Donut — Docs/Design/AiRuntime
// 11.10절). 고리 반지름은 innerRadius에서 outerRadius까지 고르게 나뉜다.
//
// 사용 예:
//   donut.numberOfRings.defaultValue = 2;
//   donut.useSpiralPattern = true;
ROCKS_CLASS()
class ROCKS_AI_API EnvQueryGeneratorDonut final : public EnvQueryGeneratorProjectedPoints {
    ROCKS_GENERATED_BODY()

public:
    explicit EnvQueryGeneratorDonut(Allocator& allocator) noexcept;

    Result<UniquePtr<EnvQueryRuntimeGenerator>>
    CreateRuntimeGenerator(EnvQueryBuildContext& context) const noexcept override;

    // 안 반지름(cm)이다(UE InnerRadius, 기본 300).
    ROCKS_PROPERTY(Edit, Category = "Generator", Help = "Inner radius.")
    AiDataProviderFloatValue innerRadius;
    // 바깥 반지름(cm)이다(UE OuterRadius, 기본 1000).
    ROCKS_PROPERTY(Edit, Category = "Generator", Help = "Outer radius.")
    AiDataProviderFloatValue outerRadius;
    // 고리 수다(UE NumberOfRings, 기본 3).
    ROCKS_PROPERTY(Edit, Category = "Generator", Help = "Number of rings.")
    AiDataProviderIntValue numberOfRings;
    // 점 간격 방식이다(UE PointOnRingSpacingMethod, 기본 ByNumberOfPoints).
    ROCKS_PROPERTY(Edit, Category = "Generator", Help = "How points are spaced on a ring.")
    EnvQueryPointSpacingMethod pointOnRingSpacingMethod =
        EnvQueryPointSpacingMethod::ByNumberOfPoints;
    // 고리 위 점 간격(cm)이다(UE SpaceBetweenPoints, 기본 50).
    ROCKS_PROPERTY(Edit, Category = "Generator", Help = "Distance between points on a ring.")
    AiDataProviderFloatValue spaceBetweenPoints;
    // 고리마다 점 수다(UE PointsPerRing, 기본 8).
    ROCKS_PROPERTY(Edit, Category = "Generator", Help = "Number of points on each ring.")
    AiDataProviderIntValue pointsPerRing;
    // 호의 방향이다(UE ArcDirection — defineArc일 때).
    ROCKS_PROPERTY(Edit, Category = "Generator", Help = "Direction of the arc cut.")
    EnvDirection arcDirection;
    // 호 각(도)이다(UE ArcAngle, 기본 360).
    ROCKS_PROPERTY(Edit, Category = "Generator", Help = "Angle of the arc.")
    AiDataProviderFloatValue arcAngle;
    // 고리마다 각을 돌려 나선을 만든다(UE bUseSpiralPattern, 기본 거짓).
    ROCKS_PROPERTY(Edit, Category = "Generator", Help = "Rotate each ring into a spiral.")
    bool useSpiralPattern = false;
    // 중심 context다(UE Center, 기본 Querier).
    ROCKS_PROPERTY(Edit, Category = "Generator", Help = "Context at the donut center.")
    Guid center;
    // 호를 쓴다(UE bDefineArc).
    ROCKS_PROPERTY(Edit, Category = "Generator", Help = "Generate points on an arc only.")
    bool defineArc = false;
};

} // namespace rocks
