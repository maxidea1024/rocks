#include "PrefabExpandTestScene.h"

#include <Base/InitializerList.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Prefab/PrefabDroppedReferences.h>
#include <TestSupport/NFailAllocator.h>
#include <WorldTestFixtures/ExpandedReferenceFixture.generated.h>
#include <WorldTestFixtures/SkipFixture.generated.h>
#include <WorldTestFixtures/SubobjectFixture.generated.h>

// 루트 하나씩 만드는 prefab에서 다른 루트를 가리키던 참조가 이어지는 시험이다
// (Docs/Design/GameNetworking 6.59절 "인스턴스 안의 참조"). 표의 규칙은 World 시험이 본다.
using namespace rocks;
using world_fixture::ExpandedReferenceProbe;
using world_fixture::NeedyComponent;
using world_fixture::PrefabLinkActor;

namespace prefab_partial_link_tests_file {

using namespace rocks::prefab_expand_test_support;

namespace {

constexpr Guid SomeInstance{0x504c494eull, 1};
constexpr Guid OtherInstance{0x504c494eull, 2};
constexpr uint32 MaxReclaimFrames = 8;
// 채울 수 있는 약한 자리의 수다(Tank::Filled가 세는 것).
constexpr uint32 LinkedSlots = 9;
// 채우지 못하는 자리는 strong, slot.target, keyed다.

// 더한 component의 NodeGuid다. handle에서 정하므로 몇 번 물어도 같다.
Result<Guid> NameNode(ObjectHandle node, void*) noexcept {
    return Result<Guid>::Success(Guid{0x504c4e4full, node.slot + 1ull});
}

constexpr PrefabNodeGuids NodeGuids{&NameNode, nullptr};

// 로그 자체의 알림(앞 시험이 LogSystem 없이 남긴 기록의 수)은 세지 않는다.
class WarningSink final : public RuntimeLogSink {
public:
    Result<void> Write(const LogEvent& event) noexcept override {
        count += event.level >= LogLevel::Warning && event.category != "Log" ? 1 : 0;
        return Result<void>::Success();
    }

    uint32 count = 0;
};

// 경고와 오류를 센다.
struct Warnings {
    Warnings() noexcept : logs(allocator, Config()), installed(logs) {
        REQUIRE((logs.Start() && logs.AddSink(sink)));
    }

    static LogSystemConfig Config() noexcept {
        LogSystemConfig config;
        config.mode = LogMode::Manual;
        config.globalMinimum = LogLevel::Debug;
        return config;
    }

    uint32 Count() noexcept {
        (void)logs.Pump();
        return sink.count;
    }

    WarningSink sink;
    SystemAllocator allocator;
    LogSystem logs;
    LogInstallScope installed;
};

// 살아 있는 Actor나 component의 handle이다. 아니면 null이다. 없어진 것의 옛 handle은 필드에 남을 수
// 있다.
ObjectHandle LiveOrNull(World& world, ObjectHandle object) noexcept {
    auto state = world.GetComponentState(object);
    const bool live = (state && state.Value() != ComponentState::PendingDestroy) ||
                      (world.HasActor(object) && !world.IsPendingDestroy(object));
    return live ? object : ObjectHandle{};
}

// 차체(PrefabLinkActor와 더한 probe)와 포탑(SubobjectActor와 더한 component)이다. 차체의 모든
// 종류의 자리가 포탑, 그 선언 component, 더한 component를 가리킨다.
struct Tank {
    explicit Tank(uint64 context) noexcept : scene(context) {
    }

    bool Build() noexcept {
        if (!scene.Ready()) {
            return false;
        }

        World& world = *scene.source;
        const ObjectHandle turret = scene.Author<SubobjectActor>();
        const ObjectHandle hull = scene.Author<PrefabLinkActor>();
        auto extra = world.AddComponent<SaveComponent>(turret);
        auto probe = world.AddComponent<ExpandedReferenceProbe>(hull);
        auto part = world.With<SubobjectActor>(
            turret, [](SubobjectActor& value) noexcept { return value.Part(); });
        if (!extra || !probe || !part) {
            return false;
        }

        const WeakObjectRef<Object> toTurret(turret);
        const WeakObjectRef<Object> toPart(part.Value());
        const WeakObjectRef<Object> toExtra(extra.Value());
        auto wrote = world.With<PrefabLinkActor>(hull, [&](PrefabLinkActor& value) noexcept {
            ObjectRegistry& objects = world.Objects();
            value.weak = toTurret;
            value.slot.weak = toExtra;
            return objects.SetReference(world.Access(), hull, value.strong, turret) &&
                   objects.SetReference(world.Access(), hull, value.slot.target, turret) &&
                   value.weakList.TryPushBack(toPart) && value.weakList.TryPushBack({}) &&
                   value.weakList.TryPushBack(toTurret) && value.keyed.Insert(3, toTurret);
        });
        auto probed = world.With<ExpandedReferenceProbe>(
            probe.Value(), [&](ExpandedReferenceProbe& value) noexcept {
                value.single = toExtra;
                value.locked = toPart;
                value.link.target = toTurret;
                return value.list.TryPushBack(toExtra) && value.list.TryPushBack(toPart);
            });
        if (!wrote || !wrote.Value() || !probed || !probed.Value()) {
            return false;
        }

        const Guid hullNode = scene.NodeOf(hull);
        const ObjectHandle roots[] = {hull, turret};
        InputBuilder builder(scene, AssetA);
        builder.Add(scene.PlainInput(roots, AssetA, NodeGuids));
        PrefabResolveOutput out(scene.allocator);
        AssetDiagnostic failure;
        if (!Resolve(scene, builder, out, failure)) {
            return false;
        }

        archetype = out.root;
        auto found = archetype->FindNode(hullNode);
        hullRoot = found ? archetype->NodeRoot(found.Value()) : 0;
        turretRoot = 1 - hullRoot;
        return static_cast<bool>(found);
    }

    Result<PrefabSpawnResult> TrySpawn(PrefabWorld& prefabs, uint32 root,
                                       PrefabPartialSpawn partial = {},
                                       const Guid& instance = SomeInstance) noexcept {
        partial.roots = Span<const uint32>(&root, 1);
        SpawnPrefabParams params;
        params.level = prefabs.GetWorld().PersistentLevel();
        params.instanceGuid = instance;
        params.partial = &partial;
        return SpawnPrefabArchetype(prefabs, archetype, params);
    }

    ObjectHandle Spawn(uint32 root, PrefabPartialSpawn partial = {},
                       const Guid& instance = SomeInstance) noexcept {
        auto spawned = TrySpawn(*scene.prefabs, root, partial, instance);
        CHECK((spawned && spawned.Value().actors.Size() == 1));
        return spawned ? spawned.Value().actors[0] : ObjectHandle{};
    }

    // 만들어 시작한다. 시작할 때 그것을 기다리던 자리를 채운다.
    ObjectHandle Start(uint32 root, PrefabPartialSpawn partial = {},
                       const Guid& instance = SomeInstance) noexcept {
        const ObjectHandle actor = Spawn(root, partial, instance);
        CHECK(Live().FinishSpawning(actor));
        return actor;
    }

    static ObjectHandle ProbeOf(World& world, ObjectHandle hull) noexcept {
        ObjectHandle probe;
        CHECK(world.With<Actor>(hull, [&](Actor& value) noexcept {
            for (const ObjectHandle component : value.Components()) {
                if (world.With<ExpandedReferenceProbe>(component,
                                                       [](ExpandedReferenceProbe&) noexcept {})) {
                    probe = component;
                }
            }
        }));
        return probe;
    }

    // 차체의 자리 가운데 turret의 것을 바르게 가리키는 수다. 하나라도 다른 것을 가리키면 100을
    // 더한다. 채울 수 없는 자리는 언제나 비어 있어야 한다.
    static uint32 Filled(World& world, ObjectHandle hull, ObjectHandle turret) noexcept {
        ObjectHandle part;
        ObjectHandle extra;
        if (!turret.IsNull()) {
            CHECK(world.With<SubobjectActor>(turret, [&](SubobjectActor& value) noexcept {
                part = value.Part();
                for (const ObjectHandle component : value.Components()) {
                    if (world.With<SaveComponent>(component, [](SaveComponent&) noexcept {})) {
                        extra = component;
                    }
                }
            }));
            CHECK((!part.IsNull() && !extra.IsNull() && part != extra));
        }

        uint32 filled = 0;
        const auto see = [&](const WeakObjectRef<Object>& slot, ObjectHandle wanted) noexcept {
            const ObjectHandle held = LiveOrNull(world, slot.Handle());
            filled += held.IsNull() ? 0 : held == wanted ? 1 : 100;
        };
        CHECK(world.With<PrefabLinkActor>(hull, [&](PrefabLinkActor& value) noexcept {
            see(value.weak, turret);
            see(value.slot.weak, extra);
            REQUIRE(value.weakList.Size() == 3);
            see(value.weakList[0], part);
            see(value.weakList[2], turret);
            CHECK(value.weakList[1].Handle().IsNull());
            CHECK((value.strong.Handle().IsNull() && value.slot.target.Handle().IsNull()));
            for (const auto& entry : value.keyed) {
                CHECK(entry.value.Handle().IsNull());
            }
        }));
        CHECK(world.With<ExpandedReferenceProbe>(ProbeOf(world, hull),
                                                 [&](ExpandedReferenceProbe& value) noexcept {
                                                     see(value.single, extra);
                                                     see(value.locked, part);
                                                     see(value.link.target, turret);
                                                     REQUIRE(value.list.Size() == 2);
                                                     see(value.list[0], extra);
                                                     see(value.list[1], part);
                                                 }));
        return filled;
    }

    void Destroy(ObjectHandle actor) noexcept {
        CHECK(scene.target->DestroyActor(actor));
        CHECK(scene.target->Settle());
    }

    World& Live() noexcept {
        return *scene.target;
    }

    ExpandScene scene;
    SharedPtr<const PrefabArchetype> archetype;
    uint32 hullRoot = 0;
    uint32 turretRoot = 0;
};

} // namespace

// 어느 쪽이 먼저 와도 모든 종류의 약한 자리가 채워진다. 대상이 다시 와도 채우고, 되풀이해도 연결이
// 늘지 않는다. 채우지 못하는 자리는 prefab마다 한 번만 알린다.
TEST(PrefabPartialLinks_FillWhenTheOtherRootArrives) {
    Warnings warnings;
    Tank tank(1300);
    REQUIRE(tank.Build());
    World& world = tank.Live();
    REQUIRE(world.BeginPlay());
    CHECK(warnings.Count() == 0);
    for (uint32 round = 0; round < 6; ++round) {
        const bool hullFirst = round % 2 == 0;
        ObjectHandle turret = hullFirst ? ObjectHandle{} : tank.Spawn(tank.turretRoot);
        const ObjectHandle hull = tank.Spawn(tank.hullRoot);
        REQUIRE(!hull.IsNull());
        CHECK(world.EntityLinkCount() == LinkedSlots);
        CHECK(Tank::Filled(world, hull, turret) == (hullFirst ? 0 : LinkedSlots));
        REQUIRE(world.FinishSpawning(hull));
        if (hullFirst) {
            turret = tank.Spawn(tank.turretRoot);
        }

        REQUIRE(world.FinishSpawning(turret));
        REQUIRE(world.Tick(1.0 / 60.0));
        CHECK(Tank::Filled(world, hull, turret) == LinkedSlots);
        // 다른 인스턴스의 것은 상관없다.
        const ObjectHandle stranger = tank.Start(tank.turretRoot, {}, OtherInstance);
        CHECK(Tank::Filled(world, hull, turret) == LinkedSlots);
        tank.Destroy(stranger);

        tank.Destroy(turret);
        CHECK(Tank::Filled(world, hull, {}) == 0);
        turret = tank.Start(tank.turretRoot);
        CHECK(Tank::Filled(world, hull, turret) == LinkedSlots);
        CHECK(world.EntityLinkCount() == LinkedSlots);
        tank.Destroy(hull);
        CHECK(world.EntityLinkCount() == 0);
        tank.Destroy(turret);
    }

    CHECK(warnings.Count() == 1);
}

// 서버에도 없는 것은 잇지 않는다: 지운 루트와, 고른 루트에서 뺀 component. 알릴 일도 아니다.
TEST(PrefabPartialLinks_IgnoreWhatTheServerDoesNotHave) {
    Warnings warnings;
    Tank tank(1301);
    REQUIRE(tank.Build());
    World& world = tank.Live();
    PrefabPartialSpawn partial;
    partial.removedRoots = Span<const uint32>(&tank.turretRoot, 1);
    const ObjectHandle hull = tank.Start(tank.hullRoot, partial);
    REQUIRE(!hull.IsNull());
    CHECK((world.EntityLinkCount() == 0 && warnings.Count() == 0));
    const ObjectHandle turret = tank.Start(tank.turretRoot);
    CHECK(Tank::Filled(world, hull, turret) == 0);
}

// 자기 것을 뺀 자리는 뒤에 다른 것이 와도 비어 있다.
TEST(PrefabPartialLinks_IgnoreOmittedComponents) {
    ExpandScene scene(1302);
    REQUIRE(scene.Ready());
    World& source = *scene.source;
    const ObjectHandle hull = scene.Author<PrefabLinkActor>();
    const ObjectHandle other = scene.Scored(1);
    auto extra = source.AddComponent<SaveComponent>(hull);
    REQUIRE(extra);
    REQUIRE(source.With<PrefabLinkActor>(hull, [&](PrefabLinkActor& value) noexcept {
        value.weak = WeakObjectRef<Object>(extra.Value());
    }));
    const Guid node = scene.NodeOf(hull);
    const ObjectHandle roots[] = {hull, other};
    InputBuilder builder(scene, AssetA);
    builder.Add(scene.PlainInput(roots, AssetA, NodeGuids));
    PrefabResolveOutput out(scene.allocator);
    AssetDiagnostic failure;
    REQUIRE(Resolve(scene, builder, out, failure));
    const uint32 root = out.root->NodeRoot(out.root->FindNode(node).Value());
    REQUIRE(out.root->RootComponents(root).Size() == 1);
    const uint16 first = 1;
    PrefabPartialSpawn partial;
    partial.roots = Span<const uint32>(&root, 1);
    partial.omitted = Span<const uint16>(&first, 1);
    SpawnPrefabParams params;
    params.level = scene.target->PersistentLevel();
    params.instanceGuid = SomeInstance;
    params.partial = &partial;
    REQUIRE(SpawnPrefabArchetype(*scene.prefabs, out.root, params));
    CHECK(scene.target->EntityLinkCount() == 0);
}

// 대상이 오기 전에 게임이 쓴 자리는 그대로 둔다. 배열의 원소 수가 바뀌면 그 배열을 놓는다.
TEST(PrefabPartialLinks_GameValuesStay) {
    Tank tank(1303);
    REQUIRE(tank.Build());
    World& world = tank.Live();
    const ObjectHandle hull = tank.Start(tank.hullRoot);
    REQUIRE(!hull.IsNull());
    REQUIRE(world.With<PrefabLinkActor>(hull, [&](PrefabLinkActor& value) noexcept {
        value.weak = WeakObjectRef<Object>(hull);
        REQUIRE(value.weakList.TryPushBack({}));
    }));
    const ObjectHandle turret = tank.Start(tank.turretRoot);
    REQUIRE(!turret.IsNull());
    auto kept = world.With<PrefabLinkActor>(hull, [&](PrefabLinkActor& value) noexcept {
        return value.weak.Handle() == hull && value.weakList[0].Handle().IsNull() &&
               value.weakList[2].Handle().IsNull() && !value.slot.weak.Handle().IsNull();
    });
    CHECK((kept && kept.Value()));
    // weak 하나와 weakList의 둘이다.
    CHECK(world.EntityLinkCount() == LinkedSlots - 3);
}

// 새 ID를 받은 대상도 찾는다. 유도한 ID로 온 것이 있으면 그것이 이긴다. 가리키는 쪽의 ID는
// 상관없다.
TEST(PrefabPartialLinks_TargetsWithTheirOwnIds) {
    for (const bool hullFirst : {true, false}) {
        Tank tank(1304);
        REQUIRE(tank.Build());
        World& world = tank.Live();
        PrefabPartialSpawn own;
        own.ownEntityId = true;
        ObjectHandle hull = hullFirst ? tank.Start(tank.hullRoot, own) : ObjectHandle{};
        const ObjectHandle fresh = tank.Start(tank.turretRoot, own);
        hull = hullFirst ? hull : tank.Start(tank.hullRoot, own);
        REQUIRE((!hull.IsNull() && !fresh.IsNull()));
        CHECK(Tank::Filled(world, hull, fresh) == LinkedSlots);
        // 차체도 대신하지만 그것을 가리키는 연결은 없다.
        CHECK(world.EntityStandInCount() == 2);
        const ObjectHandle turret = tank.Start(tank.turretRoot);
        CHECK(Tank::Filled(world, hull, turret) == LinkedSlots);
        CHECK(world.EntityStandInCount() == 1);
        tank.Destroy(turret);
        CHECK(Tank::Filled(world, hull, {}) == 0);
    }
}

// 제 ID를 가진 옛것이 남아 있어도 뒤에 온 것을 가리킨다. 뒤의 것이 없어지면 옛것으로 돌아가지
// 않는다.
TEST(PrefabPartialLinks_LeftTargetsAreReplaced) {
    Tank tank(1307);
    REQUIRE(tank.Build());
    World& world = tank.Live();
    const ObjectHandle old = tank.Start(tank.turretRoot);
    const ObjectHandle hull = tank.Start(tank.hullRoot);
    CHECK(Tank::Filled(world, hull, old) == LinkedSlots);
    PrefabPartialSpawn own;
    own.ownEntityId = true;
    const ObjectHandle fresh = tank.Start(tank.turretRoot, own);
    CHECK(Tank::Filled(world, hull, fresh) == LinkedSlots);
    // 다른 인스턴스에는 상관없다.
    const ObjectHandle stranger = tank.Start(tank.hullRoot, {}, OtherInstance);
    CHECK(Tank::Filled(world, stranger, {}) == 0);
    tank.Destroy(fresh);
    CHECK((Tank::Filled(world, hull, {}) == 0 && world.HasActor(old)));
    tank.Destroy(old);
    CHECK(world.EntityStandInCount() == 0);
    const ObjectHandle again = tank.Start(tank.turretRoot);
    CHECK(Tank::Filled(world, hull, again) == LinkedSlots);
}

// 새것에 그 component가 없으면 그것을 가리키던 자리는 빈다. 옛것의 component에 남지 않는다. 먼저
// 온 차체와 뒤에 온 차체가 같다.
TEST(PrefabPartialLinks_LeftPartsAreLetGo) {
    Tank tank(1308);
    REQUIRE(tank.Build());
    World& world = tank.Live();
    const ObjectHandle old = tank.Start(tank.turretRoot);
    ObjectHandle hulls[2] = {tank.Start(tank.hullRoot), ObjectHandle{}};
    REQUIRE(Tank::Filled(world, hulls[0], old) == LinkedSlots);
    const uint16 extra = 1;
    PrefabPartialSpawn own;
    own.ownEntityId = true;
    PrefabPartialSpawn bare = own;
    bare.omitted = Span<const uint16>(&extra, 1);
    const ObjectHandle fresh = tank.Start(tank.turretRoot, bare);
    hulls[1] = tank.Start(tank.hullRoot, own);
    auto part = world.With<SubobjectActor>(
        fresh, [](SubobjectActor& value) noexcept { return value.Part(); });
    REQUIRE((part && world.HasActor(old)));
    for (const ObjectHandle hull : hulls) {
        CHECK(world.With<PrefabLinkActor>(hull, [&](PrefabLinkActor& value) noexcept {
            CHECK((value.weak.Handle() == fresh && value.weakList[2].Handle() == fresh));
            CHECK((value.weakList[0].Handle() == part.Value()));
            CHECK(value.slot.weak.Handle().IsNull());
        }));
        CHECK(world.With<ExpandedReferenceProbe>(
            Tank::ProbeOf(world, hull), [&](ExpandedReferenceProbe& value) noexcept {
                CHECK(
                    (value.locked.Handle() == part.Value() && value.link.target.Handle() == fresh));
                CHECK((value.single.Handle().IsNull() && value.list[0].Handle().IsNull()));
                CHECK(value.list[1].Handle() == part.Value());
            }));
    }

    // 다 갖춘 것이 오면 비운 자리도 채운다.
    const ObjectHandle whole = tank.Start(tank.turretRoot, own);
    for (const ObjectHandle hull : hulls) {
        CHECK(Tank::Filled(world, hull, whole) == LinkedSlots);
    }
}

// 만들지 않은 것 때문에 빈 Required는 실패가 아니다. 지운 것이어도 그렇다. 처음부터 비어 있거나
// 펼친 뒤에 빈 것은 해석이 거절하므로 원형에 없다.
TEST(PrefabPartialLinks_RequiredReferences) {
    ExpandScene scene(1305);
    REQUIRE(scene.Ready());
    World& source = *scene.source;
    const ObjectHandle target = scene.Scored(1);
    const ObjectHandle holder = scene.Scored(2);
    auto needy = source.AddComponent<NeedyComponent>(holder);
    REQUIRE(needy);
    REQUIRE(source.With<NeedyComponent>(needy.Value(), [&](NeedyComponent& value) noexcept {
        return source.Objects().SetReference(source.Access(), needy.Value(), value.needed, target);
    }));
    const ObjectHandle roots[] = {target, holder};
    const Guid node = scene.NodeOf(holder);
    InputBuilder builder(scene, AssetA);
    builder.Add(scene.PlainInput(roots, AssetA, NodeGuids));
    PrefabResolveOutput out(scene.allocator);
    AssetDiagnostic failure;
    REQUIRE(Resolve(scene, builder, out, failure));
    const uint32 root = out.root->NodeRoot(out.root->FindNode(node).Value());
    const uint32 other = 1 - root;
    for (const bool removed : {false, true}) {
        PrefabPartialSpawn partial;
        partial.roots = Span<const uint32>(&root, 1);
        partial.removedRoots = Span<const uint32>(&other, removed ? 1 : 0);
        SpawnPrefabParams params;
        params.level = scene.target->PersistentLevel();
        params.instanceGuid = removed ? OtherInstance : SomeInstance;
        params.partial = &partial;
        CHECK(SpawnPrefabArchetype(*scene.prefabs, out.root, params));
    }

    CHECK(scene.target->EntityLinkCount() == 0);
}

// 비운 자리는 노드와 경로가 모두 같아야 같은 것이다.
TEST(PrefabPartialLinks_DroppedReferencesAreTold) {
    SystemAllocator allocator;
    PrefabDroppedReferences dropped(allocator);
    PathStep field;
    field.fieldId = Guid{1, 1};
    PathStep other = field;
    other.fieldId = Guid{1, 2};
    PathStep element[2] = {field, {}};
    element[1].selector = PathSelector::Index;
    element[1].index = 1;
    CHECK(!dropped.Contains(0, Span<const PathStep>(&field, 1)));
    REQUIRE((dropped.Add({.node = 2, .target = 9}, Span<const PathStep>(&field, 1)) &&
             dropped.Add({.node = 2, .target = 9}, Span<const PathStep>(element, 2)) &&
             dropped.Add({.node = 5, .target = 9}, Span<const PathStep>(&other, 1))));
    CHECK(dropped.Contains(2, Span<const PathStep>(&field, 1)));
    CHECK(dropped.Contains(2, Span<const PathStep>(element, 2)));
    CHECK(dropped.Contains(5, Span<const PathStep>(&other, 1)));
    CHECK(!dropped.Contains(5, Span<const PathStep>(&field, 1)));
    CHECK(!dropped.Contains(2, Span<const PathStep>(&other, 1)));
    CHECK(!dropped.Contains(3, Span<const PathStep>(&field, 1)));
    CHECK(!dropped.Contains(6, Span<const PathStep>(&other, 1)));
    element[1].index = 2;
    CHECK(!dropped.Contains(2, Span<const PathStep>(element, 2)));
    REQUIRE(dropped.Rows().Size() == 3);
    CHECK((dropped.PathOf(dropped.Rows()[1]).Size() == 2 && dropped.Rows()[2].target == 9));
}

// 어느 할당이 실패해도 만든 것과 연결이 남지 않는다. 연결을 채우다 실패하면 다음 Tick이 잇는다.
TEST(PrefabPartialLinks_EveryAllocationFailure) {
    Tank tank(1306);
    REQUIRE(tank.Build());
    ExpandScene& scene = tank.scene;
    test::NFailAllocator failing(scene.allocator);
    WorldDesc desc;
    desc.name = "PartialLinkFailures";
    desc.context = {ExpandContextKind, 990011};
    desc.objects.names = &scene.names;
    desc.timeStep = {1.0 / 60.0, 0.25, 8};
    auto world = UniquePtr<World>::TryMake(scene.allocator, failing, scene.types, desc);
    REQUIRE((world && world.Value()->Initialize()));
    World& target = *world.Value();
    REQUIRE(target.BeginPlay());
    PrefabWorldDesc prefabDesc;
    prefabDesc.world = &target;
    prefabDesc.cache = &scene.cache;
    prefabDesc.configuration = scene.configuration;
    auto prefabs = PrefabWorld::Create(failing, prefabDesc);
    REQUIRE(prefabs);
    for (const bool hullFirst : {true, false}) {
        const uint32 last = hullFirst ? tank.turretRoot : tank.hullRoot;
        const usize before = hullFirst ? LinkedSlots : 0;
        bool succeeded = false;
        uint32 failures = 0;
        for (uint64 attempt = 1; attempt < 4000 && !succeeded; ++attempt) {
            auto first = tank.TrySpawn(*prefabs.Value(), 1 - last);
            REQUIRE((first && target.FinishSpawning(first.Value().actors[0])));
            const WorldStats stats = target.Stats();
            failing.FailOnAttempt(attempt);
            auto second = tank.TrySpawn(*prefabs.Value(), last);
            const bool started = second && target.FinishSpawning(second.Value().actors[0]);
            succeeded = failing.Attempts() < attempt;
            failing.DisableFailure();
            if (!started) {
                ++failures;
                CHECK((second || second.Error() == ErrorCode::OutOfMemory));
                // 시작하지 못한 Actor는 World가 없앤다.
                REQUIRE(target.Settle());
                CHECK(target.EntityLinkCount() == before);
                CHECK(target.Stats().actors == stats.actors);
                second = tank.TrySpawn(*prefabs.Value(), last);
                REQUIRE((second && target.FinishSpawning(second.Value().actors[0])));
            }

            const ObjectHandle hull = (hullFirst ? first : second).Value().actors[0];
            const ObjectHandle turret = (hullFirst ? second : first).Value().actors[0];
            REQUIRE(target.Tick(1.0 / 60.0));
            CHECK(Tank::Filled(target, hull, turret) == LinkedSlots);
            CHECK(target.EntityLinkCount() == LinkedSlots);
            REQUIRE((target.DestroyActor(hull) && target.DestroyActor(turret)));
            REQUIRE(target.Settle());
            CHECK(target.EntityLinkCount() == 0);
        }

        CHECK((succeeded && failures > 10));
    }

    for (uint32 frame = 0; frame < MaxReclaimFrames; ++frame) {
        REQUIRE(target.Tick(1.0 / 60.0));
    }

    prefabs.Value().Reset();
    REQUIRE(target.Shutdown());
}

} // namespace prefab_partial_link_tests_file
