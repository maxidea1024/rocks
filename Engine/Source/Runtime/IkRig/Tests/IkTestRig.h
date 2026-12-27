#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/RandomStream.h>
#include <Core/Math/Transform.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/Name.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringView.h>
#include <IkRig/IkBindReport.h>
#include <IkRig/IkGoalBone.h>
#include <IkRig/IkHierarchy.h>
#include <IkRig/IkPose.h>
#include <IkRig/IkResolvedGoal.h>
#include <IkRig/IkSolver.h>

// IK 시험이 함께 쓰는 뼈대다.
namespace rocks::ik_test {

// 본을 하나씩 더해 뼈대를 만들고 솔버를 돌린다. 본의 이름은 준 글자이고, 목표의 이름도 같은 표에서
// 만든다. 실패는 ready가 거짓이 된다.
//
//   TestRig rig;
//   rig.Add("hip", -1, Vec3(0, 0, 100));
//   rig.Add("knee", 0, Vec3(5, 0, -50));
//   rig.Add("foot", 1, Vec3(-5, 0, -50));
//   const usize goal = rig.AddGoal("footGoal", 2);
//   REQUIRE(rig.Finish());
//   rig.goals[goal].position = ...;
//   CHECK(rig.Run(solver) == IkSolveOutcome::Changed);
class TestRig {
public:
    TestRig() noexcept;

    Name Intern(StringView text) noexcept;

    // 본을 더하고 번호를 준다. local은 부모 기준이다.
    uint32 Add(StringView name, int32 parent, const Vec3& translation,
               const Quat& rotation = Quat::Identity(), const Vec3& scale = Vec3::One()) noexcept;

    // bone에 목표를 놓는다. 값은 Finish 뒤에 본의 자리로 시작한다.
    usize AddGoal(StringView name, uint32 bone) noexcept;

    // 뼈대를 만들고 입력 pose(기준 pose)를 담는다.
    bool Finish() noexcept;

    // local을 바꾼 뒤 pose를 다시 담고 목표를 본의 자리로 되돌린다.
    void Reload() noexcept;

    // 목표를 본의 자리로 되돌린다. 계산하지 않는 본의 목표는 끈다.
    void ResetGoals() noexcept;

    // 연결하고 한 번 돌린다. 연결하지 못하면 ready를 거짓으로 만든다.
    IkSolveOutcome Run(IkSolver& solver) noexcept;

    // 연결만 해 본다. report는 앞의 것을 지우고 채운다.
    bool Bind(IkSolver& solver) noexcept;

    IkBindContext Context() const noexcept {
        return {hierarchy, goalBones.View()};
    }

    Vec3d Position(uint32 bone) const noexcept {
        return pose.Component(bone).translation;
    }

    Quatd Rotation(uint32 bone) const noexcept {
        return pose.Component(bone).rotation;
    }

    // 모든 본에서 부모의 component와 local로 구한 component가 지금 component와 같은지 본다.
    bool IsConsistent(double tolerance = 1.0e-4) const noexcept;

    SystemAllocator allocator;
    NamePool names;
    Array<Name> boneNames;
    Array<int32> parents;
    Array<Transform3f> local;
    uint32 rawBoneCount = 0;
    // 거짓인 본은 pose가 계산하지 않는다. Finish 뒤에는 Reload가 반영한다.
    Array<bool> evaluated;
    Array<IkGoalBone> goalBones;
    Array<IkResolvedGoal> goals;
    Array<uint16> evaluatedBones;
    IkHierarchy hierarchy;
    IkPose pose;
    IkBindReport report;
    bool ready = false;
};

// 무작위로 굽은 사슬과 그 옆 가지(side), 끝 본 아래의 본(toe)이다. 사슬은 0에서 count − 1까지이고
// 이름은 start에서 end까지다. 목표 goal은 끝 본에 있다. count는 2에서 8까지다.
class ChainRig : public TestRig {
public:
    ChainRig(RandomStream& random, usize count) noexcept;

    // 앞 본에서 joint까지의 길이다. joint는 1 이상이다.
    double Length(usize joint) const noexcept;

    // 사슬을 다 편 길이다.
    double Reach() const noexcept;

    uint32 Last() const noexcept {
        return static_cast<uint32>(count) - 1;
    }

    usize count = 0;
    uint32 side = 0;
    uint32 toe = 0;
    Name start;
    Name end;
    Name goal;
};

// 각 성분이 −range에서 range 사이인 벡터다.
Vec3d RandomVector(RandomStream& random, double range) noexcept;

// 고르게 퍼진 방향이 아니어도 된다. 어느 쪽으로든 도는 회전이다.
Quatd RandomRotation(RandomStream& random) noexcept;

bool NearPoint(const Vec3d& left, const Vec3d& right, double tolerance) noexcept;

// 같은 회전이면 참이다(q와 −q는 같다). tolerance는 라디안이다.
bool NearRotation(const Quatd& left, const Quatd& right, double tolerance) noexcept;

} // namespace rocks::ik_test
