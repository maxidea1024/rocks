#include "ControlRigMeshScene.h"

#include <Base/InitializerList.h>

// 스켈레탈 메시의 자세를 rig가 읽는 것과 기준 메시다(Docs/Design/ControlRig 12.1, 12.2절).
namespace rocks::test {
namespace control_rig_mesh_input_tests_file {

using namespace control_rig_mesh_fixture;

// 메시의 본과 이름이 같은 본 spine, arm, hand와 커브 smile, 컨트롤 hook이 있는 rig다. 푼 수를 센다.
struct ReadingScene : MeshScene {
    ReadingScene() noexcept {
        for (const StringView name : {"spine", "arm", "hand"}) {
            Bone(Text(name), NoElement, At(0.0, 0.0, 0.0));
        }

        Control("hook", NoElement, RigControlType::Transform);
        CHECK(builder.AddCurve(Text("smile")));
        On(RigEvent::Forward, 1);
        action = [](ComponentScene& scene, RigExecutionContext&, int32) noexcept {
            ++static_cast<ReadingScene&>(scene).solves;
        };
    }

    bool Start() noexcept {
        if (!MeshScene::Start()) {
            return false;
        }

        body = AddMesh(actor, "Body");
        poser = AddPart(actor, "Poser");
        return !body.IsNull() && !poser.IsNull();
    }

    // 메시의 자세를 정하고 두 프레임을 돌린다. 첫 프레임에 메시가 새 자세가 된다.
    void Show(const Transform3d& arm, float smile = 0.0f,
              const Transform3d& hand = At(10.0, 0.0, 0.0)) noexcept {
        const Transform3d local[] = {At(1.0, 0.0, 0.0), At(0.0, 0.0, 40.0), arm, hand};
        Pose(body, poser, Span<const Transform3d>(local), smile);
        Step(2);
    }

    bool Reads(StringView bone) noexcept {
        return IsNear(Element(RigElementKind::Bone, bone), MeshBone(body, bone));
    }

    int Ran(int frames = 1) noexcept {
        const int before = solves;
        Step(frames);
        return solves - before;
    }

    ObjectHandle body;
    ObjectHandle poser;
    int solves = 0;
};

TEST(ControlRigMeshInput_ReadsBonesAndCurvesWithTheSameName) {
    ReadingScene scene;
    REQUIRE(scene.Start());
    (void)scene.LinkMesh(scene.MeshInput("Body"));
    for (const double yaw : {20.0, -65.0}) {
        scene.Show(Turned(0.0, yaw, 0.0, 25.0), static_cast<float>(yaw / 100.0));
        CHECK(scene.MeshState(0) == ControlRigLinkState::Linked);
        CHECK(IsNear(scene.MeshBone(scene.body, "arm"),
                     PlaceRigTransform(Turned(0.0, yaw, 0.0, 25.0), At(1.0, 0.0, 40.0))));
        CHECK((scene.Reads("spine") && scene.Reads("arm") && scene.Reads("hand")));
        CHECK(math::Abs(scene.Curve("smile") - yaw / 100.0) < 1.0e-6);
    }
}

TEST(ControlRigMeshInput_WorldSpaceReadsThePlaceInTheWorld) {
    ReadingScene scene;
    REQUIRE(scene.Start());
    ControlRigMeshLink link = scene.MeshInput("Body");
    link.space = ControlRigLinkSpace::World;
    (void)scene.LinkMesh(link);
    scene.Put(scene.component, Turned(0.0, 90.0, 0.0, 30.0));
    scene.Put(scene.body, Turned(0.0, -20.0, 0.0, 400.0));
    scene.Show(Turned(0.0, 10.0, 0.0, 25.0));
    CHECK(NearTransform(
        PlaceRigTransform(scene.Element(RigElementKind::Bone, "arm"), scene.Place(scene.component)),
        scene.MeshBoneInWorld(scene.body, "arm"), 1.0e-2));
}

// 이번 LOD에서 계산하지 않는 본은 기준 자세로 조상을 따른다.
TEST(ControlRigMeshInput_BonesTheLodDropsFollow) {
    ReadingScene scene;
    REQUIRE(scene.Start());
    REQUIRE(scene.UseMesh(scene.body, OtherMesh, scene.kit.Make(MeshScene::Bones(), 3)));
    (void)scene.LinkMesh(scene.MeshInput("Body"));
    const Transform3d arm = Turned(0.0, 50.0, 0.0, 25.0);
    // 계산하지 않는 hand에 준 값은 쓰이지 않는다.
    scene.Show(arm, 0.0f, At(77.0, 5.0, 0.0));
    const Transform3d place = PlaceRigTransform(arm, At(1.0, 0.0, 40.0));
    CHECK(IsNear(scene.Element(RigElementKind::Bone, "arm"), place));
    CHECK(IsNear(scene.Element(RigElementKind::Bone, "hand"),
                 PlaceRigTransform(MeshScene::Bones()[3].local, place)));
}

// 본 하나를 컨트롤에 잇는다. 가중만큼 섞고, 메시 잇기보다 이긴다.
TEST(ControlRigMeshInput_LinksOneBone) {
    ReadingScene scene;
    REQUIRE(scene.Start());
    ControlRigLink link = scene.Input("Body", RigElementKind::Control, "hook");
    link.bone = scene.Text("hand");
    link.space = ControlRigLinkSpace::Component;
    link.weight = 0.5f;
    (void)scene.Link(link);
    link.element = scene.Text("spine");
    link.elementKind = RigElementKind::Bone;
    link.weight = 1.0f;
    (void)scene.Link(link);
    (void)scene.LinkMesh(scene.MeshInput("Body"));
    scene.Show(At(25.0, 0.0, 0.0));
    CHECK((scene.State(0) == ControlRigLinkState::Linked &&
           scene.State(1) == ControlRigLinkState::Linked));
    const Transform3d hand = scene.MeshBone(scene.body, "hand");
    CHECK(IsNear(scene.Element(RigElementKind::Control, "hook"), At(18.0, 0.0, 20.0)));
    CHECK(IsNear(scene.Element(RigElementKind::Bone, "spine"), hand));
    CHECK(scene.Reads("arm"));
}

TEST(ControlRigMeshInput_LinksOneCurve) {
    ReadingScene scene;
    REQUIRE(scene.Start());
    ControlRigLink link = scene.Input("Body", RigElementKind::Curve, "smile");
    link.weight = 0.25f;
    (void)scene.Link(link);
    scene.Show(At(25.0, 0.0, 0.0), 0.8f);
    scene.Step(5);
    // 여러 프레임이 지나도 쌓이지 않는다.
    CHECK(math::Abs(scene.Curve("smile") - 0.2) < 1.0e-6);
}

// 먼저 온 메시 잇기의 요소를 뒤의 것이 가져간다. 나머지는 앞의 것이 넣는다.
TEST(ControlRigMeshInput_LaterMeshLinksWin) {
    ReadingScene scene;
    REQUIRE(scene.Start());
    const MeshBoneSpec bones[] = {{"base", At(0.0, 0.0, 9.0)}, {"arm", At(1.0, 0.0, 0.0)}};
    const ObjectHandle other = scene.AddEmptyMesh(scene.actor, "Other");
    REQUIRE(scene.UseMesh(other, OtherMesh, scene.kit.Make(Span<const MeshBoneSpec>(bones))));
    (void)scene.LinkMesh(scene.MeshInput("Body"));
    (void)scene.LinkMesh(scene.MeshInput("Other"));
    scene.Show(At(25.0, 0.0, 0.0));
    CHECK(scene.Reads("spine"));
    CHECK(IsNear(scene.Element(RigElementKind::Bone, "arm"), At(1.0, 0.0, 9.0)));
}

TEST(ControlRigMeshInput_SolvesOnlyWhenThePoseMoves) {
    ReadingScene scene;
    REQUIRE(scene.Start());
    (void)scene.LinkMesh(scene.MeshInput("Body"));
    scene.With([](ControlRigComponent& rig) noexcept { rig.evaluatesOnlyWhenMoved = true; });
    scene.Show(At(25.0, 0.0, 0.0), 0.5f);
    CHECK(scene.Ran(3) == 0);
    scene.solves = 0;
    scene.Show(At(26.0, 0.0, 0.0), 0.5f);
    CHECK((scene.solves == 1 && scene.Ran(3) == 0));
    scene.solves = 0;
    scene.Show(At(26.0, 0.0, 0.0), 0.6f);
    CHECK((scene.solves == 1 && scene.Ran(3) == 0));
    CHECK(math::Abs(scene.Curve("smile") - 0.6) < 1.0e-6);
}

// 읽는 메시의 자세는 같은 프레임의 것이다.
TEST(ControlRigMeshInput_ReadsThePoseOfTheSameFrame) {
    ReadingScene scene;
    REQUIRE(scene.Start());
    (void)scene.LinkMesh(scene.MeshInput("Body"));
    scene.Show(At(25.0, 0.0, 0.0));
    for (int frame = 1; frame <= 4; ++frame) {
        const Transform3d local[] = {At(0.0, 0.0, 0.0), At(0.0, 0.0, 40.0),
                                     At(5.0 * frame, 0.0, 0.0), At(10.0, 0.0, 0.0)};
        scene.Pose(scene.body, scene.poser, Span<const Transform3d>(local));
        scene.Step();
        CHECK(IsNear(scene.Element(RigElementKind::Bone, "arm"), At(5.0 * frame, 0.0, 40.0)));
    }
}

// 다른 Actor의 메시를 읽어 이 Actor의 메시를 움직인다. 이름을 비우면 루트다.
TEST(ControlRigMeshInput_CopiesToAnotherMesh) {
    ReadingScene scene;
    REQUIRE(scene.Start());
    const ObjectHandle other = scene.AddActor();
    const ObjectHandle source = scene.AddMesh(other, "Source");
    const ObjectHandle poser = scene.AddPart(other, "Poser");
    ControlRigMeshLink link = scene.MeshInput("Source");
    link.usesOtherActor = true;
    link.actor = WeakObjectRef<Actor>(other);
    (void)scene.LinkMesh(link);
    (void)scene.LinkMesh(scene.MeshOutput("Body"));
    const Transform3d local[] = {At(0.0, 0.0, 0.0), Turned(0.0, 15.0, 0.0, 40.0),
                                 Turned(30.0, 0.0, 0.0, 20.0), Turned(0.0, 0.0, 45.0, 10.0)};
    scene.Pose(source, poser, Span<const Transform3d>(local), 0.7f);
    scene.Step(2);
    for (const StringView bone : {"spine", "arm", "hand"}) {
        CHECK(IsNear(scene.MeshBone(scene.body, bone), scene.MeshBone(source, bone)));
    }

    CHECK(math::Abs(scene.MeshCurve(scene.body, "smile") - 0.7f) < 1.0e-6f);
    // rig가 준 자세에는 속성이 없다.
    CHECK((scene.MeshAttributes(source) == 1 && scene.MeshAttributes(scene.body) == 0));
    CHECK(scene.world->DestroyActor(other));
    scene.Step(2);
    CHECK(scene.MeshState(0) == ControlRigLinkState::WaitingForActor);
    CHECK(scene.MeshState(1) == ControlRigLinkState::Linked);
}

// 기준 메시를 적으면 rig의 본이 그 메시의 기준 자세에서 시작한다. 적지 않으면 rig의 것이다.
TEST(ControlRigMeshReference_SetsTheInitialPose) {
    ReadingScene scene;
    REQUIRE(scene.Start());
    (void)scene.LinkMesh(scene.MeshOutput("Body"));
    scene.Step();
    CHECK(IsNear(scene.Element(RigElementKind::Bone, "arm"), At(0.0, 0.0, 0.0)));
    scene.With([&](ControlRigComponent& rig) noexcept { rig.referenceMesh = scene.Text("Body"); });
    scene.Step();
    CHECK(IsNear(scene.Element(RigElementKind::Bone, "arm"), MeshScene::Reference(2)));
    CHECK(IsNear(scene.Element(RigElementKind::Bone, "hand"), MeshScene::Reference(3)));
    // 메시를 바꾸면 다시 맞춘다. 새 메시에 없는 본은 rig의 것이다.
    const MeshBoneSpec bones[] = {{"base", At(0.0, 0.0, 9.0)}, {"arm", At(1.0, 0.0, 0.0)}};
    REQUIRE(scene.UseMesh(scene.body, OtherMesh, scene.kit.Make(Span<const MeshBoneSpec>(bones))));
    scene.Step(2);
    CHECK(IsNear(scene.Element(RigElementKind::Bone, "arm"), At(1.0, 0.0, 9.0)));
    CHECK(IsNear(scene.Element(RigElementKind::Bone, "hand"), At(0.0, 0.0, 0.0)));
    scene.With([](ControlRigComponent& rig) noexcept { rig.referenceMesh = Name(); });
    scene.Step();
    CHECK(IsNear(scene.Element(RigElementKind::Bone, "arm"), At(0.0, 0.0, 0.0)));
}

} // namespace control_rig_mesh_input_tests_file
} // namespace rocks::test
