#include <Base/Compiler.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <EditorBackend/WorldEditing/LevelSelectionView.h>
#include <Object/ModuleRegistration.h>
#include <Object/TypeRegistry.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Primitives/BoxComponent.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>

// 레벨 선택 나눠 읽기 시험이다(Docs/Design/RocksStrata 47장 STD292): Actor와 컴포넌트로 나눔·고른
// 순서, 파괴 대기·World 밖 원소는 빠짐, IsOnlyActor, 옮길 루트(Actor의 루트·조상 Actor가 함께면
// 빠짐, 고른 SceneComponent·조상 컴포넌트가 함께면 빠짐), 다시 읽기와 Clear.
#if ROCKS_WITH_EDITOR_DATA

using namespace rocks;

namespace level_selection_view_tests_file {

using editor::LevelSelectionView;

namespace {

constexpr double SelectionViewFrameSeconds = 1.0 / 60.0;

// 편집 World 하나다(소멸: World → 등록).
struct SelectionViewFixture {
    SelectionViewFixture() noexcept : types(allocator), modules(types, allocator) {
        registered = RegisterWorldTypes(modules).IsOk();
        WorldDesc desc;
        desc.name = "LevelSelectionView";
        desc.context = {0x4C53454C56494557ull, 1u};
        desc.timeStep = {SelectionViewFrameSeconds, 0.25, 8};
        desc.kind = WorldKind::Editor;
        auto created = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (created) {
            world = Move(created.Value());
        }
    }

    ~SelectionViewFixture() {
        world.Reset();
        CHECK(modules.Unregister().IsOk());
    }

    bool Start() noexcept {
        return registered && world && world->Initialize().IsOk();
    }

    // 루트 BoxComponent를 가진 Actor다. root에 그 컴포넌트를 준다.
    ObjectHandle Spawn(ObjectHandle& root) noexcept {
        auto spawned = world->SpawnActor<Actor>(SpawnParams{});
        if (!spawned) {
            return {};
        }

        auto added = world->AddComponent<BoxComponent>(spawned.Value());
        if (!added) {
            return {};
        }

        root = added.Value();
        auto rooted = world->With<Actor>(spawned.Value(), [&](Actor& value) noexcept {
            return value.SetRootComponent(added.Value());
        });
        return rooted ? spawned.Value() : ObjectHandle{};
    }

    // actor에 parent 아래 SceneComponent를 더한다.
    ObjectHandle AddChild(ObjectHandle actor, ObjectHandle parent) noexcept {
        auto added = world->AddComponent<SceneComponent>(actor);
        if (!added || !Attach(added.Value(), parent)) {
            return {};
        }

        return added.Value();
    }

    bool Attach(ObjectHandle child, ObjectHandle parent) noexcept {
        return world
            ->With<SceneComponent>(
                child, [&](SceneComponent& value) noexcept { return value.AttachTo(parent); })
            .IsOk();
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    UniquePtr<World> world;
    bool registered = false;
};

bool SameHandles(Span<const ObjectHandle> actual, Span<const ObjectHandle> expected) noexcept {
    if (actual.Size() != expected.Size()) {
        return false;
    }

    for (usize index = 0; index < actual.Size(); ++index) {
        if (actual[index] != expected[index]) {
            return false;
        }
    }

    return true;
}

} // namespace

TEST(LevelSelectionView_SplitsActorsAndComponents) {
    SelectionViewFixture fixture;
    REQUIRE(fixture.Start());
    ObjectHandle rootA;
    ObjectHandle rootB;
    const ObjectHandle a = fixture.Spawn(rootA);
    const ObjectHandle b = fixture.Spawn(rootB);
    REQUIRE(!a.IsNull());
    REQUIRE(!b.IsNull());

    LevelSelectionView view(fixture.allocator);
    CHECK(view.Actors().IsEmpty());
    CHECK(!view.IsOnlyActor(a));

    // 고른 순서 그대로 나눈다.
    const ObjectHandle mixed[] = {b, rootB, a, rootA};
    REQUIRE(view.Read(*fixture.world, mixed));
    const ObjectHandle actors[] = {b, a};
    const ObjectHandle components[] = {rootB, rootA};
    CHECK(SameHandles(view.Actors(), actors));
    CHECK(SameHandles(view.Components(), components));
    CHECK(view.Contains(rootB));
    CHECK(!view.IsOnlyActor(a));

    // 다시 읽으면 앞 목록을 덮는다. 컴포넌트가 함께여도 Actor 하나다.
    const ObjectHandle one[] = {a, rootA};
    REQUIRE(view.Read(*fixture.world, one));
    CHECK(view.IsOnlyActor(a));
    CHECK(!view.IsOnlyActor(b));
    CHECK(!view.Contains(b));

    view.Clear();
    CHECK(view.Actors().IsEmpty());
    CHECK(view.Components().IsEmpty());
    CHECK(!view.Contains(a));
}

TEST(LevelSelectionView_SkipsForeignAndPendingDestroy) {
    SelectionViewFixture fixture;
    REQUIRE(fixture.Start());
    ObjectHandle rootA;
    ObjectHandle rootB;
    const ObjectHandle a = fixture.Spawn(rootA);
    const ObjectHandle b = fixture.Spawn(rootB);
    REQUIRE(!a.IsNull());
    REQUIRE(!b.IsNull());
    REQUIRE(fixture.world->DestroyActor(b));

    LevelSelectionView view(fixture.allocator);
    const ObjectHandle mixed[] = {b, ObjectHandle{}, a};
    REQUIRE(view.Read(*fixture.world, mixed));
    const ObjectHandle kept[] = {a};
    CHECK(SameHandles(view.Actors(), kept));
    CHECK(view.Components().IsEmpty());
    CHECK(!view.Contains(b));
}

TEST(LevelSelectionView_ManipulationRootsSkipSelectedAncestors) {
    SelectionViewFixture fixture;
    REQUIRE(fixture.Start());
    ObjectHandle rootA;
    ObjectHandle rootB;
    const ObjectHandle a = fixture.Spawn(rootA);
    const ObjectHandle b = fixture.Spawn(rootB);
    REQUIRE(!a.IsNull());
    REQUIRE(!b.IsNull());
    const ObjectHandle child = fixture.AddChild(a, rootA);
    const ObjectHandle leaf = fixture.AddChild(a, child);
    REQUIRE(!child.IsNull());
    REQUIRE(!leaf.IsNull());
    // b는 a에 붙어 있다.
    REQUIRE(fixture.Attach(rootB, rootA));

    LevelSelectionView view(fixture.allocator);
    Array<ObjectHandle> roots(fixture.allocator);

    // Actor만이면 그 루트다. 조상 Actor가 함께면 자식 Actor는 빠진다(두 번 옮기지 않는다).
    const ObjectHandle onlyB[] = {b};
    REQUIRE(view.Read(*fixture.world, onlyB));
    REQUIRE(view.ManipulationRoots(*fixture.world, roots));
    const ObjectHandle expectB[] = {rootB};
    CHECK(SameHandles(roots.View(), expectB));

    const ObjectHandle both[] = {b, a};
    REQUIRE(view.Read(*fixture.world, both));
    REQUIRE(view.ManipulationRoots(*fixture.world, roots));
    const ObjectHandle expectA[] = {rootA};
    CHECK(SameHandles(roots.View(), expectA));

    // 컴포넌트를 골랐으면 그것만이다. 조상 컴포넌트가 함께면 자식은 빠진다.
    const ObjectHandle oneLeaf[] = {a, leaf};
    REQUIRE(view.Read(*fixture.world, oneLeaf));
    REQUIRE(view.ManipulationRoots(*fixture.world, roots));
    const ObjectHandle expectLeaf[] = {leaf};
    CHECK(SameHandles(roots.View(), expectLeaf));

    const ObjectHandle nested[] = {a, leaf, child};
    REQUIRE(view.Read(*fixture.world, nested));
    REQUIRE(view.ManipulationRoots(*fixture.world, roots));
    const ObjectHandle expectChild[] = {child};
    CHECK(SameHandles(roots.View(), expectChild));
}

} // namespace level_selection_view_tests_file

#endif
