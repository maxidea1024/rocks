#include "../../MotionWarpingWorld/Tests/WarpWarningLog.h"
#include "ControlRigMeshScene.h"

#include <Base/InitializerList.h>

// 메시와 이을 수 없는 까닭과, 저절로 돌아오는 것이다(Docs/Design/ControlRig 12.2절).
namespace rocks::test {
namespace control_rig_mesh_link_state_tests_file {

using namespace control_rig_mesh_fixture;
using motion_warping_fixture::WarpWarningLog;
using State = ControlRigLinkState;

struct StateScene : MeshScene {
    StateScene() noexcept {
        Bone("arm", NoElement, At(1.0, 2.0, 3.0));
    }

    bool Start() noexcept {
        if (!MeshScene::Start()) {
            return false;
        }

        body = AddMesh(actor, "Body");
        return log.ready && !body.IsNull();
    }

    ControlRigLink BoneOutput(StringView part, StringView bone) noexcept {
        ControlRigLink link = Output(part, RigElementKind::Bone, "arm");
        link.bone = Text(bone);
        link.space = ControlRigLinkSpace::Component;
        return link;
    }

    WarpWarningLog log;
    ObjectHandle body;
};

TEST(ControlRigMeshLinkState_NeedsASkeletalMesh) {
    StateScene scene;
    REQUIRE(scene.Start());
    (void)scene.AddPart(scene.actor, "Part");
    (void)scene.LinkMesh(scene.MeshOutput("Part"));
    (void)scene.LinkMesh(scene.MeshInput("Nothing"));
    (void)scene.Link(scene.BoneOutput("Part", "arm"));
    scene.Step(3);
    CHECK(scene.MeshState(0) == State::NotSkeletalMesh);
    CHECK(scene.MeshState(1) == State::MissingComponent);
    CHECK(scene.State(0) == State::NotSkeletalMesh);
    CHECK(scene.log.Count("bones and curves need a skeletal mesh component") == 2);
    CHECK(scene.log.Count("the actor has no scene component with this name") == 1);
}

// 메시를 읽는 동안에는 말없이 기다린다.
TEST(ControlRigMeshLinkState_WaitsForTheMesh) {
    StateScene scene;
    REQUIRE(scene.Start());
    const ObjectHandle late = scene.AddEmptyMesh(scene.actor, "Late");
    (void)scene.LinkMesh(scene.MeshOutput("Late"));
    (void)scene.LinkMesh(scene.MeshInput("Late"));
    (void)scene.Link(scene.BoneOutput("Late", "hand"));
    scene.Step(2);
    CHECK((scene.MeshState(0) == State::WaitingForMesh && scene.State(0) == State::WaitingForMesh));
    CHECK(scene.MeshState(1) == State::WaitingForMesh);
    CHECK(scene.log.Count("is not used") == 0);
    REQUIRE(scene.UseMesh(late, HeroMesh, scene.kit.Make(MeshScene::Bones())));
    scene.Step(2);
    CHECK((scene.MeshState(0) == State::Linked && scene.State(0) == State::Linked));
    CHECK(IsNear(scene.MeshBone(late, "arm"), At(1.0, 2.0, 3.0)));
}

TEST(ControlRigMeshLinkState_NamesThatDoNotMatch) {
    StateScene scene;
    REQUIRE(scene.Start());
    const MeshBoneSpec bones[] = {{"base", At(0.0, 0.0, 9.0)}};
    const ObjectHandle other = scene.AddEmptyMesh(scene.actor, "Other");
    REQUIRE(scene.UseMesh(other, OtherMesh, scene.kit.Make(Span<const MeshBoneSpec>(bones))));
    (void)scene.LinkMesh(scene.MeshOutput("Other"));
    (void)scene.LinkMesh(scene.MeshInput("Other"));
    (void)scene.Link(scene.BoneOutput("Body", "tail"));
    scene.Step(3);
    CHECK((scene.MeshState(0) == State::NothingInCommon));
    CHECK(scene.State(0) == State::MissingBone);
    CHECK(scene.log.Count("no bone or curve of the mesh has the name of a rig element") >= 1);
    CHECK(scene.log.Count("the mesh has no such bone") == 1);
    CHECK((scene.SourceOf(other).IsNull() && scene.SourceOf(scene.body).IsNull()));
    // 이름이 맞는 메시로 바꾸면 이어진다.
    REQUIRE(scene.UseMesh(other, HeroMesh, scene.kit.Make(MeshScene::Bones())));
    scene.Step(2);
    CHECK(scene.MeshState(0) == State::Linked);
}

// 자세를 주는 메시는 읽지 않는다. 제 결과를 다시 읽게 된다.
TEST(ControlRigMeshLinkState_DoesNotReadItsOwnPose) {
    StateScene scene;
    REQUIRE(scene.Start());
    (void)scene.LinkMesh(scene.MeshInput("Body"));
    (void)scene.LinkMesh(scene.MeshOutput("Body"));
    scene.Step(3);
    CHECK((scene.MeshState(0) == State::ReadsOwnPose && scene.MeshState(1) == State::Linked));
    CHECK(scene.log.Count("would read its own result") == 1);
    CHECK(IsNear(scene.MeshBone(scene.body, "arm"), At(1.0, 2.0, 3.0)));
    // 출력을 끊으면 읽는다.
    scene.With([](ControlRigComponent& rig) noexcept { CHECK(rig.RemoveMeshLink(1)); });
    scene.Step(2);
    CHECK(scene.MeshState(0) == State::Linked);
    CHECK(IsNear(scene.Element(RigElementKind::Bone, "arm"), MeshScene::Reference(2)));
}

// 먼저 잡은 컴포넌트가 이긴다. 놓으면 기다리던 것이 잡는다.
TEST(ControlRigMeshLinkState_OneComponentPosesAMesh) {
    StateScene scene;
    REQUIRE(scene.Start());
    (void)scene.LinkMesh(scene.MeshOutput("Body"));
    scene.Step();
    const ObjectHandle second = scene.AddRig(scene.actor, "Second");
    scene.WithRig(second, [&](ControlRigComponent& rig) noexcept {
        CHECK(rig.AddMeshLink(scene.MeshOutput("Body")));
    });
    const auto stateOfSecond = [&]() noexcept {
        State state = State::NotReady;
        scene.WithRig(
            second, [&](const ControlRigComponent& rig) noexcept { state = rig.MeshLinkState(0); });
        return state;
    };
    scene.Step(3);
    CHECK((stateOfSecond() == State::PosedByAnother && scene.MeshState(0) == State::Linked));
    CHECK(scene.log.Count("another component poses the mesh") == 1);
    scene.With([](ControlRigComponent& rig) noexcept { CHECK(rig.SetEnabled(false)); });
    scene.Step(2);
    CHECK((stateOfSecond() == State::Linked && scene.SourceOf(scene.body) == second));
}

TEST(ControlRigMeshLinkState_FollowersKeepTheirLeader) {
    StateScene scene;
    REQUIRE(scene.Start());
    const ObjectHandle follower = scene.AddMesh(scene.actor, "Follower", scene.body);
    const auto follow = [&](ObjectHandle leader) noexcept {
        scene.WithMesh(follower, [&](SkeletalMeshComponent& mesh) noexcept {
            CHECK(mesh.SetLeaderPoseComponent(leader));
        });
    };
    follow(scene.body);
    (void)scene.LinkMesh(scene.MeshOutput("Follower"));
    scene.Step(3);
    CHECK(scene.MeshState(0) == State::FollowsAnotherMesh);
    CHECK(scene.log.Count("the mesh follows the pose of another mesh") == 1);
    follow({});
    scene.Step(2);
    CHECK(scene.MeshState(0) == State::Linked);
}

// 본이나 소켓에 붙은 rig가 그 메시를 움직이면 제 자리가 제 결과에 따라 움직인다.
TEST(ControlRigMeshLinkState_RigOnABoneOfItsMesh) {
    StateScene scene;
    REQUIRE(scene.Start());
    const auto attach = [&](StringView socket) noexcept {
        scene.WithScene(scene.component, [&](SceneComponent& rig) noexcept {
            CHECK(rig.AttachTo(scene.body, AttachmentRules::KeepRelativeTransform(), socket));
        });
    };
    attach("grip");
    (void)scene.LinkMesh(scene.MeshOutput("Body"));
    (void)scene.Link(scene.BoneOutput("Body", "hand"));
    scene.Step(3);
    CHECK((scene.MeshState(0) == State::AttachedToBone && scene.State(0) == State::AttachedToBone));
    CHECK(scene.log.Count("attach it to the mesh itself") == 2);
    CHECK(scene.SourceOf(scene.body).IsNull());
    attach({});
    scene.Step(2);
    CHECK((scene.MeshState(0) == State::Linked && scene.State(0) == State::Linked));
}

// 다른 메시를 따르는 메시는 그 메시의 자세를 보인다. 그것도 제 결과다.
TEST(ControlRigMeshLinkState_DoesNotReadItsOwnPoseThroughAFollower) {
    StateScene scene;
    REQUIRE(scene.Start());
    const ObjectHandle follower = scene.AddMesh(scene.actor, "Follower", scene.body);
    scene.WithMesh(follower, [&](SkeletalMeshComponent& mesh) noexcept {
        CHECK(mesh.SetLeaderPoseComponent(scene.body));
    });
    (void)scene.LinkMesh(scene.MeshInput("Follower"));
    (void)scene.LinkMesh(scene.MeshOutput("Body"));
    scene.Step(3);
    CHECK((scene.MeshState(0) == State::ReadsOwnPose && scene.MeshState(1) == State::Linked));
    CHECK(IsNear(scene.MeshBone(scene.body, "arm"), At(1.0, 2.0, 3.0)));
}

// 자세를 주는 메시의 소켓에 붙은 출력은 부모 기준으로만 쓴다.
TEST(ControlRigMeshLinkState_OutputOnABoneOfAPosedMesh) {
    StateScene scene;
    REQUIRE(scene.Start());
    const ObjectHandle part = scene.AddPart(scene.actor, "Part");
    scene.WithScene(part, [&](SceneComponent& value) noexcept {
        CHECK(value.AttachTo(scene.body, AttachmentRules::KeepRelativeTransform(),
                             StringView("grip")));
    });
    ControlRigLink link = scene.Output("Part", RigElementKind::Bone, "arm");
    link.space = ControlRigLinkSpace::World;
    (void)scene.Link(link);
    // 자세를 주는 줄이 뒤에 있어도 먼저 본다.
    (void)scene.Link(scene.BoneOutput("Body", "arm"));
    scene.Step();
    CHECK((scene.State(0) == State::AttachedToBone && scene.State(1) == State::Linked));
    CHECK(scene.log.Count("attached to a bone or socket") == 1);
    link.space = ControlRigLinkSpace::Component;
    scene.With([&](ControlRigComponent& rig) noexcept {
        const ControlRigLink links[] = {link, scene.BoneOutput("Body", "arm")};
        CHECK(rig.SetLinks(Span<const ControlRigLink>(links)));
    });
    scene.Step(2);
    CHECK((scene.State(0) == State::Linked && scene.State(1) == State::Linked));
    CHECK(IsNear(scene.Relative(part), At(1.0, 2.0, 3.0)));
}

} // namespace control_rig_mesh_link_state_tests_file
} // namespace rocks::test
