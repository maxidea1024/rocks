#pragma once

#include "IkTestRig.h"
#include "IkUeFullBody.h"

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Math/RandomStream.h>
#include <Core/Math/Transform.h>
#include <Core/Math/Vector3.h>
#include <Core/Text/StringView.h>
#include <IkRig/FullBodyIkGoal.h>
#include <IkRig/FullBodyIkSettings.h>
#include <IkRig/IkSolver.h>

// 전신 솔버의 시험이 함께 쓰는 사람 모양 뼈대다.
namespace rocks::ik_test {

// 본의 번호다.
struct BodyBone {
    enum : uint32 {
        Root,
        Pelvis,
        Spine,
        Chest,
        Head,
        LeftShoulder,
        LeftUpperArm,
        LeftLowerArm,
        LeftHand,
        LeftFinger,
        RightShoulder,
        RightUpperArm,
        RightLowerArm,
        RightHand,
        LeftThigh,
        LeftCalf,
        LeftFoot,
        RightThigh,
        RightCalf,
        RightFoot,
        RightToe,
        Count,
    };
};

// 앞은 X, 왼쪽은 Y다. 본의 축은 random으로 아무렇게나 돌아 있고 자리도 조금 흔들린다. 본의 이름은
// 번호의 이름과 같다("LeftHand"). 목표는 AddBodyGoal로 놓고 Finish를 부른다.
class BodyRig : public TestRig {
public:
    explicit BodyRig(RandomStream& random, double sway = 3.0) noexcept;

    // bone에 목표를 놓고 전신 설정에 넣는다. 목표의 이름은 본의 이름이다. 번호를 준다.
    usize AddBodyGoal(uint32 bone, const FullBodyIkGoal& goal = {}) noexcept;

    // bone의 설정이다. 없으면 넣는다.
    FullBodyIkBone& BoneSettings(uint32 bone) noexcept;

    // settings로 솔버를 만들어 한 번 돌린다.
    IkSolveOutcome Solve() noexcept;

    // 같은 문제를 UE의 식으로 풀어 component 변환을 transforms에 담는다. Solve보다 먼저 부른다.
    void SolveReference(ReferenceRules rules, Transform3d (&transforms)[BodyBone::Count]) noexcept;

    // 목표 goal의 본에서 목표까지의 거리다.
    double Missed(usize goal) const noexcept;

    // 부모에서 bone까지의 길이다.
    double BoneLength(uint32 bone) const noexcept;

    static StringView BoneName(uint32 bone) noexcept;

    FullBodyIkSettings settings;
};

// 솔버는 설정을 옮겨 받는다. 시험이 같은 설정을 다시 쓰도록 복사한다.
bool CopyFullBodySettings(const FullBodyIkSettings& from, FullBodyIkSettings& to) noexcept;

} // namespace rocks::ik_test
