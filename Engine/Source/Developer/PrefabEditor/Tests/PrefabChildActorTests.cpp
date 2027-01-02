#include <Base/InitializerList.h>
#include <PrefabEditor/PrefabNodeTag.h>
#include <TestSupport/Test.h>
#include <World/ChildActorComponent.generated.h>
#include <World/ChildActorComponent.h>
#include <WorldTestFixtures/ChildTemplateFixture.generated.h>
#include <WorldTestFixtures/ChildTemplateFixture.h>
#include <WorldTestFixtures/PrefabFixture.generated.h>
#include "PrefabInPlaceTestScene.h"

// 자식 Actor 템플릿의 prefab 전파 시험이다(Docs/Design/EngineRuntime 47.12절): 원형에서 템플릿만
// 바꿔 저장하면 놓인 인스턴스의 자식이 새 값으로 다시 만들어지고, 템플릿을 override한 인스턴스는
// 제 값을 지킨다. 제자리 갱신과 다시 spawn을 모두 본다.
namespace rocks::prefab_placement_test::prefab_child_actor_file {

using namespace in_place_test;
using world_fixture::TemplatePartComponent;
using world_fixture::TemplateTurretActor;

namespace {

constexpr int32 FirstPower = 11;
constexpr int32 RevisedPower = 12;
constexpr int32 InstancePower = 13;
constexpr Guid SecondInstance{0x43484c44ull, 2};
constexpr PrefabNodeTag PartTag{"Fixture.Part", "yes"};

// mount의 템플릿을 power만 바꾼 터릿의 값으로 둔다. 저장이 미룬 파괴(터릿과 옛 자식)가 남은 World를
// 거부하므로 끝에 정리한다.
bool SetPower(World& world, ObjectHandle mount, int32 power, Allocator& allocator) noexcept {
    SpawnParams params;
    params.transient = true;
    auto turret = world.SpawnActor<TemplateTurretActor>(params);
    Array<ChildActorTemplatePart> parts(allocator);
    return turret &&
           world.With<TemplateTurretActor>(
               turret.Value(),
               [power](TemplateTurretActor& value) noexcept { value.power = power; }) &&
           world.CaptureChildActorTemplate(turret.Value(), parts) &&
           world.DestroyActor(turret.Value()) &&
           world.With<ChildActorComponent>(mount,
                                           [&parts](ChildActorComponent& value) noexcept {
                                               return value.SetChildActorTemplate(parts);
                                           }) &&
           world.Settle();
}

// mount가 만든 자식의 power다(자식이 없으면 -1).
int32 PowerOf(World& world, ObjectHandle mount) noexcept {
    auto power = world.With<TemplateTurretActor>(
        world.ChildActorOf(mount), [](TemplateTurretActor& value) noexcept { return value.power; });
    return power ? power.Value() : -1;
}

uint32 TurretCount(World& world) noexcept {
    uint32 count = 0;
    CHECK(world.With<Level>(world.PersistentLevel(), [&](Level& level) noexcept {
        for (const Span<const ObjectHandle> actors : {level.Actors(), level.SpawnedActors()}) {
            for (const ObjectHandle actor : actors) {
                count += !world.IsPendingDestroy(actor) &&
                                 world.With<TemplateTurretActor>(
                                     actor, [](TemplateTurretActor&) noexcept {})
                             ? 1
                             : 0;
            }
        }
    }));
    return count;
}

// main에 터릿 자식을 두고 저장한 원형이다.
bool AuthorChild(InPlaceScene& scene) noexcept {
    return scene.ready && scene.AddMainComponent<ChildActorComponent>() &&
           scene.Edit().With<ChildActorComponent>(
               scene.component,
               [](ChildActorComponent& value) noexcept {
                   return value.SetChildActorClass(
                       ClassRef<Actor>(ObjectTypeIdOf<TemplateTurretActor>()));
               }) &&
           SetPower(scene.Edit(), scene.component, FirstPower, scene.Alloc()) && scene.Resave();
}

} // namespace

TEST(PrefabChildActor_PropagatesTheTemplate) {
    for (const bool respawn : {false, true}) {
        InPlaceScene scene(respawn ? "prefab-child-respawn" : "prefab-child-in-place");
        REQUIRE(AuthorChild(scene));
        World& world = scene.Edit();
        auto placed = scene.Place();
        auto changed = scene.Place(SecondInstance);
        REQUIRE(placed && changed);
        REQUIRE(world.Settle());
        const ObjectHandle mount = scene.Node(placed.Value(), ComponentNode);
        const ObjectHandle changedMount = scene.Node(changed.Value(), ComponentNode);
        const ObjectHandle oldChild = world.ChildActorOf(mount);
        CHECK(PowerOf(world, mount) == FirstPower);
        CHECK(PowerOf(world, changedMount) == FirstPower);
        REQUIRE(SetPower(world, changedMount, InstancePower, scene.Alloc()));
        REQUIRE(SetPower(world, scene.component, RevisedPower, scene.Alloc()));
        if (respawn) {
            // 본문의 모양이 바뀌면 다시 spawn한다.
            const ObjectHandle roots[] = {scene.main, scene.side, scene.owner,
                                          scene.save.Spawn<SaveActor>()};
            REQUIRE(scene.Resave(roots));
        } else {
            REQUIRE(scene.Resave());
        }

        PrefabRebaseResult first(scene.Alloc());
        PrefabRebaseResult second(scene.Alloc());
        REQUIRE(scene.Rebase(placed.Value(), first));
        REQUIRE(scene.Rebase(changed.Value(), second));
        CHECK(first.rebased && first.inPlace == !respawn);
        CHECK(second.rebased && second.inPlace == !respawn);
        REQUIRE(world.Settle());
        const ObjectHandle newMount = scene.Node(first.current, ComponentNode);
        CHECK((newMount == mount) == !respawn);
        CHECK(PowerOf(world, newMount) == RevisedPower);
        CHECK(!world.HasActor(oldChild) || world.IsPendingDestroy(oldChild));
        CHECK(PowerOf(world, scene.Node(second.current, ComponentNode)) == InstancePower);
        // 원형과 인스턴스 둘의 자식이다. 옛 자식은 남지 않는다.
        CHECK(TurretCount(world) == 3);
    }
}

// 자식은 저장하지 않으므로 태그를 내는 타입을 쓰는 클래스면 저장이 알린다.
TEST(PrefabChildActor_SaveWarnsAboutMissingTags) {
    InPlaceScene scene("prefab-child-tags");
    REQUIRE(AuthorChild(scene));
    LogCount warnings("child actors are not saved");
    REQUIRE(warnings.started);
    REQUIRE(scene.Resave());
    CHECK(warnings.Count() == 0);
    auto tag = RegisterPrefabNodeTag(scene.save.scene.hooks,
                                     GeneratedType<TemplatePartComponent>::Id(), PartTag);
    REQUIRE(tag);
    REQUIRE(scene.Resave());
    CHECK(warnings.Count() == 1);
}

} // namespace rocks::prefab_placement_test::prefab_child_actor_file
