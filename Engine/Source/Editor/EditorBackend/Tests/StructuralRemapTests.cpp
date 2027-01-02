#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <EditorBackend/RegistryEditing.h>
#include <EditorBackend/Transactions/ObjectReplaceScope.h>
#include <EditorBackend/Transactions/TransactionScope.h>
#include <EditorBackend/WorldEditing/StructuralEdits.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeRegistry.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/SceneComponent.generated.h>
#include <World/SceneComponent.h>
#include <World/World.h>
#include <WorldTestFixtures/EditorOnlyFixture.generated.h>
#include <WorldTestFixtures/WorldTestFixtures.module.generated.h>

// World 구조 단계 reload remap 시험이다(Docs/Design/RocksStrata/15-Transactions.ko.md 15.13절 4 —
// RM1b): 생성 기록의 루트가 새 Actor로 바뀌어 undo·redo가 새 Actor를 없애고 되살림, 부착 기록의
// 부모 교체, Component 생성·루트 지정 기록의 교체, 루트·부착 부모가 끝나면 그 항목만 빠짐, 삭제
// 기록의 없음 쪽 owner가 바뀌면 그 항목만 빠짐(새 Outer 아래로는 같은 handle로 되살릴 수 없음).
#if ROCKS_WITH_EDITOR_DATA

using namespace rocks;

namespace structural_remap_tests_file {

using editor::AddComponentRecorded;
using editor::AttachRecorded;
using editor::DestroyActorsRecorded;
using editor::DestroyComponentsRecorded;
using editor::ObjectRemapInput;
using editor::ObjectRemapOutcome;
using editor::ObjectReplaceScope;
using editor::RegistryEditing;
using editor::SpawnActorRecorded;
using editor::TransactionHistory;
using editor::TransactionScope;
using world_fixture::ReferenceProbeComponent;

namespace {

constexpr double RemapFrameSeconds = 1.0 / 60.0;

class RemapActor final : public Actor {
    ROCKS_NATIVE_TYPE(RemapActor, Actor, 0x3d84b1e6f20a957cull, 0x8e19c4a7b05d63f2ull)

public:
    explicit RemapActor(Allocator& allocator) noexcept : Actor(allocator) {
    }
};

// 편집 World 하나와 그 Registry의 편집 기반이다(소멸: 편집 기반 → World → 등록).
struct Fixture {
    Fixture() noexcept : types(allocator), modules(types, allocator) {
        registered = RegisterWorldTypes(modules).IsOk() &&
                     generated::WorldTestFixtures::RegisterModuleTypes(modules).IsOk();
        auto token = RegisterNativeClass<RemapActor>(types);
        registered = registered && token.IsOk();
        if (token) {
            actorToken = token.Value();
            hasToken = true;
        }

        WorldDesc desc;
        desc.name = "StructuralRemap";
        desc.context = {0x52454D50ull, 1u};
        desc.timeStep = {RemapFrameSeconds, 0.25, 8};
        desc.kind = WorldKind::Editor;
        auto created = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (!created) {
            return;
        }

        world = Move(created.Value());
        auto made = UniquePtr<RegistryEditing>::TryMake(allocator, allocator, world->Objects(),
                                                        world->Access());
        if (made) {
            editing = Move(made.Value());
        }
    }

    ~Fixture() {
        editing.Reset();
        world.Reset();
        if (hasToken) {
            CHECK(types.Unregister(actorToken).IsOk());
        }

        CHECK(modules.Unregister().IsOk());
    }

    bool Start() noexcept {
        return registered && world && editing && world->Initialize().IsOk() &&
               editing->Start().IsOk();
    }

    TransactionHistory& History() noexcept {
        return editing->History();
    }

    bool IsAlive(ObjectHandle handle) noexcept {
        auto state = world->Objects().InspectLifecycle(world->Access(), handle);
        return state && state.Value() == ObjectLifecycle::Alive;
    }

    ObjectHandle Spawn() noexcept {
        auto spawned = world->SpawnActor<RemapActor>();
        return spawned ? spawned.Value() : ObjectHandle{};
    }

    ObjectHandle AddScene(ObjectHandle actor) noexcept {
        auto added = world->AddComponent<SceneComponent>(actor);
        return added ? added.Value() : ObjectHandle{};
    }

    ObjectHandle ParentOf(ObjectHandle scene) noexcept {
        auto parent = world->With<SceneComponent>(
            scene, [](SceneComponent& value) noexcept { return value.Parent(); });
        return parent ? parent.Value() : ObjectHandle{};
    }

    ObjectHandle RootOf(ObjectHandle actor) noexcept {
        auto root =
            world->With<Actor>(actor, [](Actor& value) noexcept { return value.RootComponent(); });
        return root ? root.Value() : ObjectHandle{};
    }

    // 교체 구간 안에서 RemapObjects를 부른다(구간은 닫고 돌려준다).
    Result<ObjectRemapOutcome> Remap(const ObjectRemapInput& input) noexcept {
        ObjectReplaceScope scope(History());
        if (!scope.IsOpen()) {
            return Result<ObjectRemapOutcome>::Failure(scope.Error());
        }

        return History().RemapObjects(input);
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    TypeRegistrationToken actorToken;
    bool hasToken = false;
    bool registered = false;
    UniquePtr<World> world;
    UniquePtr<RegistryEditing> editing;
};

} // namespace

// 생성 기록: 루트 Actor를 새 Actor로 바꾸면 undo가 새 Actor를 없애고 redo가 같은 handle로 되살린다.
// 옛 Actor는 건드리지 않는다.
TEST(StructuralRemap_SpawnFollowsFreshActor) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    TransactionHistory& history = fixture.History();
    ObjectHandle old{};
    {
        TransactionScope scope(history, "Add Actor");
        auto spawned = SpawnActorRecorded<RemapActor>(history, *fixture.world);
        REQUIRE(spawned);
        old = spawned.Value();
    }

    const ObjectHandle fresh = fixture.Spawn();
    REQUIRE(!fresh.IsNull());
    const ObjectReplacement pairs[] = {{old, fresh}};
    auto remapped = fixture.Remap(ObjectRemapInput{pairs, {}, {}});
    REQUIRE(remapped);
    CHECK(!remapped.Value().reset);
    REQUIRE(history.UndoCount() == 1);

    REQUIRE(history.Undo());
    CHECK(!fixture.IsAlive(fresh));
    CHECK(fixture.IsAlive(old));
    REQUIRE(history.Redo());
    CHECK(fixture.IsAlive(fresh));
    CHECK(fixture.IsAlive(old));
}

// 생성 기록의 루트가 끝나면 그 기록만 빠지고 남은 기록은 그대로 되돌린다.
TEST(StructuralRemap_EndedRootIsDropped) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    TransactionHistory& history = fixture.History();
    ObjectHandle kept{};
    ObjectHandle spawned{};
    for (ObjectHandle* made : {&kept, &spawned}) {
        TransactionScope scope(history, "Add Actor");
        auto actor = SpawnActorRecorded<RemapActor>(history, *fixture.world);
        REQUIRE(actor);
        *made = actor.Value();
    }

    REQUIRE(history.UndoCount() == 2);
    const ObjectHandle endedHandles[] = {spawned};
    auto remapped = fixture.Remap(ObjectRemapInput{{}, endedHandles, {}});
    REQUIRE(remapped);
    CHECK(!remapped.Value().reset);
    CHECK(remapped.Value().droppedEntries == 1 && remapped.Value().droppedTransactions == 1);
    REQUIRE(history.UndoCount() == 1);
    REQUIRE(history.Undo());
    CHECK(!fixture.IsAlive(kept));
}

// 없앤 Actor가 붙어 있던 부모가 끝나면 부모 없이 그 World 자리로 되살아난다.
TEST(StructuralRemap_DeletedChildKeepsWorldPlace) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    TransactionHistory& history = fixture.History();
    const ObjectHandle owner = fixture.Spawn();
    const ObjectHandle doomed = fixture.Spawn();
    REQUIRE(!owner.IsNull() && !doomed.IsNull());
    const ObjectHandle parent = fixture.AddScene(owner);
    const ObjectHandle child = fixture.AddScene(doomed);
    REQUIRE(!parent.IsNull() && !child.IsNull());
    const auto place = [&](ObjectHandle scene, double x) noexcept {
        auto moved =
            fixture.world->With<SceneComponent>(scene, [&](SceneComponent& value) noexcept {
                Transform at;
                at.translation = Vec3d(x, 0.0, 0.0);
                return value.SetRelativeTransform(at);
            });
        return moved.IsOk();
    };
    REQUIRE(place(parent, 100.0));
    REQUIRE(fixture.world->With<SceneComponent>(
        child, [&](SceneComponent& value) noexcept { return value.AttachTo(parent); }));
    REQUIRE(place(child, 5.0));
    {
        TransactionScope scope(history, "Delete");
        const ObjectHandle one[] = {doomed};
        REQUIRE(DestroyActorsRecorded(history, *fixture.world, one));
    }

    const ObjectHandle endedHandles[] = {parent};
    auto remapped = fixture.Remap(ObjectRemapInput{{}, endedHandles, {}});
    REQUIRE(remapped);
    CHECK(!remapped.Value().reset);
    REQUIRE(history.Undo());
    REQUIRE(fixture.IsAlive(child));
    CHECK(fixture.ParentOf(child).IsNull());
    auto restored = fixture.world->With<SceneComponent>(
        child, [](SceneComponent& value) noexcept { return value.WorldTransformOrComponents(); });
    REQUIRE(restored);
    CHECK(restored.Value().translation.Equals(Vec3d(105.0, 0.0, 0.0), 1.0e-6));
}

// 없앤 Actor가 가리키던 객체가 끝나면 그 참조만 비운 채 되살아난다.
TEST(StructuralRemap_EndedImportsAreCleared) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    TransactionHistory& history = fixture.History();
    World& world = *fixture.world;
    const ObjectHandle owner = fixture.Spawn();
    const ObjectHandle doomed = fixture.Spawn();
    REQUIRE(!owner.IsNull() && !doomed.IsNull());
    const ObjectHandle strong = fixture.AddScene(owner);
    const ObjectHandle weak = fixture.AddScene(owner);
    auto probe = world.AddComponent<ReferenceProbeComponent>(doomed);
    REQUIRE(!strong.IsNull() && !weak.IsNull() && probe);
    REQUIRE(world.With<ReferenceProbeComponent>(probe.Value(), [&](ReferenceProbeComponent& value) {
        value.weak = WeakObjectRef<Object>(weak);
        return world.Objects().SetReference(world.Access(), probe.Value(), value.strong, strong);
    }));
    {
        TransactionScope scope(history, "Delete");
        const ObjectHandle one[] = {doomed};
        REQUIRE(DestroyActorsRecorded(history, world, one));
    }

    const ObjectHandle endedHandles[] = {strong, weak};
    auto remapped = fixture.Remap(ObjectRemapInput{{}, endedHandles, {}});
    REQUIRE(remapped);
    CHECK(!remapped.Value().reset && remapped.Value().droppedEntries == 0);
    REQUIRE(history.Undo());
    REQUIRE(fixture.IsAlive(doomed) && fixture.IsAlive(probe.Value()));
    auto cleared = world.With<ReferenceProbeComponent>(
        probe.Value(), [](ReferenceProbeComponent& value) noexcept {
            return value.strong.Handle().IsNull() && value.weak.Handle().IsNull();
        });
    CHECK(cleared && cleared.Value());
}

// 더하고 지운 Component의 owner가 새 객체로 바뀌면 만들기와 지우기가 함께 빠진다. 앞의 만들기만
// 남으면 죽은 handle을 쥔다.
TEST(StructuralRemap_DroppedComponentLeavesNoRecord) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    TransactionHistory& history = fixture.History();
    const ObjectHandle old = fixture.Spawn();
    REQUIRE(!old.IsNull());
    // 루트가 없으면 더한 Component가 루트가 되어 지울 수 없으므로 루트를 먼저 둔다.
    const ObjectHandle root = fixture.AddScene(old);
    REQUIRE(!root.IsNull());
    REQUIRE(fixture.world->With<Actor>(
        old, [root](Actor& value) noexcept { return value.SetRootComponent(root); }));
    ObjectHandle component{};
    {
        TransactionScope scope(history, "Add Component");
        auto added = AddComponentRecorded<SceneComponent>(history, *fixture.world, old);
        REQUIRE(added);
        component = added.Value();
    }

    REQUIRE(fixture.RootOf(old) == root);

    {
        TransactionScope scope(history, "Delete Component");
        const ObjectHandle doomed[] = {component};
        REQUIRE(DestroyComponentsRecorded(history, *fixture.world, doomed));
    }

    REQUIRE(history.UndoCount() == 2);
    const ObjectHandle fresh = fixture.Spawn();
    REQUIRE(!fresh.IsNull());
    const ObjectReplacement pairs[] = {{old, fresh}};
    auto remapped = fixture.Remap(ObjectRemapInput{pairs, {}, {}});
    REQUIRE(remapped);
    CHECK(!remapped.Value().reset);
    CHECK(history.UndoCount() == 0 && history.RedoCount() == 0);
}

// 부착 기록: 부모를 새 Component로 바꾸면 redo가 새 부모에 붙인다. 부모가 끝나면 그 기록만
// 빠지고 지금 부착은 그대로다.
TEST(StructuralRemap_AttachFollowsFreshParent) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    TransactionHistory& history = fixture.History();
    const ObjectHandle actor = fixture.Spawn();
    REQUIRE(!actor.IsNull());
    const ObjectHandle parent = fixture.AddScene(actor);
    const ObjectHandle child = fixture.AddScene(actor);
    const ObjectHandle freshParent = fixture.AddScene(actor);
    REQUIRE(!parent.IsNull() && !child.IsNull() && !freshParent.IsNull());
    {
        TransactionScope scope(history, "Attach");
        REQUIRE(AttachRecorded(history, *fixture.world, child, parent));
    }

    REQUIRE(history.Undo());
    CHECK(fixture.ParentOf(child).IsNull());
    const ObjectReplacement pairs[] = {{parent, freshParent}};
    auto remapped = fixture.Remap(ObjectRemapInput{pairs, {}, {}});
    REQUIRE(remapped);
    CHECK(!remapped.Value().reset);
    REQUIRE(history.Redo());
    CHECK(fixture.ParentOf(child) == freshParent);

    const ObjectHandle endedHandles[] = {freshParent};
    auto ended = fixture.Remap(ObjectRemapInput{{}, endedHandles, {}});
    REQUIRE(ended);
    CHECK(!ended.Value().reset && ended.Value().droppedEntries == 1);
    CHECK(history.UndoCount() == 0);
    CHECK(fixture.ParentOf(child) == freshParent);
}

// Component 생성과 루트 지정 기록: Component를 새 Component로 바꾸면 undo가 새 Component를 없애고
// 루트를 비우며, redo가 되살려 루트로 둔다.
TEST(StructuralRemap_ComponentRootFollowsFresh) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    TransactionHistory& history = fixture.History();
    const ObjectHandle actor = fixture.Spawn();
    REQUIRE(!actor.IsNull());
    ObjectHandle old{};
    {
        TransactionScope scope(history, "Add Component");
        auto added = AddComponentRecorded<SceneComponent>(history, *fixture.world, actor);
        REQUIRE(added);
        old = added.Value();
    }

    REQUIRE(fixture.RootOf(actor) == old);
    const ObjectHandle fresh = fixture.AddScene(actor);
    REQUIRE(!fresh.IsNull());
    const ObjectReplacement pairs[] = {{old, fresh}};
    auto remapped = fixture.Remap(ObjectRemapInput{pairs, {}, {}});
    REQUIRE(remapped);
    CHECK(!remapped.Value().reset);

    REQUIRE(history.Undo());
    CHECK(!fixture.IsAlive(fresh));
    CHECK(fixture.RootOf(actor).IsNull());
    REQUIRE(history.Redo());
    CHECK(fixture.IsAlive(fresh));
    CHECK(fixture.RootOf(actor) == fresh);
}

// 삭제 기록: 없음 쪽 항목의 owner가 pairs면 되살릴 수 없으므로(붙잡은 슬롯은 (Outer, 이름)으로
// 맞춘다) 그 기록만 빠진다.
TEST(StructuralRemap_DestroyedComponentOwnerReplacedIsDropped) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    TransactionHistory& history = fixture.History();
    const ObjectHandle old = fixture.Spawn();
    REQUIRE(!old.IsNull());
    const ObjectHandle component = fixture.AddScene(old);
    REQUIRE(!component.IsNull());
    {
        TransactionScope scope(history, "Delete Component");
        const ObjectHandle doomed[] = {component};
        REQUIRE(DestroyComponentsRecorded(history, *fixture.world, doomed));
    }

    REQUIRE(!fixture.IsAlive(component));
    const ObjectHandle fresh = fixture.Spawn();
    REQUIRE(!fresh.IsNull());
    const ObjectReplacement pairs[] = {{old, fresh}};
    auto remapped = fixture.Remap(ObjectRemapInput{pairs, {}, {}});
    REQUIRE(remapped);
    CHECK(!remapped.Value().reset);
    CHECK(history.UndoCount() == 0);
    CHECK(history.RedoCount() == 0);
}

} // namespace structural_remap_tests_file

#endif
