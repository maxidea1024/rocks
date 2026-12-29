#include "../../MotionWarpingWorld/Tests/WarpWarningLog.h"
#include "ControlRigMeshScene.h"

#include <Base/InitializerList.h>

// rig가 스켈레탈 메시의 자세를 정하는 것이다(Docs/Design/ControlRig 12.2, 12.4절).
namespace rocks::test {
namespace control_rig_mesh_output_tests_file {

using namespace control_rig_mesh_fixture;
using motion_warping_fixture::WarpWarningLog;

// 본 spine, arm과 커브 smile을 프레임마다 spine, arm, smile의 값으로 놓는 rig다.
struct PosingScene : MeshScene {
    PosingScene() noexcept {
        Bone("spine", NoElement, At(0.0, 0.0, 0.0));
        Bone("arm", NoElement, At(0.0, 0.0, 0.0));
        CHECK(builder.AddCurve(Text("smile")));
        On(RigEvent::Forward, 1);
        action = [](ComponentScene& scene, RigExecutionContext& context, int32) noexcept {
            auto& self = static_cast<PosingScene&>(scene);
            RigHierarchy& rig = context.Hierarchy();
            CHECK(rig.SetTransform(0, self.spine, RigSpace::Global));
            CHECK(rig.SetTransform(1, self.arm, RigSpace::Global));
            (void)rig.SetCurveValue(rig.Find({RigElementKind::Curve, self.Text("smile")}),
                                    self.smile);
        };
    }

    bool Start() noexcept {
        if (!MeshScene::Start()) {
            return false;
        }

        body = AddMesh(actor, "Body");
        return !body.IsNull();
    }

    // spine, arm과 그 아래의 hand가 rig가 정한 자리에 있는지다.
    bool IsPosed() noexcept {
        return IsNear(MeshBone(body, "spine"), spine) && IsNear(MeshBone(body, "arm"), arm) &&
               IsNear(MeshBone(body, "hand"), PlaceRigTransform(Bones()[3].local, arm));
    }

    Transform3d spine = Turned(0.0, 10.0, 0.0, 5.0);
    Transform3d arm = Turned(15.0, -40.0, 0.0, 60.0);
    double smile = 0.5;
    ObjectHandle body;
};

TEST(ControlRigMeshOutput_PosesBonesAndCurvesWithTheSameName) {
    PosingScene scene;
    REQUIRE(scene.Start());
    scene.Step();
    CHECK(scene.IsAtReference(scene.body));
    (void)scene.LinkMesh(scene.MeshOutput("Body"));
    scene.Step();
    CHECK(scene.MeshState(0) == ControlRigLinkState::Linked);
    CHECK(scene.SourceOf(scene.body) == scene.component);
    CHECK(scene.IsPosed());
    CHECK(IsNear(scene.MeshBone(scene.body, "root"), At(0.0, 0.0, 0.0)));
    CHECK(math::Abs(scene.MeshCurve(scene.body, "smile") - 0.5f) < 1.0e-6f);
    CHECK(scene.MeshCurve(scene.body, "tint") < 0.0f);
}

// 화면이 없는 서버다. 본을 계산하는 메시(소켓으로 판정하는 것)만 자세를 받고, 화면이 생기면 보인다.
TEST(ControlRigMeshOutput_OnADedicatedServer) {
    for (const bool refreshesBones : {false, true}) {
        PosingScene scene;
        REQUIRE(scene.Start());
        scene.world->SetDedicatedServer(true);
        const ObjectHandle part = scene.AddPart(scene.actor, "Part");
        scene.WithMesh(scene.body, [&](SkeletalMeshComponent& mesh) noexcept {
            mesh.SetVisibilityBasedPoseTick(
                refreshesBones ? VisibilityBasedPoseTick::AlwaysTickPoseAndRefreshBones
                               : VisibilityBasedPoseTick::AlwaysTickPose);
        });
        (void)scene.LinkMesh(scene.MeshOutput("Body"));
        (void)scene.Link(scene.Output("Part", RigElementKind::Bone, "arm"));
        for (int frame = 0; frame < 3; ++frame) {
            scene.arm.translation.z += 5.0;
            scene.Step();
            CHECK(scene.MeshState(0) == ControlRigLinkState::Linked);
            CHECK(IsNear(scene.Place(part), scene.arm));
            CHECK(!refreshesBones || scene.IsPosed());
        }

        scene.world->SetDedicatedServer(false);
        scene.Step();
        CHECK(scene.IsPosed());
    }
}

// 프레임마다 다른 자세가 그 프레임에 보인다. 컴포넌트를 만든 순서는 상관없다.
TEST(ControlRigMeshOutput_ShowsThePoseOfTheSameFrame) {
    PosingScene scene;
    REQUIRE(scene.Start());
    ControlRigMeshLink link = scene.MeshOutput("Body");
    link.space = ControlRigLinkSpace::World;
    (void)scene.LinkMesh(link);
    scene.Step();
    for (int frame = 1; frame <= 6; ++frame) {
        scene.arm = At(10.0 * frame, 0.0, 3.0);
        scene.smile = 0.1 * frame;
        scene.Put(scene.RootOf(scene.actor), Turned(0.0, 25.0 * frame, 0.0, 100.0 * frame));
        scene.Step();
        const Transform3d place = PlaceRigTransform(scene.arm, scene.Place(scene.component));
        CHECK(NearTransform(scene.MeshBoneInWorld(scene.body, "arm"), place, 1.0e-2));
        CHECK(math::Abs(scene.MeshCurve(scene.body, "smile") - 0.1f * frame) < 1.0e-5f);
    }
}

// Component 공간은 rig와 메시가 떨어져 있어도 기준 자리가 같다. World 공간은 세계의 자리가 같다.
TEST(ControlRigMeshOutput_Spaces) {
    for (const auto space : {ControlRigLinkSpace::Component, ControlRigLinkSpace::World}) {
        PosingScene scene;
        REQUIRE(scene.Start());
        ControlRigMeshLink link = scene.MeshOutput("Body");
        link.space = space;
        (void)scene.LinkMesh(link);
        scene.Put(scene.component, Turned(0.0, 90.0, 0.0, 30.0));
        Transform3d place = Turned(0.0, -45.0, 0.0, -80.0);
        place.scale = Vec3d::Splat(2.0);
        scene.Put(scene.body, place);
        scene.Step(2);
        if (space == ControlRigLinkSpace::Component) {
            CHECK(scene.IsPosed());
            continue;
        }

        const Transform3d rig = scene.Place(scene.component);
        CHECK(NearTransform(scene.MeshBoneInWorld(scene.body, "arm"),
                            PlaceRigTransform(scene.arm, rig), 1.0e-2));
        // 풀 것이 없는 프레임에도 메시가 움직이면 다시 맞춘다.
        scene.With(
            [](ControlRigComponent& value) noexcept { value.evaluatesOnlyWhenMoved = true; });
        scene.Step();
        scene.Put(scene.body, At(500.0, 0.0, 0.0));
        scene.Step();
        CHECK(NearTransform(scene.MeshBoneInWorld(scene.body, "arm"),
                            PlaceRigTransform(scene.arm, rig), 1.0e-2));
    }
}

// 한 본만 다른 이름으로 잇는다. 나머지는 기준 자세다.
TEST(ControlRigMeshOutput_LinksOneBone) {
    PosingScene scene;
    REQUIRE(scene.Start());
    ControlRigLink link = scene.Output("Body", RigElementKind::Bone, "arm");
    link.bone = scene.Text("hand");
    link.space = ControlRigLinkSpace::Component;
    link.offset = At(0.0, 0.0, 7.0).ToTransform();
    (void)scene.Link(link);
    scene.Step(2);
    CHECK(scene.State(0) == ControlRigLinkState::Linked);
    CHECK(IsNear(scene.MeshBone(scene.body, "arm"), MeshScene::Reference(2)));
    CHECK(IsNear(scene.MeshBone(scene.body, "hand"),
                 PlaceRigTransform(At(0.0, 0.0, 7.0), scene.arm)));
    // 컴포넌트는 움직이지 않는다.
    CHECK(IsNear(scene.Relative(scene.body), At(0.0, 0.0, 0.0)));
}

TEST(ControlRigMeshOutput_LinksOneCurve) {
    PosingScene scene;
    REQUIRE(scene.Start());
    ControlRigLink link = scene.Output("Body", RigElementKind::Curve, "smile");
    (void)scene.Link(link);
    link.bone = scene.Text("tint");
    link.weight = 0.5f;
    (void)scene.Link(link);
    scene.Step(2);
    CHECK(math::Abs(scene.MeshCurve(scene.body, "smile") - 0.5f) < 1.0e-6f);
    CHECK(math::Abs(scene.MeshCurve(scene.body, "tint") - 0.25f) < 1.0e-6f);
    CHECK(scene.IsAtReference(scene.body));
}

// 본 하나의 잇기가 메시 잇기를 이긴다. 가중이 0이면 그 본은 기준 자세로 남는다.
TEST(ControlRigMeshOutput_LinksWinOverMeshLinks) {
    PosingScene scene;
    REQUIRE(scene.Start());
    (void)scene.LinkMesh(scene.MeshOutput("Body"));
    ControlRigLink link = scene.Output("Body", RigElementKind::Bone, "spine");
    link.bone = scene.Text("arm");
    link.space = ControlRigLinkSpace::Component;
    (void)scene.Link(link);
    scene.Step(2);
    CHECK(IsNear(scene.MeshBone(scene.body, "arm"), scene.spine));
    CHECK(IsNear(scene.MeshBone(scene.body, "spine"), scene.spine));
    link.weight = 0.0f;
    scene.With([&](ControlRigComponent& rig) noexcept {
        CHECK(rig.SetLinks(Span<const ControlRigLink>(&link, 1)));
    });
    scene.Step();
    CHECK(IsNear(scene.MeshBone(scene.body, "arm"),
                 PlaceRigTransform(MeshScene::Bones()[2].local, scene.spine)));
}

// 뒤의 메시 잇기가 앞의 것을 이긴다.
TEST(ControlRigMeshOutput_LaterMeshLinksWin) {
    PosingScene scene;
    REQUIRE(scene.Start());
    scene.Put(scene.component, At(100.0, 0.0, 0.0));
    ControlRigMeshLink link = scene.MeshOutput("Body");
    (void)scene.LinkMesh(link);
    link.space = ControlRigLinkSpace::World;
    (void)scene.LinkMesh(link);
    scene.Step(2);
    CHECK(IsNear(scene.MeshBoneInWorld(scene.body, "spine"),
                 PlaceRigTransform(scene.spine, At(100.0, 0.0, 0.0))));
    CHECK(scene.MeshState(0) == ControlRigLinkState::Linked);
}

// 가중이 모두 0이면 메시의 재생을 바꾸지 않는다.
TEST(ControlRigMeshOutput_ZeroWeightLeavesTheMeshAlone) {
    PosingScene scene;
    REQUIRE(scene.Start());
    ControlRigLink link = scene.Output("Body", RigElementKind::Bone, "arm");
    link.bone = scene.Text("arm");
    link.weight = 0.0f;
    (void)scene.Link(link);
    scene.Step(2);
    CHECK(scene.SourceOf(scene.body).IsNull());
    CHECK(scene.IsAtReference(scene.body));
}

// 끊거나, 끄거나, 지우면 메시가 하던 재생을 한다.
TEST(ControlRigMeshOutput_ReleasesTheMesh) {
    PosingScene scene;
    REQUIRE(scene.Start());
    (void)scene.LinkMesh(scene.MeshOutput("Body"));
    const auto isReleased = [&]() noexcept {
        scene.Step();
        return scene.SourceOf(scene.body).IsNull() && scene.IsAtReference(scene.body);
    };
    const auto isPosed = [&]() noexcept {
        scene.Step();
        return scene.SourceOf(scene.body) == scene.component && scene.IsPosed();
    };
    CHECK(isPosed());
    scene.With([](ControlRigComponent& rig) noexcept { CHECK(rig.RemoveMeshLink(0)); });
    CHECK(isReleased());
    (void)scene.LinkMesh(scene.MeshOutput("Body"));
    CHECK(isPosed());
    scene.With([](ControlRigComponent& rig) noexcept { CHECK(rig.SetEnabled(false)); });
    CHECK(isReleased());
    scene.With([](ControlRigComponent& rig) noexcept { CHECK(rig.SetEnabled(true)); });
    CHECK(isPosed());
    scene.With([](ControlRigComponent& rig) noexcept {
        detail::ControlRigComponentTestAccess::Stop(rig);
    });
    CHECK(isReleased());
}

TEST(ControlRigMeshOutput_DestroyingTheRigReleasesTheMesh) {
    PosingScene scene;
    REQUIRE(scene.Start());
    (void)scene.LinkMesh(scene.MeshOutput("Body"));
    scene.Step();
    REQUIRE(scene.SourceOf(scene.body) == scene.component);
    CHECK(scene.world->DestroyComponent(scene.component));
    scene.Step(2);
    CHECK(scene.SourceOf(scene.body).IsNull());
    CHECK(scene.IsAtReference(scene.body));
}

// 본의 수와 차례가 다른 메시로 바꾸어도 이름으로 다시 잇는다.
TEST(ControlRigMeshOutput_FollowsAChangedMesh) {
    PosingScene scene;
    REQUIRE(scene.Start());
    (void)scene.LinkMesh(scene.MeshOutput("Body"));
    scene.Step();
    const MeshBoneSpec bones[] = {{"base", At(0.0, 0.0, 9.0)}, {"arm", At(1.0, 0.0, 0.0)}};
    REQUIRE(scene.UseMesh(scene.body, OtherMesh, scene.kit.Make(Span<const MeshBoneSpec>(bones))));
    scene.Step(2);
    CHECK(scene.MeshState(0) == ControlRigLinkState::Linked);
    CHECK(scene.SourceOf(scene.body) == scene.component);
    CHECK(IsNear(scene.MeshBone(scene.body, "base"), At(0.0, 0.0, 9.0)));
    CHECK(IsNear(scene.MeshBone(scene.body, "arm"), scene.arm));
}

TEST(ControlRigMeshOutput_UnusablePlacesWarnOnce) {
    PosingScene scene;
    WarpWarningLog log;
    REQUIRE((scene.Start() && log.ready));
    (void)scene.LinkMesh(scene.MeshOutput("Body"));
    scene.Step();
    const Transform3d arm = scene.arm;
    scene.arm = At(1.0e300, 0.0, 0.0);
    scene.Step(3);
    CHECK(scene.MeshState(0) == ControlRigLinkState::UnusableTransform);
    CHECK(log.Count("its transform cannot be used") == 1);
    CHECK(IsNear(scene.MeshBone(scene.body, "arm"),
                 PlaceRigTransform(MeshScene::Bones()[2].local, scene.spine)));
    scene.arm = arm;
    scene.Step();
    CHECK(scene.MeshState(0) == ControlRigLinkState::Linked);
    CHECK(scene.IsPosed());
}

// rig의 결과를 읽는 다른 메시도 같은 프레임의 것을 본다.
TEST(ControlRigMeshOutput_RigAttachedToItsMesh) {
    PosingScene scene;
    REQUIRE(scene.Start());
    scene.WithScene(scene.component, [&](SceneComponent& rig) noexcept {
        CHECK(rig.AttachTo(scene.body, AttachmentRules::KeepRelativeTransform()));
    });
    ControlRigMeshLink link = scene.MeshOutput("Body");
    link.space = ControlRigLinkSpace::World;
    (void)scene.LinkMesh(link);
    scene.Step();
    for (int frame = 1; frame <= 4; ++frame) {
        scene.arm = At(12.0 * frame, 0.0, 0.0);
        scene.Put(scene.body, Turned(0.0, 30.0 * frame, 0.0, 50.0 * frame));
        scene.Step();
        CHECK(scene.MeshState(0) == ControlRigLinkState::Linked);
        CHECK(scene.IsPosed());
    }
}

// 도중에 할당이 실패해도 앞의 자세가 남고, 다음 프레임에 맞는다.
TEST(ControlRigMeshOutput_SurvivesAllocationFailures) {
    for (uint32 attempt = 1; attempt <= 40; ++attempt) {
        PosingScene scene;
        REQUIRE(scene.Start());
        scene.Step();
        (void)scene.LinkMesh(scene.MeshOutput("Body"));
        scene.objects.FailOnAttempt(attempt);
        (void)scene.world->Tick(FrameSeconds);
        scene.objects.DisableFailure();
        scene.Step(2);
        CHECK(scene.MeshState(0) == ControlRigLinkState::Linked);
        CHECK(scene.IsPosed());
        // 순서의 간선을 잃었으면 바뀐 자세가 한 프레임 늦다.
        scene.arm = At(static_cast<double>(attempt), 3.0, 70.0);
        scene.Step();
        CHECK(scene.IsPosed());
    }
}

} // namespace control_rig_mesh_output_tests_file
} // namespace rocks::test
