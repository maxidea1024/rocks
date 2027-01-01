#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <LevelAssets/LevelAdopt.h>
#include <LevelAssets/LevelBody.h>
#include <ReflectionTestFixtures/ClassWithoutSubobject.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Level.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>
#include <World/WorldTypes.generated.h>
#include <WorldBody/WorldBody.h>
#include <WorldTestFixtures/PlacedActorFixture.generated.h>
#include <WorldTestFixtures/WorldTestFixtures.module.generated.h>

// 선언이 사라진 Component가 root이거나 부착 부모이던 레벨을 여는 시험이다(Docs/Design/Prefab/
// 39-VanishedSubobjects.ko.md 16.46.5절). 원래 클래스로 저장하고, 선언을 뺀 클래스를 등록한 다른
// World에서 연다. 살아남은 것이 저장할 때의 월드 자리에 있어야 한다.
using namespace rocks;
using reflection_fixture::ClassWithoutSubobject;
using world_fixture::PlacedActor;
using world_fixture::PlacedArm;
using world_fixture::PlacedMount;
using world_fixture::PlacedRoot;
namespace level_vanished_component_tests_file {

namespace {

constexpr double PlaceError = 1.0e-6;

bool IsNear(const Vec3d& left, const Vec3d& right) noexcept {
    return (left - right).Length() <= PlaceError * math::Max(1.0, right.Length());
}

bool IsSamePlace(const Transform& left, const Transform& right) noexcept {
    return IsNear(left.translation, right.translation) && IsNear(left.scale, right.scale) &&
           IsNear(left.rotation.RotateVector(Vec3d::UnitX()),
                  right.rotation.RotateVector(Vec3d::UnitX())) &&
           IsNear(left.rotation.RotateVector(Vec3d::UnitZ()),
                  right.rotation.RotateVector(Vec3d::UnitZ()));
}

// 위쪽 축으로 degrees도 돌리고 scale배로 키운 자리다.
Transform Place(double x, double y, double z, double degrees, double scale) noexcept {
    return Transform(
        Quatd::TryFromAxisAngle(Vec3d::UnitZ(), math::DegreesToRadians(degrees)).Value(),
        Vec3d(x, y, z), Vec3d(scale, scale, scale));
}

// World 하나와 그 타입이다.
struct Side {
    explicit Side(Allocator& allocator, uint64 context) noexcept
        : allocator(allocator), types(allocator), modules(types, allocator), context(context) {
        registered = RegisterWorldTypes(modules).IsOk();
    }

    ~Side() {
        if (world) {
            CHECK(world->Shutdown());
        }

        world.Reset();
        CHECK(modules.Unregister().IsOk());
    }

    bool Start() noexcept {
        WorldDesc desc;
        desc.name = "LevelVanished";
        desc.context = {0x4c564eull, context};
        desc.timeStep = {1.0 / 60.0, 0.25, 8};
        desc.kind = WorldKind::Editor;
        auto created = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (!registered || !created) {
            return false;
        }

        world = Move(created.Value());
        return world->Initialize().IsOk();
    }

    template <class T>
    bool Add() noexcept {
        return modules.RegisterIfAbsent(GeneratedType<T>::Schema(), GeneratedType<T>::Ops()).IsOk();
    }

    Allocator& allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    uint64 context = 0;
    bool registered = false;
    UniquePtr<World> world;
};

// PlacedActor의 선언 셋이다.
struct Parts {
    ObjectHandle base;
    ObjectHandle arm;
    ObjectHandle mount;
};

Parts PartsOf(World& world, ObjectHandle actor) noexcept {
    Parts parts;
    (void)world.With<PlacedActor>(actor, [&parts](PlacedActor& value) noexcept {
        parts = Parts{value.base.Handle(), value.arm.Handle(), value.mount.Handle()};
    });
    return parts;
}

Transform WorldOf(World& world, ObjectHandle component) noexcept {
    Transform out;
    (void)world.With<SceneComponent>(component, [&out](SceneComponent& scene) noexcept {
        if (auto placed = scene.TryWorldTransform()) {
            out = placed.Value();
        }
    });
    return out;
}

ObjectHandle ParentOf(World& world, ObjectHandle component) noexcept {
    auto parent = world.With<SceneComponent>(
        component, [](SceneComponent& scene) noexcept { return scene.Parent(); });
    return parent ? parent.Value() : ObjectHandle{};
}

ObjectHandle RootOf(World& world, ObjectHandle actor) noexcept {
    auto root =
        world.With<Actor>(actor, [](Actor& value) noexcept { return value.RootComponent(); });
    return root ? root.Value() : ObjectHandle{};
}

// 원래 클래스로 만든 레벨이다. owner의 부분이 나중에 사라지고 rider는 그대로인 Actor다. rider는
// 다른 클래스라야 부분을 잃지 않으므로 root만 가진 Actor다.
struct SavedLevel {
    explicit SavedLevel(Allocator& allocator) noexcept
        : source(allocator, 1), target(allocator, 2), body(allocator) {
        source.registered =
            source.registered &&
            generated::WorldTestFixtures::RegisterModuleTypes(source.modules).IsOk();
    }

    // 레벨과 Actor 셋(carrier, owner, rider)을 만들고 owner의 부분을 저마다 다른 자리에 둔다.
    bool Build() noexcept {
        if (!source.Start()) {
            return false;
        }

        World& world = *source.world;
        auto created = world.CreateLevel("Vanished");
        if (!created) {
            return false;
        }

        level = created.Value();
        SpawnParams params;
        params.level = level;
        auto first = world.SpawnActor<PlacedActor>(params);
        auto second = world.SpawnActor<Actor>(params);
        if (!first || !second) {
            return false;
        }

        owner = first.Value();
        rider = second.Value();
        auto added = world.AddComponent<PlacedArm>(rider);
        if (!added || !world.With<Actor>(rider, [&](Actor& value) noexcept {
                return value.SetRootComponent(added.Value()).IsOk();
            })) {
            return false;
        }

        seat = added.Value();
        parts = PartsOf(world, owner);
        return Put(parts.base, Place(300.0, -40.0, 20.0, 30.0, 2.0)) &&
               Put(parts.arm, Place(15.0, 25.0, 35.0, 90.0, 0.5)) &&
               Put(parts.mount, Place(-60.0, 5.0, 7.0, -45.0, 3.0)) &&
               Put(seat, Place(1.0, 2.0, 3.0, 15.0, 1.5));
    }

    bool Put(ObjectHandle component, const Transform& relative) noexcept {
        auto placed = source.world->With<SceneComponent>(
            component, [&relative](SceneComponent& scene) noexcept {
                return scene.SetRelativeTransform(relative).IsOk();
            });
        return placed && placed.Value();
    }

    bool Attach(ObjectHandle child, ObjectHandle parent, StringView socket = {}) noexcept {
        auto attached =
            source.world->With<SceneComponent>(child, [&](SceneComponent& scene) noexcept {
                return scene.AttachTo(parent, AttachmentRules::KeepRelativeTransform(), socket)
                    .IsOk();
            });
        return attached && attached.Value();
    }

    // 저장하고, changed로 바뀐 클래스를 등록한 World에서 연다.
    bool Reopen(const ClassWithoutSubobject& changed) noexcept {
        World& world = *source.world;
        if (!EncodeLevelBody(source.allocator, world.Objects(), source.types, world.Access(), level,
                             LevelSaveConfig::Editor, body) ||
            !target.Add<PlacedRoot>() || !target.Add<PlacedArm>() || !target.Add<PlacedMount>() ||
            !target.modules.RegisterIfAbsent(changed.Schema(), changed.Ops()) || !target.Start()) {
            return false;
        }

        World& opened = *target.world;
        WorldBodyLoadOptions options;
        options.configuration = ClassDefaultsConfiguration::Editor;
        auto stage = BeginLevelBody(
            target.allocator, opened.Objects(), target.types, opened.Access(), body.bytes.View(),
            WorldBodyTables{body.description.types.View(), body.description.subobjects.View()},
            options);
        if (!stage || !ValidateWorldBody(*stage.Value())) {
            return false;
        }

        vanished = stage.Value()->VanishedNodes().Size();
        auto adopted = AdoptLevelBody(target.allocator, opened, *stage.Value());
        if (!adopted || adopted.Value().droppedEntries != 0) {
            return false;
        }

        // Level은 WorldSettings도 가진다.
        Array<ObjectHandle> actors(target.allocator);
        auto listed = opened.With<Level>(adopted.Value().level, [&](Level& value) noexcept {
            return actors.TryAppend(value.Actors());
        });
        if (!listed) {
            return false;
        }

        for (const ObjectHandle actor : actors) {
            auto type = opened.Objects().AcquireType(opened.Access(), actor);
            if (!type) {
                return false;
            }

            newOwner = type.Value().Id() == TypeIdOf<PlacedActor>() ? actor : newOwner;
            newRider = type.Value().Id() == TypeIdOf<Actor>() ? actor : newRider;
        }

        newParts = PartsOf(opened, newOwner);
        newSeat = RootOf(opened, newRider);
        return !newOwner.IsNull() && !newRider.IsNull();
    }

    // 살아남은 Component가 저장할 때의 월드 자리에 있는지다.
    bool Kept(ObjectHandle before, ObjectHandle after) noexcept {
        return !after.IsNull() &&
               IsSamePlace(WorldOf(*target.world, after), WorldOf(*source.world, before));
    }

    Side source;
    Side target;
    LevelBodyEncodeResult body;
    ObjectHandle level;
    ObjectHandle owner;
    ObjectHandle rider;
    ObjectHandle seat;
    Parts parts;
    usize vanished = 0;
    ObjectHandle newOwner;
    ObjectHandle newRider;
    ObjectHandle newSeat;
    Parts newParts;
};

} // namespace

// root가 아닌 부분이 사라지면 그것에 붙어 있던 다른 Actor가 월드 자리를 지키며 root에 붙는다.
TEST(LevelVanishedComponents_ChildMovesToRoot) {
    SystemAllocator allocator;
    {
        SavedLevel scene(allocator);
        REQUIRE(scene.Build());
        REQUIRE(scene.Attach(scene.seat, scene.parts.arm));
        ClassWithoutSubobject changed(allocator);
        REQUIRE(changed.Begin<PlacedActor>() && changed.Remove("arm"));
        changed.DropDefaultsHook();
        REQUIRE(scene.Reopen(changed));
        World& world = *scene.target.world;
        CHECK(scene.vanished == 1);
        CHECK(scene.newParts.arm.IsNull());
        CHECK(RootOf(world, scene.newOwner) == scene.newParts.base);
        CHECK(ParentOf(world, scene.newSeat) == scene.newParts.base);
        CHECK(scene.Kept(scene.parts.base, scene.newParts.base));
        CHECK(scene.Kept(scene.parts.mount, scene.newParts.mount));
        CHECK(scene.Kept(scene.seat, scene.newSeat));
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// root가 사라지면 새 root가 옛 root의 자리와 부착 부모를 이어받고, 옛 root에 붙어 있던 것은 상대
// 값과 socket을 지킨 채 새 root에 붙는다.
TEST(LevelVanishedComponents_NewRootInherits) {
    SystemAllocator allocator;
    for (const bool carried : {false, true}) {
        SavedLevel scene(allocator);
        REQUIRE(scene.Build());
        const Transform oldRoot = WorldOf(*scene.source.world, scene.parts.base);
        if (carried) {
            REQUIRE(scene.Attach(scene.parts.base, scene.seat));
        } else {
            REQUIRE(scene.Attach(scene.seat, scene.parts.base));
        }

        ClassWithoutSubobject changed(allocator);
        REQUIRE(changed.Begin<PlacedActor>() && changed.Remove("base") && changed.MakeRoot("arm"));
        changed.DropDefaultsHook();
        REQUIRE(scene.Reopen(changed));
        World& world = *scene.target.world;
        CHECK(RootOf(world, scene.newOwner) == scene.newParts.arm);
        // 옛 root가 있던 자리다(arm이 있던 자리가 아니다).
        CHECK(scene.Kept(scene.parts.base, scene.newParts.arm));
        CHECK(ParentOf(world, scene.newParts.mount) == scene.newParts.arm);
        CHECK(scene.Kept(scene.parts.mount, scene.newParts.mount));
        CHECK(scene.Kept(scene.seat, scene.newSeat));
        if (carried) {
            CHECK(ParentOf(world, scene.newParts.arm) == scene.newSeat);
        } else {
            CHECK(ParentOf(world, scene.newParts.arm).IsNull());
            CHECK(ParentOf(world, scene.newSeat) == scene.newParts.arm);
            CHECK(IsSamePlace(WorldOf(world, scene.newParts.arm), oldRoot));
        }
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 사라진 것과 살아 있는 것이 섞인 사슬이다: seat → arm(사라짐) → mount(새 root) → base(사라짐).
// mount가 옛 root 자리로 옮겨 가도 seat의 자리는 저장할 때의 mount로 계산한다.
TEST(LevelVanishedComponents_ChainThroughNewRoot) {
    SystemAllocator allocator;
    {
        SavedLevel scene(allocator);
        REQUIRE(scene.Build());
        REQUIRE(scene.Attach(scene.parts.arm, scene.parts.mount));
        REQUIRE(scene.Attach(scene.seat, scene.parts.arm));
        ClassWithoutSubobject changed(allocator);
        REQUIRE(changed.Begin<PlacedActor>() && changed.Remove("arm") && changed.Remove("base") &&
                changed.MakeRoot("mount"));
        changed.DropDefaultsHook();
        REQUIRE(scene.Reopen(changed));
        World& world = *scene.target.world;
        CHECK(scene.vanished == 2);
        CHECK(RootOf(world, scene.newOwner) == scene.newParts.mount);
        CHECK(scene.Kept(scene.parts.base, scene.newParts.mount));
        CHECK(ParentOf(world, scene.newSeat) == scene.newParts.mount);
        CHECK(scene.Kept(scene.seat, scene.newSeat));
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 새 클래스에 root 선언이 없으면 떼어 내고 월드 자리를 지킨다.
TEST(LevelVanishedComponents_NoNewRootDetaches) {
    SystemAllocator allocator;
    {
        SavedLevel scene(allocator);
        REQUIRE(scene.Build());
        REQUIRE(scene.Attach(scene.seat, scene.parts.base));
        ClassWithoutSubobject changed(allocator);
        REQUIRE(changed.Begin<PlacedActor>() && changed.Remove("base"));
        changed.DropDefaultsHook();
        REQUIRE(scene.Reopen(changed));
        World& world = *scene.target.world;
        for (const ObjectHandle part : {scene.newSeat, scene.newParts.arm, scene.newParts.mount}) {
            CHECK(!part.IsNull() && ParentOf(world, part).IsNull());
        }

        CHECK(scene.Kept(scene.parts.arm, scene.newParts.arm));
        CHECK(scene.Kept(scene.parts.mount, scene.newParts.mount));
        CHECK(scene.Kept(scene.seat, scene.newSeat));
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 새 root가 옛 사슬의 아래에 있던 것이어도 순환이 생기지 않는다: mount → arm → base에서 base를
// 지우고 mount를 root로 삼는다.
TEST(LevelVanishedComponents_InvertedChainHasNoCycle) {
    SystemAllocator allocator;
    {
        SavedLevel scene(allocator);
        REQUIRE(scene.Build());
        REQUIRE(scene.Attach(scene.parts.mount, scene.parts.arm));
        ClassWithoutSubobject changed(allocator);
        REQUIRE(changed.Begin<PlacedActor>() && changed.Remove("base") &&
                changed.MakeRoot("mount"));
        changed.DropDefaultsHook();
        REQUIRE(scene.Reopen(changed));
        World& world = *scene.target.world;
        CHECK(RootOf(world, scene.newOwner) == scene.newParts.mount);
        CHECK(ParentOf(world, scene.newParts.mount).IsNull());
        CHECK(ParentOf(world, scene.newParts.arm) == scene.newParts.mount);
        CHECK(scene.Kept(scene.parts.base, scene.newParts.mount));
        CHECK(scene.Kept(scene.parts.arm, scene.newParts.arm));
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

} // namespace level_vanished_component_tests_file
