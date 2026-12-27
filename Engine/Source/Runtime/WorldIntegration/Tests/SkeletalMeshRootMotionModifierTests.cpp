#include "RootMotionRig.h"

#include <Animation/RootMotionMode.generated.h>
#include <AnimationRuntime/Composition/AnimationCompositionRootMotionSource.h>
#include <World/Movement/IRootMotionModifier.generated.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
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

// 고치는 동안에는 이번 움직임이 나온 재생이 보인다. 처리기가 재생을 멈추거나, 다시 시작하거나,
// 메시나 Actor를 없애거나, root를 옮길 수 없게 해도 된다.
TEST(SkeletalMeshRootMotionModifier_Handler) {
    enum class Change : uint8 {
        None,
        Stop,
        Restart,
        RemoveMesh,
        DestroyActor,
        Freeze
    };
    struct Target {
        ModifierRig* rig;
        SkeletalMeshComponent* mesh;
        Handle handle;
        Change change;
    };
    for (const Change change : {Change::None, Change::Stop, Change::Restart, Change::RemoveMesh,
                                Change::DestroyActor, Change::Freeze}) {
        ModifierRig rig;
        REQUIRE(rig.ready);
        Target target{&rig, nullptr, rig.Play(Attack), change};
        REQUIRE(!target.handle.IsNull() && rig.With([&](SkeletalMeshComponent& c) noexcept {
            target.mesh = &c;
            return true;
        }));
        REQUIRE(rig.Modifier([&](RootMotionModifierFixture& value) noexcept {
            value.hookUser = &target;
            value.hook = [](void* user) noexcept {
                const Target& own = *static_cast<Target*>(user);
                const auto sources = own.mesh->RootMotionSources();
                CHECK(sources.Size() == 1 && sources[0].handle == own.handle &&
                      Near(sources[0].motion.translation.x, Speed * 0.25f, Tolerance));
                // 시간을 다시 진행하지 못한다.
                CHECK(!own.mesh->AdvanceRootMotion(0.25));
                World& world = *own.rig->fixture.world;
                switch (own.change) {
                case Change::None:
                    break;
                case Change::Stop:
                    CHECK(own.mesh->StopAnimationComposition(own.handle));
                    break;
                case Change::Restart:
                    CHECK(!own.rig->Play(Attack).IsNull());
                    break;
                case Change::RemoveMesh:
                    CHECK(world.DestroyComponent(own.rig->component));
                    break;
                case Change::DestroyActor:
                    CHECK(world.DestroyActor(own.rig->owner));
                    break;
                case Change::Freeze:
                    own.mesh->SetMobility(ComponentMobility::Static);
                    break;
                }
            };
        }));
        CHECK(rig.Tick(0.25));
        if (change == Change::RemoveMesh || change == Change::DestroyActor) {
            CHECK(!rig.With([](SkeletalMeshComponent&) noexcept { return true; }));
            continue;
        }

        CHECK(rig.IsActorAt(change == Change::Freeze ? 0.0f : Speed * 0.25f));
    }
}

// Actor가 움직임을 직접 가져가면 메시는 수정자를 부르지 않는다. 옮기는 쪽이 부른다.
TEST(SkeletalMeshRootMotionModifier_MoverCalls) {
    MoverRig rig;
    REQUIRE(rig.ready && generated::WorldTestFixtures::RegisterModuleTypes(rig.fixture.modules) &&
            rig.Apply(Attack, rig.Moving()));
    ObjectHandle owner;
    REQUIRE(rig.With([&](SkeletalMeshComponent& c) noexcept {
        owner = c.GetOwner();
        return true;
    }));
    auto modifier = rig.fixture.world->AddComponent<RootMotionModifierFixture>(owner);
    REQUIRE(modifier && !rig.Play(Attack).IsNull() && rig.Tick(0.25));
    CHECK(Near(rig.Advance(0.0), Speed * 0.25f, Tolerance));
    CHECK(rig.fixture.world->With<RootMotionModifierFixture>(
        modifier.Value(),
        [](const RootMotionModifierFixture& value) noexcept { CHECK(value.calls == 0); }));
}

} // namespace skeletal_mesh_root_motion_modifier_tests_file
} // namespace rocks::test
