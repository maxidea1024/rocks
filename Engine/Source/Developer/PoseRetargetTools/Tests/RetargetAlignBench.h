#pragma once

#include "../../../Runtime/PoseRetarget/Tests/RetargetTestScene.h"

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/RandomStream.h>
#include <Core/Math/Transform.h>
#include <Core/Text/StringView.h>
#include <PoseRetarget/RetargetPose.h>
#include <PoseRetarget/RetargetSide.h>
#include <PoseRetargetTools/RetargetAlignInput.h>
#include <PoseRetargetTools/RetargetAlignIssue.h>
#include <PoseRetargetTools/RetargetAlignMethod.h>

// 리타깃 pose를 맞추는 시험이 함께 쓰는 것이다(Docs/Design/PoseRetarget 7.16절).
namespace rocks::retarget_test {

// 두 뼈대와 쪽마다의 pose 하나다. 결과를 시험의 뼈대(TestSkeleton)로 따로 세워 잰다.
//
//   AlignBench bench;
//   FillBody(bench.scene.source, {});
//   FillBody(bench.scene.target, {});
//   AddBodyChains(bench.scene, {}, {});
//   REQUIRE(bench.scene.Bind());
//   REQUIRE(bench.Align(RetargetAlignMethod::Direction));
//   const Array<Transform3d> stood = bench.Stand(RetargetSide::Target);
struct AlignBench {
    AlignBench() noexcept;

    TestSkeleton& Skeleton(RetargetSide side) noexcept {
        return side == RetargetSide::Source ? scene.source : scene.target;
    }

    RetargetPose& Pose(RetargetSide side) noexcept {
        return side == RetargetSide::Source ? sourcePose : targetPose;
    }

    const RetargetSkeleton& Bound(RetargetSide side) const noexcept {
        return side == RetargetSide::Source ? scene.binding->Source() : scene.binding->Target();
    }

    // side의 pose에 본마다 angle(라디안)까지 무작위로 돌린 줄을 적는다.
    void TurnAll(RetargetSide side, RandomStream& random, double angle) noexcept;
    void Turn(RetargetSide side, StringView bone, const Quatd& rotation) noexcept;

    // side를 맞추는 입력이다. pose 둘을 빌린다.
    RetargetAlignInput Input(RetargetSide side) noexcept;

    // side의 pose를 맞춘 것으로 바꾼다. bones를 비우면 모두다. issues는 앞의 것을 지우고 채운다.
    bool Align(RetargetAlignMethod method, RetargetSide side = RetargetSide::Target,
               Span<const Name> bones = {}) noexcept;

    // side의 pose로 선 자세의 component 변환이다.
    Array<Transform3d> Stand(RetargetSide side) noexcept;

    bool HasIssue(RetargetAlignIssue::Kind kind, StringView bone,
                  RetargetSide side = RetargetSide::Target) noexcept;

    // pose에서 bone의 줄이다. 없으면 돌지 않은 것이다.
    Quatd RowOf(RetargetSide side, StringView bone) noexcept;

    RetargetScene scene;
    RetargetPose sourcePose;
    RetargetPose targetPose;
    Array<RetargetAlignIssue> issues;
};

} // namespace rocks::retarget_test
