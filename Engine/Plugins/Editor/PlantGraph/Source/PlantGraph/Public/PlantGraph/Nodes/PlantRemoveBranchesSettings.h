#pragma once

#include <Core/Result.h>
#include <Meta/Annotations.h>
#include <PlantGraph/Nodes/PlantRemoveBasis.h>

namespace rocks::plant {

// Remove Branches 노드의 설정이다(Docs/Design/Foliage 15.4절).
ROCKS_STRUCT()
struct ROCKS_PLANTGRAPH_API PlantRemoveBranchesSettings {
    ROCKS_GENERATED_BODY()

    // 리플렉션 검증 hook이다. 오류: 비유한 값이나 범위를 벗어난 값 InvalidArgument.
    static Result<void> Validate(const PlantRemoveBranchesSettings& settings) noexcept;

    ROCKS_PROPERTY(
        Edit, Category = "Remove Branches",
        Help =
            "What is measured: short, thin, shaded, young or deeply nested branches are removed.")
    PlantRemoveBasis basis = PlantRemoveBasis::Length;
    ROCKS_PROPERTY(
        Edit, Category = "Remove Branches", Min = 0, Max = 1,
        Help = "Branches below this value are removed with everything that grows from them.")
    float threshold = 0.0f;
};

} // namespace rocks::plant
