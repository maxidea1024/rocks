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
#include <World/LevelSaveChecks.h>
#include <World/LevelStrip.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>
#include <World/WorldSettings.generated.h>
#include <World/WorldSettings.h>
#include <World/WorldCreationPermit.h>
#include <WorldTestFixtures/EditorOnlyFixture.generated.h>
#include <WorldTestFixtures/SaveFixture.generated.h>
#include <WorldTestFixtures/SubobjectFixture.generated.h>
#include <WorldTestFixtures/WorldTestFixtures.module.generated.h>

// 레벨 패키지의 World 몫 LP2w·LP3w 시험이다(Docs/Design/LevelPackage/06-World.ko.md 6.1·6.2·6.4절):
// 표시 이름 label, Level 소속 판정, 쿠킹 전처리 Strip, 편집 World의 순서 보존 제거, 복제 도메인
// 상수, 저장 검증(LD6·EditorOnly 규칙).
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
    // level의 Actor 배열에서 0번 WorldSettings를 뺀 것이다(그 자리가 WorldSettings인지도 본다).
    Array<ObjectHandle> ActorsOf(ObjectHandle level) noexcept {
        Array<ObjectHandle> listed(allocator);
        const ObjectHandle settings = world->LevelWorldSettings(level);
        auto copied = world->With<Level>(level, [&](Level& value) noexcept {
            const Span<const ObjectHandle> actors = value.Actors();
            if (actors.Size() == 0 || actors[0] != settings) {
                return false;
            }

            for (usize index = 1; index < actors.Size(); ++index) {
                if (!listed.TryPushBack(actors[index])) {
                    return false;
                }
            }

            return true;
        });
        CHECK(copied && copied.Value());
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

// probe의 강한 참조 필드를 target으로 쓴다.
Result<void> SetProbeStrong(World& world, ObjectHandle probe, ObjectHandle target) noexcept {
    return world.With<world_fixture::ReferenceProbeComponent>(
        probe, [&](world_fixture::ReferenceProbeComponent& value) noexcept {
            return world.Objects().SetReference(world.Access(), probe, value.strong, target);
        });
}

Result<void> SetProbeWeak(World& world, ObjectHandle probe, ObjectHandle target) noexcept {
    return world.With<world_fixture::ReferenceProbeComponent>(
        probe, [&](world_fixture::ReferenceProbeComponent& value) noexcept {
            value.weak = WeakObjectRef<Object>(target);
        });
}

#if ROCKS_WITH_EDITOR_DATA
Result<void> SetProbeEditorStrong(World& world, ObjectHandle probe, ObjectHandle target) noexcept {
    return world.With<world_fixture::ReferenceProbeComponent>(
        probe, [&](world_fixture::ReferenceProbeComponent& value) noexcept {
            return world.Objects().SetReference(world.Access(), probe, value.editorStrong, target);
        });
}
#endif

// level을 point로 검사해 진단을 돌려준다(성공 여부는 passed).
struct CheckOutcome {
    explicit CheckOutcome(Allocator& allocator) noexcept : found(allocator) {
    }

    bool passed = false;
    ErrorCode error = ErrorCode::None;
    Array<LevelDiagnostic> found;

    // code 진단의 수다.
    usize Count(LevelDiagnosticCode code) const noexcept {
        usize count = 0;
        for (const LevelDiagnostic& diagnostic : found) {
            count += diagnostic.code == code ? 1 : 0;
        }

        return count;
    }

    // code·object·target·fieldPath가 모두 같은 진단이 있는지다.
    bool Has(LevelDiagnosticCode code, ObjectHandle object, ObjectHandle target,
             StringView field) const noexcept {
        for (const LevelDiagnostic& diagnostic : found) {
            if (diagnostic.code == code && diagnostic.object == object &&
                diagnostic.target == target && diagnostic.fieldPath.View() == field) {
                return true;
            }
        }

        return false;
    }
};

// found에 expected와 코드·객체·대상·필드가 같은 진단이 있는지다.
bool HasDiagnostic(const Array<LevelDiagnostic>& found, const LevelDiagnostic& expected) noexcept {
    for (const LevelDiagnostic& diagnostic : found) {
        if (diagnostic.code == expected.code && diagnostic.object == expected.object &&
            diagnostic.target == expected.target &&
            diagnostic.fieldPath.View() == expected.fieldPath.View()) {
            return true;
        }
    }

    return false;
}

CheckOutcome RunCheck(PackageFixture& fixture, ObjectHandle level, LevelCheckPoint point) noexcept {
    CheckOutcome outcome(fixture.allocator);
    World& world = *fixture.world;
    auto checked = ValidateLevelForSave(world.Objects(), fixture.types, world.Access(), level,
                                        point, outcome.found);
    outcome.passed = checked.IsOk();
    outcome.error = checked ? ErrorCode::None : checked.Error();
    return outcome;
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

// 컴포넌트 이름이다(Docs/Design/RocksStrata 47장 STD294 — Actor와 같은 규칙).
TEST(LevelPackage_ComponentLabelIsEditorOnlyDisplayName) {
    PackageFixture fixture(WorldKind::Editor);
    REQUIRE(fixture.registered && fixture.world);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    auto actor = world.SpawnActor<Actor>();
    REQUIRE(actor);
    auto component = world.AddComponent<SceneComponent>(actor.Value());
    REQUIRE(component);
    char tooLong[Component::MaxLabelBytes + 1];
    for (char& byte : tooLong) {
        byte = 'a';
    }

    auto named = world.With<Component>(component.Value(), [&](Component& value) noexcept {
        CHECK(value.Label().IsEmpty());
        CHECK(value.SetLabel(StringView(tooLong, Component::MaxLabelBytes)).IsOk());
        CHECK(value.SetLabel("Handle").IsOk());
        CHECK(value.Label() == "Handle");
        CHECK(value.SetLabel(StringView(tooLong, sizeof(tooLong))).Error() ==
              ErrorCode::InvalidArgument);
        CHECK(value.Label() == "Handle");
    });
    CHECK(named.IsOk());

    REQUIRE(world.DestroyComponent(component.Value()));
    auto destroyed = world.With<Component>(component.Value(), [](Component& value) noexcept {
        return value.SetLabel("Gone").Error() == ErrorCode::Destroyed;
    });
    REQUIRE(destroyed);
    CHECK(destroyed.Value());

    // 쿠킹 본문에 빠지는 EditorOnly 필드다.
    bool found = false;
    for (const FieldSchema& field : GeneratedType<Component>::Schema().fields) {
        if (StringView(field.toolName.Data(), field.toolName.Size()) == Component::LabelFieldName) {
            found = true;
            CHECK(HasFlag(field.flags, FieldFlags::EditorOnly));
        }
    }

    CHECK(found);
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
    Array<LevelDiagnostic> stripFound(fixture.allocator);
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
#if ROCKS_WITH_EDITOR_DATA
    REQUIRE(world.With<Component>(
        keep.Value(), [](Component& value) noexcept { return value.SetLabel("Handle"); }));
#endif

    // 편입한 Level은 고치지 않는다.
    auto adopted = StripEditorOnlyLevelObjects(world.Objects(), world.Access(), level, stripFound);
    CHECK(!adopted && adopted.Error() == ErrorCode::InvalidArgument);

    ObjectRegistry scratch(fixture.allocator, fixture.types, {0x4c505354ull, 1});
    const ObjectAccessContext access = scratch.OwnerAccess();
    auto root = ReloadDetached(fixture, scratch, level);
    REQUIRE(root);
    auto stripped = StripEditorOnlyLevelObjects(scratch, access, root.Value().Handle(), stripFound);
    REQUIRE(stripped);
    CHECK(stripped.Value().removedActors == 1);
    CHECK(stripped.Value().removedComponents == 1);

    // 남은 Actor 둘·Component 둘이 원래 순서다(null 원소 없음). 0번은 persistent Level의
    // WorldSettings다.
    ObjectAccessScope scope(access);
    auto levelBorrow = scratch.Resolve<Level>(access, root.Value().Handle());
    REQUIRE(levelBorrow);
    auto levelObject = levelBorrow.Value().Get();
    REQUIRE(levelObject);
    const Span<const ObjectHandle> actors = levelObject.Value()->Actors();
    REQUIRE(actors.Size() == 3);
    CHECK(scratch.Resolve<WorldSettings>(access, actors[0]));
    for (const ObjectHandle remaining : actors) {
        CHECK(!remaining.IsNull());
        auto editor = scratch.Resolve<world_fixture::EditorMarkerActor>(access, remaining);
        CHECK(!editor);
    }

    auto firstBorrow = scratch.Resolve<Actor>(access, actors[1]);
    REQUIRE(firstBorrow);
    auto firstObject = firstBorrow.Value().Get();
    REQUIRE(firstObject);
    const Span<const ObjectHandle> components = firstObject.Value()->Components();
    REQUIRE(components.Size() == 2);
    for (const ObjectHandle component : components) {
        auto editor = scratch.Resolve<world_fixture::EditorMarkerComponent>(access, component);
        CHECK(!editor);
    }

#if ROCKS_WITH_EDITOR_DATA
    // 컴포넌트 이름은 저장했다 읽어도 같다.
    auto keptBorrow = scratch.Resolve<Component>(access, components[0]);
    REQUIRE(keptBorrow);
    auto keptObject = keptBorrow.Value().Get();
    REQUIRE(keptObject);
    CHECK(keptObject.Value()->Label() == "Handle");
#endif

    // 다시 해도 뺄 것이 없다.
    auto again = StripEditorOnlyLevelObjects(scratch, access, root.Value().Handle(), stripFound);
    REQUIRE(again);
    CHECK(again.Value().removedActors == 0);
    CHECK(again.Value().removedComponents == 0);
    auto notLevel = StripEditorOnlyLevelObjects(scratch, access, actors[1], stripFound);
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
    CHECK(cookedObject.Value()->Actors().Size() == 3);
    for (const ObjectHandle remaining : cookedObject.Value()->Actors()) {
        auto editor = cooked.Resolve<world_fixture::EditorMarkerActor>(cookedAccess, remaining);
        CHECK(!editor);
    }
}

// 쿠킹이 빼는 객체 판정(RocksStrata 40.8절 2 — IsUnderEditorOnlyClass): 자신이 EditorOnly
// 클래스이거나 Outer 사슬에 EditorOnly 클래스 객체가 있으면 참이다(EditorOnly Actor 아래의 보통
// Component 포함).
TEST(LevelPackage_IsUnderEditorOnlyClassFollowsOuters) {
    PackageFixture fixture(WorldKind::Editor);
    REQUIRE(fixture.registered && fixture.world);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    auto plain = world.SpawnActor<Actor>();
    auto marker = world.SpawnActor<world_fixture::EditorMarkerActor>();
    REQUIRE(plain && marker);
    auto kept = world.AddComponent<SceneComponent>(plain.Value());
    auto editorOnly = world.AddComponent<world_fixture::EditorMarkerComponent>(plain.Value());
    auto underMarker = world.AddComponent<SceneComponent>(marker.Value());
    REQUIRE(kept && editorOnly && underMarker);
    auto stripped = [&](ObjectHandle node) noexcept {
        auto result = IsUnderEditorOnlyClass(world.Objects(), world.Access(), node);
        return result ? (result.Value() ? 1 : 0) : -1;
    };

    CHECK(stripped(plain.Value()) == 0);
    CHECK(stripped(kept.Value()) == 0);
    CHECK(stripped(editorOnly.Value()) == 1);
    CHECK(stripped(marker.Value()) == 1);
    CHECK(stripped(underMarker.Value()) == 1);
    CHECK(stripped(world.PersistentLevel()) == 0);
}

TEST(LevelPackage_StripRejectsEditorOnlyRootWithoutChanges) {
    PackageFixture fixture(WorldKind::Editor);
    Array<LevelDiagnostic> stripFound(fixture.allocator);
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
    auto stripped = StripEditorOnlyLevelObjects(scratch, access, root.Value().Handle(), stripFound);
    CHECK(!stripped && stripped.Error() == ErrorCode::InvalidArgument);
    REQUIRE(stripFound.Size() == 1);
    CHECK(stripFound[0].code == LevelDiagnosticCode::EditorOnlyRoot);

    // root 판정은 배열을 바꾸기 전이라 Component 둘이 그대로다(0번은 persistent Level의
    // WorldSettings).
    ObjectAccessScope scope(access);
    auto levelBorrow = scratch.Resolve<Level>(access, root.Value().Handle());
    REQUIRE(levelBorrow);
    auto levelObject = levelBorrow.Value().Get();
    REQUIRE(levelObject && levelObject.Value()->Actors().Size() == 2);
    auto actorBorrow = scratch.Resolve<Actor>(access, levelObject.Value()->Actors()[1]);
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

// 소속 안 참조·소유 배열의 EditorOnly 객체·EditorOnly 필드의 EditorOnly 참조·EditorOnly 객체를
// 가리키는 weak는 위반이 아니다(세 지점 모두 통과).
TEST(LevelPackage_SaveChecksPassCleanLevel) {
    PackageFixture fixture(WorldKind::Editor);
    REQUIRE(fixture.registered && fixture.world);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    const ObjectHandle level = world.PersistentLevel();
    auto actor = world.SpawnActor<Actor>();
    auto other = world.SpawnActor<Actor>();
    auto marker = world.SpawnActor<world_fixture::EditorMarkerActor>();
    REQUIRE(actor && other && marker);
    auto scene = world.AddComponent<SceneComponent>(actor.Value());
    auto child = world.AddComponent<SceneComponent>(actor.Value());
    auto editorOnly = world.AddComponent<world_fixture::EditorMarkerComponent>(actor.Value());
    auto probe = world.AddComponent<world_fixture::ReferenceProbeComponent>(actor.Value());
    REQUIRE(scene && child && editorOnly && probe);
    REQUIRE(world.With<SceneComponent>(child.Value(), [&](SceneComponent& value) noexcept {
        return value.AttachTo(scene.Value());
    }));
    REQUIRE(SetProbeStrong(world, probe.Value(), other.Value()));
    REQUIRE(SetProbeWeak(world, probe.Value(), marker.Value()));
#if ROCKS_WITH_EDITOR_DATA
    REQUIRE(SetProbeEditorStrong(world, probe.Value(), editorOnly.Value()));
#endif

    for (LevelCheckPoint point :
         {LevelCheckPoint::EditorSave, LevelCheckPoint::Cook, LevelCheckPoint::CookedLoad}) {
        const CheckOutcome outcome = RunCheck(fixture, level, point);
        CHECK(outcome.passed);
        CHECK(outcome.found.IsEmpty());
    }

    // Level이 아니면 TypeMismatch다.
    const CheckOutcome notLevel = RunCheck(fixture, actor.Value(), LevelCheckPoint::EditorSave);
    CHECK(notLevel.error == ErrorCode::TypeMismatch);
    REQUIRE(world.Shutdown());
}

// 선언 subobject를 가진 Actor(Component Outer·부착이 선언에서 온다)도 깨끗한 Level이다(세 지점 모두
// 통과).
TEST(LevelPackage_SaveChecksPassSubobjectActor) {
    PackageFixture fixture(WorldKind::Editor);
    REQUIRE(fixture.registered && fixture.world);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    const ObjectHandle level = world.PersistentLevel();
    auto actor = world.SpawnActor<world_fixture::SubobjectActor>();
    REQUIRE(actor);
    for (LevelCheckPoint point :
         {LevelCheckPoint::EditorSave, LevelCheckPoint::Cook, LevelCheckPoint::CookedLoad}) {
        const CheckOutcome outcome = RunCheck(fixture, level, point);
        CHECK(outcome.passed);
        CHECK(outcome.error == ErrorCode::None);
        CHECK(outcome.found.IsEmpty());
    }

    REQUIRE(world.Shutdown());
}

// EditorOnly root·EditorOnly 부모·소유 배열 밖 강한 참조는 편집기 저장과 쿠킹에서 위반이고 쿠킹
// 본문 로드는 보지 않는다. Strip도 같은 위반으로 거부한다.
TEST(LevelPackage_SaveChecksReportEditorOnlyRules) {
    PackageFixture fixture(WorldKind::Editor);
    Array<LevelDiagnostic> stripFound(fixture.allocator);
    REQUIRE(fixture.registered && fixture.world);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    const ObjectHandle level = world.PersistentLevel();
    auto actor = world.SpawnActor<Actor>();
    REQUIRE(actor);
    auto markerScene = world.AddComponent<world_fixture::EditorMarkerScene>(actor.Value());
    auto child = world.AddComponent<SceneComponent>(actor.Value());
    auto editorOnly = world.AddComponent<world_fixture::EditorMarkerComponent>(actor.Value());
    auto probe = world.AddComponent<world_fixture::ReferenceProbeComponent>(actor.Value());
    REQUIRE(markerScene && child && editorOnly && probe);
    REQUIRE(world.With<Actor>(actor.Value(), [&](Actor& value) noexcept {
        return value.SetRootComponent(markerScene.Value());
    }));
    REQUIRE(world.With<SceneComponent>(child.Value(), [&](SceneComponent& value) noexcept {
        return value.AttachTo(markerScene.Value());
    }));
    REQUIRE(SetProbeStrong(world, probe.Value(), editorOnly.Value()));

    for (LevelCheckPoint point : {LevelCheckPoint::EditorSave, LevelCheckPoint::Cook}) {
        const CheckOutcome outcome = RunCheck(fixture, level, point);
        CHECK(!outcome.passed);
        CHECK(outcome.error == ErrorCode::InvalidArgument);
        CHECK(outcome.found.Size() == 3);
        CHECK(outcome.Has(LevelDiagnosticCode::EditorOnlyRoot, actor.Value(), markerScene.Value(),
                          "rootComponent"));
        CHECK(outcome.Has(LevelDiagnosticCode::EditorOnlyAttachment, child.Value(),
                          markerScene.Value(), "attachParent"));
        CHECK(outcome.Has(LevelDiagnosticCode::EditorOnlyStrongReference, probe.Value(),
                          editorOnly.Value(), "strong"));
        CHECK(outcome.Count(LevelDiagnosticCode::CrossLevelReference) == 0);
    }

    const CheckOutcome cookedLoad = RunCheck(fixture, level, LevelCheckPoint::CookedLoad);
    CHECK(cookedLoad.passed);

    // 강한 참조만 남겨도(root·부모를 되돌려) Strip이 쿠킹 검증으로 거부한다.
    REQUIRE(world.With<SceneComponent>(
        child.Value(), [](SceneComponent& value) noexcept { return value.Detach(); }));
    REQUIRE(world.With<Actor>(actor.Value(), [&](Actor& value) noexcept {
        return value.SetRootComponent(child.Value());
    }));
    const CheckOutcome strongOnly = RunCheck(fixture, level, LevelCheckPoint::Cook);
    CHECK(strongOnly.found.Size() == 1);
    CHECK(strongOnly.Count(LevelDiagnosticCode::EditorOnlyStrongReference) == 1);

    ObjectRegistry scratch(fixture.allocator, fixture.types, {0x4c505343ull, 1});
    const ObjectAccessContext access = scratch.OwnerAccess();
    auto copy = ReloadDetached(fixture, scratch, level);
    REQUIRE(copy);
    auto stripped = StripEditorOnlyLevelObjects(scratch, access, copy.Value().Handle(), stripFound);
    CHECK(!stripped && stripped.Error() == ErrorCode::InvalidArgument);
    REQUIRE(stripFound.Size() == 1);
    CHECK(stripFound[0].code == LevelDiagnosticCode::EditorOnlyStrongReference);
    stripFound.Clear();

    // 참조를 비우면 통과하고 Strip이 EditorOnly Component를 뺀다.
    REQUIRE(SetProbeStrong(world, probe.Value(), ObjectHandle{}));
    const CheckOutcome cleared = RunCheck(fixture, level, LevelCheckPoint::Cook);
    CHECK(cleared.passed);
    ObjectRegistry scratchAgain(fixture.allocator, fixture.types, {0x4c505344ull, 1});
    const ObjectAccessContext againAccess = scratchAgain.OwnerAccess();
    auto clean = ReloadDetached(fixture, scratchAgain, level);
    REQUIRE(clean);
    auto strippedAgain =
        StripEditorOnlyLevelObjects(scratchAgain, againAccess, clean.Value().Handle(), stripFound);
    REQUIRE(strippedAgain);
    CHECK(strippedAgain.Value().removedComponents == 2);
    REQUIRE(world.Shutdown());
}

// prefab 본문 검사(ValidateEditorOnlyObjects — Docs/Design/Prefab/29-Pf8Cook.ko.md 16.37.2절 C5)는
// Level 쿠킹 검증과 같은 EditorOnly 위반(코드·객체·대상·필드)을 낸다(World의 Actor는 Outer가 없어
// root가 된다). Outer 있는 root(Component)는 InvalidArgument이고 out은 그대로다. 모든 노드가
// EditorOnly면 남는 노드가 없어 볼 대상이 없다.
TEST(LevelPackage_EditorOnlyObjectsMatchLevelCheck) {
    PackageFixture fixture(WorldKind::Editor);
    REQUIRE(fixture.registered && fixture.world);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    const ObjectHandle level = world.PersistentLevel();
    auto actor = world.SpawnActor<Actor>();
    REQUIRE(actor);
    auto markerScene = world.AddComponent<world_fixture::EditorMarkerScene>(actor.Value());
    auto child = world.AddComponent<SceneComponent>(actor.Value());
    auto editorOnly = world.AddComponent<world_fixture::EditorMarkerComponent>(actor.Value());
    auto probe = world.AddComponent<world_fixture::ReferenceProbeComponent>(actor.Value());
    REQUIRE(markerScene && child && editorOnly && probe);
    REQUIRE(world.With<Actor>(actor.Value(), [&](Actor& value) noexcept {
        return value.SetRootComponent(markerScene.Value());
    }));
    REQUIRE(world.With<SceneComponent>(child.Value(), [&](SceneComponent& value) noexcept {
        return value.AttachTo(markerScene.Value());
    }));
    REQUIRE(SetProbeStrong(world, probe.Value(), editorOnly.Value()));
    const CheckOutcome levelOutcome = RunCheck(fixture, level, LevelCheckPoint::Cook);
    REQUIRE(levelOutcome.found.Size() == 3);

    Array<LevelDiagnostic> found(fixture.allocator);
    const ObjectHandle inner[] = {probe.Value()};
    auto outerRoot = ValidateEditorOnlyObjects(world.Objects(), fixture.types, world.Access(),
                                               Span<const ObjectHandle>(inner), found);
    CHECK(!outerRoot && outerRoot.Error() == ErrorCode::InvalidArgument);
    CHECK(found.IsEmpty());

    const ObjectHandle roots[] = {actor.Value()};
    auto checked = ValidateEditorOnlyObjects(world.Objects(), fixture.types, world.Access(),
                                             Span<const ObjectHandle>(roots), found);
    CHECK(!checked && checked.Error() == ErrorCode::InvalidArgument);
    REQUIRE(found.Size() == levelOutcome.found.Size());
    for (const LevelDiagnostic& expected : levelOutcome.found) {
        CHECK(HasDiagnostic(found, expected));
    }

    // EditorOnly Actor 하나뿐이면 볼 대상이 없다.
    auto marker = world.SpawnActor<world_fixture::EditorMarkerActor>();
    REQUIRE(marker);
    found.Clear();
    const ObjectHandle onlyEditor[] = {marker.Value()};
    CHECK(ValidateEditorOnlyObjects(world.Objects(), fixture.types, world.Access(),
                                    Span<const ObjectHandle>(onlyEditor), found));
    CHECK(found.IsEmpty());
    REQUIRE(world.Shutdown());
}

// 다른 Level 객체를 가리키는 강한·weak 참조는 LD6 위반이다. EditorOnly 필드의 참조는 편집기
// 저장만 위반이다(쿠킹에는 쓰이지 않는다).
TEST(LevelPackage_SaveChecksReportCrossLevelReferences) {
    PackageFixture fixture(WorldKind::Editor);
    REQUIRE(fixture.registered && fixture.world);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    const ObjectHandle level = world.PersistentLevel();
    auto other = world.CreateLevel("Other");
    REQUIRE(other);
    SpawnParams inOther;
    inOther.level = other.Value();
    auto foreign = world.SpawnActor<Actor>(inOther);
    REQUIRE(foreign);
    auto foreignScene = world.AddComponent<SceneComponent>(foreign.Value());
    auto actor = world.SpawnActor<Actor>();
    REQUIRE(foreignScene && actor);
    auto probe = world.AddComponent<world_fixture::ReferenceProbeComponent>(actor.Value());
    REQUIRE(probe);
    REQUIRE(SetProbeStrong(world, probe.Value(), foreign.Value()));
    REQUIRE(SetProbeWeak(world, probe.Value(), foreignScene.Value()));
    usize editorFieldReferences = 0;
#if ROCKS_WITH_EDITOR_DATA
    REQUIRE(SetProbeEditorStrong(world, probe.Value(), other.Value()));
    editorFieldReferences = 1;
#endif

    const CheckOutcome editorSave = RunCheck(fixture, level, LevelCheckPoint::EditorSave);
    CHECK(editorSave.error == ErrorCode::InvalidArgument);
    CHECK(editorSave.found.Size() == 2 + editorFieldReferences);
    CHECK(editorSave.Has(LevelDiagnosticCode::CrossLevelReference, probe.Value(), foreign.Value(),
                         "strong"));
    CHECK(editorSave.Has(LevelDiagnosticCode::CrossLevelReference, probe.Value(),
                         foreignScene.Value(), "weak"));
#if ROCKS_WITH_EDITOR_DATA
    CHECK(editorSave.Has(LevelDiagnosticCode::CrossLevelReference, probe.Value(), other.Value(),
                         "editorStrong"));
#endif

    const CheckOutcome cook = RunCheck(fixture, level, LevelCheckPoint::Cook);
    CHECK(cook.error == ErrorCode::InvalidArgument);
    CHECK(cook.found.Size() == 2);
    CHECK(cook.Count(LevelDiagnosticCode::CrossLevelReference) == 2);

    // Map 항목 참조도 위반이다(경로는 텍스트로 쓸 수 없어 맨 위 필드 + "[...]").
    REQUIRE(world.With<world_fixture::ReferenceProbeComponent>(
        probe.Value(), [&](world_fixture::ReferenceProbeComponent& value) noexcept {
            return world.Objects().SetMapReference(world.Access(), probe.Value(), value.mapped, 7,
                                                   foreign.Value());
        }));
    const CheckOutcome mapped = RunCheck(fixture, level, LevelCheckPoint::Cook);
    CHECK(mapped.found.Size() == 3);
    CHECK(mapped.Has(LevelDiagnosticCode::CrossLevelReference, probe.Value(), foreign.Value(),
                     "mapped[...]"));

    // 다른 Level 쪽에서 보면 그 Level 안 참조는 없다(probe는 이 Level 소속이 아니다).
    const CheckOutcome fromOther = RunCheck(fixture, other.Value(), LevelCheckPoint::EditorSave);
    CHECK(fromOther.passed);
    REQUIRE(world.Shutdown());
}

// 배치 기록 맞바꾸기(Docs/Design/Prefab/29-Pf8Cook.ko.md 16.37.3절 B1 — 레벨 쿠킹 재인코드):
// 편입하지 않은 사본 Level의 배치 기록과 호출자 배열을 맞바꾸고 다시 맞바꾸면 처음 그대로다. 편입한
// Level은 InvalidArgument이고 기록도 배열도 그대로다.
TEST(LevelStrip_ExchangeUnadoptedPlacements) {
    PackageFixture fixture(WorldKind::Editor);
    REQUIRE(fixture.registered && fixture.world);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    const ObjectHandle level = world.PersistentLevel();
    auto placement = [&](int32 value) noexcept {
        InstancedStruct<> element;
        if (element.Emplace<world_fixture::SavePlacement>(fixture.types, fixture.allocator)) {
            element.Get<world_fixture::SavePlacement>()->value = value;
        }

        return element;
    };
    {
        Array<InstancedStruct<>> saved(fixture.allocator);
        REQUIRE(saved.TryPushBack(placement(1)));
        REQUIRE(saved.TryPushBack(placement(2)));
        REQUIRE(world.SetLevelPlacements(level, Move(saved)));
    }

    auto valueAt = [](Span<const InstancedStruct<>> elements, usize index) noexcept {
        const auto* value = elements[index].Get<world_fixture::SavePlacement>();
        return value != nullptr ? value->value : -1;
    };

    // 편입한 Level은 고치지 않는다.
    Array<InstancedStruct<>> held(fixture.allocator);
    REQUIRE(held.TryPushBack(placement(3)));
    auto adopted = ExchangeUnadoptedLevelPlacements(world.Objects(), world.Access(), level, held);
    CHECK(!adopted && adopted.Error() == ErrorCode::InvalidArgument);
    REQUIRE(held.Size() == 1);
    CHECK(valueAt(held.View(), 0) == 3);
    auto kept = world.With<Level>(level, [&](Level& value) noexcept {
        return value.Placements().Size() == 2 && valueAt(value.Placements(), 0) == 1;
    });
    CHECK(kept && kept.Value());

    ObjectRegistry scratch(fixture.allocator, fixture.types, {0x4c505843ull, 1});
    const ObjectAccessContext access = scratch.OwnerAccess();
    auto root = ReloadDetached(fixture, scratch, level);
    REQUIRE(root);
    const ObjectHandle copy = root.Value().Handle();
    auto copyPlacements = [&]() noexcept -> Array<int32> {
        Array<int32> values(fixture.allocator);
        ObjectAccessScope scope(access);
        auto borrowed = scratch.Resolve<Level>(access, copy);
        auto object = borrowed ? borrowed.Value().Get() : Result<Level*>::Failure(borrowed.Error());
        if (object) {
            const Span<const InstancedStruct<>> elements = object.Value()->Placements();
            for (usize index = 0; index < elements.Size(); ++index) {
                CHECK(values.TryPushBack(valueAt(elements, index)));
            }
        }

        return values;
    };

    REQUIRE(ExchangeUnadoptedLevelPlacements(scratch, access, copy, held));
    REQUIRE(held.Size() == 2);
    CHECK(valueAt(held.View(), 0) == 1 && valueAt(held.View(), 1) == 2);
    {
        Array<int32> values = copyPlacements();
        REQUIRE(values.Size() == 1);
        CHECK(values[0] == 3);
    }

    REQUIRE(ExchangeUnadoptedLevelPlacements(scratch, access, copy, held));
    REQUIRE(held.Size() == 1);
    CHECK(valueAt(held.View(), 0) == 3);
    {
        Array<int32> values = copyPlacements();
        REQUIRE(values.Size() == 2);
        CHECK(values[0] == 1 && values[1] == 2);
    }

    // Level이 아닌 handle은 그 Resolve 오류다.
    auto notLevel = ExchangeUnadoptedLevelPlacements(scratch, access, ObjectHandle{}, held);
    CHECK(!notLevel);
}

} // namespace world_level_package_tests_file
