#include <Base/Compiler.h>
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

// World 구조 단계 reload remap 시험이다(Docs/Design/RocksStrata/15-Transactions.ko.md 15.13절 4 —
// RM1b): 생성 기록의 루트가 새 Actor로 바뀌어 undo·redo가 새 Actor를 없애고 되살림, 부착 기록의
// 부모 교체, Component 생성·루트 지정 기록의 교체, 루트·부착 부모가 ended면 구간 끝 비우기, 삭제
// 기록의 없음 쪽 owner가 바뀌면 구간 끝 비우기(새 Outer 아래로는 같은 handle로 되살릴 수 없음).
#if ROCKS_WITH_EDITOR_DATA

using namespace rocks;

namespace structural_remap_tests_file {

using editor::AddComponentRecorded;
using editor::AttachRecorded;
using editor::DestroyComponentsRecorded;
using editor::ObjectRemapInput;
using editor::ObjectRemapOutcome;
using editor::ObjectReplaceScope;
using editor::RegistryEditing;
using editor::SpawnActorRecorded;
using editor::TransactionHistory;
using editor::TransactionScope;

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
        registered = RegisterWorldTypes(modules).IsOk();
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

// 생성 기록의 루트가 ended면 구간 끝에 기록부를 비운다.
TEST(StructuralRemap_EndedRootResets) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    TransactionHistory& history = fixture.History();
    ObjectHandle spawned{};
    {
        TransactionScope scope(history, "Add Actor");
        auto made = SpawnActorRecorded<RemapActor>(history, *fixture.world);
        REQUIRE(made);
        spawned = made.Value();
    }

    REQUIRE(history.UndoCount() == 1);
    const ObjectHandle endedHandles[] = {spawned};
    auto remapped = fixture.Remap(ObjectRemapInput{{}, endedHandles, {}});
    REQUIRE(remapped);
    CHECK(remapped.Value().reset);
    CHECK(history.UndoCount() == 0);
    CHECK(history.RedoCount() == 0);
}

// 부착 기록: 부모를 새 Component로 바꾸면 redo가 새 부모에 붙인다. 부모가 ended면 비운다.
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
    CHECK(ended.Value().reset);
    CHECK(history.UndoCount() == 0);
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
// 맞춘다) 구간 끝에 기록부를 비운다.
TEST(StructuralRemap_DestroyedComponentOwnerReplacedResets) {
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
    CHECK(remapped.Value().reset);
    CHECK(history.UndoCount() == 0);
    CHECK(history.RedoCount() == 0);
}

} // namespace structural_remap_tests_file

#endif
