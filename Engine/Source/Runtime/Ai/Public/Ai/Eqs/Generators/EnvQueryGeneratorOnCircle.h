#pragma once

#include <Ai/DataProviders/AiDataProviderFloatValue.h>
#include <Ai/DataProviders/AiDataProviderIntValue.h>
#include <Ai/Eqs/EnvDirection.h>
#include <Ai/Eqs/Generators/EnvQueryGeneratorProjectedPoints.h>
#include <Base/Guid.h>
#include <Meta/Annotations.h>

namespace rocks {

// context 둘레 원(또는 호) 위의 점 생성기다(UE UEnvQueryGenerator_OnCircle — Docs/Design/AiRuntime
// 11.10·12.5절). 원 위 후보 점을 원 중심에서 traceData로 trace한다(기본 Navigation — 막힌 점은 막힌
// 자리로 옮긴다).
//
// 사용 예:
//   circle.circleRadius.defaultValue = 600.0f;
//   circle.pointOnCircleSpacingMethod = EnvQueryPointSpacingMethod::ByNumberOfPoints;
//   circle.numberOfPoints.defaultValue = 12;
ROCKS_CLASS()
class ROCKS_AI_API EnvQueryGeneratorOnCircle final : public EnvQueryGeneratorProjectedPoints {
    ROCKS_GENERATED_BODY()

public:
    explicit EnvQueryGeneratorOnCircle(Allocator& allocator) noexcept;

    Result<UniquePtr<EnvQueryRuntimeGenerator>>
    CreateRuntimeGenerator(EnvQueryBuildContext& context) const noexcept override;

    // 원 반지름(cm)이다(UE CircleRadius, 기본 1000).
    ROCKS_PROPERTY(Edit, Category = "Generator", Help = "Circle radius.")
    AiDataProviderFloatValue circleRadius;
    // 점 간격 방식이다(UE PointOnCircleSpacingMethod, 기본 BySpaceBetween).
    ROCKS_PROPERTY(Edit, Category = "Generator", Help = "How points are spaced on the circle.")
    EnvQueryPointSpacingMethod pointOnCircleSpacingMethod =
        EnvQueryPointSpacingMethod::BySpaceBetween;
    // 점 간격(cm)이다(UE SpaceBetween, 기본 50).
    ROCKS_PROPERTY(Edit, Category = "Generator", Help = "Distance between points on the circle.")
    AiDataProviderFloatValue spaceBetween;
    // 점 수다(UE NumberOfPoints, 기본 8).
    ROCKS_PROPERTY(Edit, Category = "Generator", Help = "Number of points on the circle.")
    AiDataProviderIntValue numberOfPoints;
    // 호의 방향이다(UE ArcDirection — defineArc일 때).
    ROCKS_PROPERTY(Edit, Category = "Generator", Help = "Direction of the arc cut.")
    EnvDirection arcDirection;
    // 호 방향에 더하는 각(도, 시계 반대 Z축)이다(UE ArcDirectionOffsetDegrees).
    ROCKS_PROPERTY(Edit, Category = "Generator",
                   Help = "Offset in degrees added to the arc direction around the up axis.")
    AiDataProviderFloatValue arcDirectionOffsetDegrees;
    // 호 각(도)이다(UE ArcAngle, 기본 360).
    ROCKS_PROPERTY(Edit, Category = "Generator", Help = "Angle of the arc.")
    AiDataProviderFloatValue arcAngle;
    // 원 중심 context다(UE CircleCenter, 기본 Querier).
    ROCKS_PROPERTY(Edit, Category = "Generator", Help = "Context at the circle center.")
    Guid circleCenter;
    // 원 물리 trace가 중심 context Actor를 무시한다(UE
    // bIgnoreAnyContextActorsWhenGeneratingCircle).
    ROCKS_PROPERTY(Edit, Category = "Generator",
                   Help = "The circle trace ignores the context actors.")
    bool ignoreAnyContextActorsWhenGeneratingCircle = false;
    // 중심 Z 오프셋(cm)이다(UE CircleCenterZOffset).
    ROCKS_PROPERTY(Edit, Category = "Generator", Help = "Vertical offset of the circle center.")
    AiDataProviderFloatValue circleCenterZOffset;
    // 호를 쓴다(UE bDefineArc — 편집기가 arcAngle이 360 미만일 때 켠다).
    ROCKS_PROPERTY(Edit, Category = "Generator", Help = "Generate points on an arc only.")
    bool defineArc = false;
    // 원 중심에서 후보 점까지의 trace다(UE TraceData — 기본 Navigation).
    ROCKS_PROPERTY(Edit, Category = "Generator", Help = "Trace from the center to each point.")
    EnvTraceData traceData;
};

} // namespace rocks
