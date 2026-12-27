#pragma once

#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <Object/FieldNotifications.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/ActorRegeneration.h>
#include <World/Level.generated.h>
#include <World/World.h>
#include <World/WorldCreationPermit.h>
#include <WorldTestFixtures/PlacedSwitchFixture.generated.h>
#include <WorldTestFixtures/PrefabFixture.generated.h>
#include <WorldTestFixtures/WorldTestFixtures.module.generated.h>

// 실행 중에 오가는 대상을 따르는 연결을 시험하는 도구다(Docs/Design/EngineRuntime 44.15절).
namespace rocks::world_entity_link_start {

using world_fixture::PlacedSwitch;
using world_fixture::PrefabHookActor;

inline constexpr Guid TargetId{0x574c5354ull, 1};
inline constexpr usize MaxSwitches = 4;

struct StartScene;

// 스위치 하나의 door가 바뀌었다는 통지를 센다.
struct DoorWatch {
    StartScene* scene = nullptr;
    usize index = 0;
    uint32 calls = 0;
    // 통지를 받을 때 할 일이다.
    void (*act)(StartScene& scene, usize index) noexcept = nullptr;
};

// 스위치들은 near에, 대상은 영구 Level에 산다. 모두 TargetId를 가리킨다.
struct StartScene {
    explicit StartScene(WorldKind kind = WorldKind::Game) noexcept
        : failing(allocator), types(allocator), modules(types, allocator) {
        REQUIRE(RegisterWorldTypes(modules));
        REQUIRE(generated::WorldTestFixtures::RegisterModuleTypes(modules));
        WorldDesc desc;
        desc.name = "EntityLinkStarts";
        desc.context = {0x454c5354ull, 1};
        desc.kind = kind;
        desc.timeStep = {1.0 / 60.0, 0.25, 8};
        auto made = UniquePtr<World>::TryMake(allocator, failing, types, desc);
        REQUIRE(made);
        world = Move(made.Value());
        REQUIRE((world->Initialize() && (kind == WorldKind::Editor || world->BeginPlay())));
        auto level = world->CreateLevel("Near");
        REQUIRE(level);
        near = level.Value();
        for (const FieldSchema& field : TypeOf<PlacedSwitch>().fields) {
            if (StringView(field.name.Data(), field.name.Size()) == StringView("door")) {
                door = field.id;
            }
        }

        REQUIRE(door != Guid{});
    }

    ~StartScene() {
        PrefabHookActor::SetAwakeHook(nullptr, nullptr);
        CHECK(world->Shutdown());
        world.Reset();
        CHECK(modules.Unregister());
    }

    // 편입하지 않은 Actor를 만든다.
    void Make(const TypeId& type, RootRef<Object>& held) noexcept {
        auto permit = world->BeginExternalCreation();
        REQUIRE(permit);
        auto context = permit.Value().CreateContext(allocator);
        REQUIRE(context);
        auto actor = context.Value()->Create<Actor>(type);
        REQUIRE(actor);
        const ObjectHandle handle = actor.Value();
        REQUIRE(context.Value()->Commit(Span<const ObjectHandle>(&handle, 1),
                                        Span<RootRef<Object>>(&held, 1)));
    }

    // 시작하지 않은 스위치를 편입해 지켜본다.
    void AddSwitch() noexcept {
        REQUIRE(count < MaxSwitches);
        RootRef<Object> held;
        Make(ObjectTypeIdOf<PlacedSwitch>(), held);
        const ObjectHandle handle = held.Handle();
        const Guid id{0x574c5354ull, 100 + count};
        const PathStep path{door};
        const ActorAdoptLink link{handle, Span<const PathStep>(&path, 1), TargetId};
        ActorAdoptGroup group;
        group.actorCount = 1;
        ActorAdoptOptions options;
        options.level = near;
        options.entityIds = Span<const Guid>(&id, 1);
        options.groups = Span<const ActorAdoptGroup>(&group, 1);
        options.entityLinks = Span<const ActorAdoptLink>(&link, 1);
        options.deferred = true;
        REQUIRE(world->AdoptActors(Span<RootRef<Object>>(&held, 1), options));
        switches[count] = handle;
        Watch(count++);
    }

    void AddStartedSwitches(usize wanted) noexcept {
        for (usize index = 0; index < wanted; ++index) {
            AddSwitch();
            REQUIRE(world->FinishSpawning(switches[count - 1]));
        }
    }

    void Watch(usize index) noexcept {
        watches[index].scene = this;
        watches[index].index = index;
        DoorWatch* watch = &watches[index];
        auto subscribed = world->Objects().TrySubscribe(
            world->Access(), switches[index], NotifyTarget{door},
            FieldChangeDelegate::CreateLambda([watch](ObjectHandle, Guid) noexcept {
                ++watch->calls;
                if (watch->act != nullptr) {
                    watch->act(*watch->scene, watch->index);
                }
            }));
        REQUIRE(subscribed);
    }

    // 시작하지 않은 대상이다. level이 null이면 영구 Level에 둔다.
    ObjectHandle AddTarget(ObjectHandle level = {}) noexcept {
        SpawnParams params;
        params.level = level.IsNull() ? world->PersistentLevel() : level;
        params.entityGuid = TargetId;
        auto made = world->SpawnActorDeferred(ObjectTypeIdOf<PrefabHookActor>(), params);
        CHECK(made);
        target = made ? made.Value() : ObjectHandle{};
        return target;
    }

    ObjectHandle StartTarget(ObjectHandle level = {}) noexcept {
        const ObjectHandle made = AddTarget(level);
        CHECK(world->FinishSpawning(made));
        return made;
    }

    // TargetId를 대신하는 Actor를 편입한다. 시작하지 않는다. failAt이 0이 아니면 편입의 그 번째
    // 할당을 실패시킨다. 되돌리는 것은 부르는 쪽이다.
    Result<ObjectHandle> TryAddStandIn(ActorAdoptOptions options = {}, uint64 failAt = 0) noexcept {
        RootRef<Object> held;
        Make(ObjectTypeIdOf<PrefabHookActor>(), held);
        const ObjectHandle handle = held.Handle();
        const Guid id{0x574c5354ull, 200 + standIns++};
        ActorAdoptGroup group;
        group.actorCount = 1;
        options.entityIds = Span<const Guid>(&id, 1);
        options.groups = Span<const ActorAdoptGroup>(&group, 1);
        options.deferred = true;
        if (options.standsFor.IsEmpty()) {
            options.standsFor = Span<const Guid>(&TargetId, 1);
        }

        if (failAt != 0) {
            failing.FailOnAttempt(failAt);
        }

        auto adopted = world->AdoptActors(Span<RootRef<Object>>(&held, 1), options);
        return adopted ? Result<ObjectHandle>::Success(handle)
                       : Result<ObjectHandle>::Failure(adopted.Error());
    }

    ObjectHandle StartStandIn(ActorAdoptOptions options = {}) noexcept {
        auto made = TryAddStandIn(options);
        CHECK((made && world->FinishSpawning(made.Value())));
        return made ? made.Value() : ObjectHandle{};
    }

    // 앞의 스위치 wanted개가 모두 actor를 가리키는지다.
    bool AllPointTo(usize wanted, ObjectHandle actor) noexcept {
        bool same = true;
        for (usize index = 0; index < wanted; ++index) {
            same = same && DoorOf(index) == actor;
        }

        return same;
    }

    void Destroy(ObjectHandle actor) noexcept {
        CHECK((world->DestroyActor(actor) && world->Settle()));
    }

    // 살아 있는 Actor의 handle이다. 아니면 null이다.
    ObjectHandle DoorOf(usize index) noexcept {
        auto held = world->With<PlacedSwitch>(
            switches[index], [](PlacedSwitch& value) noexcept { return value.door.Handle(); });
        CHECK(held);
        const bool live =
            held && world->HasActor(held.Value()) && !world->IsPendingDestroy(held.Value());
        return live ? held.Value() : ObjectHandle{};
    }

    void PointDoor(usize index, ObjectHandle actor) noexcept {
        CHECK(world->With<PlacedSwitch>(switches[index], [&](PlacedSwitch& value) noexcept {
            value.door = WeakObjectRef<Object>(actor);
        }));
    }

    bool IsLive(ObjectHandle actor) noexcept {
        return world->HasActor(actor) && !world->IsPendingDestroy(actor);
    }

    SystemAllocator allocator;
    test::NFailAllocator failing;
    TypeRegistry types;
    ModuleRegistration modules;
    UniquePtr<World> world;
    Guid door{};
    ObjectHandle near;
    ObjectHandle switches[MaxSwitches];
    DoorWatch watches[MaxSwitches];
    usize count = 0;
    usize standIns = 0;
    ObjectHandle target;
};

// 재생성한 Actor 하나의 옛 handle과 새 handle이다.
struct Moved {
    static ObjectHandle Map(void* user, ObjectHandle old) noexcept {
        const Moved& self = *static_cast<const Moved*>(user);
        return old == self.from ? self.to : old;
    }

    ObjectHandle from;
    ObjectHandle to;
};

// old를 새 Actor로 바꾼다. 필드의 값은 옮기지 않는다. survives가 거짓이면 새 Actor를 만들지 않는다.
inline ObjectHandle Regenerate(StartScene& scene, ObjectHandle old, bool survives) noexcept {
    World& world = *scene.world;
    ActorRegenerationRecord record(scene.allocator);
    CHECK(world.CaptureActorRegeneration(old, record));
    CHECK(world.EndActorsForRegeneration(Span<const ObjectHandle>(&old, 1)));
    Moved moved{old, ObjectHandle{}};
    if (survives) {
        auto fresh = world.SpawnActorForRegeneration(record.type, record);
        CHECK(fresh);
        moved.to = fresh ? fresh.Value() : ObjectHandle{};
        CHECK(world.RestoreActorRegeneration(moved.to, record, &Moved::Map, &moved));
    }

    // 참조 교체가 하는 일이다.
    for (usize index = 0; index < scene.count; ++index) {
        scene.switches[index] = Moved::Map(&moved, scene.switches[index]);
        if (scene.switches[index].IsNull()) {
            continue;
        }

        CHECK(world.With<PlacedSwitch>(scene.switches[index], [&](PlacedSwitch& value) noexcept {
            value.door = WeakObjectRef<Object>(Moved::Map(&moved, value.door.Handle()));
        }));
    }

    CHECK(world.RemapRegeneratedHandles(&Moved::Map, &moved));
    if (survives) {
        CHECK(world.FinishSpawning(moved.to));
    }

    world.ReleaseRegenerationSlot(old);
    return moved.to;
}

// actors를 한 묶음으로 다시 만든다. 비트가 선 것은 만들었다가 버린다. 실제 재생성처럼 그런 것의
// handle은 옛것 그대로 둔다. 성공한 것은 새 handle로 바꿔 적는다.
inline void RegenerateAll(StartScene& scene, Span<ObjectHandle> actors, uint32 lost) noexcept {
    struct Map {
        static ObjectHandle Find(void* user, ObjectHandle old) noexcept {
            const Map& self = *static_cast<const Map*>(user);
            for (usize index = 0; index < self.count; ++index) {
                if (self.from[index] == old) {
                    return self.to[index];
                }
            }

            return old;
        }

        ObjectHandle from[4];
        ObjectHandle to[4];
        usize count = 0;
    };

    World& world = *scene.world;
    REQUIRE(actors.Size() <= 4);
    Array<ActorRegenerationRecord> records(scene.allocator);
    for (const ObjectHandle actor : actors) {
        ActorRegenerationRecord record(scene.allocator);
        REQUIRE(
            (world.CaptureActorRegeneration(actor, record) && records.TryPushBack(Move(record))));
    }

    Map map;
    map.count = actors.Size();
    for (usize index = 0; index < map.count; ++index) {
        map.from[index] = map.to[index] = actors[index];
    }

    REQUIRE(world.EndActorsForRegeneration(Span<const ObjectHandle>(map.from, map.count)));
    // 버리는 것을 먼저 해서 나머지의 레코드가 하나도 없을 때를 본다.
    for (const bool losing : {true, false}) {
        for (usize index = 0; index < map.count; ++index) {
            if (((lost >> index & 1u) != 0) != losing) {
                continue;
            }

            auto fresh = world.SpawnActorForRegeneration(records[index].type, records[index]);
            REQUIRE(fresh);
            const ObjectHandle made = fresh.Value();
            if (losing) {
                REQUIRE(world.EndActorsForRegeneration(Span<const ObjectHandle>(&made, 1)));
            } else {
                map.to[index] = made;
            }
        }
    }

    for (usize index = 0; index < map.count; ++index) {
        if ((lost >> index & 1u) == 0) {
            CHECK(world.RestoreActorRegeneration(map.to[index], records[index], &Map::Find, &map));
        }
    }

    // 참조 교체가 하는 일이다.
    for (usize index = 0; index < scene.count; ++index) {
        CHECK(world.With<PlacedSwitch>(scene.switches[index], [&](PlacedSwitch& value) noexcept {
            value.door = WeakObjectRef<Object>(Map::Find(&map, value.door.Handle()));
        }));
    }

    CHECK(world.RemapRegeneratedHandles(&Map::Find, &map));
    for (usize index = 0; index < map.count; ++index) {
        if ((lost >> index & 1u) == 0) {
            CHECK(world.FinishSpawning(map.to[index]));
        }
    }

    for (usize index = 0; index < map.count; ++index) {
        world.ReleaseRegenerationSlot(map.from[index]);
        actors[index] = map.to[index];
    }
}

} // namespace rocks::world_entity_link_start
