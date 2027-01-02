#pragma once

#include <Core/Result.h>
#include <Meta/Annotations.h>
#include <PlantGraph/Distribution/PlantConditionValues.h>

namespace rocks::plant {

// 붙일 작은 나무 하나다(Docs/Design/Foliage 17.17절 — UE FPVGraftInfo). 나무는 노드의 핀에 잇는다.
ROCKS_STRUCT()
struct ROCKS_PLANTGRAPH_API PlantGraftEntry {
    ROCKS_GENERATED_BODY()

    // 리플렉션 검증 hook이다. 오류: 비유한 값이나 범위를 벗어난 값 InvalidArgument.
    static Result<void> Validate(const PlantGraftEntry& settings) noexcept;

    ROCKS_PROPERTY(Edit, Category = "Graft",
                   Help = "Keeps the places of this entry empty. The entry has no pin.")
    bool isMask = false;
    ROCKS_PROPERTY(Edit, Category = "Graft",
                   Help = "Places this entry is made for. A distributor uses the conditions that "
                          "are active in it.")
    PlantConditionValues conditions;
};

} // namespace rocks::plant
