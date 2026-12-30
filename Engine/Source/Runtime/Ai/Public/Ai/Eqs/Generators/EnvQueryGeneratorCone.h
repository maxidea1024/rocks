#pragma once

#include <Ai/DataProviders/AiDataProviderFloatValue.h>
#include <Ai/Eqs/Generators/EnvQueryGeneratorProjectedPoints.h>
#include <Base/Guid.h>
#include <Meta/Annotations.h>

namespace rocks {

// Actor context 앞쪽 원뿔 안의 점 생성기다(UE UEnvQueryGenerator_Cone — Docs/Design/AiRuntime
// 11.10절). 각도마다 alignedPointsDistance 간격으로 range까지 점을 둔다.
//
// 사용 예:
//   cone.coneDegrees.defaultValue = 60.0f;
//   cone.range.defaultValue = 800.0f;
ROCKS_CLASS()
class ROCKS_AI_API EnvQueryGeneratorCone final : public EnvQueryGeneratorProjectedPoints {
    ROCKS_GENERATED_BODY()

public:
    explicit EnvQueryGeneratorCone(Allocator& allocator) noexcept;

    Result<UniquePtr<EnvQueryRuntimeGenerator>>
    CreateRuntimeGenerator(EnvQueryBuildContext& context) const noexcept override;

    // 같은 각의 점 간격(cm)이다(UE AlignedPointsDistance, 기본 100).
    ROCKS_PROPERTY(Edit, Category = "Generator",
                   Help = "Distance between points of the same angle.")
    AiDataProviderFloatValue alignedPointsDistance;
    // 원뿔 각(도)이다(UE ConeDegrees, 기본 90 — 0–359로 자른다).
    ROCKS_PROPERTY(Edit, Category = "Generator", Help = "Cone angle.")
    AiDataProviderFloatValue coneDegrees;
    // 각 간격(도)이다(UE AngleStep, 기본 10 — 1–359로 자른다).
    ROCKS_PROPERTY(Edit, Category = "Generator", Help = "Angle step.")
    AiDataProviderFloatValue angleStep;
    // 생성 거리(cm)다(UE Range, 기본 1000).
    ROCKS_PROPERTY(Edit, Category = "Generator", Help = "Generation range.")
    AiDataProviderFloatValue range;
    // 원뿔을 내는 Actor context다(UE CenterActor, 기본 Querier).
    ROCKS_PROPERTY(Edit, Category = "Generator", Help = "Actors that cast a cone forward.")
    Guid centerActor;
    // context Actor 위치도 item으로 더한다(UE bIncludeContextLocation).
    ROCKS_PROPERTY(Edit, Category = "Generator", Help = "Add the context actor locations too.")
    bool includeContextLocation = false;
};

} // namespace rocks
