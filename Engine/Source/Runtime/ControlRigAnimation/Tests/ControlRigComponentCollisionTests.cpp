#include "ControlRigComponentScene.h"

#include <Collision/CollisionQuery.h>
#include <Physics/PhysicsWorldSubsystem.h>
#include <World/Primitives/BoxComponent.generated.h>
#include <World/Primitives/BoxComponent.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/Primitives/ShapeComponent.generated.h>

#include <Base/InitializerList.h>

// ControlRigComponent의 rig가 World의 충돌을 묻는다(Docs/Design/ControlRig 17.1, 17.4절).
namespace rocks::test {
namespace control_rig_component_collision_tests_file {

using namespace control_rig_component_fixture;

constexpr double BoxHalf = 50.0;
constexpr double Tolerance = 0.05;
constexpr int32 Constructed = 0;
constexpr int32 Solved = 1;
constexpr int32 Lifted = 2;
constexpr double Nothing = -1.0e6;

// 본 arm이 발밑의 땅에 선다. 원점의 위에서 아래로 묻는다.
struct GroundScene : ComponentScene {
    GroundScene() noexcept {
        // 답이 스스로 바뀌는 노드다.
        RigNodeType ask = rig_test::ExecutionNode("Test.Ask", ActionPins, &Act);
        ask.changesOverTime = true;
        CHECK(nodes.Register(ask, ModuleLease()));
        Bone("arm", NoElement, At(0.0, 0.0, 0.0));
        Ask(RigEvent::Construction, Constructed);
        Ask(RigEvent::Forward, Solved);
        Ask(RigEvent::Named, Lifted, Text("Lift"));
        action = [](ComponentScene& scene, RigExecutionContext& context, int32 step) noexcept {
            auto& self = static_cast<GroundScene&>(scene);
            CollisionTrace trace;
            trace.start = Vec3d(0.0, 0.0, 1000.0);
            trace.end = Vec3d(0.0, 0.0, -1000.0);
            trace.traceComplex = false;
            CollisionTraceHit hit;
            const CollisionQuery* const query = context.Collision();
            const bool isHit =
                query != nullptr && query->Trace(trace, hit) == CollisionTraceResult::Hit;
            self.ground[step] = isHit ? hit.position.z : Nothing;
            if (step == Solved) {
                ++self.solves;
                CHECK(context.Hierarchy().SetTransform(
                    0, At(0.0, 0.0, isHit ? hit.position.z : 0.0), RigSpace::Global));
            }
        };
    }

    void Ask(RigEvent event, int32 step, Name name = Name()) noexcept {
        tables.Event(event, name);
        (void)tables.Call("Test.Ask", tables.Constant(RigValueType::Int, step));
        (void)tables.Emit(RigOpcode::End);
    }

    bool Start() noexcept {
        const bool isStarted =
            ComponentScene::Start(WorldKind::Game, [this](WorldDesc& desc) noexcept {
                subsystems[0] = ControlRigDriverSubsystem::Type();
                subsystems[1] = PhysicsWorldSubsystem::Type();
                desc.subsystems = Span<const WorldSubsystemType>(subsystems, 2);
            });
        if (!isStarted) {
            return false;
        }

        part = AddPart(actor, "Part");
        (void)Link(Output("Part", RigElementKind::Bone, "arm"));
        return true;
    }

    // 윗면의 높이가 top인 상자를 owner에 더한다.
    ObjectHandle AddBox(ObjectHandle owner, double top) noexcept {
        const ObjectHandle box = Add(owner, ObjectTypeIdOf<BoxComponent>(), "Box", RootOf(owner));
        CHECK(world->With<BoxComponent>(box, [&](BoxComponent& value) noexcept {
            value.SetMobility(ComponentMobility::Movable);
            CHECK(value.SetBoxExtent(Vec3d(BoxHalf, BoxHalf, BoxHalf)));
            CHECK(value.SetCollisionEnabled(CollisionEnabled::QueryAndPhysics));
            CHECK(value.SetCollisionResponseToAllChannels(CollisionResponse::Block));
        }));
        PutTop(box, top);
        return box;
    }

    void PutTop(ObjectHandle box, double top) noexcept {
        Put(box, At(0.0, 0.0, top - BoxHalf));
    }

    bool StandsAt(double height) noexcept {
        return math::Abs(Place(part).translation.z - height) < Tolerance;
    }

    WorldSubsystemType subsystems[2];
    ObjectHandle part;
    double ground[3] = {Nothing, Nothing, Nothing};
    int solves = 0;
};

// 자기 Actor의 상자는 지나친다.
TEST(ControlRigComponentCollision_EveryEventCanAsk) {
    GroundScene scene;
    REQUIRE(scene.Start());
    const ObjectHandle floor = scene.AddBox(scene.AddActor(), 20.0);
    (void)scene.AddBox(scene.actor, 400.0);
    scene.Step();
    CHECK(math::Abs(scene.ground[Constructed] - 20.0) < Tolerance);
    CHECK(math::Abs(scene.ground[Solved] - 20.0) < Tolerance);
    CHECK(scene.ground[Lifted] == Nothing && scene.StandsAt(20.0));
    scene.PutTop(floor, 35.0);
    scene.With(
        [&](ControlRigComponent& rig) noexcept { CHECK(rig.Execute(scene.Text("Lift"), 0.0)); });
    CHECK(math::Abs(scene.ground[Lifted] - 35.0) < Tolerance);
}

// 자리가 바뀔 때만 푸는 컴포넌트도 묻는 노드가 있으면 매 프레임 푼다.
TEST(ControlRigComponentCollision_RestingRigsFollowTheWorld) {
    GroundScene scene;
    REQUIRE(scene.Start());
    scene.With([](ControlRigComponent& rig) noexcept { rig.evaluatesOnlyWhenMoved = true; });
    const ObjectHandle floor = scene.AddBox(scene.AddActor(), 0.0);
    scene.Step(2);
    CHECK((scene.solves == 2 && scene.StandsAt(0.0)));
    for (const double top : {30.0, -15.0}) {
        scene.PutTop(floor, top);
        scene.Step();
        CHECK(scene.StandsAt(top));
    }
}

} // namespace control_rig_component_collision_tests_file
} // namespace rocks::test
