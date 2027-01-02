#include "../Private/WorldEditing/DuplicateEntityIds.h"
#include "../Private/WorldEditing/ReferenceMove.h"

#include <Base/Compiler.h>
#include <Core/Algorithms.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <EditorBackend/RegistryEditing.h>
#include <EditorBackend/Transactions/TransactionScope.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeRegistry.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/SceneComponent.h>
#include <World/World.h>
#include <WorldTestFixtures/EditorOnlyFixture.generated.h>
#include <WorldTestFixtures/EntityReferenceFixture.generated.h>
#include <WorldTestFixtures/FixedReferenceFixture.generated.h>
#include <WorldTestFixtures/WorldTestFixtures.module.generated.h>

// 지울 객체를 가리키는 참조를 새 객체로 옮기는 시험이다(Docs/Design/Prefab/42-Pf10gMakePrefab.ko.md
// M2).
#if ROCKS_WITH_EDITOR_DATA

using namespace rocks;

namespace reference_move_tests_file {

using editor::RegistryEditing;
using editor::TransactionScope;
using editor::detail::DuplicateEntityIds;
using editor::detail::ReferenceMove;
using editor::detail::ReferenceMoveRefusal;
using editor::detail::RootNode;
using world_fixture::EntityReferenceProbeComponent;
using world_fixture::FixedReferenceComponent;
using world_fixture::ReferenceProbeComponent;

namespace {

struct RootedActor {
    ObjectHandle actor{};
    ObjectHandle root{};
};

// 지울 Actor old, 그 자리를 이을 Actor fresh, 밖에서 참조를 가진 Actor holder다.
struct MoveScene {
    MoveScene() noexcept : types(allocator), modules(types, allocator), doomed(allocator) {
        const bool registered = RegisterWorldTypes(modules).IsOk() &&
                                generated::WorldTestFixtures::RegisterModuleTypes(modules).IsOk();
        WorldDesc desc;
        desc.name = "ReferenceMove";
        desc.context = {0x5245464dull, 1u};
        desc.timeStep = {1.0 / 60.0, 0.25, 8};
        desc.kind = WorldKind::Editor;
        auto created = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (!registered || !created) {
            return;
        }

        world = Move(created.Value());
        auto made = UniquePtr<RegistryEditing>::TryMake(allocator, allocator, world->Objects(),
                                                        world->Access());
        if (!made) {
            return;
        }

        editing = Move(made.Value());
        if (!world->Initialize() || !editing->Start()) {
            return;
        }

        old = Spawn();
        fresh = Spawn();
        holder = Spawn();
        references = Add<ReferenceProbeComponent>(holder.actor);
        entities = Add<EntityReferenceProbeComponent>(holder.actor);
        inside = Add<ReferenceProbeComponent>(old.actor);
        ready = !references.IsNull() && !entities.IsNull() && !inside.IsNull() &&
                Point(references, old.root, old.actor) && Point(inside, old.root, old.actor) &&
                SetEntities() && ListDoomed();
    }

    ~MoveScene() {
        editing.Reset();
        world.Reset();
        CHECK(modules.Unregister().IsOk());
    }

    RootedActor Spawn() noexcept {
        RootedActor made;
        auto actor = world->SpawnActor<Actor>();
        if (!actor) {
            return made;
        }

        made.actor = actor.Value();
        made.root = Add<SceneComponent>(made.actor);
        CHECK(world->With<Actor>(made.actor, [&](Actor& value) noexcept {
            CHECK(value.SetRootComponent(made.root).IsOk());
        }));
        return made;
    }

    template <class T>
    ObjectHandle Add(ObjectHandle actor) noexcept {
        auto added = world->AddComponent<T>(actor);
        return added ? added.Value() : ObjectHandle{};
    }

    bool Point(ObjectHandle probe, ObjectHandle strong, ObjectHandle weak) noexcept {
        auto set = world->With<ReferenceProbeComponent>(
            probe, [&](ReferenceProbeComponent& value) noexcept {
                value.weak = WeakObjectRef<Object>(weak);
                return world->Objects()
                    .SetReference(world->Access(), probe, value.strong, strong)
                    .IsOk();
            });
        return set && set.Value();
    }

    bool SetEntities() noexcept {
        auto set = world->With<EntityReferenceProbeComponent>(
            entities, [&](EntityReferenceProbeComponent& value) noexcept {
                SoftEntityId listed(world->Objects().ObjectAllocator());
                SoftEntityId outside(world->Objects().ObjectAllocator());
                value.target.entity = world->GetEntityId(old.actor);
                listed.entity = world->GetEntityId(old.actor);
                outside.entity = world->GetEntityId(holder.actor);
                return value.others.TryPushBack(Move(listed)).IsOk() &&
                       value.others.TryPushBack(Move(outside)).IsOk();
            });
        return set && set.Value();
    }

    bool ListDoomed() noexcept {
        Array<ObjectHandle> nodes(allocator);
        if (!world->CollectSubtree(old.actor, nodes)) {
            return false;
        }

        for (const ObjectHandle node : nodes) {
            if (!doomed.TryPushBack(RootNode{node, 0})) {
                return false;
            }
        }

        algo::Sort(doomed.View(), [](const RootNode& left, const RootNode& right) noexcept {
            return ObjectHandleLess(left.handle, right.handle);
        });
        return true;
    }

    // old의 Entity를 to의 것으로 바꿀 표다.
    bool AddIds(ObjectHandle to, DuplicateEntityIds& ids) noexcept {
        auto level = world->GetActorLevel(old.actor);
        const Guid from = world->GetEntityId(old.actor);
        return level && ids.Add(level.Value(), Guid{}, from, world->GetEntityId(to), from).IsOk();
    }

    // holder의 모든 참조가 target을 가리키는지다.
    bool PointsTo(const RootedActor& target) noexcept {
        const Guid entity = world->GetEntityId(target.actor);
        const Guid outside = world->GetEntityId(holder.actor);
        auto objects = world->With<ReferenceProbeComponent>(
            references, [&](ReferenceProbeComponent& value) noexcept {
                return value.strong.Handle() == target.root && value.weak.Handle() == target.actor;
            });
        auto ids = world->With<EntityReferenceProbeComponent>(
            entities, [&](EntityReferenceProbeComponent& value) noexcept {
                return value.target.entity == entity && value.others.Size() == 2 &&
                       value.others[0].entity == entity && value.others[1].entity == outside;
            });
        return objects && objects.Value() && ids && ids.Value();
    }

    // 지울 Actor 안의 참조가 그대로인지다.
    bool InsideKept() noexcept {
        auto kept = world->With<ReferenceProbeComponent>(
            inside, [&](ReferenceProbeComponent& value) noexcept {
                return value.strong.Handle() == old.root && value.weak.Handle() == old.actor;
            });
        return kept && kept.Value();
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    UniquePtr<World> world;
    UniquePtr<RegistryEditing> editing;
    RootedActor old;
    RootedActor fresh;
    RootedActor holder;
    ObjectHandle references{};
    ObjectHandle entities{};
    ObjectHandle inside{};
    Array<RootNode> doomed;
    bool ready = false;
};

} // namespace

// 강한, weak, SoftEntityId가 모두 새 Actor로 옮겨지고 undo와 redo가 따라간다. 지울 Actor 안의
// 참조와 부착은 그대로다.
TEST(ReferenceMove_MovesOutsideReferences) {
    MoveScene scene;
    REQUIRE(scene.ready);
    World& world = *scene.world;
    const RootedActor child = scene.Spawn();
    REQUIRE(world.With<SceneComponent>(child.root, [&](SceneComponent& value) noexcept {
        CHECK(value.AttachTo(scene.old.root).IsOk());
    }));
    const auto attached = [&]() noexcept {
        auto parent = world.With<SceneComponent>(
            child.root, [](SceneComponent& value) noexcept { return value.Parent(); });
        return parent && parent.Value() == scene.old.root;
    };
    DuplicateEntityIds same(scene.allocator);
    DuplicateEntityIds ids(scene.allocator);
    REQUIRE(scene.AddIds(scene.old.actor, same) && scene.AddIds(scene.fresh.actor, ids));
    const ObjectReplacement pairs[] = {{scene.old.root, scene.fresh.root},
                                       {scene.old.actor, scene.fresh.actor}};
    editor::TransactionHistory& history = scene.editing->History();
    {
        TransactionScope scope(history, "Move");
        ReferenceMove references(history, world);
        REQUIRE(references.Check(scene.doomed.View(), same));
        CHECK(scene.PointsTo(scene.old));
        REQUIRE(references.Move(scene.doomed.View(), pairs, ids));
        CHECK(scene.PointsTo(scene.fresh));
        CHECK(scene.InsideKept() && attached());
    }

    REQUIRE(history.UndoCount() == 1);
    for (uint32 round = 0; round < 2; ++round) {
        REQUIRE(history.Undo());
        CHECK(scene.PointsTo(scene.old));
        REQUIRE(history.Redo());
        CHECK(scene.PointsTo(scene.fresh));
    }

    CHECK(scene.InsideKept() && attached());
}

// 옮긴 뒤의 단계가 실패하면 되돌린다. 짝이 지울 것 밖이거나 겹치면 아무것도 쓰지 않는다.
TEST(ReferenceMove_RevertRestores) {
    MoveScene scene;
    REQUIRE(scene.ready);
    DuplicateEntityIds ids(scene.allocator);
    REQUIRE(scene.AddIds(scene.fresh.actor, ids));
    const ObjectReplacement pairs[] = {{scene.old.actor, scene.fresh.actor},
                                       {scene.old.root, scene.fresh.root}};
    const ObjectReplacement outside[] = {{scene.holder.actor, scene.fresh.actor}};
    const ObjectReplacement twice[] = {pairs[0], pairs[0]};
    TransactionScope scope(scene.editing->History(), "Move");
    ReferenceMove references(scene.editing->History(), *scene.world);
    CHECK(references.Move(scene.doomed.View(), outside, ids).Error() == ErrorCode::InvalidArgument);
    CHECK(references.Move(scene.doomed.View(), twice, ids).Error() == ErrorCode::InvalidArgument);
    CHECK(scene.PointsTo(scene.old));
    REQUIRE(references.Move(scene.doomed.View(), pairs, ids));
    CHECK(scene.PointsTo(scene.fresh));
    REQUIRE(references.Revert());
    CHECK(scene.PointsTo(scene.old));
}

// 기록할 수 없는 자리(정적 배열)가 가리키면 가진 객체를 알리고 거부한다. 다른 참조도 그대로다.
TEST(ReferenceMove_RefusesFixedReference) {
    MoveScene scene;
    REQUIRE(scene.ready);
    World& world = *scene.world;
    const ObjectHandle fixed = scene.Add<FixedReferenceComponent>(scene.holder.actor);
    REQUIRE(!fixed.IsNull());
    REQUIRE(
        world.With<FixedReferenceComponent>(fixed, [&](FixedReferenceComponent& value) noexcept {
            CHECK(world.Objects()
                      .SetReference(world.Access(), fixed, value.pair[1], scene.old.actor)
                      .IsOk());
        }));
    DuplicateEntityIds ids(scene.allocator);
    REQUIRE(scene.AddIds(scene.fresh.actor, ids));
    const ObjectReplacement pairs[] = {{scene.old.actor, scene.fresh.actor},
                                       {scene.old.root, scene.fresh.root}};
    TransactionScope scope(scene.editing->History(), "Move");
    ReferenceMove references(scene.editing->History(), world);
    CHECK(references.Check(scene.doomed.View(), ids).Error() == ErrorCode::Unsupported);
    CHECK(references.Refusal() == ReferenceMoveRefusal::FixedReference);
    CHECK(references.Blocked() == fixed);
    CHECK(references.Move(scene.doomed.View(), pairs, ids).Error() == ErrorCode::Unsupported);
    CHECK(scene.PointsTo(scene.old));
}

} // namespace reference_move_tests_file

#endif
