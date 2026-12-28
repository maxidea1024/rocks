#include <Core/Memory/SystemAllocator.h>
#include <IkRig/IkRig.generated.h>
#include <PoseRetarget/ChainRetargetStepDefinition.generated.h>
#include <PoseRetarget/PelvisRetargetStepDefinition.generated.h>
#include <PoseRetarget/PoseRetarget.generated.h>
#include <PoseRetarget/Tests/RetargetProfileScene.h>
#include <PoseRetargetAnimation/PoseRetargetNodeAsset.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// Pose Retarget 노드가 읽는 에셋이다(Docs/Design/PoseRetarget 5.3절).
namespace pose_retarget_node_asset_tests {

using namespace rocks;
using namespace rocks::retarget_test;

// 골반과 사슬을 옮기는 에셋이다. 프로필 "Standing"은 골반을 끈다.
struct NodeAssetScene : RetargetProfileScene {
    NodeAssetScene() noexcept {
        auto* const pelvis = AddStep<PelvisRetargetStepDefinition>();
        auto* const chains = AddStep<ChainRetargetStepDefinition>();
        ready = ready && pelvis != nullptr && chains != nullptr;
        if (!ready) {
            return;
        }

        pelvis->name = Intern("Pelvis");
        chains->name = Intern("Chains");
        speed = AddGameValue("Speed", RetargetGameValueKind::Number);
        lean = AddGameValue("Lean", RetargetGameValueKind::Rotation);
        standing = AddProfile("Standing");
        Override(standing, "Pelvis", {}, "isEnabled", "false");
    }

    Result<SharedPtr<const AnimationNodeAsset>> Read(Allocator& allocator) noexcept {
        return ReadPoseRetargetNodeAsset(registry, access, Asset(), allocator);
    }

    Name speed;
    Name lean;
    uint32 standing = 0;
};

TEST(PoseRetargetNodeAsset_ReadsTheRetargetAndItsGameValues) {
    NodeAssetScene scene;
    REQUIRE(scene.ready);
    const auto made = scene.Read(scene.env.allocator);
    REQUIRE(made);
    const auto* const asset = made.Value()->As<PoseRetargetNodeAsset>();
    REQUIRE(asset != nullptr);
    CHECK(asset->Retarget()->steps.Size() == 2);
    REQUIRE(asset->GameValues().Size() == 2);
    CHECK(asset->GameValues()[0].name == scene.speed &&
          asset->GameValues()[0].kind == RetargetGameValueKind::Number);
    CHECK(asset->GameValues()[1].name == scene.lean &&
          asset->GameValues()[1].kind == RetargetGameValueKind::Rotation);
}

// 처음부터 켜는 프로필만 듣는다.
TEST(PoseRetargetNodeAsset_AppliesTheDefaultProfiles) {
    NodeAssetScene scene;
    REQUIRE(scene.ready);
    scene.Profile(scene.standing).isActiveByDefault = true;
    const auto made = scene.Read(scene.env.allocator);
    REQUIRE(made);
    const auto* const asset = made.Value()->As<PoseRetargetNodeAsset>();
    REQUIRE((asset != nullptr && asset->Retarget()->steps.Size() == 1));
    CHECK(asset->Retarget()->steps[0].index == 1);
}

TEST(PoseRetargetNodeAsset_AllocationFailures) {
    NodeAssetScene scene;
    REQUIRE(scene.ready);
    test::NFailAllocator failing(scene.env.allocator);
    REQUIRE(scene.Read(failing));
    const uint64 attempts = failing.Attempts();
    REQUIRE(attempts > 0);
    for (uint64 attempt = 1; attempt <= attempts; ++attempt) {
        failing.FailOnAttempt(attempt);
        const auto failed = scene.Read(failing);
        CHECK(!failed && failed.Error() == ErrorCode::OutOfMemory);
    }
}

} // namespace pose_retarget_node_asset_tests
