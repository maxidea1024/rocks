#pragma once

#include <Core/Result.h>
#include <Meta/Annotations.h>

namespace rocks::plant {

// Scale 노드의 설정이다(Docs/Design/Foliage 15.4절).
ROCKS_STRUCT()
struct ROCKS_PLANTGRAPH_API PlantScaleSettings {
    ROCKS_GENERATED_BODY()

    // 리플렉션 검증 hook이다. 오류: 비유한 값이나 범위를 벗어난 값 InvalidArgument.
    static Result<void> Validate(const PlantScaleSettings& settings) noexcept;

    ROCKS_PROPERTY(Edit, Category = "Scale", Min = 0.01, Max = 100, SliderMax = 10,
                   Help = "Size of the whole plant, including its thickness.")
    float scale = 1.0f;
};

} // namespace rocks::plant
