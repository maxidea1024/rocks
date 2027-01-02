#pragma once

#include <Base/Types.h>
#include <Core/Result.h>
#include <Meta/Annotations.h>
#include <PlantGraph/Distribution/PlantConditionInfluence.h>

namespace rocks::plant {

// 팔레트에서 자리에 어울리는 항목을 고르는 설정이다(Docs/Design/Foliage 17.14절 — UE
// FPVDistributionConditionParams).
ROCKS_STRUCT()
struct ROCKS_PLANTGRAPH_API PlantConditionSettings {
    ROCKS_GENERATED_BODY()

    bool HasActive() const noexcept {
        return light.isActive || radius.isActive || upwardness.isActive || tip.isActive ||
               health.isActive || height.isActive || generation.isActive;
    }

    // 리플렉션 검증 hook이다. 오류: 비유한 값이나 범위를 벗어난 값 InvalidArgument.
    static Result<void> Validate(const PlantConditionSettings& settings) noexcept;

    ROCKS_PROPERTY(Edit, Category = "Conditions", Min = 0, Max = 1,
                   Help = "Entries closer to the place than this are picked at random. 0 is the "
                          "best entry and 1 the worst.")
    float cutoff = 0.3f;
    ROCKS_PROPERTY(Edit, Category = "Conditions", Min = 1, Max = 100, SliderMax = 10,
                   Help = "Picks from at least this many entries, the closest first.")
    int32 minCandidates = 1;
    ROCKS_PROPERTY(Edit, Category = "Conditions", Help = "Compares the light.")
    PlantConditionInfluence light;
    ROCKS_PROPERTY(Edit, Category = "Conditions", Help = "Compares the radius of the branch.")
    PlantConditionInfluence radius;
    ROCKS_PROPERTY(Edit, Category = "Conditions", Help = "Compares how far up the branch points.")
    PlantConditionInfluence upwardness;
    ROCKS_PROPERTY(Edit, Category = "Conditions", Help = "Keeps entries made for tips at the tips.")
    PlantConditionInfluence tip;
    ROCKS_PROPERTY(Edit, Category = "Conditions", Help = "Compares the health of the branch.")
    PlantConditionInfluence health;
    ROCKS_PROPERTY(Edit, Category = "Conditions", Help = "Compares the height.")
    PlantConditionInfluence height;
    ROCKS_PROPERTY(Edit, Category = "Conditions", Help = "Compares the generation of the branch.")
    PlantConditionInfluence generation;
};

} // namespace rocks::plant
