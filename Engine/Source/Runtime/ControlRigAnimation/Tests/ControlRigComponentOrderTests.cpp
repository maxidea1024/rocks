#include "ControlRigComponentScene.h"
#include "../../ControlRig/Tests/RigInstanceTestScene.h"

#include <Physics/PhysicsWorldSubsystem.h>
#include <World/Primitives/BoxComponent.generated.h>
#include <World/Primitives/BoxComponent.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/Primitives/ShapeComponent.generated.h>

#include <Base/InitializerList.h>

// 잇기의 Tick 순서와, 남이 옮기는 대상이다(Docs/Design/ControlRig 12.2, 12.6절).
namespace rocks::test {
namespace control_rig_component_order_tests_file {

using namespace control_rig_component_fixture;

constexpr double StepUp = 10.0;

// Tick마다 part를 위로 옮긴다.
class LiftActor final : public Actor {
    ROCKS_NATIVE_TYPE(LiftActor, Actor, 0x4c7e19a2d58b36f0ull, 0x93f1b8260ea74d5cull)

public:
    explicit LiftActor(Allocator& allocator) noexcept : Actor(allocator) {
        PrimaryTick().tick = true;
    }

    void OnTick(const TickContext&) noexcept override {
        (void)GetWorld().With<SceneComponent>(part, [](SceneComponent& value) noexcept {
            const Vec3d place = value.RelativeTransform().ToTransform3d().translation;
            CHECK(value.SetRelativeLocation(place + Vec3d(0.0, 0.0, StepUp)));
        });
    }

    ObjectHandle part;
};

// 컨트롤 hook이 입력이고, 본 arm은 그보다 1만큼 위다.
struct OrderScene : ComponentScene {
    OrderScene() noexcept {
        Bone("arm", NoElement, At(0.0, 0.0, 0.0));
        (void)Control("hook", NoElement, RigControlType::Transform);
        On(RigEvent::Forward, 0);
        action = [](ComponentScene&, RigExecutionContext& context, int32) noexcept {
            RigHierarchy& rig = context.Hierarchy();
            const uint32 hook = rig.Find({RigElementKind::Control, current->Text("hook")});
            const Vec3d place = rig.Transform(hook, RigSpace::Global).translation;
            const uint32 arm = rig.Find({RigElementKind::Bone, current->Text("arm")});
            CHECK(rig.SetTransform(arm, At(place.x, place.y, place.z + 1.0), RigSpace::Global));
        };
        auto registered = RegisterNativeClass<LiftActor>(types);
        CHECK(registered);
        token = registered ? registered.Value() : TypeRegistrationToken{};
    }

    ~OrderScene() noexcept {
        if (world) {
            CHECK(world->Shutdown());
        }

        world.Reset();
        CHECK(types.Unregister(token));
    }

    // 스스로 part를 옮기는 Actor다.
    ObjectHandle AddLift() noexcept {
        const auto spawned = world->SpawnActor<LiftActor>();
        CHECK(spawned);
        const ObjectHandle lift = spawned ? spawned.Value() : ObjectHandle{};
        const ObjectHandle root =
            Add(lift, ObjectTypeIdOf<SceneComponent>(), "Root", ObjectHandle{});
        CHECK(world->With<Actor>(
            lift, [&](Actor& value) noexcept { CHECK(value.SetRootComponent(root)); }));
        const ObjectHandle hand = AddPart(lift, "Hand");
        CHECK(world->With<LiftActor>(lift, [&](LiftActor& value) noexcept { value.part = hand; }));
        return lift;
    }

    ObjectHandle HandOf(ObjectHandle lift) noexcept {
        const auto hand = world->With<LiftActor>(
            lift, [](const LiftActor& value) noexcept { return value.part; });
        return hand ? hand.Value() : ObjectHandle{};
    }

    ControlRigLink InputFrom(ObjectHandle owner, StringView part) noexcept {
        ControlRigLink link = Input(part, RigElementKind::Control, "hook");
        link.usesOtherActor = true;
        link.actor = WeakObjectRef<Actor>(owner);
        return link;
    }

    double Hook() noexcept {
        return Element(RigElementKind::Control, "hook").translation.z;
    }

    double Height(ObjectHandle scene) noexcept {
        return Place(scene).translation.z;
    }

    TypeRegistrationToken token = {};
};

// 물리가 있는 World다.
struct PhysicsScene : ComponentScene {
    PhysicsScene() noexcept {
        Bone("arm", NoElement, At(0.0, 0.0, 700.0));
    }

    bool Start() noexcept {
        return ComponentScene::Start(WorldKind::Game, [this](WorldDesc& desc) noexcept {
            subsystems[0] = ControlRigDriverSubsystem::Type();
            subsystems[1] = PhysicsWorldSubsystem::Type();
            desc.subsystems = Span<const WorldSubsystemType>(subsystems, 2);
        });
    }

    WorldSubsystemType subsystems[2];
};

// --- 자기 Actor가 옮기는 입력 ---

TEST(ControlRigComponentOrder_ReadsAfterTheActorsTick) {
    for (const bool actorFirst : {false, true}) {
        OrderScene scene;
        REQUIRE(scene.Start());
        const ObjectHandle lift = scene.AddLift();
        if (actorFirst) {
            scene.actor = scene.AddActor();
            scene.component = scene.AddRig(scene.actor);
        }

        (void)scene.Link(scene.InputFrom(lift, "Hand"));
        for (int frame = 1; frame <= 4; ++frame) {
            scene.Step();
            CHECK(scene.Height(scene.HandOf(lift)) == StepUp * frame);
            CHECK(scene.Hook() == StepUp * frame);
        }
    }
}

// --- 도는 동안 더한 잇기 ---

TEST(ControlRigComponentOrder_InputsAddedWhileRunningAreCurrent) {
    for (const bool actorFirst : {false, true}) {
        OrderScene scene;
        REQUIRE(scene.Start());
        const ObjectHandle lift = scene.AddLift();
        if (actorFirst) {
            scene.actor = scene.AddActor();
            scene.component = scene.AddRig(scene.actor);
        }

        scene.Step(3);
        CHECK(scene.Hook() == 0.0);
        (void)scene.Link(scene.InputFrom(lift, "Hand"));
        CHECK(scene.State(0) == ControlRigLinkState::Linked);
        for (int frame = 4; frame <= 6; ++frame) {
            scene.Step();
            CHECK(scene.Height(scene.HandOf(lift)) == StepUp * frame);
            CHECK(scene.Hook() == StepUp * frame);
        }
    }
}

// 이미 도는 두 rig의 사이를 잇는다. 더한 차례와 등록한 차례가 어느 쪽이든 그 프레임에 이어진다.
TEST(ControlRigComponentOrder_ChainsRigsLinkedWhileRunning) {
    for (const int32 variant : {0, 1, 2, 3}) {
        const bool readerFirst = (variant & 1) != 0;
        const bool linksReaderFirst = (variant & 2) != 0;
        OrderScene scene;
        REQUIRE(scene.Start());
        const ObjectHandle lift = scene.AddLift();
        const ObjectHandle other = scene.AddRig(scene.actor, "Other");
        const ObjectHandle writer = readerFirst ? other : scene.component;
        const ObjectHandle reader = readerFirst ? scene.component : other;
        (void)scene.AddPart(scene.actor, "Middle");
        const ObjectHandle end = scene.AddPart(scene.actor, "End");
        scene.WithRig(writer, [&](ControlRigComponent& rig) noexcept {
            CHECK(rig.AddLink(scene.InputFrom(lift, "Hand")));
        });
        scene.WithRig(reader, [&](ControlRigComponent& rig) noexcept {
            CHECK(rig.AddLink(scene.Output("End", RigElementKind::Bone, "arm")));
        });
        scene.Step(2);
        CHECK(scene.Height(end) == 1.0);
        const auto write = [&]() noexcept {
            scene.WithRig(writer, [&](ControlRigComponent& rig) noexcept {
                CHECK(rig.AddLink(scene.Output("Middle", RigElementKind::Bone, "arm")));
            });
        };
        const auto read = [&]() noexcept {
            scene.WithRig(reader, [&](ControlRigComponent& rig) noexcept {
                CHECK(rig.AddLink(scene.Input("Middle", RigElementKind::Control, "hook")));
            });
        };
        if (linksReaderFirst) {
            read();
            write();
        } else {
            write();
            read();
        }

        for (int frame = 3; frame <= 5; ++frame) {
            scene.Step();
            CHECK(scene.Height(end) == StepUp * frame + 2.0);
        }
    }
}

// --- 순환 ---

// 서로의 출력을 읽으면 한쪽이 앞 프레임의 것을 읽는다. 경고는 한 번이다.
TEST(ControlRigComponentOrder_ACycleIsOneFrameLate) {
    rig_test::RigLogCapture log;
    log.Find(0, "Skipped automatic tick prerequisite");
    OrderScene scene;
    REQUIRE(scene.Start());
    const ObjectHandle other = scene.AddRig(scene.actor, "Other");
    const ObjectHandle first = scene.AddPart(scene.actor, "First");
    const ObjectHandle second = scene.AddPart(scene.actor, "Second");
    scene.With([&](ControlRigComponent& rig) noexcept {
        CHECK(rig.AddLink(scene.Input("Second", RigElementKind::Control, "hook")));
        CHECK(rig.AddLink(scene.Output("First", RigElementKind::Bone, "arm")));
    });
    scene.WithRig(other, [&](ControlRigComponent& rig) noexcept {
        CHECK(rig.AddLink(scene.Input("First", RigElementKind::Control, "hook")));
        CHECK(rig.AddLink(scene.Output("Second", RigElementKind::Bone, "arm")));
    });
    scene.Step(2);
    double before = scene.Height(first);
    double beforeOther = scene.Height(second);
    CHECK(math::Abs(before - beforeOther) == 1.0);
    for (int frame = 0; frame < 4; ++frame) {
        scene.Step();
        CHECK(scene.Height(first) == before + 2.0);
        CHECK(scene.Height(second) == beforeOther + 2.0);
        before += 2.0;
        beforeOther += 2.0;
    }

    CHECK(log.Count(0) == 1);
}

// --- 다시 만든 대상 ---

// 에디터가 컴포넌트를 다시 만들면 잇기는 새것으로 이어지고, 가중의 바탕도 그대로다.
TEST(ControlRigComponentOrder_FollowsARegeneratedComponent) {
    for (const bool isRemapped : {false, true}) {
        ComponentScene scene;
        scene.Bone("arm", NoElement, At(0.0, 0.0, 100.0));
        REQUIRE(scene.Start());
        World& world = *scene.world;
        ObjectHandle parts[2] = {scene.AddPart(scene.actor, "Part"), ObjectHandle{}};
        ControlRigLink link = scene.Output("Part", RigElementKind::Bone, "arm");
        link.weight = 0.5f;
        (void)scene.Link(link);
        scene.Step(3);
        CHECK(scene.Place(parts[0]).translation.z == 50.0);
        REQUIRE(world.EndComponentsForRegeneration(Span<const ObjectHandle>(parts, 1)));
        parts[1] = scene.AddPart(scene.actor, "Part");
        scene.Put(parts[1], At(0.0, 0.0, 50.0));
        if (isRemapped) {
            const auto replace = [](void* user, ObjectHandle old) noexcept {
                const auto* const pair = static_cast<const ObjectHandle*>(user);
                return old == pair[0] ? pair[1] : old;
            };
            const auto changed = world.RemapRegeneratedHandles(replace, parts);
            CHECK((changed && changed.Value() > 0));
        }

        scene.Step(3);
        CHECK(scene.State(0) == ControlRigLinkState::Linked);
        // 알리지 않으면 처음 보는 대상이라 지금 자리가 바탕이다.
        CHECK(scene.Place(parts[1]).translation.z == (isRemapped ? 50.0 : 75.0));
    }
}

// --- 게임이 건 순서 ---

TEST(ControlRigComponentOrder_KeepsTheOrderTheGameSet) {
    OrderScene scene;
    REQUIRE(scene.Start());
    World& world = *scene.world;
    const ObjectHandle lift = scene.AddLift();
    const TickPoint rig{scene.component};
    const TickPoint mover{lift};
    REQUIRE(world.AddTickPrerequisite(rig, mover));
    (void)scene.Link(scene.InputFrom(lift, "Hand"));
    scene.Step(2);
    CHECK(scene.Hook() == StepUp * 2.0);
    // 잇기를 떼면 잇기가 건 것만 없어진다.
    scene.With([](ControlRigComponent& value) noexcept { CHECK(value.SetLinks({})); });
    scene.Step();
    CHECK(world.RemoveTickPrerequisite(rig, mover, TickEdgeSource::Target).Error() ==
          ErrorCode::NotFound);
    CHECK(world.RemoveTickPrerequisite(rig, mover));
    CHECK(world.RemoveTickPrerequisite(rig, mover).Error() == ErrorCode::NotFound);
    // 게임이 뗀 뒤에도 잇기는 자기 것을 새로 건다.
    (void)scene.Link(scene.InputFrom(lift, "Hand"));
    scene.Step();
    CHECK(scene.Hook() == StepUp * 4.0);
}

// --- Tick의 간격 ---

struct CountState {
    int32 count;
};

// 간격이 길어도 이어진 실행이다. 이벤트는 간격만큼의 시간을 받고, 기억은 처음부터 시작하지 않는다.
TEST(ControlRigComponentOrder_AnIntervalKeepsTheState) {
    ComponentScene scene;
    static int32 runs;
    static int32 lastCount;
    static double lastSeconds;
    runs = 0;
    lastCount = 0;
    lastSeconds = 0.0;
    RigNodeType count =
        rig_test::ExecutionNode("Test.IntervalCount", ComponentScene::ActionPins,
                                [](RigExecutionContext& context, const void*,
                                   Span<const RigValueView>, Span<const RigValueSlot>) noexcept {
                                    ++runs;
                                    lastCount = ++context.State<CountState>().count;
                                    lastSeconds = context.DeltaSeconds();
                                });
    count.stateSize = sizeof(CountState);
    count.stateAlign = alignof(CountState);
    count.stateUse = RigStateUse::Continuous;
    REQUIRE(scene.nodes.Register(count, ModuleLease()));
    (void)scene.Bone("arm", NoElement, At(0.0, 0.0, 0.0));
    scene.tables.Event(RigEvent::Forward);
    (void)scene.tables.Call("Test.IntervalCount", scene.tables.Constant(RigValueType::Int, 0));
    (void)scene.tables.Emit(RigOpcode::End);
    REQUIRE(scene.Start());
    REQUIRE(scene.world->SetTickInterval(scene.component, 1.0));
    constexpr int FramesPerSecond = 8;
    scene.Step(FramesPerSecond - 1);
    CHECK(runs == 0);
    for (int32 second = 1; second <= 3; ++second) {
        scene.Step(second == 1 ? 1 : FramesPerSecond);
        CHECK((runs == second && lastCount == second && lastSeconds == 1.0));
    }

    // 껐다 켜면 처음부터다.
    scene.With([](ControlRigComponent& rig) noexcept { CHECK(rig.SetEnabled(false)); });
    scene.Step(FramesPerSecond);
    scene.With([](ControlRigComponent& rig) noexcept { CHECK(rig.SetEnabled(true)); });
    scene.Step(FramesPerSecond * 2);
    CHECK((runs > 3 && lastCount == runs - 3));
}

// --- 남이 옮기는 대상 ---

TEST(ControlRigComponentOrder_LeavesASimulatingBodyAlone) {
    PhysicsScene scene;
    REQUIRE(scene.Start());
    const ObjectHandle owner = scene.AddActor();
    const ObjectHandle box =
        scene.Add(owner, ObjectTypeIdOf<BoxComponent>(), "Box", ObjectHandle{});
    const auto simulate = [&](bool isOn) noexcept {
        CHECK(scene.world->With<BoxComponent>(
            box, [&](BoxComponent& value) noexcept { value.SetSimulatePhysics(isOn); }));
    };
    CHECK(scene.world->With<BoxComponent>(box, [](BoxComponent& value) noexcept {
        value.SetMobility(ComponentMobility::Movable);
        CHECK(value.SetCollisionEnabled(CollisionEnabled::QueryAndPhysics));
    }));
    scene.Put(box, At(0.0, 0.0, 500.0));
    simulate(true);
    ControlRigLink link = scene.Output("Box", RigElementKind::Bone, "arm");
    link.usesOtherActor = true;
    link.actor = WeakObjectRef<Actor>(owner);
    (void)scene.Link(link);
    scene.Step(4);
    CHECK(scene.State(0) == ControlRigLinkState::Simulating);
    CHECK(scene.Place(box).translation.z < 500.0);
    simulate(false);
    scene.Step();
    CHECK(scene.State(0) == ControlRigLinkState::Linked);
    // 옮긴 프레임의 속도가 남지 않게 한 프레임 더 둔다.
    scene.Step();
    CHECK(NearTransform(scene.Place(box), At(0.0, 0.0, 700.0)));
    simulate(true);
    scene.Step(4);
    CHECK(scene.State(0) == ControlRigLinkState::Simulating);
    CHECK(scene.Place(box).translation.z < 700.0);
}

// 서버가 옮기는 컴포넌트와, 서버가 옮기는 Actor의 루트다.
TEST(ControlRigComponentOrder_LeavesServerMovedTargetsAlone) {
    OrderScene scene;
    REQUIRE(scene.Start());
    World& world = *scene.world;
    const ObjectHandle received = scene.AddActor();
    REQUIRE(world.MarkActorReceived(received));
    const ObjectHandle part = scene.AddPart(received, "Part");
    const ObjectHandle root = scene.RootOf(received);
    for (const StringView name : {StringView("Part"), StringView()}) {
        ControlRigLink link = scene.Output(name, RigElementKind::Bone, "arm");
        link.usesOtherActor = true;
        link.actor = WeakObjectRef<Actor>(received);
        (void)scene.Link(link);
    }

    REQUIRE(world.SetComponentMovedByServer(part, true));
    REQUIRE(world.SetActorMovedByServer(received, true));
    scene.Put(root, At(5.0, 0.0, 0.0));
    scene.Put(part, At(8.0, 0.0, 0.0));
    scene.Step(2);
    CHECK(scene.State(0) == ControlRigLinkState::MovedByServer);
    CHECK(scene.State(1) == ControlRigLinkState::MovedByServer);
    CHECK(scene.Place(root).translation == Vec3d(5.0, 0.0, 0.0));
    CHECK(scene.Place(part).translation == Vec3d(8.0, 0.0, 0.0));
    REQUIRE(world.SetActorMovedByServer(received, false));
    REQUIRE(world.SetComponentMovedByServer(part, false));
    scene.Step();
    CHECK((scene.State(0) == ControlRigLinkState::Linked &&
           scene.State(1) == ControlRigLinkState::Linked));
    CHECK(scene.Place(root).translation == Vec3d(0.0, 0.0, 1.0));
    CHECK(scene.Place(part).translation == Vec3d(0.0, 0.0, 1.0));
}

} // namespace control_rig_component_order_tests_file
} // namespace rocks::test
