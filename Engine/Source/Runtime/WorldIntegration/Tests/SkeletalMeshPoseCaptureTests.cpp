#include "AnimationPostProcessRig.h"

#include <AnimationGraph/Trace/AnimationCapturedPose.h>
#include <Base/Compiler.h>

#include <Base/InitializerList.h>

#if ROCKS_WITH_EDITOR_DATA

// 컴포넌트에서 노드의 자세를 남긴다(Docs/Design/AnimationGraph 28.2절).
namespace rocks::test {
namespace skeletal_mesh_pose_capture_tests_file {

using namespace graph_component_fixture;

using Role = SkeletalMeshGraphRole;
using State = AnimationPoseCaptureState;

constexpr float Tolerance = 1.0e-3f;
// slot을 뺀 GraphRig::NewGraph의 노드다.
constexpr uint32 MainOutput = 0;
constexpr uint32 CalmNode = 2;
// PostRig::NewPost의 노드다.
constexpr uint32 PostResult = 1;
constexpr uint32 PostInput = 2;

GraphSpec PlainMain() noexcept {
    GraphSpec spec;
    spec.slot = {};
    return spec;
}

struct CaptureRig : PostRig {
    AnimationPoseCaptureKey MainKey(uint32 node) noexcept {
        return {Name(), Loaded()->programHash, node};
    }

    AnimationPoseCaptureKey PostKey(uint32 node) noexcept {
        return {N("PostProcess"), LoadedPost()->programHash, node};
    }

    ErrorCode AskError(Role role, const AnimationPoseCaptureKey& key) noexcept {
        ErrorCode error = ErrorCode::OutOfMemory;
        (void)With([&](SkeletalMeshComponent& c) noexcept {
            const auto asked =
                c.DebugCapturePoses(role, Span<const AnimationPoseCaptureKey>(&key, 1));
            error = asked ? ErrorCode::None : asked.Error();
            return true;
        });
        return error;
    }

    bool Ask(Role role, const AnimationPoseCaptureKey& key) noexcept {
        return AskError(role, key) == ErrorCode::None;
    }

    bool IsMissing(Role role, const AnimationPoseCaptureKey& key) noexcept {
        return With([&](SkeletalMeshComponent& c) noexcept {
            return c.DebugCapturedPose(role, key) == nullptr;
        });
    }

    bool IsState(Role role, const AnimationPoseCaptureKey& key, State state) noexcept {
        return With([&](SkeletalMeshComponent& c) noexcept {
            const AnimationCapturedPose* const pose = c.DebugCapturedPose(role, key);
            return pose != nullptr && pose->state == state;
        });
    }

    bool ShowsArm(Role role, const AnimationPoseCaptureKey& key, float arm) noexcept {
        return IsState(role, key, State::Captured) && With([&](SkeletalMeshComponent& c) noexcept {
                   const AnimationCapturedPose& pose = *c.DebugCapturedPose(role, key);
                   return pose.component.Size() >= 2 &&
                          Near(pose.component[1].translation.x, arm, Tolerance);
               });
    }
};

TEST(SkeletalMeshPoseCapture_BothGraphs) {
    CaptureRig rig;
    REQUIRE(rig.ready);
    const AnimationPoseCaptureKey none;
    CHECK(rig.AskError(Role::Main, none) == ErrorCode::NotReady && rig.IsMissing(Role::Main, none));
    REQUIRE(rig.UseGraph(rig.NewGraph(PlainMain())) && rig.Set("Speed", 0.5f) &&
            rig.Tick(ShortFrame));
    CHECK(rig.AskError(Role::PostProcess, none) == ErrorCode::NotReady);
    REQUIRE(rig.UsePost() && rig.Tick(ShortFrame));

    const AnimationPoseCaptureKey output = rig.MainKey(MainOutput);
    const AnimationPoseCaptureKey calm = rig.MainKey(CalmNode);
    const AnimationPoseCaptureKey input = rig.PostKey(PostInput);
    const AnimationPoseCaptureKey result = rig.PostKey(PostResult);
    REQUIRE(rig.Ask(Role::Main, output) && rig.Ask(Role::Main, calm) &&
            rig.Ask(Role::PostProcess, input) && rig.Ask(Role::PostProcess, result));
    CHECK(rig.IsState(Role::Main, output, State::Waiting) &&
          rig.IsState(Role::PostProcess, input, State::Waiting));
    REQUIRE(rig.Tick(ShortFrame));
    const float middle = (CalmArm + FastestArm) * 0.5f;
    CHECK(rig.ShowsArm(Role::Main, output, middle) && rig.ShowsArm(Role::Main, calm, CalmArm));
    // 후처리는 주 그래프의 자세를 받아 arm을 더한다.
    CHECK(rig.ShowsArm(Role::PostProcess, input, middle) &&
          rig.ShowsArm(Role::PostProcess, result, middle + PostArm));
    // 부탁한 그래프에만 있다.
    CHECK(rig.IsMissing(Role::PostProcess, output) && rig.IsMissing(Role::Main, input));

    REQUIRE(rig.EnablePost(false) && rig.Tick(ShortFrame));
    CHECK(rig.IsMissing(Role::PostProcess, input));
    CHECK(rig.ShowsArm(Role::Main, output, middle));
}

// 새 판을 받으면 부탁도 사라진다. 다시 부탁하면 된다.
TEST(SkeletalMeshPoseCapture_NewVersionStartsOver) {
    CaptureRig rig;
    REQUIRE(rig.ready && rig.UseGraph(rig.NewGraph(PlainMain())) && rig.Tick(ShortFrame));
    const AnimationPoseCaptureKey key = rig.MainKey(MainOutput);
    REQUIRE(rig.Ask(Role::Main, key) && rig.Tick(ShortFrame));
    CHECK(rig.ShowsArm(Role::Main, key, CalmArm));
    REQUIRE(rig.ApplyGraphError(rig.NewGraph(PlainMain())) == ErrorCode::None &&
            rig.Tick(ShortFrame));
    CHECK(rig.IsMissing(Role::Main, key));
    REQUIRE(rig.Ask(Role::Main, key) && rig.Tick(ShortFrame));
    CHECK(rig.ShowsArm(Role::Main, key, CalmArm));
}

} // namespace skeletal_mesh_pose_capture_tests_file
} // namespace rocks::test

#endif // ROCKS_WITH_EDITOR_DATA
