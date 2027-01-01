#pragma once

#include <Core/Containers/Array.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Vector3.h>
#include <Core/Result.h>
#include <PlantGraphTools/Skeleton/PlantSkeleton.h>
#include <PlantGraphTools/Skeleton/PlantSkeletonTree.h>

// 뿌리에서 끝으로 가며 마디를 돌린다(Docs/Design/Foliage 15.4절 — UE RecursiveRotateBranchPoints).
// 점마다 세상 기준의 회전 하나를 정하면, 앞 점에서 그 점까지의 벡터를 그만큼 돌려 새 앞 점에
// 잇는다. 그래서 마디의 길이는 그대로이고 자식 가지는 붙은 점을 따라 움직인다.
//
// 가지는 tree의 차례로, 가지 안의 점은 뿌리부터 돌린다. 돌기 전의 자리는 OldPosition으로 본다.
//
// 사용 예:
//   PlantPointTurns turns(skeleton);
//   if (auto begun = turns.Begin(); !begun) { return begun; }
//   for (가지) { for (점 1부터) { turns.Turn(before, point, rotation); } }
//   turns.TurnDirections();
namespace rocks::plant {

class PlantPointTurns {
public:
    explicit PlantPointTurns(PlantSkeleton& skeleton) noexcept;

    // 돌기 전의 자리를 기억하고 모든 회전을 없음으로 둔다. 오류: 할당 실패.
    Result<void> Begin() noexcept;

    const Vec3& OldPosition(uint32 point) const noexcept {
        return oldPositions_[point];
    }

    // 그 점의 회전이다. 아직 돌리지 않았으면 없음이다.
    const Quat& Rotation(uint32 point) const noexcept {
        return rotations_[point];
    }

    // before에서 point까지의 마디를 rotation으로 돌린다. before는 이미 돌린 점이다.
    void Turn(uint32 before, uint32 point, const Quat& rotation) noexcept;

    // 줄기의 첫 점을 pivot 둘레로 돌린다.
    void TurnRoot(const Vec3& pivot, uint32 point, const Quat& rotation) noexcept;

    // 눈의 방향을 그 점의 회전만큼 돌린다. 밝은 쪽은 세상의 방향이라 그대로다.
    void TurnDirections() noexcept;

private:
    void Place(const Vec3& oldPivot, const Vec3& newPivot, uint32 point,
               const Quat& rotation) noexcept;

    PlantSkeleton& skeleton_;
    Array<Vec3> oldPositions_;
    Array<Quat> rotations_;
};

} // namespace rocks::plant
