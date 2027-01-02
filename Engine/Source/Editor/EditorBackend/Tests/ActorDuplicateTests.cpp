#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <EditorBackend/RegistryEditing.h>
#include <EditorBackend/Transactions/TransactionScope.h>
#include <EditorBackend/WorldEditing/ActorDuplicate.h>
#include <EditorBackend/WorldEditing/StructuralEdits.h>
#include <Object/ConstructionContext.h>
#include <Object/EventOps.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeRegistry.h>
#include <ObjectSerialization/ObjectGraph.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/ChildActorComponent.generated.h>
#include <World/ChildActorComponent.h>
#include <World/Component.generated.h>
#include <World/Level.generated.h>
#include <World/Primitives/TriggerBox.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/SceneComponent.h>
#include <World/World.h>
#include <World/WorldCreationPermit.h>
#include <WorldTestFixtures/EditorOnlyFixture.generated.h>
#include <WorldTestFixtures/EntityReferenceFixture.generated.h>
#include <WorldTestFixtures/FixedReferenceFixture.generated.h>
#include <WorldTestFixtures/NativeEditDataFixture.generated.h>
#include <WorldTestFixtures/PrefabFixture.generated.h>
#include <WorldTestFixtures/SkipFixture.generated.h>
#include <WorldTestFixtures/TransientSceneFixture.generated.h>
#include <WorldTestFixtures/WorldTestFixtures.module.generated.h>

// Actor 복제 시험이다(Docs/Design/RocksStrata/59-ActorDuplicate.ko.md 59.9절): 값, 참조, 이벤트,
// 부착과 옮기기, 이름, 차례, 거부, undo와 redo, 한도, 실패.
#if ROCKS_WITH_EDITOR_DATA

using namespace rocks;

namespace actor_duplicate_tests_file {

using editor::ActorDuplicateOptions;
using editor::ActorDuplicateRefusal;
using editor::ActorSpawn;
using editor::CheckActorDuplicate;
using editor::DestroyActorsRecorded;
using editor::DuplicateActorsRecorded;
using editor::RegistryEditing;
using editor::SpawnActorsRecorded;
using editor::SpawnPrepare;
using editor::TransactionHistory;
using editor::TransactionScope;
using world_fixture::EntityReferenceProbeComponent;
using world_fixture::FixedReferenceComponent;
using world_fixture::NativePayloadComponent;
using world_fixture::PrefabCacheActor;
using world_fixture::PrefabEventComponent;
using world_fixture::ReferenceProbeComponent;
using world_fixture::TransientSceneComponent;

namespace {

constexpr double DuplicateTolerance = 1.0e-6;

class CopyActor final : public Actor {
    ROCKS_NATIVE_TYPE(CopyActor, Actor, 0x51d0c9e47ab2f386ull, 0xb8e61f3a9c0d4725ull)

public:
    explicit CopyActor(Allocator& allocator) noexcept : Actor(allocator) {
    }
};

// 복제를 거부하는 클래스다.
class RefusingActor final : public Actor {
    ROCKS_NATIVE_TYPE(RefusingActor, Actor, 0x4e92a7f10d63c8b5ull, 0x8c3b5d7e2f1a6094ull)

public:
    explicit RefusingActor(Allocator& allocator) noexcept : Actor(allocator) {
    }

    bool CanBeDuplicated() const noexcept override {
        return false;
    }
};

// 등록 hook이 본 것을 적고, 부탁하면 실패하는 component다.
struct RegisterWatch {
    // 0이 아니면 그 차례의 등록이 실패한다(1부터).
    uint32 failAt = 0;
    uint32 calls = 0;
    // 등록할 때 부모가 이미 등록돼 있었는지와 World 자리다(마지막 등록).
    bool parentRegistered = false;
    Vec3d location{};
};

RegisterWatch g_registerWatch;

class WatchedScene final : public SceneComponent {
    ROCKS_NATIVE_TYPE(WatchedScene, SceneComponent, 0x7f06d3b8e419ca52ull, 0xd4a81c6e90b7f235ull)

public:
    explicit WatchedScene(Allocator& allocator) noexcept : SceneComponent(allocator) {
    }

    Result<void> OnRegister() noexcept override {
        ++g_registerWatch.calls;
        if (g_registerWatch.failAt == g_registerWatch.calls) {
            return Result<void>::Failure(ErrorCode::DependencyFailed);
        }

        g_registerWatch.location = WorldLocation();
        g_registerWatch.parentRegistered = false;
        if (!Parent().IsNull()) {
            auto registered = GetWorld().With<Component>(
                Parent(), [](Component& value) noexcept { return value.IsRegistered(); });
            g_registerWatch.parentRegistered = registered && registered.Value();
        }

        return SceneComponent::OnRegister();
    }
};

template <class T>
ErrorCode ErrorOf(const Result<T>& result) noexcept {
    return result ? ErrorCode::None : result.Error();
}

// 편집 World 하나와 그 Registry의 편집 기반이다. 편집 기반은 실패를 넣을 수 있는 allocator를 쓴다.
struct Fixture {
    Fixture() noexcept : failing(allocator), types(allocator), modules(types, allocator) {
        g_registerWatch = {};
        registered = RegisterWorldTypes(modules).IsOk() &&
                     generated::WorldTestFixtures::RegisterModuleTypes(modules).IsOk();
        Register<CopyActor>();
        Register<RefusingActor>();
        Register<WatchedScene>();
        WorldDesc desc;
        desc.name = "ActorDuplicate";
        desc.context = {0x44555043ull, 1u};
        desc.timeStep = {1.0 / 60.0, 0.25, 8};
        desc.kind = WorldKind::Editor;
        auto created = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (!created) {
            return;
        }

        world = Move(created.Value());
        auto made = UniquePtr<RegistryEditing>::TryMake(allocator, failing, world->Objects(),
                                                        world->Access());
        if (made) {
            editing = Move(made.Value());
        }
    }

    ~Fixture() {
        failing.DisableFailure();
        editing.Reset();
        world.Reset();
        while (tokenCount > 0) {
            CHECK(types.Unregister(tokens[--tokenCount]).IsOk());
        }

        CHECK(modules.Unregister().IsOk());
    }

    template <class T>
    void Register() noexcept {
        auto token = RegisterNativeClass<T>(types);
        registered = registered && token.IsOk();
        if (token) {
            tokens[tokenCount++] = token.Value();
        }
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

    // label과 위치를 둔 Actor다(루트는 T).
    template <class T = SceneComponent>
    ObjectHandle Spawn(StringView label, const Vec3d& location, ObjectHandle level = {}) noexcept {
        SpawnParams params;
        params.level = level;
        auto actor = world->SpawnActor<CopyActor>(params);
        if (!actor) {
            return {};
        }

        auto root = world->AddComponent<T>(actor.Value());
        if (!root) {
            return {};
        }

        auto set = world->With<Actor>(actor.Value(), [&](Actor& value) noexcept {
            if (auto rooted = value.SetRootComponent(root.Value()); !rooted) {
                return rooted;
            }

            return label.IsEmpty() ? Result<void>::Success() : value.SetLabel(label);
        });
        auto placed =
            world->With<SceneComponent>(root.Value(), [&](SceneComponent& scene) noexcept {
                return scene.SetRelativeLocation(location);
            });
        return set && placed ? actor.Value() : ObjectHandle{};
    }

    ObjectHandle RootOf(ObjectHandle actor) noexcept {
        auto root =
            world->With<Actor>(actor, [](Actor& value) noexcept { return value.RootComponent(); });
        return root ? root.Value() : ObjectHandle{};
    }

    // actor의 T 하나다.
    template <class T>
    ObjectHandle PartOf(ObjectHandle actor) noexcept {
        Array<ObjectHandle> parts(allocator);
        (void)world->With<Actor>(
            actor, [&](Actor& value) noexcept { (void)parts.TryAppend(value.Components()); });
        for (const ObjectHandle part : parts) {
            if (world->With<T>(part, [](T&) noexcept {})) {
                return part;
            }
        }

        return {};
    }

    bool Attach(ObjectHandle child, ObjectHandle parent, StringView socket = {}) noexcept {
        return world
            ->With<SceneComponent>(child,
                                   [&](SceneComponent& scene) noexcept {
                                       return scene.AttachTo(
                                           parent, AttachmentRules::KeepWorldTransform(), socket);
                                   })
            .IsOk();
    }

    ObjectHandle ParentOf(ObjectHandle scene) noexcept {
        auto parent = world->With<SceneComponent>(
            scene, [](SceneComponent& value) noexcept { return value.Parent(); });
        return parent ? parent.Value() : ObjectHandle{};
    }

    bool SocketIs(ObjectHandle scene, StringView socket) noexcept {
        auto same = world->With<SceneComponent>(scene, [&](SceneComponent& value) noexcept {
            return value.AttachSocketName() == socket;
        });
        return same && same.Value();
    }

    // scene이 World에서 location에 있는지다.
    bool IsAt(ObjectHandle scene, const Vec3d& location) noexcept {
        auto near_ = world->With<SceneComponent>(scene, [&](SceneComponent& value) noexcept {
            return (value.WorldLocation() - location).Length() <= DuplicateTolerance;
        });
        return near_ && near_.Value();
    }

    bool LabelIs(ObjectHandle actor, StringView label) noexcept {
        auto same = world->With<Actor>(
            actor, [&](Actor& value) noexcept { return value.Label() == label; });
        return same && same.Value();
    }

    // probe의 강한 참조와 weak 참조를 기록 없이 둔다.
    bool Point(ObjectHandle probe, ObjectHandle strong, ObjectHandle weak = {}) noexcept {
        return world
            ->With<ReferenceProbeComponent>(
                probe,
                [&](ReferenceProbeComponent& value) noexcept {
                    if (auto set = world->Objects().SetReference(world->Access(), probe,
                                                                 value.strong, strong);
                        !set) {
                        return set;
                    }

                    value.weak = WeakObjectRef<Object>(weak);
                    return Result<void>::Success();
                })
            .IsOk();
    }

    // 정적 배열의 index 칸이 target을 가리키게 한다.
    bool PointFixed(ObjectHandle holder, usize index, ObjectHandle target) noexcept {
        return world
            ->With<FixedReferenceComponent>(holder,
                                            [&](FixedReferenceComponent& value) noexcept {
                                                return world->Objects().SetReference(
                                                    world->Access(), holder, value.pair[index],
                                                    target);
                                            })
            .IsOk();
    }

    // child가 parent의 몇째 자식인지다(없으면 자식 수).
    usize ChildIndexOf(ObjectHandle parent, ObjectHandle child) noexcept {
        auto index = world->With<SceneComponent>(parent, [&](SceneComponent& value) noexcept {
            const Span<const ObjectHandle> children = value.Children();
            usize at = 0;
            while (at < children.Size() && !(children[at] == child)) {
                ++at;
            }

            return at;
        });
        return index ? index.Value() : 0;
    }

    // 외부 장부 칸이 있는 Actor다(prefab 인스턴스의 Actor와 같은 표시다).
    ObjectHandle AdoptWithLedger(uint32 entry) noexcept {
        auto permit = world->BeginExternalCreation();
        if (!permit) {
            return {};
        }

        auto context = permit.Value().CreateContext(allocator);
        if (!context) {
            return {};
        }

        auto actor = context.Value()->Create<Actor>(ObjectTypeIdOf<CopyActor>());
        if (!actor) {
            return {};
        }

        const ObjectHandle roots[] = {actor.Value()};
        RootRef<Object> held[1];
        if (!context.Value()->Commit(roots, held)) {
            return {};
        }

        const Guid ids[] = {Guid{0xD0, 1}};
        ActorAdoptGroup group;
        group.actorCount = 1;
        group.ledgerEntry = entry;
        ActorAdoptOptions options;
        options.entityIds = ids;
        options.groups = Span<const ActorAdoptGroup>(&group, 1);
        return world->AdoptActors(held, options) ? roots[0] : ObjectHandle{};
    }

    ObjectHandle StrongOf(ObjectHandle probe) noexcept {
        auto target = world->With<ReferenceProbeComponent>(
            probe, [](ReferenceProbeComponent& value) noexcept { return value.strong.Handle(); });
        return target ? target.Value() : ObjectHandle{};
    }

    ObjectHandle WeakOf(ObjectHandle probe) noexcept {
        auto target = world->With<ReferenceProbeComponent>(
            probe, [](ReferenceProbeComponent& value) noexcept { return value.weak.Handle(); });
        return target ? target.Value() : ObjectHandle{};
    }

    usize ActorCount() noexcept {
        usize count = 0;
        world->ForEachActor(
            [&](ObjectHandle actor) noexcept { count += world->IsPendingDestroy(actor) ? 0 : 1; });
        return count;
    }

    // Transaction 하나 안에서 복제한다.
    template <usize Count>
    Result<void> Duplicate(const ObjectHandle (&sources)[Count], ObjectHandle (&copies)[Count],
                           const Vec3d& offset = {}) noexcept {
        TransactionScope scope(History(), "Duplicate Actors");
        ActorDuplicateOptions options;
        options.offset = offset;
        return DuplicateActorsRecorded(History(), *world, sources, options, copies);
    }

    SystemAllocator allocator;
    test::NFailAllocator failing;
    TypeRegistry types;
    ModuleRegistration modules;
    TypeRegistrationToken tokens[4] = {};
    usize tokenCount = 0;
    bool registered = false;
    UniquePtr<World> world;
    UniquePtr<RegistryEditing> editing;
};

// PrefabEventComponent::Add를 publisher의 이벤트에 잇는다.
bool BindAdd(Fixture& fixture, ObjectHandle publisher, ObjectHandle target) noexcept {
    auto function = fixture.types.FindFunctionByName(ObjectTypeIdOf<PrefabEventComponent>(), "Add");
    if (!function) {
        return false;
    }

    const Guid id = function.Value().Schema().id;
    World& world = *fixture.world;
    auto bound =
        world.With<PrefabEventComponent>(publisher, [&](PrefabEventComponent& value) noexcept {
            return value.fired.TryBind(world.Objects(), world.Access(), target, id).IsOk();
        });
    return bound && bound.Value();
}

// 찾지 못한 함수의 연결을 publisher의 이벤트에 남긴다(함수가 없어진 레벨을 연 상태다).
bool KeepMissing(Fixture& fixture, ObjectHandle publisher, ObjectHandle target) noexcept {
    ObjectRegistry& objects = fixture.world->Objects();
    const ObjectAccessContext& access = fixture.world->Access();
    auto lease = objects.AcquireType(access, publisher);
    if (!lease) {
        return false;
    }

    for (usize index = 0; index < lease.Value().Schema().fields.Size(); ++index) {
        if (const RuntimeEventOps* ops = lease.Value().EventOps(index)) {
            return ops->keepUnresolved(*ops, objects, access, publisher, target, Guid{7, 7}).IsOk();
        }
    }

    return false;
}

usize UnresolvedOf(Fixture& fixture, ObjectHandle publisher) noexcept {
    auto count = fixture.world->With<PrefabEventComponent>(
        publisher,
        [](PrefabEventComponent& value) noexcept { return value.fired.UnresolvedCount(); });
    return count ? count.Value() : 0;
}

// publisher의 이벤트를 부르고 target이 받은 합을 돌려준다.
int32 FireInto(Fixture& fixture, ObjectHandle publisher, ObjectHandle target) noexcept {
    World& world = *fixture.world;
    (void)world.With<PrefabEventComponent>(
        target, [](PrefabEventComponent& value) noexcept { value.total = 0; });
    (void)world.With<PrefabEventComponent>(publisher, [&](PrefabEventComponent& value) noexcept {
        value.fired.Broadcast({world.Objects(), world.Access(), publisher}, 5);
    });
    auto total = world.With<PrefabEventComponent>(
        target, [](PrefabEventComponent& value) noexcept { return value.total; });
    return total ? total.Value() : -1;
}

} // namespace

// 값과 편집 데이터가 같고 Entity Guid와 이름은 새것이다.
TEST(ActorDuplicate_CopiesValues) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    const ObjectHandle source = fixture.Spawn("Lamp", Vec3d(100.0, 20.0, 3.0));
    REQUIRE(!source.IsNull());
    auto payload = world.AddComponent<NativePayloadComponent>(source);
    REQUIRE(payload);
    REQUIRE(world.With<NativePayloadComponent>(
        payload.Value(), [](NativePayloadComponent& value) noexcept {
            value.level = 7;
            const uint8 bytes[] = {4, 5, 6};
            return value.payload.TryAppend(Span<const uint8>(bytes, 3));
        }));
    const ObjectHandle sources[] = {source};
    ObjectHandle copies[1];
    REQUIRE(fixture.Duplicate(sources, copies, Vec3d(50.0, 0.0, 0.0)));
    const ObjectHandle copy = copies[0];
    REQUIRE(fixture.IsAlive(copy));
    CHECK(!(copy == source));
    CHECK(fixture.LabelIs(copy, "Lamp2"));
    CHECK(fixture.LabelIs(source, "Lamp"));
    CHECK(fixture.IsAt(fixture.RootOf(copy), Vec3d(150.0, 20.0, 3.0)));
    CHECK(fixture.IsAt(fixture.RootOf(source), Vec3d(100.0, 20.0, 3.0)));
    CHECK((!(world.GetEntityId(copy) == Guid{})));
    CHECK(!(world.GetEntityId(copy) == world.GetEntityId(source)));
    CHECK(world.GetActorState(copy).Value() == world.GetActorState(source).Value());

    const ObjectHandle part = fixture.PartOf<NativePayloadComponent>(copy);
    REQUIRE(!part.IsNull());
    String sourceName(fixture.allocator);
    String copyName(fixture.allocator);
    REQUIRE(world.Objects().GetName(world.Access(), payload.Value(), sourceName));
    REQUIRE(world.Objects().GetName(world.Access(), part, copyName));
    CHECK(sourceName.View() == copyName.View());
    REQUIRE(world.With<NativePayloadComponent>(part, [](NativePayloadComponent& value) noexcept {
        CHECK(value.level == 7);
        CHECK(value.payload.Size() == 3 && value.payload[2] == 6);
        CHECK(value.reads == 1);
        CHECK(!value.readWhileRegistered);
        CHECK(value.readPurpose == NativeEditDataPurpose::Duplicate);
        CHECK(value.IsRegistered());
    }));
    CHECK(fixture.History().UndoCount() == 1);
}

// 복제할 때 빼는 필드는 기본값으로 남는다.
TEST(ActorDuplicate_SkipsMarkedFields) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    auto source = world.SpawnActor<PrefabCacheActor>();
    REQUIRE(source);
    REQUIRE(world.With<PrefabCacheActor>(source.Value(), [](PrefabCacheActor& value) noexcept {
        value.cached = 5;
        value.kept = 6;
    }));
    const ObjectHandle sources[] = {source.Value()};
    ObjectHandle copies[1];
    REQUIRE(fixture.Duplicate(sources, copies));
    REQUIRE(world.With<PrefabCacheActor>(copies[0], [](PrefabCacheActor& value) noexcept {
        CHECK(value.cached == 0);
        CHECK(value.kept == 6);
    }));
}

// 사본끼리의 참조는 사본을, 밖의 참조는 밖을 가리킨다. 서로 가리키는 강한 참조도 undo와 redo를
// 견딘다.
TEST(ActorDuplicate_ReferencesFollowCopies) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    const ObjectHandle first = fixture.Spawn("First", Vec3d::Zero());
    const ObjectHandle second = fixture.Spawn("Second", Vec3d::Zero());
    const ObjectHandle outside = fixture.Spawn("Outside", Vec3d::Zero());
    const ObjectHandle doomed = fixture.Spawn("Doomed", Vec3d::Zero());
    auto a = world.AddComponent<ReferenceProbeComponent>(first);
    auto b = world.AddComponent<ReferenceProbeComponent>(second);
    auto c = world.AddComponent<ReferenceProbeComponent>(second);
    REQUIRE(a && b && c);
    // a와 b는 서로를 강하게, a는 밖을 weak로, c는 밖을 강하게 가리킨다.
    REQUIRE(fixture.Point(a.Value(), second, outside));
    REQUIRE(fixture.Point(b.Value(), first, first));
    REQUIRE(fixture.Point(c.Value(), outside, doomed));
    REQUIRE(world.DestroyActor(doomed));
    REQUIRE(world.Settle());
    REQUIRE(world.Objects().Collect(world.Access()));

    const ObjectHandle sources[] = {first, second};
    ObjectHandle copies[2];
    REQUIRE(fixture.Duplicate(sources, copies));
    const ObjectHandle copyA = fixture.PartOf<ReferenceProbeComponent>(copies[0]);
    Array<ObjectHandle> parts(fixture.allocator);
    REQUIRE(world.With<Actor>(
        copies[1], [&](Actor& value) noexcept { return parts.TryAppend(value.Components()); }));
    REQUIRE(parts.Size() == 3);
    const ObjectHandle copyB = parts[1];
    const ObjectHandle copyC = parts[2];
    const auto linked = [&]() noexcept {
        return fixture.StrongOf(copyA) == copies[1] && fixture.WeakOf(copyA) == outside &&
               fixture.StrongOf(copyB) == copies[0] && fixture.WeakOf(copyB) == copies[0] &&
               fixture.StrongOf(copyC) == outside && fixture.WeakOf(copyC).IsNull();
    };
    CHECK(linked());
    CHECK(fixture.StrongOf(a.Value()) == second && fixture.StrongOf(b.Value()) == first);
    for (uint32 round = 0; round < 2; ++round) {
        auto undone = fixture.History().Undo();
        REQUIRE(undone && undone.Value().structuralFailed == 0);
        CHECK(!fixture.IsAlive(copies[0]) && !fixture.IsAlive(copies[1]));
        auto redone = fixture.History().Redo();
        REQUIRE(redone && redone.Value().structuralFailed == 0);
        CHECK(fixture.IsAlive(copies[0]) && fixture.IsAlive(copies[1]));
        CHECK(linked());
    }
}

// 묶음으로 만든 Actor끼리 서로 강하게 가리켜도 undo와 redo가 된다(STD429).
TEST(ActorDuplicate_SpawnedActorsKeepMutualReferences) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    struct Prepared {
        ObjectHandle probe{};
        ObjectHandle actor{};
        Prepared* other = nullptr;
    };

    Prepared states[2];
    states[0].other = &states[1];
    states[1].other = &states[0];
    const auto prepare = +[](World& target, ObjectHandle actor, void* user) noexcept {
        Prepared& state = *static_cast<Prepared*>(user);
        auto probe = target.AddComponent<ReferenceProbeComponent>(actor);
        if (!probe) {
            return Result<void>::Failure(probe.Error());
        }

        state.actor = actor;
        state.probe = probe.Value();
        Prepared& other = *state.other;
        if (other.actor.IsNull()) {
            return Result<void>::Success();
        }

        const ObjectHandle probes[] = {state.probe, other.probe};
        const ObjectHandle targets[] = {other.actor, state.actor};
        for (usize index = 0; index < 2; ++index) {
            auto set = target.With<ReferenceProbeComponent>(
                probes[index], [&](ReferenceProbeComponent& value) noexcept {
                    return target.Objects().SetReference(target.Access(), probes[index],
                                                         value.strong, targets[index]);
                });
            if (!set) {
                return set;
            }
        }

        return Result<void>::Success();
    };

    const SpawnParams params;
    const ActorSpawn spawns[] = {
        ActorSpawn{ObjectTypeIdOf<CopyActor>(), &params, SpawnPrepare{prepare, &states[0]}},
        ActorSpawn{ObjectTypeIdOf<CopyActor>(), &params, SpawnPrepare{prepare, &states[1]}}};
    ObjectHandle spawned[2];
    {
        TransactionScope scope(fixture.History(), "Spawn Pair");
        REQUIRE(SpawnActorsRecorded(fixture.History(), world, spawns, spawned));
    }

    for (uint32 round = 0; round < 2; ++round) {
        auto undone = fixture.History().Undo();
        REQUIRE(undone && undone.Value().structuralFailed == 0);
        auto redone = fixture.History().Redo();
        REQUIRE(redone && redone.Value().structuralFailed == 0);
        CHECK(fixture.StrongOf(states[0].probe) == spawned[1]);
        CHECK(fixture.StrongOf(states[1].probe) == spawned[0]);
    }
}

// SoftEntityId는 함께 복제한 Actor를 따라가고 밖의 값은 그대로다.
TEST(ActorDuplicate_EntityIdsFollowCopies) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    const ObjectHandle first = fixture.Spawn("First", Vec3d::Zero());
    const ObjectHandle second = fixture.Spawn("Second", Vec3d::Zero());
    const ObjectHandle outside = fixture.Spawn("Outside", Vec3d::Zero());
    // 다른 Level에 든 Actor도 함께 복제한다.
    auto level = world.CreateLevel("Other");
    REQUIRE(level);
    const ObjectHandle far_ = fixture.Spawn("Far", Vec3d::Zero(), level.Value());
    REQUIRE(!far_.IsNull());
    auto probe = world.AddComponent<EntityReferenceProbeComponent>(first);
    REQUIRE(probe);
    REQUIRE(world.With<EntityReferenceProbeComponent>(
        probe.Value(), [&](EntityReferenceProbeComponent& value) noexcept {
            value.target.entity = world.GetEntityId(second);
            value.part.entity = world.GetEntityId(outside);
            value.shown.entity = world.GetEntityId(far_);
        }));
    const ObjectHandle sources[] = {far_, first, second};
    ObjectHandle copies[3];
    REQUIRE(fixture.Duplicate(sources, copies));
    CHECK(world.GetActorLevel(copies[0]).Value() == level.Value());
    CHECK(world.GetActorLevel(copies[1]).Value() == world.PersistentLevel());
    CHECK(fixture.LabelIs(copies[0], "Far2") && fixture.LabelIs(copies[1], "First2") &&
          fixture.LabelIs(copies[2], "Second2"));
    const ObjectHandle copied = fixture.PartOf<EntityReferenceProbeComponent>(copies[1]);
    REQUIRE(world.With<EntityReferenceProbeComponent>(
        copied, [&](EntityReferenceProbeComponent& value) noexcept {
            CHECK(value.target.entity == world.GetEntityId(copies[2]));
            CHECK(value.part.entity == world.GetEntityId(outside));
            CHECK(value.shown.entity == world.GetEntityId(copies[0]));
        }));
}

// 같은 레벨을 두 번 연 레벨 인스턴스에서 같은 Actor를 하나씩 복제해도 서로 섞이지 않는다.
TEST(ActorDuplicate_LevelInstancesStayApart) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    auto level = world.CreateLevel("Template");
    REQUIRE(level);
    const ObjectHandle holder = fixture.Spawn("Holder", Vec3d::Zero(), level.Value());
    const ObjectHandle other = fixture.Spawn("Target", Vec3d::Zero(), level.Value());
    auto probe = world.AddComponent<EntityReferenceProbeComponent>(holder);
    REQUIRE(!other.IsNull() && probe);
    REQUIRE(world.With<EntityReferenceProbeComponent>(
        probe.Value(), [&](EntityReferenceProbeComponent& value) noexcept {
            value.target.entity = world.GetEntityId(other);
        }));
    auto bytes = SaveObjectGraph(fixture.allocator, world.Objects(), world.Access(), level.Value());
    REQUIRE(bytes);
    const Guid instances[] = {Guid{1, 11}, Guid{1, 12}};
    ObjectHandle sources[4];
    for (usize index = 0; index < 2; ++index) {
        auto permit = world.BeginExternalCreation();
        REQUIRE(permit);
        ObjectGraphLoadOptions load;
        load.worldOnlyCreationKey = permit.Value().CreationKey();
        auto root = LoadObjectGraph(fixture.allocator, world.Objects(), fixture.types,
                                    world.Access(), bytes.Value().View(), load);
        REQUIRE(root);
        permit.Value().Release();
        LevelAdoptOptions options;
        options.levelInstanceGuid = instances[index];
        auto adopted = world.AdoptLevel(Move(root.Value()), Move(options));
        REQUIRE(adopted);
        world.ForEachActor([&](ObjectHandle actor) noexcept {
            auto owner = world.GetActorLevel(actor);
            if (!owner || !(owner.Value() == adopted.Value().level)) {
                return;
            }

            if (fixture.LabelIs(actor, "Holder")) {
                sources[index * 2] = actor;
            } else if (fixture.LabelIs(actor, "Target")) {
                sources[index * 2 + 1] = actor;
            }
        });
        REQUIRE(!sources[index * 2].IsNull() && !sources[index * 2 + 1].IsNull());
    }

    ObjectHandle copies[4];
    REQUIRE(fixture.Duplicate(sources, copies));
    for (usize index = 0; index < 2; ++index) {
        const ObjectHandle copy = copies[index * 2];
        CHECK(world.GetActorLevel(copy).Value() == world.GetActorLevel(sources[index * 2]).Value());
        const ObjectHandle copied = fixture.PartOf<EntityReferenceProbeComponent>(copy);
        Guid entity{};
        REQUIRE(world.With<EntityReferenceProbeComponent>(
            copied,
            [&](EntityReferenceProbeComponent& value) noexcept { entity = value.target.entity; }));
        EntityRef ref(fixture.allocator);
        ref.entity = entity;
        CHECK(world.Resolve(ref, world.GetActorLevel(copy).Value()) == copies[index * 2 + 1]);
    }
}

// 사본끼리의 이벤트는 사본에 이어지고, 되살린 뒤에도 남는다. 여러 Actor를 지웠다 되살릴 때도 같다.
TEST(ActorDuplicate_EventsFollowCopies) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    const ObjectHandle first = fixture.Spawn("First", Vec3d::Zero());
    const ObjectHandle second = fixture.Spawn("Second", Vec3d::Zero());
    auto a = world.AddComponent<PrefabEventComponent>(first);
    auto b = world.AddComponent<PrefabEventComponent>(second);
    REQUIRE(a && b);
    REQUIRE(BindAdd(fixture, a.Value(), b.Value()));
    REQUIRE(BindAdd(fixture, b.Value(), a.Value()));
    REQUIRE(KeepMissing(fixture, b.Value(), a.Value()));
    const ObjectHandle sources[] = {first, second};
    ObjectHandle copies[2];
    REQUIRE(fixture.Duplicate(sources, copies));
    const ObjectHandle copyA = fixture.PartOf<PrefabEventComponent>(copies[0]);
    const ObjectHandle copyB = fixture.PartOf<PrefabEventComponent>(copies[1]);
    CHECK(FireInto(fixture, copyA, copyB) == 5);
    CHECK(FireInto(fixture, copyB, copyA) == 5);
    CHECK(FireInto(fixture, copyA, b.Value()) == 0);
    CHECK(UnresolvedOf(fixture, copyB) == 1);
    for (uint32 round = 0; round < 2; ++round) {
        REQUIRE(fixture.History().Undo());
        REQUIRE(fixture.History().Redo());
        CHECK(FireInto(fixture, copyA, copyB) == 5);
        CHECK(FireInto(fixture, copyB, copyA) == 5);
        CHECK(UnresolvedOf(fixture, copyB) == 1);
    }

    {
        TransactionScope scope(fixture.History(), "Delete");
        REQUIRE(DestroyActorsRecorded(fixture.History(), world, sources));
    }

    REQUIRE(fixture.History().Undo());
    CHECK(FireInto(fixture, a.Value(), b.Value()) == 5);
    CHECK(FireInto(fixture, b.Value(), a.Value()) == 5);
    CHECK(UnresolvedOf(fixture, b.Value()) == 1);
}

// 부모와 자식을 함께 복제하면 자식의 사본이 부모의 사본에 붙고 한 번만 옮겨진다.
TEST(ActorDuplicate_AttachesToCopies) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle parent = fixture.Spawn<WatchedScene>("Parent", Vec3d(100.0, 0.0, 0.0));
    const ObjectHandle child = fixture.Spawn<WatchedScene>("Child", Vec3d(100.0, 50.0, 0.0));
    REQUIRE(fixture.Attach(fixture.RootOf(child), fixture.RootOf(parent), "Hand"));
    // 자식이 목록에서 앞이다.
    const ObjectHandle sources[] = {child, parent};
    ObjectHandle copies[2];
    g_registerWatch = {};
    REQUIRE(fixture.Duplicate(sources, copies, Vec3d(0.0, 0.0, 10.0)));
    const ObjectHandle copyChild = fixture.RootOf(copies[0]);
    const ObjectHandle copyParent = fixture.RootOf(copies[1]);
    // 마지막 등록은 자식이다. 끝난 부모와 옮긴 자리를 본다.
    CHECK(g_registerWatch.calls == 2);
    CHECK(g_registerWatch.parentRegistered);
    CHECK((g_registerWatch.location - Vec3d(100.0, 50.0, 10.0)).Length() <= DuplicateTolerance);
    const auto placed = [&]() noexcept {
        return fixture.ParentOf(copyChild) == copyParent && fixture.SocketIs(copyChild, "Hand") &&
               fixture.IsAt(copyParent, Vec3d(100.0, 0.0, 10.0)) &&
               fixture.IsAt(copyChild, Vec3d(100.0, 50.0, 10.0));
    };
    CHECK(placed());
    CHECK(fixture.ParentOf(fixture.RootOf(child)) == fixture.RootOf(parent));
    for (uint32 round = 0; round < 2; ++round) {
        auto undone = fixture.History().Undo();
        REQUIRE(undone && undone.Value().structuralFailed == 0);
        CHECK(fixture.IsAlive(parent) && fixture.IsAlive(child));
        auto redone = fixture.History().Redo();
        REQUIRE(redone && redone.Value().structuralFailed == 0);
        CHECK(placed());
    }
}

// 자식만 복제하면 소스와 같은 부모에 붙고 World 기준으로 옮겨진다.
TEST(ActorDuplicate_AttachesToOutsideParent) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    const ObjectHandle parent = fixture.Spawn("Parent", Vec3d(100.0, 0.0, 0.0));
    const ObjectHandle child = fixture.Spawn("Child", Vec3d(100.0, 50.0, 0.0));
    REQUIRE(world.With<SceneComponent>(fixture.RootOf(parent), [](SceneComponent& value) noexcept {
        return value.SetRelativeTransform(Transform(Rotator<double>(0.0, 90.0, 0.0).ToQuaternion(),
                                                    Vec3d(100.0, 0.0, 0.0), Vec3d(2.0, 3.0, 4.0)));
    }));
    REQUIRE(fixture.Attach(fixture.RootOf(child), fixture.RootOf(parent), "Hand"));
    const ObjectHandle sources[] = {child};
    ObjectHandle copies[1];
    REQUIRE(fixture.Duplicate(sources, copies, Vec3d(5.0, 6.0, 7.0)));
    const ObjectHandle copy = fixture.RootOf(copies[0]);
    const auto placed = [&]() noexcept {
        return fixture.ParentOf(copy) == fixture.RootOf(parent) && fixture.SocketIs(copy, "Hand") &&
               fixture.IsAt(copy, Vec3d(105.0, 56.0, 7.0));
    };
    CHECK(placed());
    REQUIRE(fixture.History().Undo());
    REQUIRE(fixture.History().Redo());
    CHECK(placed());
}

// 부모가 다른 Level에 있어도 같은 부모에 붙는다. redo 뒤에도 자식의 차례가 같다.
TEST(ActorDuplicate_KeepsParentInOtherLevelAndOrder) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    auto level = world.CreateLevel("Other");
    REQUIRE(level);
    const ObjectHandle parent = fixture.Spawn("Parent", Vec3d(10.0, 0.0, 0.0), level.Value());
    const ObjectHandle first = fixture.Spawn("First", Vec3d(20.0, 0.0, 0.0));
    const ObjectHandle second = fixture.Spawn("Second", Vec3d(30.0, 0.0, 0.0));
    const ObjectHandle root = fixture.RootOf(parent);
    REQUIRE(fixture.Attach(fixture.RootOf(first), root));
    REQUIRE(fixture.Attach(fixture.RootOf(second), root));
    const ObjectHandle sources[] = {first, second};
    ObjectHandle copies[2];
    REQUIRE(fixture.Duplicate(sources, copies, Vec3d(0.0, 1.0, 0.0)));
    const auto placed = [&]() noexcept {
        return fixture.ChildIndexOf(root, fixture.RootOf(first)) == 0 &&
               fixture.ChildIndexOf(root, fixture.RootOf(second)) == 1 &&
               fixture.ChildIndexOf(root, fixture.RootOf(copies[0])) == 2 &&
               fixture.ChildIndexOf(root, fixture.RootOf(copies[1])) == 3 &&
               fixture.IsAt(fixture.RootOf(copies[0]), Vec3d(20.0, 1.0, 0.0)) &&
               fixture.IsAt(fixture.RootOf(copies[1]), Vec3d(30.0, 1.0, 0.0));
    };
    CHECK(placed());
    CHECK(world.GetActorLevel(copies[0]).Value() == world.PersistentLevel());
    for (uint32 round = 0; round < 2; ++round) {
        auto undone = fixture.History().Undo();
        REQUIRE(undone && undone.Value().structuralFailed == 0);
        CHECK(fixture.ChildIndexOf(root, fixture.RootOf(second)) == 1);
        auto redone = fixture.History().Redo();
        REQUIRE(redone && redone.Value().structuralFailed == 0);
        CHECK(placed());
    }
}

// 저장하지 않는 component는 복제하지 않는다. 그 아래에 붙은 것은 그 위의 부모에 World의 자리를 지켜
// 붙는다.
TEST(ActorDuplicate_ReattachesUnderSkippedParent) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    const ObjectHandle holder = fixture.Spawn("Holder", Vec3d(100.0, 0.0, 0.0));
    const ObjectHandle rider = fixture.Spawn("Rider", Vec3d(0.0, 0.0, 50.0));
    auto skipped = world.AddComponent<TransientSceneComponent>(holder);
    auto part = world.AddComponent<WatchedScene>(holder);
    REQUIRE(skipped && part);
    REQUIRE(fixture.Attach(skipped.Value(), fixture.RootOf(holder)));
    REQUIRE(world.With<SceneComponent>(skipped.Value(), [](SceneComponent& value) noexcept {
        return value.SetRelativeTransform(Transform(Rotator<double>(0.0, 90.0, 0.0).ToQuaternion(),
                                                    Vec3d(10.0, 0.0, 0.0), Vec3d(2.0, 2.0, 2.0)));
    }));
    REQUIRE(fixture.Attach(part.Value(), skipped.Value(), "Hand"));
    REQUIRE(world.With<SceneComponent>(part.Value(), [](SceneComponent& value) noexcept {
        return value.SetRelativeLocation(Vec3d(5.0, 0.0, 0.0));
    }));
    REQUIRE(fixture.Attach(fixture.RootOf(rider), skipped.Value()));
    // 부품은 (110, 10, 0)에 있다.
    CHECK(fixture.IsAt(part.Value(), Vec3d(110.0, 10.0, 0.0)));

    const ObjectHandle both[] = {holder, rider};
    ObjectHandle copies[2];
    REQUIRE(fixture.Duplicate(both, copies, Vec3d(0.0, 0.0, 7.0)));
    CHECK(fixture.PartOf<TransientSceneComponent>(copies[0]).IsNull());
    const ObjectHandle copyRoot = fixture.RootOf(copies[0]);
    const ObjectHandle copyPart = fixture.PartOf<WatchedScene>(copies[0]);
    const auto placed = [&]() noexcept {
        return fixture.ParentOf(copyPart) == copyRoot && fixture.SocketIs(copyPart, "") &&
               fixture.IsAt(copyPart, Vec3d(110.0, 10.0, 7.0)) &&
               fixture.ParentOf(fixture.RootOf(copies[1])) == copyRoot &&
               fixture.IsAt(fixture.RootOf(copies[1]), Vec3d(0.0, 0.0, 57.0));
    };
    CHECK(placed());
    REQUIRE(fixture.History().Undo());
    REQUIRE(fixture.History().Redo());
    CHECK(placed());

    // 저장하지 않는 부모가 사본 밖이면 소스와 같은 부모에 붙는다.
    const ObjectHandle alone[] = {rider};
    ObjectHandle copy[1];
    REQUIRE(fixture.Duplicate(alone, copy, Vec3d(1.0, 2.0, 3.0)));
    CHECK(fixture.ParentOf(fixture.RootOf(copy[0])) == skipped.Value());
    CHECK(fixture.IsAt(fixture.RootOf(copy[0]), Vec3d(1.0, 2.0, 53.0)));
}

// ChildActorComponent의 자식은 복제하지 않고 사본이 새로 만든다. 자식에 붙은 Actor는 자식을 만든
// 컴포넌트의 사본에 World 자리를 지켜 붙고, 자식을 가리키던 참조는 빈다.
TEST(ActorDuplicate_ChildActorsStayOut) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    const ObjectHandle holder = fixture.Spawn("Holder", Vec3d(100.0, 0.0, 0.0));
    const ObjectHandle guest = fixture.Spawn("Guest", Vec3d(0.0, 0.0, 50.0));
    auto mount = world.AddComponent<ChildActorComponent>(holder);
    auto probe = world.AddComponent<ReferenceProbeComponent>(guest);
    REQUIRE(mount && probe);
    REQUIRE(fixture.Attach(mount.Value(), fixture.RootOf(holder)));
    REQUIRE(world.With<ChildActorComponent>(mount.Value(), [](ChildActorComponent& value) noexcept {
        return value.SetChildActorClass(ClassRef<Actor>(ObjectTypeIdOf<TriggerBox>()));
    }));
    const ObjectHandle child = world.ChildActorOf(mount.Value());
    REQUIRE(!child.IsNull());
    REQUIRE(fixture.Attach(fixture.RootOf(guest), fixture.RootOf(child), "Hand"));
    REQUIRE(fixture.Point(probe.Value(), child, fixture.RootOf(child)));

    const ObjectHandle both[] = {guest, holder};
    ObjectHandle copies[2];
    REQUIRE(fixture.Duplicate(both, copies, Vec3d(0.0, 0.0, 7.0)));
    const ObjectHandle copyRoot = fixture.RootOf(copies[0]);
    const ObjectHandle copyMount = fixture.PartOf<ChildActorComponent>(copies[1]);
    const ObjectHandle copyProbe = fixture.PartOf<ReferenceProbeComponent>(copies[0]);
    const auto placed = [&]() noexcept {
        const ObjectHandle made = world.ChildActorOf(copyMount);
        return !made.IsNull() && !(made == child) && fixture.ParentOf(copyRoot) == copyMount &&
               fixture.SocketIs(copyRoot, "") && fixture.IsAt(copyRoot, Vec3d(0.0, 0.0, 57.0)) &&
               fixture.StrongOf(copyProbe).IsNull() && fixture.WeakOf(copyProbe).IsNull();
    };
    CHECK(placed());
    // 소스는 그대로다.
    CHECK(world.ChildActorOf(mount.Value()) == child);
    CHECK(fixture.ParentOf(fixture.RootOf(guest)) == fixture.RootOf(child));
    for (uint32 round = 0; round < 2; ++round) {
        auto undone = fixture.History().Undo();
        REQUIRE(undone && undone.Value().structuralFailed == 0);
        CHECK(!fixture.IsAlive(copyMount));
        auto redone = fixture.History().Redo();
        REQUIRE(redone && redone.Value().structuralFailed == 0);
        CHECK(placed());
    }

    // 자식을 만든 컴포넌트를 복제하지 않으면 그 컴포넌트에 붙고 참조는 그대로다.
    const ObjectHandle alone[] = {guest};
    ObjectHandle copy[1];
    REQUIRE(fixture.Duplicate(alone, copy, Vec3d(1.0, 2.0, 3.0)));
    CHECK(fixture.ParentOf(fixture.RootOf(copy[0])) == mount.Value());
    CHECK(fixture.IsAt(fixture.RootOf(copy[0]), Vec3d(1.0, 2.0, 53.0)));
    CHECK(fixture.StrongOf(fixture.PartOf<ReferenceProbeComponent>(copy[0])) == child);

    // 자식만 따로 복제하지는 못한다.
    const ObjectHandle inner[] = {child};
    CHECK(ErrorOf(fixture.Duplicate(inner, copy)) == ErrorCode::Unsupported);
}

// 두 Actor가 서로의 다른 component에 붙어 있어도 복제하고 되살린다.
TEST(ActorDuplicate_CrossedAttachments) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    const ObjectHandle first = fixture.Spawn("First", Vec3d(10.0, 0.0, 0.0));
    const ObjectHandle second = fixture.Spawn("Second", Vec3d(20.0, 0.0, 0.0));
    auto arm = world.AddComponent<WatchedScene>(first);
    REQUIRE(arm);
    // Second의 루트는 First의 루트에, First의 팔은 Second의 루트에 붙는다.
    REQUIRE(fixture.Attach(fixture.RootOf(second), fixture.RootOf(first)));
    REQUIRE(fixture.Attach(arm.Value(), fixture.RootOf(second)));
    const ObjectHandle sources[] = {first, second};
    ObjectHandle copies[2];
    REQUIRE(fixture.Duplicate(sources, copies, Vec3d(1.0, 0.0, 0.0)));
    const ObjectHandle copyArm = fixture.PartOf<WatchedScene>(copies[0]);
    const auto placed = [&]() noexcept {
        return fixture.ParentOf(fixture.RootOf(copies[1])) == fixture.RootOf(copies[0]) &&
               fixture.ParentOf(copyArm) == fixture.RootOf(copies[1]) &&
               fixture.IsAt(fixture.RootOf(copies[1]), Vec3d(21.0, 0.0, 0.0));
    };
    CHECK(placed());
    REQUIRE(fixture.History().Undo());
    auto redone = fixture.History().Redo();
    REQUIRE(redone && redone.Value().structuralFailed == 0);
    CHECK(placed());
}

// 위치가 절대인 자식은 부모를 따라가지 않으므로 스스로 옮긴다. 크기가 0인 부모 아래로는 옮길 수
// 없다.
TEST(ActorDuplicate_MovesAbsoluteAndRefusesFlatParent) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    const ObjectHandle parent = fixture.Spawn("Parent", Vec3d(100.0, 0.0, 0.0));
    const ObjectHandle child = fixture.Spawn("Child", Vec3d(7.0, 0.0, 0.0));
    REQUIRE(fixture.Attach(fixture.RootOf(child), fixture.RootOf(parent)));
    REQUIRE(world.With<SceneComponent>(fixture.RootOf(child), [](SceneComponent& value) noexcept {
        if (auto absolute = value.SetAbsolute(true, false, false); !absolute) {
            return absolute;
        }

        return value.SetRelativeLocation(Vec3d(7.0, 0.0, 0.0));
    }));
    const ObjectHandle both[] = {parent, child};
    ObjectHandle copies[2];
    REQUIRE(fixture.Duplicate(both, copies, Vec3d(1.0, 2.0, 0.0)));
    CHECK(fixture.IsAt(fixture.RootOf(copies[0]), Vec3d(101.0, 2.0, 0.0)));
    CHECK(fixture.IsAt(fixture.RootOf(copies[1]), Vec3d(8.0, 2.0, 0.0)));

    const ObjectHandle flat = fixture.Spawn("Flat", Vec3d::Zero());
    const ObjectHandle leaf = fixture.Spawn("Leaf", Vec3d::Zero());
    REQUIRE(fixture.Attach(fixture.RootOf(leaf), fixture.RootOf(flat)));
    REQUIRE(world.With<SceneComponent>(fixture.RootOf(flat), [](SceneComponent& value) noexcept {
        return value.SetRelativeScale(Vec3d(1.0, 0.0, 1.0));
    }));
    const usize count = fixture.ActorCount();
    const ObjectHandle leaves[] = {leaf};
    ObjectHandle none[1];
    CHECK(ErrorOf(fixture.Duplicate(leaves, none, Vec3d(1.0, 0.0, 0.0))) ==
          ErrorCode::InvalidArgument);
    CHECK(none[0].IsNull() && fixture.ActorCount() == count);
    // 옮기지 않으면 복제할 수 있다.
    CHECK(fixture.Duplicate(leaves, none));
}

// 이름은 받은 차례로 비는 숫자를 받는다. 빈 이름은 타입 이름에서 짓고, 긴 이름은 줄인다.
// 루트를 정하지 않은 Actor는 부모가 없는 component가 모두 옮겨진다. 붙은 것은 부모를 따라간다.
TEST(ActorDuplicate_MovesActorWithoutRoot) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    auto actor = world.SpawnActor<Actor>();
    REQUIRE(actor);
    ObjectHandle parts[3];
    for (usize index = 0; index < 3; ++index) {
        auto added = world.AddComponent<SceneComponent>(actor.Value());
        REQUIRE(added);
        parts[index] = added.Value();
        REQUIRE(world.With<SceneComponent>(parts[index], [index](SceneComponent& scene) noexcept {
            return scene.SetRelativeLocation(Vec3d(1.0 + static_cast<double>(index), 0.0, 0.0));
        }));
    }

    REQUIRE(fixture.Attach(parts[2], parts[1]));
    REQUIRE(world.With<Actor>(
        actor.Value(), [](Actor& value) noexcept { CHECK(value.RootComponent().IsNull()); }));
    const ObjectHandle sources[] = {actor.Value()};
    ObjectHandle copies[1];
    REQUIRE(fixture.Duplicate(sources, copies, Vec3d(0.0, 10.0, 0.0)));
    bool found[3] = {};
    REQUIRE(world.With<Actor>(copies[0], [&](Actor& copy) noexcept {
        CHECK(copy.Components().Size() == 3);
        for (const ObjectHandle part : copy.Components()) {
            CHECK(world.With<SceneComponent>(part, [&](SceneComponent& scene) noexcept {
                for (usize index = 0; index < 3; ++index) {
                    const Vec3d place(1.0 + static_cast<double>(index), 10.0, 0.0);
                    found[index] = found[index] || scene.WorldLocation() == place;
                }
            }));
        }
    }));
    CHECK(found[0] && found[1] && found[2]);
}

TEST(ActorDuplicate_Labels) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    const ObjectHandle cube = fixture.Spawn("Cube", Vec3d::Zero());
    const ObjectHandle cube3 = fixture.Spawn("cube3", Vec3d::Zero());
    const ObjectHandle unnamed = fixture.Spawn("", Vec3d::Zero());
    // 끝이 세 byte 글자다.
    String longest(fixture.allocator);
    while (longest.View().ByteCount() + 3 <= Actor::MaxLabelBytes) {
        REQUIRE(longest.TryAppend(StringView("\xEA\xB0\x80", 3)));
    }

    while (longest.View().ByteCount() < Actor::MaxLabelBytes) {
        REQUIRE(longest.TryAppend("a"));
    }

    const ObjectHandle wide = fixture.Spawn(longest.View(), Vec3d::Zero());
    REQUIRE(!wide.IsNull());
    const ObjectHandle sources[] = {cube, cube3, unnamed, wide};
    ObjectHandle copies[4];
    REQUIRE(fixture.Duplicate(sources, copies));
    CHECK(fixture.LabelIs(copies[0], "Cube2"));
    CHECK(fixture.LabelIs(copies[1], "cube4"));
    REQUIRE(world.With<Actor>(copies[2], [](Actor& value) noexcept {
        CHECK(!value.Label().IsEmpty());
        CHECK(value.Label().Data()[value.Label().ByteCount() - 1] == '2');
    }));
    REQUIRE(world.With<Actor>(copies[3], [](Actor& value) noexcept {
        const StringView label = value.Label();
        CHECK(label.ByteCount() <= Actor::MaxLabelBytes);
        CHECK(label.Data()[label.ByteCount() - 1] == '2');
        // 숫자 앞은 온전한 글자로 끝난다.
        CHECK((static_cast<uint8>(label.Data()[label.ByteCount() - 2]) == 0x80u));
    }));

    // 다시 복제하면 이미 지은 이름을 건너뛴다.
    const ObjectHandle one[] = {cube};
    ObjectHandle copy[1];
    REQUIRE(fixture.Duplicate(one, copy));
    CHECK(fixture.LabelIs(copy[0], "Cube5"));
}

// 하나라도 복제할 수 없으면 아무것도 만들지 않는다.
TEST(ActorDuplicate_Refusals) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    const ObjectHandle good = fixture.Spawn("Good", Vec3d::Zero());
    auto refusing = world.SpawnActor<RefusingActor>();
    SpawnParams params;
    params.transient = true;
    auto passing = world.SpawnActor<CopyActor>(params);
    REQUIRE(!good.IsNull() && refusing && passing);
    const ObjectHandle settings = world.LevelWorldSettings(world.PersistentLevel());
    const auto refusal = [&](ObjectHandle actor) noexcept {
        auto checked = CheckActorDuplicate(world, actor);
        return checked ? checked.Value() : ActorDuplicateRefusal::None;
    };
    CHECK(refusal(good) == ActorDuplicateRefusal::None);
    CHECK(refusal(refusing.Value()) == ActorDuplicateRefusal::ClassRefuses);
    CHECK(refusal(settings) == ActorDuplicateRefusal::ClassRefuses);
    CHECK(refusal(passing.Value()) == ActorDuplicateRefusal::Transient);
    CHECK((!CheckActorDuplicate(world, ObjectHandle{})));
    REQUIRE(world.BindActorLedger([](ObjectHandle, uint32, uint32, void*) noexcept {}, nullptr));
    const ObjectHandle ledgered = fixture.AdoptWithLedger(3);
    REQUIRE(!ledgered.IsNull());
    CHECK(refusal(ledgered) == ActorDuplicateRefusal::PrefabInstance);

    const usize count = fixture.ActorCount();
    const ObjectHandle refused[] = {refusing.Value(), settings, passing.Value(), ledgered};
    for (const ObjectHandle actor : refused) {
        const ObjectHandle sources[] = {good, actor};
        ObjectHandle copies[2] = {good, good};
        CHECK(ErrorOf(fixture.Duplicate(sources, copies)) == ErrorCode::Unsupported);
        CHECK(copies[0].IsNull() && copies[1].IsNull());
        CHECK(fixture.ActorCount() == count);
    }

    const ObjectHandle twice[] = {good, good};
    ObjectHandle pair[2];
    CHECK(ErrorOf(fixture.Duplicate(twice, pair)) == ErrorCode::InvalidArgument);
    CHECK((ErrorOf(DuplicateActorsRecorded(fixture.History(), world, {}, {}, {})) ==
           ErrorCode::InvalidArgument));
    CHECK((ErrorOf(DuplicateActorsRecorded(fixture.History(), world,
                                           Span<const ObjectHandle>(twice, 1), {}, pair)) ==
           ErrorCode::InvalidArgument));
    const ObjectHandle one[] = {good};
    ObjectHandle copy[1];
    const double zero = 0.0;
    CHECK(ErrorOf(fixture.Duplicate(one, copy, Vec3d(1.0 / zero, 0.0, 0.0))) ==
          ErrorCode::InvalidArgument);
    REQUIRE(world.DestroyActor(good));
    CHECK(!fixture.Duplicate(one, copy));
    CHECK(fixture.History().UndoCount() == 0);
    world.UnbindActorLedger();
}

// undo가 기록할 수 없는 모양의 강한 참조는 자기 Actor 안만 가리킬 때 받는다. 여러 루트 가운데 어느
// 둘 사이의 참조든 거부한다.
TEST(ActorDuplicate_RefusesHiddenReferenceBetweenCopies) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    constexpr usize HolderCount = 4;
    ObjectHandle sources[HolderCount];
    ObjectHandle parts[HolderCount];
    for (usize index = 0; index < HolderCount; ++index) {
        sources[index] = fixture.Spawn("Holder", Vec3d::Zero());
        auto part = world.AddComponent<FixedReferenceComponent>(sources[index]);
        REQUIRE(part);
        parts[index] = part.Value();
        REQUIRE(fixture.PointFixed(parts[index], 0, sources[index]));
    }

    ObjectHandle copies[HolderCount];
    REQUIRE(fixture.Duplicate(sources, copies));
    const auto linked = [&]() noexcept {
        for (const ObjectHandle copy : copies) {
            const ObjectHandle part = fixture.PartOf<FixedReferenceComponent>(copy);
            auto own = world.With<FixedReferenceComponent>(
                part, [&](FixedReferenceComponent& value) noexcept {
                    return value.pair[0].Handle() == copy && value.pair[1].Handle().IsNull();
                });
            if (!own || !own.Value()) {
                return false;
            }
        }

        return true;
    };
    CHECK(linked());
    REQUIRE(fixture.History().Undo());
    auto redone = fixture.History().Redo();
    REQUIRE(redone && redone.Value().structuralFailed == 0);
    CHECK(linked());

    const usize count = fixture.ActorCount();
    for (usize from = 0; from < HolderCount; ++from) {
        for (usize to = 0; to < HolderCount; ++to) {
            if (from == to) {
                continue;
            }

            REQUIRE(fixture.PointFixed(parts[from], 1, sources[to]));
            ObjectHandle none[HolderCount];
            CHECK(ErrorOf(fixture.Duplicate(sources, none)) == ErrorCode::Unsupported);
            REQUIRE(world.Settle());
            CHECK(fixture.ActorCount() == count);
            REQUIRE(fixture.PointFixed(parts[from], 1, ObjectHandle{}));
        }
    }
}

// undo가 끊을 수 없는 사본끼리의 Required 참조는 기록할 수 없다.
TEST(ActorDuplicate_RefusesRequiredReferenceBetweenCopies) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    const ObjectHandle first = fixture.Spawn("First", Vec3d::Zero());
    const ObjectHandle second = fixture.Spawn("Second", Vec3d::Zero());
    auto needy = world.AddComponent<world_fixture::NeedyComponent>(first);
    REQUIRE(needy);
    REQUIRE(world.With<world_fixture::NeedyComponent>(
        needy.Value(), [&](world_fixture::NeedyComponent& value) noexcept {
            return world.Objects().SetReference(world.Access(), needy.Value(), value.needed,
                                                second);
        }));
    const usize count = fixture.ActorCount();
    const ObjectHandle both[] = {first, second};
    ObjectHandle copies[2];
    CHECK(ErrorOf(fixture.Duplicate(both, copies)) == ErrorCode::Unsupported);
    REQUIRE(world.Settle());
    CHECK(copies[0].IsNull() && fixture.ActorCount() == count);
    // 대상이 사본 밖이면 된다.
    const ObjectHandle one[] = {first};
    ObjectHandle copy[1];
    CHECK(fixture.Duplicate(one, copy));
}

// 등록에 실패하면 이미 등록한 사본도 남지 않는다.
TEST(ActorDuplicate_RegisterFailureLeavesNothing) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    const ObjectHandle first = fixture.Spawn<WatchedScene>("First", Vec3d::Zero());
    const ObjectHandle second = fixture.Spawn<WatchedScene>("Second", Vec3d::Zero());
    const usize count = fixture.ActorCount();
    const ObjectHandle sources[] = {first, second};
    ObjectHandle copies[2];
    g_registerWatch = {};
    g_registerWatch.failAt = 2;
    CHECK(ErrorOf(fixture.Duplicate(sources, copies)) == ErrorCode::DependencyFailed);
    REQUIRE(world.Settle());
    CHECK(copies[0].IsNull() && copies[1].IsNull());
    CHECK(fixture.ActorCount() == count);
    CHECK(fixture.History().UndoCount() == 0);
    g_registerWatch = {};
    CHECK(fixture.Duplicate(sources, copies));
}

// 편집 데이터를 쓰지 못하거나 읽지 못하면 사본이 남지 않는다.
TEST(ActorDuplicate_NativeDataFailureLeavesNothing) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    const ObjectHandle first = fixture.Spawn("First", Vec3d::Zero());
    const ObjectHandle second = fixture.Spawn("Second", Vec3d::Zero());
    REQUIRE(world.AddComponent<NativePayloadComponent>(first));
    auto part = world.AddComponent<NativePayloadComponent>(second);
    REQUIRE(part);
    const usize count = fixture.ActorCount();
    const ObjectHandle sources[] = {first, second};
    const auto prepare = [&](ErrorCode failWrite, uint8 firstByte) noexcept {
        CHECK(world.With<NativePayloadComponent>(part.Value(),
                                                 [&](NativePayloadComponent& value) noexcept {
                                                     value.failWrite = failWrite;
                                                     value.payload.Clear();
                                                     return value.payload.TryPushBack(firstByte);
                                                 }));
    };
    const auto refuses = [&](ErrorCode error) noexcept {
        ObjectHandle copies[2];
        CHECK(ErrorOf(fixture.Duplicate(sources, copies)) == error);
        CHECK(world.Settle());
        CHECK(copies[0].IsNull() && copies[1].IsNull());
        CHECK(fixture.ActorCount() == count);
        CHECK(fixture.History().UndoCount() == 0);
    };
    prepare(ErrorCode::TypeMismatch, 1);
    refuses(ErrorCode::TypeMismatch);
    prepare(ErrorCode::None, world_fixture::NativePayloadPoison);
    refuses(ErrorCode::CorruptData);

    prepare(ErrorCode::None, 1);
    ObjectHandle copies[2];
    CHECK(fixture.Duplicate(sources, copies));
}

// 편집 기반의 할당이 어느 자리에서 실패해도 사본이 남지 않는다.
TEST(ActorDuplicate_AllocationFailuresLeaveNothing) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    const ObjectHandle parent = fixture.Spawn("Parent", Vec3d(1.0, 0.0, 0.0));
    const ObjectHandle child = fixture.Spawn("Child", Vec3d(2.0, 0.0, 0.0));
    REQUIRE(fixture.Attach(fixture.RootOf(child), fixture.RootOf(parent)));
    auto a = world.AddComponent<ReferenceProbeComponent>(parent);
    auto b = world.AddComponent<ReferenceProbeComponent>(child);
    REQUIRE(a && b);
    REQUIRE(fixture.Point(a.Value(), child));
    REQUIRE(fixture.Point(b.Value(), parent));
    const usize count = fixture.ActorCount();
    const ObjectHandle sources[] = {child, parent};
    // 상한은 무한 반복을 막을 뿐이다.
    constexpr usize MaxAttempts = 5000;
    usize attempt = 1;
    bool done = false;
    for (; attempt < MaxAttempts && !done; ++attempt) {
        ObjectHandle copies[2];
        TransactionHistory& history = fixture.History();
        TransactionScope scope(history, "Duplicate Actors");
        fixture.failing.FailOnAttempt(attempt);
        const Result<void> made = DuplicateActorsRecorded(history, world, sources, {}, copies);
        const bool failed = fixture.failing.Attempts() >= attempt;
        fixture.failing.DisableFailure();
        if (made) {
            // 실패를 넘기고 성공한 자리는 없거나, 다 지난 뒤다.
            done = !failed;
            CHECK(fixture.IsAlive(copies[0]) && fixture.IsAlive(copies[1]));
            if (!done) {
                const ObjectHandle doomed[] = {copies[0], copies[1]};
                REQUIRE(DestroyActorsRecorded(history, world, doomed));
            }
        } else {
            CHECK(made.Error() == ErrorCode::OutOfMemory);
            CHECK(copies[0].IsNull() && copies[1].IsNull());
        }

        REQUIRE(world.Settle());
        if (!done) {
            CHECK(fixture.ActorCount() == count);
        }
    }

    CHECK(done);
    CHECK(attempt > 10);
}

// 그래프 기본 한도(노드 4096)를 넘는 복제다.
TEST(ActorDuplicate_ManyActors) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    constexpr usize ActorTotal = 1500;
    Array<ObjectHandle> sources(fixture.allocator);
    Array<ObjectHandle> copies(fixture.allocator);
    REQUIRE(copies.TryResize(ActorTotal));
    for (usize index = 0; index < ActorTotal; ++index) {
        const ObjectHandle actor =
            fixture.Spawn("Rock", Vec3d(static_cast<double>(index), 0.0, 0.0));
        REQUIRE(!actor.IsNull());
        REQUIRE(world.AddComponent<ReferenceProbeComponent>(actor));
        REQUIRE(sources.TryPushBack(actor));
    }

    const usize count = fixture.ActorCount();
    {
        TransactionScope scope(fixture.History(), "Duplicate Actors");
        ActorDuplicateOptions options;
        options.offset = Vec3d(0.0, 10.0, 0.0);
        REQUIRE(DuplicateActorsRecorded(fixture.History(), world, sources.View(), options,
                                        copies.View()));
    }

    CHECK(fixture.ActorCount() == count + ActorTotal);
    CHECK(fixture.LabelIs(copies[0], "Rock2"));
    CHECK(fixture.LabelIs(copies[ActorTotal - 1], "Rock1501"));
    CHECK(fixture.IsAt(fixture.RootOf(copies[ActorTotal - 1]),
                       Vec3d(static_cast<double>(ActorTotal - 1), 10.0, 0.0)));
    REQUIRE(fixture.History().Undo());
    CHECK(fixture.ActorCount() == count);
    REQUIRE(fixture.History().Redo());
    CHECK(fixture.ActorCount() == count + ActorTotal);
}

} // namespace actor_duplicate_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
