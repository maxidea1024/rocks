// 마디 돌리기다(Docs/Design/Foliage 15.4절).
#include "PlantPointTurns.h"

namespace rocks::plant {

PlantPointTurns::PlantPointTurns(PlantSkeleton& skeleton) noexcept
    : skeleton_(skeleton), oldPositions_(skeleton.points.GetAllocator()),
      rotations_(skeleton.points.GetAllocator()) {
}

Result<void> PlantPointTurns::Begin() noexcept {
    if (auto sized = rotations_.TryResize(skeleton_.points.Size()); !sized) {
        return sized;
    }

    if (auto reserved = oldPositions_.TryReserve(skeleton_.points.Size()); !reserved) {
        return reserved;
    }

    for (const PlantPoint& point : skeleton_.points) {
        (void)oldPositions_.TryPushBack(point.position);
    }

    return Result<void>::Success();
}

void PlantPointTurns::Place(const Vec3& oldPivot, const Vec3& newPivot, uint32 point,
                            const Quat& rotation) noexcept {
    // 쌓인 곱의 길이가 1에서 벗어나지 않게 한다.
    auto normalized = rotation.TryNormalize();
    const Quat turn = normalized ? normalized.Value() : Quat::Identity();
    rotations_[point] = turn;
    if (turn == Quat::Identity() && oldPivot == newPivot) {
        return;
    }

    skeleton_.points[point].position =
        newPivot + turn.RotateVector(oldPositions_[point] - oldPivot);
}

void PlantPointTurns::Turn(uint32 before, uint32 point, const Quat& rotation) noexcept {
    Place(oldPositions_[before], skeleton_.points[before].position, point, rotation);
}

void PlantPointTurns::TurnRoot(const Vec3& pivot, uint32 point, const Quat& rotation) noexcept {
    Place(pivot, pivot, point, rotation);
}

void PlantPointTurns::TurnDirections() noexcept {
    for (usize index = 0; index < skeleton_.growth.Size(); ++index) {
        const Quat& turn = rotations_[index];
        if (turn == Quat::Identity()) {
            continue;
        }

        PlantBudDirections& ways = skeleton_.growth[index].directions;
        ways.apical = turn.RotateVector(ways.apical);
        ways.axillary = turn.RotateVector(ways.axillary);
        ways.guide = turn.RotateVector(ways.guide);
        ways.up = turn.RotateVector(ways.up);
    }
}

} // namespace rocks::plant
