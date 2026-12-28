#pragma once

#include "RetargetProbeStep.h"
#include "RetargetTestScene.h"

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/RandomStream.h>
#include <Core/Math/Transform.h>
#include <Core/Text/StringView.h>
#include <PoseRetarget/RetargetStep.h>

namespace rocks::retarget_test {

// 골반과 사슬을 옮긴 뒤에 본 step을 돌리는 장면이다(Docs/Design/PoseRetarget 4.3절). 두 몸의 뼈의
// 길이와 축이 무작위로 다르다.
//
//   BoneScene scene(seed);
//   scene.AddBoneStep(PinBoneStep::Make(settings, scene.allocator));
//   REQUIRE(scene.BindBones());
//   scene.PoseSource();
//   (void)scene.RunBones();
//   CHECK(scene.result[scene.target.Find("hand_l")] ... scene.before[...]);
class BoneScene : public RetargetScene {
public:
    // 주지 않은 axes와 lengths는 random이다. to.size에는 무작위로 0.5–1.5를 곱한다.
    explicit BoneScene(uint64 seed, BodyShape from = {}, BodyShape to = {}) noexcept;

    // 두 rig의 리타깃 pose에서 루트가 아닌 모든 본을 무작위로 돌린다.
    void TurnRetargetPoses() noexcept;

    void AddBoneStep(Result<UniquePtr<RetargetStep>> step,
                     int32 lodLimit = RetargetTemplate::Step::EveryLod) noexcept;

    // 앞의 pose를 보는 step과 지금까지 더한 본 step을 넣고 연결한다.
    bool BindBones() noexcept;

    // 원본을 무작위로 움직인다.
    void PoseSource() noexcept;

    // leftOut의 본과 그 아래의 본은 계산하지 않는다. result의 그 칸은 리타깃 pose로 이은 것이다.
    RetargetResult RunBones(Span<const StringView> leftOut = {},
                            double deltaSeconds = 1.0 / 60.0) noexcept;

    // 이번에 본 step에 들어온 원본의 component 변환이다. 크기는 1이다.
    Array<Transform3d> SourceNow() noexcept;

    const Transform3d& Before(StringView bone) noexcept {
        return before[target.Find(bone)];
    }

    const Transform3d& After(StringView bone) noexcept {
        return result[target.Find(bone)];
    }

    // 본이 메시에서 제자리에 있는지다.
    bool IsStill(uint32 bone) const noexcept;
    bool IsStill(StringView bone) noexcept {
        return IsStill(target.Find(bone));
    }

    // 본이 부모에서 본 변환이 그대로인지다.
    bool FollowsParent(uint32 bone) const noexcept;
    bool FollowsParent(StringView bone) noexcept {
        return FollowsParent(target.Find(bone));
    }

    RandomStream random;
    ProbeLog seen;
    // 본 step 앞의 대상 pose다.
    Array<Transform3d> before;

private:
    struct Added {
        UniquePtr<RetargetStep> step;
        int32 lodLimit = 0;
    };

    Array<Added> steps_;
};

} // namespace rocks::retarget_test
