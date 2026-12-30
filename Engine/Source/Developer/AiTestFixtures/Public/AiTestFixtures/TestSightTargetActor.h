#pragma once

#include <Ai/Perception/IAiSightTarget.h>
#include <Meta/Annotations.h>
#include <World/Actor.h>

namespace rocks::ai_fixture {

// sight 판정을 스스로 하는 시험 Actor다(Docs/Design/AiRuntime 9.14절 — IAiSightTarget 시험). 정한
// 답·세기를 돌려주고 불린 수를 센다. 본 위치는 Actor 위치 + seenOffset이다.
ROCKS_CLASS()
class TestSightTargetActor final : public Actor, public IAiSightTarget {
    ROCKS_GENERATED_BODY()

public:
    explicit TestSightTargetActor(Allocator& allocator) noexcept : Actor(allocator) {
    }

    AiSightVisibility CanBeSeenFrom(World& world, const AiCanBeSeenFromContext& context,
                                    Vec3d& seenLocation, int32& losChecks, float& strength,
                                    int32* userData) const noexcept override {
        (void)world;
        (void)context;
        ++calls;
        losChecks += tracesPerCall;
        strength = answerStrength;
        seenLocation = ActorLocation() + seenOffset;
        if (userData != nullptr) {
            ++*userData;
        }

        return answer;
    }

    ROCKS_NATIVE() AiSightVisibility answer = AiSightVisibility::Visible;
    ROCKS_NATIVE() float answerStrength = 1.0f;
    ROCKS_NATIVE() Vec3d seenOffset = Vec3d();
    ROCKS_NATIVE() int32 tracesPerCall = 1;
    ROCKS_NATIVE() mutable int32 calls = 0;
};

} // namespace rocks::ai_fixture
