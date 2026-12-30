#include "RootMotionRig.h"

#include <Animation/RootMotionMode.generated.h>
#include <AnimationRuntime/Composition/AnimationCompositionRootMotionSource.h>
#include <World/Movement/IRootMotionModifier.generated.h>
#include <World/Movement/RootMotionModifierContext.h>
#include <World/Movement/RootMotionMove.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/SceneComponent.generated.h>
#include <WorldTestFixtures/RootMotionModifierFixture.generated.h>
#include <WorldTestFixtures/RootMotionModifierFixture.h>
#include <WorldTestFixtures/WorldTestFixtures.module.generated.h>

#include <Base/InitializerList.h>

// 메시가 Actor를 스스로 옮기기 전에 움직임을 고치는 자리의 시험이다(Docs/Design/MotionWarping 4.1,
// 4.7절).
namespace rocks::test {
namespace skeletal_mesh_root_motion_modifier_tests_file {

using namespace root_motion_fixture;
using world_fixture::RootMotionModifierFixture;

struct ModifierRig : MotionRig {
    ModifierRig() noexcept {
        ready = ready &&
                generated::WorldTestFixtures::RegisterModuleTypes(fixture.modules).IsOk() &&
                With([&](SkeletalMeshComponent& c) noexcept {
                    owner = c.GetOwner();
                    return true;
                });
        if (!ready) {
            return;
        }

        auto added = fixture.world->AddComponent<RootMotionModifierFixture>(owner);
        ready = added.IsOk() && Apply(Attack, Moving());
        if (ready) {
            modifier = added.Value();
        }
    }

    template <class Call>
    bool Modifier(Call&& call) noexcept {
        return fixture.world
            ->With<RootMotionModifierFixture>(
                modifier, [&](RootMotionModifierFixture& value) noexcept { call(value); })
            .IsOk();
    }

    uint32 Calls() noexcept {
        uint32 calls = 0;
        CHECK(Modifier(
            [&](const RootMotionModifierFixture& value) noexcept { calls = value.calls; }));
        return calls;
    }

    bool Added(const Vec3& added) noexcept {
        return Modifier([&](RootMotionModifierFixture& value) noexcept { value.added = added; });
    }

    ObjectHandle owner;
    ObjectHandle modifier;
};

// 고친 움직임으로 옮긴다. 사정은 메시가 정한다: 배율 1, World의 위, 높이를 쓴다.
TEST(SkeletalMeshRootMotionModifier_MovesActor) {
    ModifierRig rig;
    REQUIRE(rig.ready && rig.Added(Vec3(1.0f, 2.0f, 3.0f)));
    REQUIRE(!rig.Play(Attack).IsNull() && rig.Tick(0.25));
    CHECK(rig.With([&](SkeletalMeshComponent& c) noexcept {
        const Vec3d at = c.WorldLocation();
        return Near(static_cast<float>(at.x), Speed * 0.25f + 1.0f, Tolerance) &&
               Near(static_cast<float>(at.y), 2.0f, Tolerance) &&
               Near(static_cast<float>(at.z), 3.0f, Tolerance);
    }));
    CHECK(rig.Modifier([&](const RootMotionModifierFixture& value) noexcept {
        const RootMotionModifierContext& seen = value.lastContext;
        CHECK(value.calls == 1 && Near(value.lastMotion.translation.x, Speed * 0.25f, Tolerance));
        CHECK(seen.provider == rig.component && seen.deltaSeconds == 0.25 &&
              seen.translationScale == 1.0 && seen.up == Vec3d(0.0, 0.0, 1.0) &&
              seen.appliesHeight);
    }));
}

// 움직임이 없거나 옮기지 않는 프레임에는 부르지 않는다. 옮길 수 있게 되면 다시 부른다.
TEST(SkeletalMeshRootMotionModifier_NotCalled) {
    ModifierRig rig;
    REQUIRE(rig.ready && rig.Tick(0.25) && rig.Calls() == 0);
    World& world = *rig.fixture.world;
    REQUIRE(!rig.Play(Attack).IsNull());
    REQUIRE(world.MarkActorReceived(rig.owner) && world.SetActorMovedByServer(rig.owner, true));
    REQUIRE(rig.Tick(0.25));
    CHECK(rig.Calls() == 0);
    REQUIRE(world.SetActorMovedByServer(rig.owner, false));
    const auto setMobility = [&](ComponentMobility mobility) noexcept {
        return rig.With([&](SkeletalMeshComponent& c) noexcept {
            c.SetMobility(mobility);
            return true;
        });
    };
    REQUIRE(setMobility(ComponentMobility::Static) && rig.Tick(0.25));
    CHECK(rig.Calls() == 0 && rig.IsActorAt(0.0f));
    REQUIRE(setMobility(ComponentMobility::Movable) && rig.Tick(0.25));
    CHECK(rig.Calls() == 1 && rig.IsActorAt(Speed * 0.25f));
}

// 물리가 움직이는 root 자리다.
class SimulatingRoot final : public PrimitiveComponent {
    ROCKS_NATIVE_TYPE(SimulatingRoot, PrimitiveComponent, 0x61f0c83e9d2b47a5ull,
                      0x9e574a10bd36c28full)

public:
    explicit SimulatingRoot(Allocator& allocator) noexcept : PrimitiveComponent(allocator) {
    }

    bool IsSimulatingPhysics() const noexcept override {
        return isSimulating;
    }

    bool isSimulating = true;
};

// Actor의 root는 메시가 아닌 Root이고, 메시와 다른 Actor(손에 든 물건)가 거기에 붙어 있다.
template <class Root>
struct SeparateRootRig : ModifierRig {
    SeparateRootRig() noexcept {
        if constexpr (IsSameV<Root, SimulatingRoot>) {
            auto registered = RegisterNativeClass<Root>(fixture.types);
            hasToken = registered.IsOk();
            token = hasToken ? registered.Value() : TypeRegistrationToken{};
            ready = ready && hasToken;
        }

        if (!ready) {
            return;
        }

        World& world = *fixture.world;
        root = Add<Root>(owner);
        const ObjectHandle carriedActor = fixture.AddMesh();
        ready = !root.IsNull() && !carriedActor.IsNull();
        if (!ready) {
            return;
        }

        carried = carriedActor;
        ready =
            world
                .With<Actor>(owner,
                             [&](Actor& actor) noexcept { return actor.SetRootComponent(root); })
                .IsOk() &&
            With([&](SkeletalMeshComponent& c) noexcept { return c.AttachTo(root).IsOk(); }) &&
            world
                .With<SceneComponent>(
                    carried, [&](SceneComponent& scene) noexcept { return scene.AttachTo(root); })
                .IsOk();
    }

    ~SeparateRootRig() {
        fixture.world.Reset();
        if (hasToken) {
            CHECK(fixture.types.Unregister(token).IsOk());
        }
    }

    template <class Added>
    ObjectHandle Add(ObjectHandle actor) noexcept {
        auto added = fixture.world->AddComponent<Added>(actor);
        return added ? added.Value() : ObjectHandle{};
    }

    // 없으면 비어 있다.
    Optional<double> X(ObjectHandle scene) noexcept {
        Optional<double> x;
        (void)fixture.world->template With<SceneComponent>(
            scene, [&](const SceneComponent& value) noexcept { x = value.WorldLocation().x; });
        return x;
    }

    bool IsAt(ObjectHandle scene, float x) noexcept {
        const Optional<double> found = X(scene);
        return found && Near(static_cast<float>(*found), x, Tolerance);
    }

    ObjectHandle root;
    // 다른 Actor의 컴포넌트라 이 Actor를 없애도 남는다.
    ObjectHandle carried;
    TypeRegistrationToken token{};
    bool hasToken = false;
};

enum class HandlerChange : uint8 {
    None,
    Stop,
    Restart,
    RemoveMesh,
    DestroyActor,
    Freeze,
    ReplaceRoot
};

struct HandlerTarget {
    SeparateRootRig<SceneComponent>* rig = nullptr;
    SkeletalMeshComponent* mesh = nullptr;
    Handle handle;
    HandlerChange change = HandlerChange::None;
    ObjectHandle newRoot;
};

void RunHandler(void* user) noexcept {
    HandlerTarget& own = *static_cast<HandlerTarget*>(user);
    const auto sources = own.mesh->RootMotionSources();
    CHECK(sources.Size() == 1 && sources[0].handle == own.handle &&
          Near(sources[0].motion.translation.x, Speed * 0.25f, Tolerance));
    // 시간을 다시 진행하지 못한다.
    CHECK(!own.mesh->AdvanceRootMotion(0.25));
    World& world = *own.rig->fixture.world;
    switch (own.change) {
    case HandlerChange::None:
        break;
    case HandlerChange::Stop:
        CHECK(own.mesh->StopAnimationComposition(own.handle));
        break;
    case HandlerChange::Restart:
        CHECK(!own.rig->Play(Attack).IsNull());
        break;
    case HandlerChange::RemoveMesh:
        CHECK(world.DestroyComponent(own.rig->component));
        break;
    case HandlerChange::DestroyActor:
        CHECK(world.DestroyActor(own.rig->owner));
        break;
    case HandlerChange::Freeze:
        CHECK(world.With<SceneComponent>(own.rig->root, [](SceneComponent& root) noexcept {
            root.SetMobility(ComponentMobility::Static);
        }));
        break;
    case HandlerChange::ReplaceRoot:
        own.newRoot = own.rig->Add<SceneComponent>(own.rig->owner);
        CHECK(world.With<Actor>(own.rig->owner, [&](Actor& actor) noexcept {
            return actor.SetRootComponent(own.newRoot);
        }));
        break;
    }
}

// 고치는 동안에는 이번 움직임이 나온 재생이 보인다. 처리기가 재생을 멈추거나, 다시 시작하거나,
// root를 바꿔도 된다. 메시나 Actor를 없애거나 root를 옮길 수 없게 하면 아무것도 옮기지 않는다.
TEST(SkeletalMeshRootMotionModifier_Handler) {
    for (const HandlerChange change :
         {HandlerChange::None, HandlerChange::Stop, HandlerChange::Restart,
          HandlerChange::RemoveMesh, HandlerChange::DestroyActor, HandlerChange::Freeze,
          HandlerChange::ReplaceRoot}) {
        SeparateRootRig<SceneComponent> rig;
        REQUIRE(rig.ready);
        HandlerTarget target;
        target.rig = &rig;
        target.handle = rig.Play(Attack);
        target.change = change;
        REQUIRE(!target.handle.IsNull() && rig.With([&](SkeletalMeshComponent& c) noexcept {
            target.mesh = &c;
            return true;
        }));
        REQUIRE(rig.Modifier([&](RootMotionModifierFixture& value) noexcept {
            value.hookUser = &target;
            value.hook = &RunHandler;
        }));
        CHECK(rig.Tick(0.25));
        const bool moves = change == HandlerChange::None || change == HandlerChange::Stop ||
                           change == HandlerChange::Restart;
        // 손에 든 물건은 어느 경우에도 남아 있으므로, 옮겼는지가 드러난다.
        CHECK(rig.IsAt(rig.carried, moves ? Speed * 0.25f : 0.0f));
        if (change == HandlerChange::ReplaceRoot) {
            CHECK(rig.IsAt(target.newRoot, Speed * 0.25f) && rig.IsAt(rig.root, 0.0f));
        }
    }
}

// 물리가 움직이는 root에는 부르지 않는다. 물리가 놓으면 다시 부른다.
TEST(SkeletalMeshRootMotionModifier_SimulatingRoot) {
    SeparateRootRig<SimulatingRoot> rig;
    REQUIRE(rig.ready && !rig.Play(Attack).IsNull() && rig.Tick(0.25));
    CHECK(rig.Calls() == 0 && rig.IsAt(rig.root, 0.0f));
    REQUIRE(rig.fixture.world->With<SimulatingRoot>(
        rig.root, [](SimulatingRoot& root) noexcept { root.isSimulating = false; }));
    REQUIRE(rig.Tick(0.25));
    CHECK(rig.Calls() == 1 && rig.IsAt(rig.root, Speed * 0.25f));
}

// Actor가 움직임을 직접 가져가면 메시는 수정자를 부르지 않는다. 옮기는 쪽이 갖고 있던 움직임까지
// 이어 붙여 받고 한 번 부른다.
TEST(SkeletalMeshRootMotionModifier_MoverCalls) {
    MoverRig rig;
    REQUIRE(rig.ready && generated::WorldTestFixtures::RegisterModuleTypes(rig.fixture.modules) &&
            rig.Apply(Attack, rig.Moving()));
    ObjectHandle owner;
    REQUIRE(rig.With([&](SkeletalMeshComponent& c) noexcept {
        owner = c.GetOwner();
        return true;
    }));
    World& world = *rig.fixture.world;
    auto modifier = world.AddComponent<RootMotionModifierFixture>(owner);
    REQUIRE(modifier && !rig.Play(Attack).IsNull() && rig.Tick(0.25));
    const auto calls = [&]() noexcept {
        uint32 count = 0;
        CHECK(world.With<RootMotionModifierFixture>(
            modifier.Value(),
            [&](const RootMotionModifierFixture& value) noexcept { count = value.calls; }));
        return count;
    };
    CHECK(calls() == 0);
    const Optional<Transform3f> motion = AdvanceRootMotion(world, rig.component, 0.25);
    REQUIRE(motion && Near(motion->translation.x, Speed * 0.5f, Tolerance));
    RootMotionModifierContext context;
    context.provider = rig.component;
    context.deltaSeconds = 0.25;
    CHECK(Near(ModifyRootMotion(world, owner, context, *motion).translation.x, Speed * 0.5f,
               Tolerance));
    CHECK(calls() == 1);
}

} // namespace skeletal_mesh_root_motion_modifier_tests_file
} // namespace rocks::test
