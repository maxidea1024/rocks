#include "../Private/WorldEditing/MakePrefabSelection.h"

#include <Base/Compiler.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Object/ModuleRegistration.h>
#include <Object/TypeRegistry.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/ChildActorComponent.generated.h>
#include <World/ChildActorComponent.h>
#include <World/Primitives/TriggerBox.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/SceneComponent.h>
#include <World/World.h>

// prefab으로 묶을 Actor를 모으고 거부하는 시험이다(Docs/Design/Prefab/42-Pf10gMakePrefab.ko.md).
// 놓은 prefab 인스턴스가 든 선택은 편집 세션이 있는 시험이 본다.
#if ROCKS_WITH_EDITOR_DATA

using namespace rocks;

namespace make_prefab_selection_tests_file {

using editor::MakePrefabFailure;
using editor::MakePrefabRefusal;
using editor::detail::CollectMakePrefabSelection;
using editor::detail::MakePrefabSelection;

namespace {

struct SelectionFixture {
    SelectionFixture() noexcept : types(allocator), modules(types, allocator) {
        const bool registered = RegisterWorldTypes(modules).IsOk();
        WorldDesc desc;
        desc.name = "MakePrefabSelection";
        desc.context = {0x4D505345ull, 1u};
        desc.timeStep = {1.0 / 60.0, 0.25, 8};
        desc.kind = WorldKind::Editor;
        auto created = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (created) {
            world = Move(created.Value());
            ready = registered && world->Initialize().IsOk();
        }
    }

    ~SelectionFixture() {
        world.Reset();
        CHECK(modules.Unregister().IsOk());
    }

    ObjectHandle RootOf(ObjectHandle actor) noexcept {
        auto root =
            world->With<Actor>(actor, [](Actor& value) noexcept { return value.RootComponent(); });
        return root ? root.Value() : ObjectHandle{};
    }

    // T 루트를 가진 Actor를 만들고 parent가 있으면 거기에 붙인다.
    template <class T = SceneComponent>
    ObjectHandle Spawn(ObjectHandle parent = {}, const SpawnParams& params = {}) noexcept {
        auto actor = world->SpawnActor<Actor>(params);
        if (!actor) {
            return {};
        }

        auto root = world->AddComponent<T>(actor.Value());
        if (!root) {
            return {};
        }

        auto rooted = world->With<Actor>(actor.Value(), [&](Actor& value) noexcept {
            return value.SetRootComponent(root.Value());
        });
        if (!rooted) {
            return {};
        }

        if (!parent.IsNull() && !Attach(root.Value(), parent)) {
            return {};
        }

        return actor.Value();
    }

    bool Attach(ObjectHandle child, ObjectHandle parent) noexcept {
        return world
            ->With<SceneComponent>(
                child, [&](SceneComponent& value) noexcept { return value.AttachTo(parent); })
            .IsOk();
    }

    Result<void> Collect(Span<const ObjectHandle> selected, MakePrefabSelection& out) noexcept {
        return CollectMakePrefabSelection(*world, selected, out, failure);
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    UniquePtr<World> world;
    MakePrefabFailure failure;
    bool ready = false;
};

} // namespace

// 붙은 것은 몇 단이든 함께 들고, 고른 것의 부모와 상관없는 Actor는 들지 않는다.
TEST(MakePrefabSelection_TakesAttachedActors) {
    SelectionFixture fixture;
    REQUIRE(fixture.ready);
    const ObjectHandle outside = fixture.Spawn();
    const ObjectHandle chosen = fixture.Spawn(fixture.RootOf(outside));
    const ObjectHandle child = fixture.Spawn(fixture.RootOf(chosen));
    const ObjectHandle grandchild = fixture.Spawn(fixture.RootOf(child));
    const ObjectHandle unrelated = fixture.Spawn();
    REQUIRE(!outside.IsNull() && !chosen.IsNull() && !child.IsNull());
    REQUIRE(!grandchild.IsNull() && !unrelated.IsNull());

    MakePrefabSelection out(fixture.allocator);
    const ObjectHandle twice[] = {chosen, chosen};
    REQUIRE(fixture.Collect(twice, out));
    REQUIRE(out.actors.Size() == 3);
    CHECK(out.actors[0] == chosen);
    CHECK(out.actors[1] == child);
    CHECK(out.actors[2] == grandchild);
    CHECK(out.instances.IsEmpty());
    CHECK(!out.level.IsNull());
    CHECK(fixture.failure.refusal == MakePrefabRefusal::None);

    // 부모와 자식을 함께 골라도 한 번씩만 든다.
    const ObjectHandle both[] = {grandchild, chosen};
    REQUIRE(fixture.Collect(both, out));
    CHECK(out.actors.Size() == 3);
    CHECK(out.actors[0] == grandchild);
}

TEST(MakePrefabSelection_RefusesEmptyAndUnsaved) {
    SelectionFixture fixture;
    REQUIRE(fixture.ready);
    MakePrefabSelection out(fixture.allocator);
    CHECK(fixture.Collect({}, out).Error() == ErrorCode::InvalidArgument);
    CHECK(fixture.failure.refusal == MakePrefabRefusal::Empty);

    SpawnParams params;
    params.transient = true;
    const ObjectHandle saved = fixture.Spawn();
    const ObjectHandle unsaved = fixture.Spawn({}, params);
    REQUIRE(!saved.IsNull() && !unsaved.IsNull());
    const ObjectHandle mixed[] = {saved, unsaved};
    CHECK(fixture.Collect(mixed, out).Error() == ErrorCode::Unsupported);
    CHECK(fixture.failure.refusal == MakePrefabRefusal::Unsaveable);
    CHECK(fixture.failure.object == unsaved);

    // 붙어 있어 함께 드는 것도 본다.
    REQUIRE(fixture.Attach(fixture.RootOf(unsaved), fixture.RootOf(saved)));
    const ObjectHandle parent[] = {saved};
    CHECK(fixture.Collect(parent, out).Error() == ErrorCode::Unsupported);
    CHECK(fixture.failure.refusal == MakePrefabRefusal::Unsaveable);
    CHECK(fixture.failure.object == unsaved);

    const ObjectHandle dead[] = {ObjectHandle{}};
    CHECK(!fixture.Collect(dead, out));
    CHECK(fixture.failure.refusal == MakePrefabRefusal::None);
}

TEST(MakePrefabSelection_RefusesSeveralLevels) {
    SelectionFixture fixture;
    REQUIRE(fixture.ready);
    auto second = fixture.world->CreateLevel("Second");
    REQUIRE(second);
    SpawnParams params;
    params.level = second.Value();
    const ObjectHandle first = fixture.Spawn();
    const ObjectHandle other = fixture.Spawn({}, params);
    REQUIRE(!first.IsNull() && !other.IsNull());
    const ObjectHandle mixed[] = {first, other};
    MakePrefabSelection out(fixture.allocator);
    CHECK(fixture.Collect(mixed, out).Error() == ErrorCode::Unsupported);
    CHECK(fixture.failure.refusal == MakePrefabRefusal::SeveralLevels);
    CHECK(fixture.failure.object == other);
}

// 자식 Actor는 컴포넌트가 다시 만들므로 넣지 않는다. 고를 수도 없고, 다른 Actor가 거기에 붙어
// 있으면 그 부착을 저장할 수 없다.
TEST(MakePrefabSelection_LeavesChildActors) {
    SelectionFixture fixture;
    REQUIRE(fixture.ready);
    World& world = *fixture.world;
    const ObjectHandle owner = fixture.Spawn<ChildActorComponent>();
    REQUIRE(!owner.IsNull());
    const ObjectHandle mount = fixture.RootOf(owner);
    REQUIRE(world.With<ChildActorComponent>(mount, [](ChildActorComponent& value) noexcept {
        return value.SetChildActorClass(ClassRef<Actor>(ObjectTypeIdOf<TriggerBox>()));
    }));
    const ObjectHandle childActor = world.ChildActorOf(mount);
    REQUIRE(!childActor.IsNull());

    MakePrefabSelection out(fixture.allocator);
    const ObjectHandle chosen[] = {owner};
    REQUIRE(fixture.Collect(chosen, out));
    REQUIRE(out.actors.Size() == 1);
    CHECK(out.actors[0] == owner);

    const ObjectHandle inner[] = {childActor};
    CHECK(fixture.Collect(inner, out).Error() == ErrorCode::Unsupported);
    CHECK(fixture.failure.refusal == MakePrefabRefusal::Unsaveable);

    const ObjectHandle guest = fixture.Spawn(fixture.RootOf(childActor));
    REQUIRE(!guest.IsNull());
    CHECK(fixture.Collect(chosen, out).Error() == ErrorCode::Unsupported);
    CHECK(fixture.failure.refusal == MakePrefabRefusal::NestedAttachment);
    CHECK(fixture.failure.object == guest);
}

} // namespace make_prefab_selection_tests_file

#endif
