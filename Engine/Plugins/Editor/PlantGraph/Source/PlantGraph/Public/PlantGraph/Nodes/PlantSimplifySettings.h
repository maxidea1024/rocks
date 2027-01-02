#pragma once

#include <Core/Result.h>
#include <Meta/Annotations.h>

namespace rocks::plant {

// Simplify 노드의 설정이다(Docs/Design/Foliage 15.4절).
ROCKS_STRUCT()
struct ROCKS_PLANTGRAPH_API PlantSimplifySettings {
    ROCKS_GENERATED_BODY()

    // 리플렉션 검증 hook이다. 오류: 비유한 값이나 범위를 벗어난 값 InvalidArgument.
    static Result<void> Validate(const PlantSimplifySettings& settings) noexcept;

    ROCKS_PROPERTY(Edit, Category = "Simplify", Min = 0, Max = 1,
                   Help = "How many points are removed between forks. 1 leaves straight lines.")
    float amount = 0.0f;
};

} // namespace rocks::plant
