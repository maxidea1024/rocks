#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <ObjectSerialization/ObjectGraph.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/Level.generated.h>
#include <World/LevelMembership.h>
#include <World/LevelStrip.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>
#include <World/WorldCreationPermit.h>
#include <WorldTestFixtures/EditorOnlyFixture.generated.h>
#include <WorldTestFixtures/WorldTestFixtures.module.generated.h>

// 레벨 패키지의 World 몫 LP2w 시험이다(Docs/Design/LevelPackage/06-World.ko.md 6.1·6.2절): 표시
// 이름 label, Level 소속 판정, 쿠킹 전처리 Strip, 편집 World의 순서 보존 제거, 복제 도메인 상수.
using namespace rocks;
namespace world_level_package_tests_file {

namespace {

constexpr double FrameSeconds = 1.0 / 60.0;

struct PackageFixture {
    explicit PackageFixture(WorldKind kind) noexcept : types(allocator), modules(types, allocator) {
        registered = RegisterWorldTypes(modules).IsOk() &&
                     generated::WorldTestFixtures::RegisterModuleTypes(modules).IsOk();
        WorldDesc desc;
        desc.name = "LevelPackage";
        desc.context = {0x4c504b47ull, static_cast<uint32>(kind) + 1u};
        desc.timeStep = {FrameSeconds, 0.25, 8};
        desc.kind = kind;
        auto created = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (created) {
            world = Move(created.Value());
        }
    }

    ~PackageFixture() {
        world.Reset();
        CHECK(modules.Unregister().IsOk());
    }

    // level의 Actor 목록 사본이다.
    Array<ObjectHandle> ActorsOf(ObjectHandle level) noexcept {
        Array<ObjectHandle> listed(allocator);
        auto copied = world->With<Level>(
            level, [&](Level& value) noexcept { return listed.TryAppend(value.Actors()); });
        CHECK(copied);
        return listed;
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    bool registered = false;
    UniquePtr<World> world;
};

// level 그래프를 일반 Registry(편입하지 않음 — 쿠커 임시 Registry 자리)로 다시 읽는다.
Result<RootRef<Object>> ReloadDetached(PackageFixture& fixture, ObjectRegistry& scratch,
                                       ObjectHandle level) noexcept {
    World& world = *fixture.world;
    auto bytes = SaveObjectGraph(fixture.allocator, world.Objects(), world.Access(), level);
    if (!bytes) {
        return Result<RootRef<Object>>::Failure(bytes.Error());
    }

    return LoadObjectGraph(fixture.allocator, scratch, fixture.types, scratch.OwnerAccess(),
                           bytes.Value().View());
}

} // namespace

TEST(LevelPackage_DuplicatedEntityDomainIsVersioned) {
    CHECK(World::DuplicatedEntityDomain == "Rocks.World.DuplicatedEntity.v1");
    CHECK(World::DuplicatedEntityDomain != World::LevelInstanceEntityDomain);
}

#if ROCKS_WITH_EDITOR_DATA
TEST(LevelPackage_LabelIsEditorOnlyDisplayName) {
    PackageFixture fixture(WorldKind::Editor);
    REQUIRE(fixture.registered && fixture.world);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    auto actor = world.SpawnActor<Actor>();
    REQUIRE(actor);
    // 비어 시작하고, 같은 값이어도 되며(정체성 아님), 상한을 넘으면 거부한다.
    auto initial = world.With<Actor>(actor.Value(),
                                     [](Actor& value) noexcept { return value.Label().IsEmpty(); });
    REQUIRE(initial);
    CHECK(initial.Value());
    auto named = world.With<Actor>(actor.Value(), [](Actor& value) noexcept {
        return value.SetLabel("Main Door").IsOk() && value.Label() == "Main Door";
    });
    REQUIRE(named);
    CHECK(named.Value());

    char tooLong[Actor::MaxLabelBytes + 1];
    for (char& byte : tooLong) {
        byte = 'a';
    }

    auto rejected = world.With<Actor>(actor.Value(), [&](Actor& value) noexcept {
        auto set = value.SetLabel(StringView(tooLong, sizeof(tooLong)));
        return !set && set.Error() == ErrorCode::InvalidArgument && value.Label() == "Main Door";
    });
    REQUIRE(rejected);
    CHECK(rejected.Value());

    auto exact = world.With<Actor>(actor.Value(), [&](Actor& value) noexcept {
        return value.SetLabel(StringView(tooLong, Actor::MaxLabelBytes)).IsOk();
    });
    REQUIRE(exact);
    CHECK(exact.Value());

    // 파괴 요청된 Actor는 바꾸지 않는다.
    REQUIRE(world.DestroyActor(actor.Value()));
    auto destroyed = world.With<Actor>(actor.Value(), [](Actor& value) noexcept {
        auto set = value.SetLabel("Gone");
        return !set && set.Error() == ErrorCode::Destroyed;
    });
    REQUIRE(destroyed);
    CHECK(destroyed.Value());
}
#endif

TEST(LevelPackage_MembershipClassifiesLevelObjects) {
    PackageFixture fixture(WorldKind::Editor);
    REQUIRE(fixture.registered && fixture.world);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    const ObjectHandle level = world.PersistentLevel();
    auto other = world.CreateLevel("Other");
    REQUIRE(other);
    auto actor = world.SpawnActor<Actor>();
    SpawnParams inOther;
    inOther.level = other.Value();
    auto foreign = world.SpawnActor<Actor>(inOther);
    REQUIRE(actor && foreign);
    auto component = world.AddComponent<SceneComponent>(actor.Value());
    auto foreignComponent = world.AddComponent<SceneComponent>(foreign.Value());
    REQUIRE(component && foreignComponent);

    LevelMembershipMap membership(fixture.allocator);
    auto early = membership.Classify(world.Objects(), world.Access(), actor.Value());
    CHECK(!early && early.Error() == ErrorCode::NotReady);
    auto notLevel = membership.Build(world.Objects(), world.Access(), actor.Value());
    CHECK(!notLevel && notLevel.Error() == ErrorCode::TypeMismatch);
    REQUIRE(membership.Build(world.Objects(), world.Access(), level));
    CHECK(membership.LevelHandle() == level);

    const auto classifies = [&](ObjectHandle object, LevelMembership expected) noexcept {
        auto kind = membership.Classify(world.Objects(), world.Access(), object);
        CHECK(kind);
        return kind && kind.Value() == expected;
    };
    CHECK(classifies(level, LevelMembership::Member));
    CHECK(classifies(actor.Value(), LevelMembership::Member));
    CHECK(classifies(component.Value(), LevelMembership::Member));
    CHECK(classifies(foreign.Value(), LevelMembership::OtherLevel));
    CHECK(classifies(foreignComponent.Value(), LevelMembership::OtherLevel));
    CHECK(classifies(other.Value(), LevelMembership::OtherLevel));
    CHECK(classifies(ObjectHandle{}, LevelMembership::OutsideWorld));

    // Outer가 없는 World 밖 객체(장부 밖 Component)는 World 객체가 아니다.
    auto permit = world.BeginExternalCreation();
    REQUIRE(permit);
    auto stray = world.Objects().NewObject<SceneComponent>(
        world.Access(), ObjectTypeIdOf<SceneComponent>(), {}, {}, permit.Value().CreationKey());
    permit.Value().Release();
    REQUIRE(stray);
    CHECK(classifies(stray.Value().Handle(), LevelMembership::OutsideWorld));

    // 편입하지 않은 사본(쿠커 임시 Registry 자리)에서도 같은 판정을 한다.
    ObjectRegistry scratch(fixture.allocator, fixture.types, {0x4c504d42ull, 1});
    const ObjectAccessContext scratchAccess = scratch.OwnerAccess();
    auto copy = ReloadDetached(fixture, scratch, level);
    REQUIRE(copy);
    LevelMembershipMap detached(fixture.allocator);
    REQUIRE(detached.Build(scratch, scratchAccess, copy.Value().Handle()));
    auto self = detached.Classify(scratch, scratchAccess, copy.Value().Handle());
    REQUIRE(self);
    CHECK(self.Value() == LevelMembership::Member);
}

TEST(LevelPackage_StripRemovesEditorOnlyObjectsInOrder) {
    PackageFixture fixture(WorldKind::Editor);
    REQUIRE(fixture.registered && fixture.world);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    const ObjectHandle level = world.PersistentLevel();
    auto first = world.SpawnActor<Actor>();
    auto marker = world.SpawnActor<world_fixture::EditorMarkerActor>();
    auto last = world.SpawnActor<Actor>();
    REQUIRE(first && marker && last);
    auto keep = world.AddComponent<SceneComponent>(first.Value());
    auto editorOnly = world.AddComponent<world_fixture::EditorMarkerComponent>(first.Value());
    auto keepToo = world.AddComponent<SceneComponent>(first.Value());
    REQUIRE(keep && editorOnly && keepToo);

    // 편입한 Level은 고치지 않는다.
    auto adopted = StripEditorOnlyLevelObjects(world.Objects(), world.Access(), level);
    CHECK(!adopted && adopted.Error() == ErrorCode::InvalidArgument);

    ObjectRegistry scratch(fixture.allocator, fixture.types, {0x4c505354ull, 1});
    const ObjectAccessContext access = scratch.OwnerAccess();
    auto root = ReloadDetached(fixture, scratch, level);
    REQUIRE(root);
    auto stripped = StripEditorOnlyLevelObjects(scratch, access, root.Value().Handle());
    REQUIRE(stripped);
    CHECK(stripped.Value().removedActors == 1);
    CHECK(stripped.Value().removedComponents == 1);

    // 남은 Actor 둘·Component 둘이 원래 순서다(null 원소 없음).
    ObjectAccessScope scope(access);
    auto levelBorrow = scratch.Resolve<Level>(access, root.Value().Handle());
    REQUIRE(levelBorrow);
    auto levelObject = levelBorrow.Value().Get();
    REQUIRE(levelObject);
    const Span<const ObjectHandle> actors = levelObject.Value()->Actors();
    REQUIRE(actors.Size() == 2);
    for (const ObjectHandle remaining : actors) {
        CHECK(!remaining.IsNull());
        auto editor = scratch.Resolve<world_fixture::EditorMarkerActor>(access, remaining);
        CHECK(!editor);
    }

    auto firstBorrow = scratch.Resolve<Actor>(access, actors[0]);
    REQUIRE(firstBorrow);
    auto firstObject = firstBorrow.Value().Get();
    REQUIRE(firstObject);
    const Span<const ObjectHandle> components = firstObject.Value()->Components();
    REQUIRE(components.Size() == 2);
    for (const ObjectHandle component : components) {
        auto editor = scratch.Resolve<world_fixture::EditorMarkerComponent>(access, component);
        CHECK(!editor);
    }

    // 다시 해도 뺄 것이 없다.
    auto again = StripEditorOnlyLevelObjects(scratch, access, root.Value().Handle());
    REQUIRE(again);
    CHECK(again.Value().removedActors == 0);
    CHECK(again.Value().removedComponents == 0);
    auto notLevel = StripEditorOnlyLevelObjects(scratch, access, actors[0]);
    CHECK(!notLevel && notLevel.Error() == ErrorCode::TypeMismatch);

    // 뺀 사본을 다시 인코딩하면 EditorOnly 객체가 본문에 없다(Include 발견이 찾지 않는다).
    auto encoded = SaveObjectGraph(fixture.allocator, scratch, access, root.Value().Handle());
    REQUIRE(encoded);
    ObjectRegistry cooked(fixture.allocator, fixture.types, {0x4c50434bull, 1});
    const ObjectAccessContext cookedAccess = cooked.OwnerAccess();
    auto cookedRoot = LoadObjectGraph(fixture.allocator, cooked, fixture.types, cookedAccess,
                                      encoded.Value().View());
    REQUIRE(cookedRoot);
    ObjectAccessScope cookedScope(cookedAccess);
    auto cookedLevel = cooked.Resolve<Level>(cookedAccess, cookedRoot.Value().Handle());
    REQUIRE(cookedLevel);
    auto cookedObject = cookedLevel.Value().Get();
    REQUIRE(cookedObject);
    CHECK(cookedObject.Value()->Actors().Size() == 2);
    for (const ObjectHandle remaining : cookedObject.Value()->Actors()) {
        auto editor = cooked.Resolve<world_fixture::EditorMarkerActor>(cookedAccess, remaining);
        CHECK(!editor);
    }
}

TEST(LevelPackage_StripRejectsEditorOnlyRootWithoutChanges) {
    PackageFixture fixture(WorldKind::Editor);
    REQUIRE(fixture.registered && fixture.world);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    auto actor = world.SpawnActor<Actor>();
    REQUIRE(actor);
    auto marker = world.AddComponent<world_fixture::EditorMarkerScene>(actor.Value());
    auto editorOnly = world.AddComponent<world_fixture::EditorMarkerComponent>(actor.Value());
    REQUIRE(marker && editorOnly);
    auto rooted = world.With<Actor>(actor.Value(), [&](Actor& value) noexcept {
        return value.SetRootComponent(marker.Value());
    });
    REQUIRE(rooted);

    ObjectRegistry scratch(fixture.allocator, fixture.types, {0x4c505254ull, 1});
    const ObjectAccessContext access = scratch.OwnerAccess();
    auto root = ReloadDetached(fixture, scratch, world.PersistentLevel());
    REQUIRE(root);
    auto stripped = StripEditorOnlyLevelObjects(scratch, access, root.Value().Handle());
    CHECK(!stripped && stripped.Error() == ErrorCode::InvalidArgument);

    // root 판정은 배열을 바꾸기 전이라 Component 둘이 그대로다.
    ObjectAccessScope scope(access);
    auto levelBorrow = scratch.Resolve<Level>(access, root.Value().Handle());
    REQUIRE(levelBorrow);
    auto levelObject = levelBorrow.Value().Get();
    REQUIRE(levelObject && levelObject.Value()->Actors().Size() == 1);
    auto actorBorrow = scratch.Resolve<Actor>(access, levelObject.Value()->Actors()[0]);
    REQUIRE(actorBorrow);
    auto actorObject = actorBorrow.Value().Get();
    REQUIRE(actorObject);
    CHECK(actorObject.Value()->Components().Size() == 2);
}

TEST(LevelPackage_EditorWorldKeepsActorOrderOnDestroy) {
    for (WorldKind kind : {WorldKind::Editor, WorldKind::Game}) {
        PackageFixture fixture(kind);
        REQUIRE(fixture.registered && fixture.world);
        World& world = *fixture.world;
        REQUIRE(world.Initialize());
        const ObjectHandle level = world.PersistentLevel();
        ObjectHandle spawned[4];
        for (ObjectHandle& handle : spawned) {
            auto actor = world.SpawnActor<Actor>();
            REQUIRE(actor);
            handle = actor.Value();
        }

        REQUIRE(world.DestroyActor(spawned[1]));
        REQUIRE(world.Tick(FrameSeconds));
        const Array<ObjectHandle> remaining = fixture.ActorsOf(level);
        REQUIRE(remaining.Size() == 3);
        CHECK(remaining[0] == spawned[0]);
        if (kind == WorldKind::Editor) {
            // 편집 World는 순서를 지킨다(배열 순서가 저장 값 — 6.2절).
            CHECK(remaining[1] == spawned[2]);
            CHECK(remaining[2] == spawned[3]);
        } else {
            // 게임 World는 끝 원소와 바꿔 뗀다(O(1)).
            CHECK(remaining[1] == spawned[3]);
            CHECK(remaining[2] == spawned[2]);
        }

        // 위치 장부가 맞아 이어지는 파괴도 맞는 원소를 뗀다.
        REQUIRE(world.DestroyActor(remaining[1]));
        REQUIRE(world.Tick(FrameSeconds));
        const Array<ObjectHandle> after = fixture.ActorsOf(level);
        REQUIRE(after.Size() == 2);
        CHECK(after[0] == spawned[0]);
        CHECK(after[1] == remaining[2]);
        REQUIRE(world.Shutdown());
    }
}

TEST(LevelPackage_EditorWorldKeepsOrderOnBatchedDestroys) {
    PackageFixture fixture(WorldKind::Editor);
    REQUIRE(fixture.registered && fixture.world);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    const ObjectHandle level = world.PersistentLevel();
    constexpr usize SpawnCount = 6;
    ObjectHandle spawned[SpawnCount];
    for (ObjectHandle& handle : spawned) {
        auto actor = world.SpawnActor<Actor>();
        REQUIRE(actor);
        handle = actor.Value();
    }

    // 한 정리에서 첫 원소·가운데·끝 원소를 함께 뗀다(위치 고치기가 이어진다).
    REQUIRE(world.DestroyActor(spawned[0]));
    REQUIRE(world.DestroyActor(spawned[2]));
    REQUIRE(world.DestroyActor(spawned[5]));
    REQUIRE(world.Tick(FrameSeconds));
    const Array<ObjectHandle> remaining = fixture.ActorsOf(level);
    REQUIRE(remaining.Size() == 3);
    CHECK(remaining[0] == spawned[1]);
    CHECK(remaining[1] == spawned[3]);
    CHECK(remaining[2] == spawned[4]);

    // 남은 위치가 맞아 첫 원소 하나만 다시 떼도 순서가 맞다.
    REQUIRE(world.DestroyActor(spawned[1]));
    REQUIRE(world.Tick(FrameSeconds));
    const Array<ObjectHandle> after = fixture.ActorsOf(level);
    REQUIRE(after.Size() == 2);
    CHECK(after[0] == spawned[3]);
    CHECK(after[1] == spawned[4]);
    REQUIRE(world.Shutdown());
}

} // namespace world_level_package_tests_file
