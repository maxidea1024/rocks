#pragma once

#include <Core/Result.h>
#include <Meta/Annotations.h>

namespace rocks::plant {

// 끝이 곁눈을 누르는 법이다(UE FPVAuxinParams).
ROCKS_STRUCT()
struct ROCKS_PLANTGRAPH_API PlantAuxinSettings {
    ROCKS_GENERATED_BODY()

    // 리플렉션 검증 hook이다. 오류: 비유한 값이나 범위를 벗어난 값 InvalidArgument.
    static Result<void> Validate(const PlantAuxinSettings& settings) noexcept;

    ROCKS_PROPERTY(Edit, Category = "Auxin", Min = 0, Max = 1,
                   Help = "How much of the suppression is lost each year below the tip.")
    float falloff = 0.0f;
    ROCKS_PROPERTY(Edit, Category = "Auxin", Min = 0, Max = 1,
                   Help = "How strongly a tip keeps the buds below it from growing.")
    float apicalDominance = 0.0f;
    ROCKS_PROPERTY(Edit, Category = "Auxin", Min = 0, Max = 1,
                   Help = "Keeps the buds near the base from growing. It halves at every bud, and "
                          "buds grow once it is at most 0.05.")
    float radicalAuxin = 0.0f;
};

} // namespace rocks::plant
