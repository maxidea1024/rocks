#pragma once

#include <Core/Math/Vector3.h>
#include <Core/Result.h>
#include <Meta/Annotations.h>
#include <PlantGraph/Nodes/PlantBendMode.h>

namespace rocks::plant {

// Gravity 노드의 설정이다(Docs/Design/Foliage 15.4절 — UE FPVGravityParams).
ROCKS_STRUCT()
struct ROCKS_PLANTGRAPH_API PlantGravitySettings {
    ROCKS_GENERATED_BODY()

    // 리플렉션 검증 hook이다. 오류: 비유한 값이나 범위를 벗어난 값 InvalidArgument.
    static Result<void> Validate(const PlantGravitySettings& settings) noexcept;

    ROCKS_PROPERTY(Edit, Category = "Gravity",
                   Help = "Bend along a direction, or toward the light the plant grew in.")
    PlantBendMode mode = PlantBendMode::Gravity;
    ROCKS_PROPERTY(Edit, Category = "Gravity", Min = 0, Max = 10, SliderMax = 1,
                   Help = "How strongly thin branches bend. 0 has no effect.")
    float gravity = 0.0f;
    ROCKS_PROPERTY(Edit, Category = "Gravity", EnableIf = "mode == PlantBendMode::Gravity",
                   Help = "Direction the branches bend to.")
    Vec3 direction = Vec3(0.0f, 0.0f, -1.0f);
    ROCKS_PROPERTY(Edit, Category = "Gravity", Min = 0, Max = 1,
                   Help = "Branches that already point along the direction bend less. 0 treats "
                          "every angle the same.")
    float angleCorrection = 0.0f;
};

} // namespace rocks::plant
