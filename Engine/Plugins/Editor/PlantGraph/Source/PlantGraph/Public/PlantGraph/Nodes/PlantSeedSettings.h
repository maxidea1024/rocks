#pragma once

#include <Core/Result.h>
#include <Meta/Annotations.h>

namespace rocks::plant {

// Seed Generator 노드의 설정이다(Docs/Design/Foliage 15.4절 — UE FPVConvertToSeedPointParams).
ROCKS_STRUCT()
struct ROCKS_PLANTGRAPH_API PlantSeedSettings {
    ROCKS_GENERATED_BODY()

    // 리플렉션 검증 hook이다. 오류: 비유한 값이나 범위를 벗어난 값 InvalidArgument.
    static Result<void> Validate(const PlantSeedSettings& settings) noexcept;

    ROCKS_PROPERTY(Edit, Category = "Avoidance", Min = 0, Max = 1,
                   Help = "How far seeds lean away from the others. 0 grows straight up.")
    float avoidance = 0.0f;
    ROCKS_PROPERTY(Edit, Category = "Avoidance", Min = 0, Max = 1,
                   Help = "0 leans away from the center of all seeds, 1 away from nearby seeds.")
    float avoidanceBias = 0.0f;
    ROCKS_PROPERTY(Edit, Category = "Avoidance", Min = 0, Max = 1,
                   Help = "How much less the seeds near the center lean than the outer ones.")
    float avoidanceCenterReduction = 0.0f;
};

} // namespace rocks::plant
