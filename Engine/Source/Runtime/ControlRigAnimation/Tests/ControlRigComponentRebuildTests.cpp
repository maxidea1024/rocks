#include "ControlRigComponentScene.h"

#include <Base/InitializerList.h>

// 다시 만들다 실패한 rig다. 계층이 반만 만들어졌으므로 요소의 번호를 쓰지 못한다
// (Docs/Design/ControlRig 12.3절).
namespace rocks::test {
namespace control_rig_component_rebuild_tests_file {

using namespace control_rig_component_fixture;

constexpr int32 Making = 1;

enum class Failure : uint8 {
    None,
    Limit,
    Memory
};

// 만들기가 본 tip을 더하는 rig다. failure면 더하기 전에 멈춘다.
struct RebuildScene : ComponentScene {
    RebuildScene() noexcept {
        Bone("arm", NoElement, At(0.0, 0.0, 10.0));
        On(RigEvent::Construction, Making);
        action = [](ComponentScene& scene, RigExecutionContext& context, int32) noexcept {
            auto& self = static_cast<RebuildScene&>(scene);
            if (self.failure == Failure::Limit) {
                CHECK(!context.Spend(1000000));
                return;
            }

            if (self.failure == Failure::Memory) {
                context.Fail(RigNodeError::OutOfMemory);
                return;
            }

            RigHierarchyBuilder added(context.Hierarchy());
            CHECK(added.AddBone(self.Text("tip"), 0, At(5.0, 0.0, 0.0)));
        };
    }

    Failure failure = Failure::None;
};

TEST(ControlRigComponentRebuild_AFailureStopsTheFrameUntilItIsMadeAgain) {
    for (const Failure failure : {Failure::Limit, Failure::Memory}) {
        RebuildScene scene;
        REQUIRE(scene.Start());
        const ObjectHandle part = scene.AddPart(scene.actor, "Part");
        (void)scene.Link(scene.Output("Part", RigElementKind::Bone, "tip"));
        scene.Step(2);
        const Transform3d place = At(5.0, 0.0, 10.0);
        REQUIRE(NearTransform(scene.Place(part), place));

        scene.failure = failure;
        scene.With([](ControlRigComponent& rig) noexcept { rig.RequestConstruction(); });
        // 앞의 번호로 짧아진 계층을 읽지 않는다. 출력은 그대로 남는다.
        scene.Step(3);
        CHECK(scene.State(0) == ControlRigLinkState::NotReady);
        CHECK(NearTransform(scene.Place(part), place));
        scene.With([&](ControlRigComponent& rig) noexcept {
            const RigElementKey arm{RigElementKind::Bone, scene.Text("arm")};
            CHECK(rig.ElementTransform(arm, ControlRigSpace::Component).Error() ==
                  ErrorCode::NotReady);
            CHECK(rig.SetElementTransform(arm, Transform(), ControlRigSpace::Component).Error() ==
                  ErrorCode::NotReady);
        });

        scene.failure = Failure::None;
        scene.With([](ControlRigComponent& rig) noexcept { rig.RequestConstruction(); });
        scene.Put(part, At(0.0, 0.0, 0.0));
        scene.Step();
        CHECK(scene.State(0) == ControlRigLinkState::Linked);
        CHECK(NearTransform(scene.Place(part), place));
    }
}

} // namespace control_rig_component_rebuild_tests_file
} // namespace rocks::test
