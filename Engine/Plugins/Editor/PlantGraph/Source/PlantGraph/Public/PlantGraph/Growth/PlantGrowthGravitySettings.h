#pragma once

#include <Core/Result.h>
#include <Meta/Annotations.h>
#include <PlantGraph/Growth/PlantGroundContact.h>

namespace rocks::plant {

// 자라는 동안의 무게와 부러짐이다(UE FPVGrowerGravityParams).
ROCKS_STRUCT()
struct ROCKS_PLANTGRAPH_API PlantGrowthGravitySettings {
    ROCKS_GENERATED_BODY()

    // 리플렉션 검증 hook이다. 오류: 비유한 값이나 범위를 벗어난 값 InvalidArgument.
    static Result<void> Validate(const PlantGrowthGravitySettings& settings) noexcept;

    ROCKS_PROPERTY(Edit, Category = "Gravity", Min = 0, Max = 1000, SliderMax = 10,
                   Help = "Strength of gravity. 9.8 is the gravity of the Earth.")
    float force = 9.8f;
    ROCKS_PROPERTY(Edit, Category = "Gravity", Min = 0, Max = 1000, SliderMax = 2,
                   Help = "Weight of the wood.")
    float cellWeight = 0.05f;
    ROCKS_PROPERTY(Edit, Category = "Gravity", Min = 0, Max = 1000, SliderMax = 1,
                   Help = "Weight of the leaves.")
    float foliageWeight = 0.05f;
    ROCKS_PROPERTY(
        Edit, Category = "Gravity", Min = 0, Max = 1,
        Help = "How far a branch can bend at one point before it breaks. 0 breaks at any bend.")
    float breakThreshold = 0.33f;
    ROCKS_PROPERTY(Edit, Category = "Gravity",
                   Help = "What happens to a branch that bends down to the ground. The ground is "
                          "at the base of the plant.")
    PlantGroundContact groundContact = PlantGroundContact::Remove;
    ROCKS_PROPERTY(Edit, Category = "Gravity", Min = 0, Max = 1,
                   Help = "How far up a side bud has to point to grow. 0 lets every bud grow, 0.5 "
                          "those that point above the horizon.")
    float minUpwardness = 0.0f;
    ROCKS_PROPERTY(Edit, Category = "Gravity", Min = 0, Max = 1,
                   Help = "Share of the load that does not bend the trunk.")
    float trunkReinforcement = 0.5f;
    ROCKS_PROPERTY(Edit, Category = "Gravity", Min = 0, Max = 1,
                   Help = "Share of the load that does not bend what an earlier Grower made.")
    float inputReinforcement = 0.5f;
    ROCKS_PROPERTY(Edit, Category = "Gravity", Min = 1, Max = 1000000, SliderMax = 20000,
                   Help = "Stiffness of new wood.")
    float youngStiffness = 7000.0f;
    ROCKS_PROPERTY(Edit, Category = "Gravity", Min = 1, Max = 1000000, SliderMax = 20000,
                   Help = "Stiffness of fully grown wood.")
    float matureStiffness = 10000.0f;
    ROCKS_PROPERTY(Edit, Category = "Gravity", Min = 1, Max = 1000, SliderMax = 100,
                   Help = "Years until wood is fully stiff.")
    float stiffeningYears = 5.0f;
};

} // namespace rocks::plant
