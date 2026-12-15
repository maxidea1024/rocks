#pragma once

#include <Meta/Annotations.h>
#include <World/Component.h>
#include <World/Navigation/IRvoAvoidance.h>
#include <World/Navigation/NavAvoidanceMask.h>

namespace rocks::world_fixture {

// RVO 회피 대상 fixture다(Docs/Design/AiRuntime 10.12절 Avoidance_ManagerIds): 시험이 값을 직접
// 둔다(원점·반경·높이·속도·그룹). 관리자가 넣은 id·무게를 그대로 돌려준다.
ROCKS_CLASS()
class AvoidanceAgentFixture final : public Component, public IRvoAvoidance {
    ROCKS_GENERATED_BODY()

public:
    using Component::Component;

    void SetRvoAvoidanceUid(int32 value) noexcept override {
        uid = value;
    }

    void SetRvoAvoidanceWeight(float value) noexcept override {
        weight = value;
    }

    int32 RvoAvoidanceUid() const noexcept override {
        return uid;
    }

    float RvoAvoidanceWeight() const noexcept override {
        return weight;
    }

    Vec3d RvoAvoidanceOrigin() const noexcept override {
        return origin;
    }

    float RvoAvoidanceRadius() const noexcept override {
        return radius;
    }

    float RvoAvoidanceHeight() const noexcept override {
        return halfHeight;
    }

    float RvoAvoidanceConsiderationRadius() const noexcept override {
        return considerationRadius;
    }

    Vec3d VelocityForRvoConsideration() const noexcept override {
        return velocity;
    }

    uint32 AvoidanceGroupMask() const noexcept override {
        return group;
    }

    uint32 GroupsToAvoidMask() const noexcept override {
        return avoid;
    }

    uint32 GroupsToIgnoreMask() const noexcept override {
        return ignore;
    }

    void SetAvoidanceGroupMask(uint32 bits) noexcept override {
        group = bits;
    }

    void SetGroupsToAvoidMask(uint32 bits) noexcept override {
        avoid = bits;
    }

    void SetGroupsToIgnoreMask(uint32 bits) noexcept override {
        ignore = bits;
    }

    ROCKS_NATIVE() int32 uid = -1;
    ROCKS_NATIVE() float weight = 0.0f;
    ROCKS_NATIVE() Vec3d origin;
    ROCKS_NATIVE() float radius = 34.0f;
    ROCKS_NATIVE() float halfHeight = 88.0f;
    ROCKS_NATIVE() float considerationRadius = 500.0f;
    ROCKS_NATIVE() Vec3d velocity;
    ROCKS_NATIVE() uint32 group = 1;
    ROCKS_NATIVE() uint32 avoid = NavAvoidanceBits(NavAvoidanceAllGroups);
    ROCKS_NATIVE() uint32 ignore = 0;
};

} // namespace rocks::world_fixture
