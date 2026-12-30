#include "../../MotionWarpingWorld/Tests/WarpWarningLog.h"
#include "ControlRigComponentScene.h"

#include <WorldIntegration/Components/InstancedStaticMeshComponent.generated.h>
#include <WorldIntegration/Components/InstancedStaticMeshComponent.h>
#include <WorldIntegration/Components/InstanceIndexListener.h>
#include <WorldIntegration/Components/MeshComponent.generated.h>
#include <WorldIntegration/Components/StaticMeshComponent.generated.h>

#include <Base/InitializerList.h>

// ControlRigComponent의 잇기다(Docs/Design/ControlRig 12.2절).
namespace rocks::test {
namespace control_rig_component_link_tests_file {

using namespace control_rig_component_fixture;
using motion_warping_fixture::WarpWarningLog;

Transform3d Scaled(const Transform3d& value, double scale) noexcept {
    return Transform3d(value.rotation, value.translation, Vec3d::Splat(scale));
}

// 90도 돌고 크기가 2인 rig와, 돌고 옮겨진 루트다.
struct TurnedScene : ComponentScene {
    bool Start() noexcept {
        Bone("arm", NoElement, At(0.0, 5.0, 10.0));
        Control("hook", NoElement, RigControlType::Transform);
        if (!ComponentScene::Start()) {
            return false;
        }

        part = AddPart(actor, "Part");
        Put(RootOf(actor), Turned(0.0, 90.0, 0.0, 7.0));
        Put(component, Scaled(Turned(0.0, 90.0, 0.0, 100.0), 2.0));
        return !part.IsNull();
    }

    ObjectHandle part;
};

TEST(ControlRigComponent_OutputMovesTheComponent) {
    TurnedScene scene;
    REQUIRE(scene.Start());
    ControlRigLink link = scene.Output("Part", RigElementKind::Bone, "arm");
    link.offset.translation = Vec3d(3.0, 0.0, 0.0);
    link.offset.scale = Vec3d::Splat(0.5);
    (void)scene.Link(link);
    scene.Step();
    CHECK(scene.State(0) == ControlRigLinkState::Linked);
    // rig의 (3, 5, 10)은 두 배가 되고 90도 돌아 World의 (100 - 10, 6, 20)이다.
    Transform3d expected = Turned(0.0, 90.0, 0.0);
    expected.translation = Vec3d(90.0, 6.0, 20.0);
    CHECK(NearTransform(scene.Place(scene.part), expected));
}

TEST(ControlRigComponent_OutputCopiesTheRelativeTransform) {
    TurnedScene scene;
    REQUIRE(scene.Start());
    ControlRigLink link = scene.Output("Part", RigElementKind::Bone, "arm");
    link.space = ControlRigLinkSpace::Component;
    (void)scene.Link(link);
    scene.Step();
    CHECK(NearTransform(scene.Relative(scene.part), At(0.0, 5.0, 10.0)));
}

TEST(ControlRigComponent_InputMovesTheElement) {
    TurnedScene scene;
    REQUIRE(scene.Start());
    Transform3d place = Turned(0.0, 90.0, 0.0);
    place.translation = Vec3d(90.0, 6.0, 20.0);
    scene.Put(scene.part, Scaled(place, 2.0));
    (void)scene.Link(scene.Input("Part", RigElementKind::Control, "hook"));
    ControlRigLink relative = scene.Input("Part", RigElementKind::Bone, "arm");
    relative.space = ControlRigLinkSpace::Component;
    (void)scene.Link(relative);
    scene.Step();
    CHECK(NearTransform(scene.Element(RigElementKind::Control, "hook"), At(3.0, 5.0, 10.0)));
    CHECK(NearTransform(scene.Element(RigElementKind::Bone, "arm"), scene.Relative(scene.part)));
}

// 다른 Actor의 것도 잇는다. 이름을 비우면 그 루트다.
TEST(ControlRigComponent_LinksAnotherActor) {
    TurnedScene scene;
    REQUIRE(scene.Start());
    const ObjectHandle other = scene.AddActor();
    ControlRigLink link = scene.Output("", RigElementKind::Bone, "arm");
    link.usesOtherActor = true;
    link.actor = WeakObjectRef<Actor>(other);
    link.space = ControlRigLinkSpace::Component;
    (void)scene.Link(link);
    scene.Step();
    CHECK(scene.State(0) == ControlRigLinkState::Linked);
    CHECK(NearTransform(scene.Place(scene.RootOf(other)), At(0.0, 5.0, 10.0)));
}

// 서로 붙은 두 출력은 목록의 차례와 관계없이 자기 자리에 있다.
TEST(ControlRigComponent_WritesParentsFirst) {
    for (const bool childFirst : {false, true}) {
        ComponentScene scene;
        scene.Bone("low", NoElement, At(0.0, 0.0, 10.0));
        scene.Bone("high", NoElement, Turned(0.0, 45.0, 0.0, 30.0));
        REQUIRE(scene.Start());
        const ObjectHandle low = scene.AddPart(scene.actor, "Low");
        const ObjectHandle high =
            scene.Add(scene.actor, ObjectTypeIdOf<SceneComponent>(), "High", low);
        const ControlRigLink links[] = {scene.Output("Low", RigElementKind::Bone, "low"),
                                        scene.Output("High", RigElementKind::Bone, "high")};
        (void)scene.Link(links[childFirst ? 1 : 0]);
        (void)scene.Link(links[childFirst ? 0 : 1]);
        scene.Step();
        CHECK(NearTransform(scene.Place(low), At(0.0, 0.0, 10.0)));
        CHECK(NearTransform(scene.Place(high), Turned(0.0, 45.0, 0.0, 30.0)));
    }
}

// --- 가중 ---

TEST(ControlRigComponent_WeightDoesNotDependOnTheFrameCount) {
    ComponentScene scene;
    scene.Bone("arm", NoElement, At(0.0, 0.0, 100.0));
    REQUIRE(scene.Start());
    const ObjectHandle part = scene.AddPart(scene.actor, "Part");
    ControlRigLink link = scene.Output("Part", RigElementKind::Bone, "arm");
    link.weight = 0.5f;
    (void)scene.Link(link);
    for (int frame = 0; frame < 60; ++frame) {
        scene.Step();
        CHECK(NearTransform(scene.Place(part), At(0.0, 0.0, 50.0)));
    }

    // 남이 옮긴 자리가 새 바탕이다.
    scene.Put(part, At(20.0, 0.0, 0.0));
    scene.Step(3);
    CHECK(NearTransform(scene.Place(part), At(10.0, 0.0, 50.0)));
    // 가중만 바꾸면 바탕은 그대로다. 0이면 바탕으로 돌아간다.
    link.weight = 0.0f;
    scene.With([&](ControlRigComponent& rig) noexcept {
        CHECK(rig.SetLinks(Span<const ControlRigLink>(&link, 1)));
    });
    scene.Step(2);
    CHECK(NearTransform(scene.Place(part), At(20.0, 0.0, 0.0)));
}

// --- 인스턴스 ---

struct TeleportRecorder final : InstanceIndexListener {
    void OnInstanceIndicesUpdated(const InstancedStaticMeshComponent&,
                                  Span<const InstanceIndexUpdate> updates) noexcept override {
        for (const InstanceIndexUpdate& update : updates) {
            last = update.teleport;
            ++count;
        }
    }

    TeleportMode last = TeleportMode::None;
    uint32 count = 0;
};

struct InstanceScene : ComponentScene {
    bool Start() noexcept {
        Bone("arm", NoElement, At(0.0, 5.0, 10.0));
        Control("hook", NoElement, RigControlType::Transform);
        if (!ComponentScene::Start()) {
            return false;
        }

        mesh = Add(actor, ObjectTypeIdOf<InstancedStaticMeshComponent>(), "Mesh", RootOf(actor));
        Put(mesh, Turned(0.0, 90.0, 0.0, 50.0));
        bool isAdded = true;
        CHECK(world->With<InstancedStaticMeshComponent>(
            mesh, [&](InstancedStaticMeshComponent& value) noexcept {
                for (int index = 0; index < 3; ++index) {
                    isAdded = isAdded && value.AddInstance(Placed(At(index, 0.0, 0.0))).IsOk();
                }
            }));
        return isAdded;
    }

    Transform3d Instance(int32 index, bool isWorld) noexcept {
        Transform3d place;
        CHECK(world->With<InstancedStaticMeshComponent>(
            mesh, [&](const InstancedStaticMeshComponent& value) noexcept {
                const auto read = value.GetInstanceTransform(index, isWorld);
                CHECK(read);
                place = read ? read.Value().ToTransform3d() : place;
            }));
        return place;
    }

    void Remove(int32 index) noexcept {
        CHECK(world->With<InstancedStaticMeshComponent>(
            mesh, [&](InstancedStaticMeshComponent& value) noexcept {
                CHECK(value.RemoveInstance(index));
            }));
    }

    ObjectHandle mesh;
};

TEST(ControlRigComponent_LinksInstances) {
    InstanceScene scene;
    REQUIRE(scene.Start());
    ControlRigLink output = scene.Output("Mesh", RigElementKind::Bone, "arm");
    output.instance = 1;
    (void)scene.Link(output);
    ControlRigLink copied = output;
    copied.instance = 0;
    copied.space = ControlRigLinkSpace::Component;
    (void)scene.Link(copied);
    ControlRigLink input = scene.Input("Mesh", RigElementKind::Control, "hook");
    input.instance = 2;
    (void)scene.Link(input);
    scene.Step();
    CHECK(NearTransform(scene.Instance(1, true), At(0.0, 5.0, 10.0)));
    CHECK(NearTransform(scene.Instance(0, false), At(0.0, 5.0, 10.0)));
    CHECK(NearTransform(scene.Element(RigElementKind::Control, "hook"), scene.Instance(2, true)));
}

// 앞의 것을 지워 번호가 밀려도 같은 인스턴스를 움직이고, 그 인스턴스를 지우면 끊긴다.
TEST(ControlRigComponent_FollowsTheInstanceNotTheIndex) {
    InstanceScene scene;
    REQUIRE(scene.Start());
    ControlRigLink link = scene.Output("Mesh", RigElementKind::Bone, "arm");
    link.instance = 1;
    link.space = ControlRigLinkSpace::Component;
    (void)scene.Link(link);
    scene.Step();
    scene.Remove(0);
    const auto moved = scene.world->With<InstancedStaticMeshComponent>(
        scene.mesh, [](InstancedStaticMeshComponent& value) noexcept {
            for (int32 index = 0; index < 2; ++index) {
                CHECK(value.UpdateInstanceTransform(index, Placed(At(0.0, 0.0, 0.0))));
            }
        });
    CHECK(moved);
    scene.Step();
    // 남은 둘 가운데 하나만 움직인다.
    const Transform3d arm = At(0.0, 5.0, 10.0);
    const bool isFirst = NearTransform(scene.Instance(0, false), arm);
    CHECK(isFirst != NearTransform(scene.Instance(1, false), arm));
    scene.Remove(isFirst ? 0 : 1);
    scene.Step();
    CHECK(scene.State(0) == ControlRigLinkState::MissingInstance);
    CHECK(NearTransform(scene.Instance(0, false), At(0.0, 0.0, 0.0)));
}

// 첫 프레임과 순간 이동한 프레임에는 출력도 순간 이동으로 쓴다.
TEST(ControlRigComponent_TeleportsItsOutputs) {
    InstanceScene scene;
    REQUIRE(scene.Start());
    TeleportRecorder recorder;
    InstanceIndexListenerHandle handle;
    CHECK(scene.world->With<InstancedStaticMeshComponent>(
        scene.mesh, [&](InstancedStaticMeshComponent& value) noexcept {
            auto added = value.AddInstanceIndexListener(recorder);
            REQUIRE(added);
            handle = Move(added.Value());
        }));
    ControlRigLink link = scene.Output("Mesh", RigElementKind::Bone, "arm");
    link.instance = 0;
    (void)scene.Link(link);
    scene.Step();
    CHECK((recorder.count == 1 && recorder.last == TeleportMode::TeleportPhysics));
    // 이미 그 자리면 쓰지 않는다.
    scene.Step(3);
    CHECK(recorder.count == 1);
    scene.Put(scene.component, At(1.0, 0.0, 0.0));
    scene.Step();
    CHECK((recorder.count == 2 && recorder.last == TeleportMode::None));
    scene.WithScene(scene.component, [](SceneComponent& value) noexcept {
        CHECK(value.SetWorldTransform(Placed(At(500.0, 0.0, 0.0)), TeleportMode::TeleportPhysics));
    });
    scene.Step();
    CHECK((recorder.count == 3 && recorder.last == TeleportMode::TeleportPhysics));
    scene.Put(scene.component, At(501.0, 0.0, 0.0));
    scene.Step();
    CHECK((recorder.count == 4 && recorder.last == TeleportMode::None));
}

// --- 잇지 않는 것 ---

TEST(ControlRigComponent_FindsLateTargets) {
    ComponentScene scene;
    WarpWarningLog log;
    scene.Bone("arm", NoElement, At(0.0, 0.0, 10.0));
    REQUIRE((scene.Start() && log.ready));
    (void)scene.Link(scene.Output("Late", RigElementKind::Bone, "arm"));
    ControlRigLink waiting = scene.Output("", RigElementKind::Bone, "arm");
    waiting.usesOtherActor = true;
    (void)scene.Link(waiting);
    scene.Step(3);
    CHECK(scene.State(0) == ControlRigLinkState::MissingComponent);
    CHECK(scene.State(1) == ControlRigLinkState::WaitingForActor);
    CHECK(log.Count("no scene component with this name") == 1);
    CHECK(log.Count("is not used") == 1);
    const ObjectHandle late = scene.AddPart(scene.actor, "Late");
    waiting.actor = WeakObjectRef<Actor>(scene.AddActor());
    scene.With([&](ControlRigComponent& rig) noexcept {
        const ControlRigLink links[] = {rig.Links()[0], waiting};
        CHECK(rig.SetLinks(Span<const ControlRigLink>(links)));
    });
    scene.Step();
    CHECK(scene.State(0) == ControlRigLinkState::Linked);
    CHECK(scene.State(1) == ControlRigLinkState::Linked);
    CHECK(NearTransform(scene.Place(late), At(0.0, 0.0, 10.0)));
    // 지우면 다시 끊긴다. 까닭이 다시 생겼으므로 또 알린다.
    CHECK(scene.world->DestroyComponent(late));
    scene.Step(2);
    CHECK(scene.State(0) == ControlRigLinkState::MissingComponent);
    CHECK(log.Count("no scene component with this name") == 2);
}

TEST(ControlRigComponent_RefusesElementsWithoutAPlace) {
    ComponentScene scene;
    WarpWarningLog log;
    CHECK(scene.builder.AddCurve(scene.Text("smile")));
    RigControlSettings settings;
    settings.type = RigControlType::Float;
    settings.role = RigControlRole::Channel;
    const uint32 owner = scene.Control("owner", NoElement, RigControlType::Transform);
    CHECK(scene.builder.AddControl(scene.Text("channel"), owner, settings));
    REQUIRE((scene.Start() && log.ready));
    (void)scene.AddPart(scene.actor, "Part");
    (void)scene.Link(scene.Input("Part", RigElementKind::Curve, "smile"));
    (void)scene.Link(scene.Input("Part", RigElementKind::Control, "channel"));
    (void)scene.Link(scene.Input("Part", RigElementKind::Bone, "nothing"));
    scene.Step(2);
    CHECK(scene.State(0) == ControlRigLinkState::NotSkeletalMesh);
    CHECK(scene.State(1) == ControlRigLinkState::WrongElementKind);
    CHECK(scene.State(2) == ControlRigLinkState::MissingElement);
    CHECK(log.Count("is not used") == 3);
}

TEST(ControlRigComponent_RefusesTargetsItWouldFight) {
    ComponentScene scene;
    WarpWarningLog log;
    scene.Bone("arm", NoElement, At(0.0, 0.0, 10.0));
    REQUIRE((scene.Start() && log.ready));
    const ObjectHandle still = scene.AddPart(scene.actor, "Still");
    const ObjectHandle part = scene.AddPart(scene.actor, "Part");
    (void)scene.Link(scene.Output("Root", RigElementKind::Bone, "arm"));
    (void)scene.Link(scene.Output("Rig", RigElementKind::Bone, "arm"));
    (void)scene.Link(scene.Output("Still", RigElementKind::Bone, "arm"));
    (void)scene.Link(scene.Output("Part", RigElementKind::Bone, "arm"));
    scene.WithScene(still, [](SceneComponent& value) noexcept {
        value.SetMobility(ComponentMobility::Stationary);
    });
    scene.Step(2);
    CHECK(scene.State(0) == ControlRigLinkState::CarriesTheRig);
    CHECK(scene.State(1) == ControlRigLinkState::OwnComponent);
    CHECK(scene.State(2) == ControlRigLinkState::NotMovable);
    CHECK(scene.State(3) == ControlRigLinkState::Linked);
    CHECK(NearTransform(scene.Place(scene.RootOf(scene.actor)), At(0.0, 0.0, 0.0)));
    CHECK(log.Count("is not used") == 3);
    // 도는 동안 rig를 출력에 붙였다.
    scene.WithScene(scene.component, [&](SceneComponent& value) noexcept {
        CHECK(value.AttachTo(part, AttachmentRules::KeepWorldTransform()));
    });
    scene.Step(3);
    CHECK(scene.State(3) == ControlRigLinkState::CarriesTheRig);
    CHECK(NearTransform(scene.Place(part), At(0.0, 0.0, 10.0)));
}

// 출력을 옮긴 알림에서 게임이 다시 옮기면 그 자리가 새 바탕이다.
TEST(ControlRigComponent_AHandlerThatMovesTheOutputSetsTheBase) {
    ComponentScene scene;
    scene.Bone("arm", NoElement, At(0.0, 0.0, 10.0));
    REQUIRE(scene.Start());
    const ObjectHandle part = scene.AddPart(scene.actor, "Part");
    ControlRigLink link = scene.Output("Part", RigElementKind::Bone, "arm");
    link.weight = 0.5f;
    (void)scene.Link(link);
    int moved = 0;
    scene.WithScene(part, [&](SceneComponent& value) noexcept {
        CHECK(value.transformUpdated.TryAddLambda([&](auto&&...) noexcept {
            if (++moved == 1) {
                scene.WithScene(part, [](SceneComponent& self) noexcept {
                    CHECK(self.SetRelativeTransform(At(0.0, 0.0, 100.0).ToTransform()));
                });
            }
        }));
    });
    scene.Step();
    CHECK(NearTransform(scene.Place(part), At(0.0, 0.0, 100.0)));
    scene.Step();
    CHECK(NearTransform(scene.Place(part), At(0.0, 0.0, 55.0)));
    scene.Step(5);
    CHECK(NearTransform(scene.Place(part), At(0.0, 0.0, 55.0)));
}

// 입력으로 루트를 읽는 것은 된다.
TEST(ControlRigComponent_ReadsWhatItIsAttachedTo) {
    ComponentScene scene;
    scene.Control("hook", NoElement, RigControlType::Transform);
    REQUIRE(scene.Start());
    ControlRigLink link = scene.Input("Root", RigElementKind::Control, "hook");
    link.space = ControlRigLinkSpace::Component;
    (void)scene.Link(link);
    scene.Put(scene.RootOf(scene.actor), At(4.0, 5.0, 6.0));
    scene.Step();
    CHECK(scene.State(0) == ControlRigLinkState::Linked);
    CHECK(NearTransform(scene.Element(RigElementKind::Control, "hook"), At(4.0, 5.0, 6.0)));
}

TEST(ControlRigComponent_LaterLinkWins) {
    ComponentScene scene;
    WarpWarningLog log;
    scene.Bone("low", NoElement, At(0.0, 0.0, 10.0));
    scene.Bone("high", NoElement, At(0.0, 0.0, 20.0));
    REQUIRE((scene.Start() && log.ready));
    const ObjectHandle part = scene.AddPart(scene.actor, "Part");
    (void)scene.Link(scene.Output("Part", RigElementKind::Bone, "low"));
    const uint32 later = scene.Link(scene.Output("Part", RigElementKind::Bone, "high"));
    // 입력은 요소로 견준다.
    (void)scene.AddPart(scene.actor, "Hand");
    (void)scene.Link(scene.Input("Hand", RigElementKind::Bone, "low"));
    scene.Step(2);
    CHECK(scene.State(0) == ControlRigLinkState::Replaced);
    CHECK((scene.State(1) == ControlRigLinkState::Linked &&
           scene.State(2) == ControlRigLinkState::Linked));
    CHECK(NearTransform(scene.Place(part), At(0.0, 0.0, 20.0)));
    CHECK(log.Count("a later link uses the same target") == 1);
    scene.With([&](ControlRigComponent& rig) noexcept {
        CHECK(rig.RemoveLink(later));
        CHECK(rig.RemoveLink(7).Error() == ErrorCode::InvalidArgument);
    });
    scene.Step();
    CHECK(scene.State(0) == ControlRigLinkState::Linked);
}

// 붙은 곳의 크기가 0이면 자리를 셈할 수 없다. 크기가 돌아오면 다시 쓴다.
TEST(ControlRigComponent_SkipsATargetWithNoUsablePlace) {
    ComponentScene scene;
    WarpWarningLog log;
    scene.Bone("arm", NoElement, At(0.0, 0.0, 10.0));
    REQUIRE((scene.Start() && log.ready));
    const ObjectHandle holder = scene.AddPart(scene.actor, "Holder");
    const ObjectHandle part =
        scene.Add(scene.actor, ObjectTypeIdOf<SceneComponent>(), "Part", holder);
    (void)scene.Link(scene.Output("Part", RigElementKind::Bone, "arm"));
    const auto scaleHolder = [&](double scale) noexcept {
        scene.WithScene(holder, [&](SceneComponent& value) noexcept {
            CHECK(value.SetRelativeScale(Vec3d::Splat(scale)));
        });
    };
    scaleHolder(0.0);
    scene.Step(3);
    CHECK(scene.State(0) == ControlRigLinkState::UnusableTransform);
    CHECK(log.Count("its transform cannot be used") == 1);
    scaleHolder(2.0);
    scene.Step();
    CHECK(scene.State(0) == ControlRigLinkState::Linked);
    CHECK(NearTransform(scene.Place(part), At(0.0, 0.0, 10.0)));
}

// 처음부터 끝까지 할당하지 않는다. 표를 바꾸다 메모리가 모자라면 앞의 것이 남는다.
TEST(ControlRigComponent_LinksSurviveAllocationFailures) {
    ComponentScene scene;
    scene.Bone("arm", NoElement, At(0.0, 0.0, 10.0));
    REQUIRE(scene.Start());
    const ObjectHandle part = scene.AddPart(scene.actor, "Part");
    (void)scene.Link(scene.Output("Part", RigElementKind::Bone, "arm"));
    scene.Step(2);
    ControlRigLink links[40];
    for (ControlRigLink& link : links) {
        link = scene.Output("Part", RigElementKind::Bone, "arm");
    }

    for (uint32 attempt = 1; attempt < 20; ++attempt) {
        scene.objects.FailOnAttempt(attempt);
        bool isSet = false;
        usize count = 0;
        scene.With([&](ControlRigComponent& rig) noexcept {
            isSet = rig.SetLinks(Span<const ControlRigLink>(links)).IsOk();
            count = rig.Links().Size();
        });
        scene.objects.DisableFailure();
        CHECK(count == (isSet ? 40u : 1u));
        scene.Put(part, At(1.0, 1.0, 1.0));
        scene.Step();
        CHECK(NearTransform(scene.Place(part), At(0.0, 0.0, 10.0)));
        if (isSet) {
            CHECK(attempt > 1);
            return;
        }
    }

    CHECK(false);
}

} // namespace control_rig_component_link_tests_file
} // namespace rocks::test
