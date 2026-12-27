#include "PrefabExpandTestScene.h"

#include <Base/InitializerList.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Text/String.h>
#include <World/WorldCreationPermit.h>
#include <WorldTestFixtures/EditorOnlyFixture.generated.h>
#include <WorldTestFixtures/PrefabFixture.generated.h>
#include <WorldTestFixtures/PrefabOverrideFixture.generated.h>
#include <WorldTestFixtures/ReplicatedHolderFixture.generated.h>
#include <stdio.h>
#include <string.h>

// 나누어 만드는 방법과 가리키는 것의 모양을 바꾸며 보는 연결의 시험이다(Docs/Design/GameNetworking
// 6.59절 "인스턴스 안의 참조"). 자리의 종류마다의 규칙은 PrefabPartialLinkTests.cpp에 있다.
using namespace rocks;
using world_fixture::PrefabEventComponent;
using world_fixture::PrefabLinkActor;
using world_fixture::PrefabOverrideNote;
using world_fixture::ReferenceProbeComponent;
using world_fixture::ReplicatedHolderActor;
using world_fixture::ReplicatedHolderComponent;
using world_fixture::ReplicatedHolderNote;

namespace prefab_partial_link_shape_tests_file {

using namespace rocks::prefab_expand_test_support;

namespace {

constexpr Guid SomeInstance{0x504c5348ull, 1};
constexpr Guid SomeLevelInstance{0x504c5348ull, 2};
constexpr uint32 RingSize = 5;

Result<Guid> NameNode(ObjectHandle node, void*) noexcept {
    return Result<Guid>::Success(Guid{0x504c534eull, node.slot + 1ull});
}

constexpr PrefabNodeGuids NodeGuids{&NameNode, nullptr};

// 로그 자체의 알림(앞 시험이 LogSystem 없이 남긴 기록의 수)은 세지 않는다.
class WarningSink final : public RuntimeLogSink {
public:
    Result<void> Write(const LogEvent& event) noexcept override {
        if (event.level >= LogLevel::Warning && event.category != "Log") {
            ++count;
            return last.TryAssign(event.message);
        }

        return Result<void>::Success();
    }

    uint32 count = 0;
    SystemAllocator allocator;
    String last{allocator};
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

    // 마지막 경고가 잃은 수를 이렇게 적었는지다.
    bool Lost(uint32 references, uint32 events) noexcept {
        char expected[80];
        (void)snprintf(expected, sizeof(expected), " %u references and %u event bindings ",
                       references, events);
        return Count() == 1 &&
               sink.last.View().Find(StringView(expected, strlen(expected)),
                                     StringComparison::CaseSensitive) != StringView::NotFound;
    }

    WarningSink sink;
    SystemAllocator allocator;
    LogSystem logs;
    LogInstallScope installed;
};

bool IsLive(World& world, ObjectHandle actor) noexcept {
    return world.HasActor(actor) && !world.IsPendingDestroy(actor);
}

// 짓는 World의 roots를 원형으로 만든다. rootOf에 그 루트의 번호를 적는다.
SharedPtr<const PrefabArchetype> Resolved(ExpandScene& scene, Span<const ObjectHandle> roots,
                                          uint32* rootOf) noexcept {
    InputBuilder builder(scene, AssetA);
    builder.Add(scene.PlainInput(roots, AssetA, NodeGuids));
    PrefabResolveOutput out(scene.allocator);
    AssetDiagnostic failure;
    CHECK(Resolve(scene, builder, out, failure));
    for (usize index = 0; out.root.Get() != nullptr && index < roots.Size(); ++index) {
        auto node = out.root->FindNode(scene.NodeOf(roots[index]));
        CHECK(node);
        rootOf[index] = node ? out.root->NodeRoot(node.Value()) : 0;
    }

    return out.root;
}

// 서로를 모두 가리키는 Actor 다섯이다. 원형의 루트 번호로 부른다.
struct Ring {
    explicit Ring(uint64 context) noexcept : scene(context) {
    }

    void Build() noexcept {
        REQUIRE(scene.Ready());
        World& world = *scene.source;
        ObjectHandle roots[RingSize];
        for (ObjectHandle& root : roots) {
            root = scene.Author<PrefabLinkActor>();
        }

        // 원형의 차례는 NodeGuid의 차례다. 번호대로 가리키게 먼저 줄을 세운다.
        uint32 rootOf[RingSize];
        REQUIRE(Resolved(scene, roots, rootOf).Get() != nullptr);
        ObjectHandle sorted[RingSize];
        for (uint32 index = 0; index < RingSize; ++index) {
            sorted[rootOf[index]] = roots[index];
        }

        for (uint32 index = 0; index < RingSize; ++index) {
            REQUIRE(world.With<PrefabLinkActor>(sorted[index], [&](PrefabLinkActor& value) {
                value.weak = WeakObjectRef<Object>(sorted[(index + 1) % RingSize]);
                for (const ObjectHandle other : sorted) {
                    CHECK(value.weakList.TryPushBack(WeakObjectRef<Object>(other)));
                }
            }));
        }

        archetype = Resolved(scene, sorted, rootOf);
        REQUIRE(archetype.Get() != nullptr);
        for (uint32 index = 0; index < RingSize; ++index) {
            REQUIRE(rootOf[index] == index);
        }
    }

    // bits에 든 루트를 한 번에 만들어 시작한다.
    void Spawn(uint32 bits, const SpawnPrefabParams& base = {}) noexcept {
        uint32 roots[RingSize];
        usize count = 0;
        for (uint32 index = 0; index < RingSize; ++index) {
            if ((bits >> index & 1u) != 0) {
                roots[count++] = index;
            }
        }

        PrefabPartialSpawn partial;
        partial.roots = Span<const uint32>(roots, count);
        SpawnPrefabParams params = base;
        params.level = params.level.IsNull() ? Live().PersistentLevel() : params.level;
        params.instanceGuid = SomeInstance;
        params.partial = &partial;
        auto spawned = SpawnPrefabArchetype(*scene.prefabs, archetype, params);
        REQUIRE((spawned && spawned.Value().actors.Size() == count));
        for (usize index = 0; index < count; ++index) {
            actors[roots[index]] = spawned.Value().actors[index];
            together[roots[index]] = bits;
        }

        for (usize index = 0; index < count; ++index) {
            for (usize other = 0; other < count; ++other) {
                partners[roots[index]][roots[other]] = actors[roots[other]];
            }
        }

        for (usize index = 0; index < count; ++index) {
            REQUIRE(Live().FinishSpawning(actors[roots[index]]));
        }
    }

    // 살아 있는 것마다, 살아 있는 것을 모두 바르게 가리키고 없는 것의 자리는 비었는지다. 함께 만든
    // 것끼리는 처음부터 서로를 가리켜 연결이 없다. 그것이 없어지면 다시 와도 비어 있다.
    bool Agrees() noexcept {
        World& world = Live();
        bool same = true;
        for (uint32 index = 0; index < RingSize; ++index) {
            if (!IsLive(world, actors[index])) {
                continue;
            }

            const auto holds = [&](const WeakObjectRef<Object>& slot, uint32 other) noexcept {
                const bool direct = (together[index] >> other & 1u) != 0;
                const ObjectHandle target = direct ? partners[index][other] : actors[other];
                const ObjectHandle wanted = IsLive(world, target) ? target : ObjectHandle{};
                const ObjectHandle held =
                    IsLive(world, slot.Handle()) ? slot.Handle() : ObjectHandle{};
                return held == wanted;
            };
            CHECK(world.With<PrefabLinkActor>(actors[index], [&](PrefabLinkActor& value) noexcept {
                same = same && holds(value.weak, (index + 1) % RingSize) &&
                       value.weakList.Size() == RingSize;
                for (uint32 other = 0; same && other < RingSize; ++other) {
                    same = holds(value.weakList[other], other);
                }
            }));
        }

        return same;
    }

    World& Live() noexcept {
        return *scene.target;
    }

    ExpandScene scene;
    SharedPtr<const PrefabArchetype> archetype;
    ObjectHandle actors[RingSize];
    // 함께 만든 루트의 bit와 그때의 Actor다.
    uint32 together[RingSize] = {};
    ObjectHandle partners[RingSize][RingSize];
};

// 빈 Level을 레벨 인스턴스로 편입한다.
void AdoptInstanceLevel(ExpandScene& scene, World& world, ObjectHandle& level) noexcept {
    auto host = world.CreateLevel("PartialHost");
    REQUIRE(host);
    auto bytes = SaveObjectGraph(scene.allocator, world.Objects(), world.Access(), host.Value());
    REQUIRE(bytes);
    auto permit = world.BeginExternalCreation();
    REQUIRE(permit);
    ObjectGraphLoadOptions load;
    load.worldOnlyCreationKey = permit.Value().CreationKey();
    auto loaded = LoadObjectGraph(scene.allocator, world.Objects(), scene.types, world.Access(),
                                  bytes.Value().View(), load);
    REQUIRE(loaded);
    LevelAdoptOptions options;
    options.levelInstanceGuid = SomeLevelInstance;
    auto adopted = world.AdoptLevel(Move(loaded.Value()), Move(options));
    REQUIRE(adopted);
    level = adopted.Value().level;
}

Guid FunctionOf(StringView name) noexcept {
    for (const FunctionSchema& function : TypeOf<PrefabEventComponent>().functions) {
        if (StringView(function.name.Data(), function.name.Size()) == name) {
            return function.id;
        }
    }

    CHECK(false);
    return Guid{};
}

} // namespace

// 몇 개씩 어떤 차례로 만들고 없애도, 따로 만든 것끼리는 모두 이어지고 없는 것의 자리는 빈다.
TEST(PrefabPartialLinks_AnyOrderAndBatch) {
    Ring ring(1320);
    ring.Build();
    World& world = ring.Live();
    REQUIRE(world.BeginPlay());
    uint64 random = 0xD1B54A32D192ED03ull;
    const auto next = [&](uint32 limit) noexcept {
        random ^= random << 13;
        random ^= random >> 7;
        random ^= random << 17;
        return static_cast<uint32>(random % limit);
    };
    uint32 alive = 0;
    for (uint32 step = 0; step < 400; ++step) {
        const uint32 bits = 1 + next((1u << RingSize) - 1);
        if (next(2) == 0) {
            if ((bits & ~alive) != 0) {
                ring.Spawn(bits & ~alive);
                alive |= bits;
            }
        } else {
            for (uint32 index = 0; index < RingSize; ++index) {
                if ((bits & alive & 1u << index) != 0) {
                    REQUIRE(world.DestroyActor(ring.actors[index]));
                }
            }

            alive &= ~bits;
            REQUIRE(world.Settle());
        }

        REQUIRE(ring.Agrees());
        // 가리키는 것이 없어지면 그 연결도 없다. 하나에 많아야 다섯이다(자기를 뺀 넷과 weak).
        usize live = 0;
        for (uint32 index = 0; index < RingSize; ++index) {
            live += (alive >> index & 1u) != 0 ? 1 : 0;
        }

        REQUIRE(world.EntityLinkCount() <= live * RingSize);
    }
}

// 레벨 인스턴스 안에서 만든 것과, 그 ID만 받아 밖에서 만든 것이 서로 이어진다.
TEST(PrefabPartialLinks_LevelInstances) {
    for (uint32 inside = 0; inside < 1u << RingSize; inside += 7) {
        Ring ring(1321);
        ring.Build();
        World& world = ring.Live();
        SpawnPrefabParams within;
        AdoptInstanceLevel(ring.scene, world, within.level);
        SpawnPrefabParams outside;
        outside.levelInstanceGuid = SomeLevelInstance;
        for (uint32 index = 0; index < RingSize; ++index) {
            const uint32 bit = 1u << index;
            ring.Spawn(bit, (inside & bit) != 0 ? within : outside);
            CHECK(ring.Agrees());
        }

        // 레벨이 내려가면 안의 것과 그 연결만 없어진다.
        REQUIRE((world.DestroyLevel(within.level) && world.Settle()));
        usize left = 0;
        for (uint32 index = 0; index < RingSize; ++index) {
            const bool stays = (inside >> index & 1u) == 0;
            CHECK(IsLive(world, ring.actors[index]) == stays);
            left += stays ? 1 : 0;
        }

        CHECK((ring.Agrees() && world.EntityLinkCount() <= left * RingSize));
        CHECK((left == 0) == (world.EntityLinkCount() == 0));
    }
}

// component 안의 객체처럼 여러 층 아래의 것도 가리킨다.
TEST(PrefabPartialLinks_ObjectsInsideComponents) {
    ExpandScene scene(1322);
    REQUIRE(scene.Ready());
    World& source = *scene.source;
    const ObjectHandle hull = scene.Author<PrefabLinkActor>();
    const ObjectHandle turret = scene.Author<PrefabLinkActor>();
    auto part = source.AddComponent<ReferenceProbeComponent>(turret);
    REQUIRE(part);
    auto note = source.Objects().NewObject<PrefabOverrideNote>(
        source.Access(), GeneratedType<PrefabOverrideNote>::Id(), part.Value(), "Note");
    REQUIRE(note);
    const ObjectHandle noted = note.Value().Handle();
    REQUIRE(source.With<PrefabOverrideNote>(
        noted, [](PrefabOverrideNote& value) noexcept { value.note = 41; }));
    REQUIRE(source.With<ReferenceProbeComponent>(
        part.Value(), [&](ReferenceProbeComponent& value) noexcept {
            return source.Objects().SetReference(source.Access(), part.Value(), value.strong,
                                                 noted);
        }));
    REQUIRE(source.With<PrefabLinkActor>(
        hull, [&](PrefabLinkActor& value) noexcept { value.weak = WeakObjectRef<Object>(noted); }));
    const ObjectHandle roots[] = {hull, turret};
    uint32 rootOf[2];
    const SharedPtr<const PrefabArchetype> archetype = Resolved(scene, roots, rootOf);
    REQUIRE(archetype.Get() != nullptr);
    World& world = *scene.target;
    ObjectHandle made[2];
    for (usize index = 0; index < 2; ++index) {
        PrefabPartialSpawn partial;
        partial.roots = Span<const uint32>(&rootOf[index], 1);
        SpawnPrefabParams params;
        params.level = world.PersistentLevel();
        params.instanceGuid = SomeInstance;
        params.partial = &partial;
        auto spawned = SpawnPrefabArchetype(*scene.prefabs, archetype, params);
        REQUIRE(spawned);
        made[index] = spawned.Value().actors[0];
        REQUIRE(world.FinishSpawning(made[index]));
    }

    auto weak = world.With<PrefabLinkActor>(
        made[0], [](PrefabLinkActor& value) noexcept { return value.weak.Handle(); });
    REQUIRE((weak && !weak.Value().IsNull()));
    auto read = world.With<PrefabOverrideNote>(
        weak.Value(), [](PrefabOverrideNote& value) noexcept { return value.note; });
    CHECK((read && read.Value() == 41));
    CHECK(world.EntityLinkCount() == 1);
}

// 다른 루트의 함수를 부르던 이벤트 바인딩은 이어지지 않고, 그 까닭으로 한 번 알린다. 서버에도 없는
// 루트면 알릴 일이 아니다. 자기 안의 바인딩은 그대로다.
TEST(PrefabPartialLinks_EventBindings) {
    for (const bool removed : {false, true}) {
        Warnings warnings;
        ExpandScene scene(1323);
        REQUIRE(scene.Ready());
        World& source = *scene.source;
        const ObjectHandle roots[] = {scene.Author<PrefabLinkActor>(),
                                      scene.Author<PrefabLinkActor>()};
        ObjectHandle events[2];
        for (usize index = 0; index < 2; ++index) {
            auto added = source.AddComponent<PrefabEventComponent>(roots[index]);
            REQUIRE(added);
            events[index] = added.Value();
        }

        const Guid add = FunctionOf("Add");
        REQUIRE(
            source.With<PrefabEventComponent>(events[0], [&](PrefabEventComponent& value) noexcept {
                CHECK(value.fired.TryBind(source.Objects(), source.Access(), events[1], add));
                CHECK(value.fired.TryBind(source.Objects(), source.Access(), events[0], add));
            }));
        uint32 rootOf[2];
        const SharedPtr<const PrefabArchetype> archetype = Resolved(scene, roots, rootOf);
        REQUIRE(archetype.Get() != nullptr);
        CHECK(warnings.Count() == 0);
        World& world = *scene.target;
        for (uint32 round = 0; round < 2; ++round) {
            PrefabPartialSpawn partial;
            partial.roots = Span<const uint32>(&rootOf[0], 1);
            partial.removedRoots = Span<const uint32>(&rootOf[1], removed ? 1 : 0);
            SpawnPrefabParams params;
            params.level = world.PersistentLevel();
            params.partial = &partial;
            auto spawned = SpawnPrefabArchetype(*scene.prefabs, archetype, params);
            REQUIRE(spawned);
            const ObjectHandle actor = spawned.Value().actors[0];
            REQUIRE(world.FinishSpawning(actor));
            ObjectHandle event;
            REQUIRE(world.With<Actor>(
                actor, [&](Actor& value) noexcept { event = value.Components()[0]; }));
            auto bound =
                world.With<PrefabEventComponent>(event, [](PrefabEventComponent& value) noexcept {
                    return value.fired.BindingCount();
                });
            CHECK((bound && bound.Value() == 1));
            CHECK(world.EntityLinkCount() == 0);
        }

        CHECK(warnings.Count() == (removed ? 0u : 1u));
        CHECK((removed || warnings.Lost(0, 1)));
    }
}

// 서버의 값이 채울 자리는 잃은 것으로 세지 않는다. Actor의 복제하는 필드는 딸린 것도 처음 값을
// 받는다. component는 받은 Actor의 것이고 표시를 켰을 때만 온다. component가 담은 객체는 오지
// 않는다.
TEST(PrefabPartialLinks_ReplicatedFieldsAreNotLost) {
    for (uint32 round = 0; round < 4; ++round) {
        const bool received = (round & 1u) != 0;
        const bool flagged = (round & 2u) != 0;
        Warnings warnings;
        ExpandScene scene(1324);
        REQUIRE(scene.Ready());
        World& source = *scene.source;
        ObjectRegistry& objects = source.Objects();
        const ObjectHandle holder = scene.Author<ReplicatedHolderActor>();
        const ObjectHandle target = scene.Author<PrefabLinkActor>();
        auto part = source.AddComponent<ReplicatedHolderComponent>(holder);
        REQUIRE(part);
        auto made = objects.NewObject<ReplicatedHolderNote>(
            source.Access(), GeneratedType<ReplicatedHolderNote>::Id(), part.Value(), "Note");
        REQUIRE(made);
        const ObjectHandle note = made.Value().Handle();
        const auto hold = [&](ObjectHandle owner, ObjectRef<Object>& slot,
                              ObjectHandle held) noexcept {
            return objects.SetReference(source.Access(), owner, slot, held).IsOk();
        };
        CHECK(
            source.With<ReplicatedHolderActor>(holder, [&](ReplicatedHolderActor& value) noexcept {
                CHECK(hold(holder, value.held, target));
            }));
        CHECK(source.With<ReplicatedHolderNote>(note, [&](ReplicatedHolderNote& value) noexcept {
            CHECK(hold(note, value.held, target));
        }));
        CHECK(source.With<ReplicatedHolderComponent>(
            part.Value(), [&](ReplicatedHolderComponent& value) noexcept {
                CHECK((hold(part.Value(), value.held, target) &&
                       hold(part.Value(), value.note, note)));
                value.aim = WeakObjectRef<Object>(target);
                value.memo = WeakObjectRef<Object>(target);
                CHECK(value.SetReplicated(flagged));
            }));
        const ObjectHandle roots[] = {holder, target};
        uint32 rootOf[2];
        const SharedPtr<const PrefabArchetype> archetype = Resolved(scene, roots, rootOf);
        REQUIRE(archetype.Get() != nullptr);
        PrefabPartialSpawn partial;
        partial.roots = Span<const uint32>(&rootOf[0], 1);
        partial.received = received;
        SpawnPrefabParams params;
        params.level = scene.target->PersistentLevel();
        params.partial = &partial;
        REQUIRE(SpawnPrefabArchetype(*scene.prefabs, archetype, params));
        // 약한 자리 둘은 잃지 않는다. 대상이 오면 채운다.
        CHECK(scene.target->EntityLinkCount() == 2);
        CHECK(warnings.Lost(received && flagged ? 1 : 2, 0));
    }
}

} // namespace prefab_partial_link_shape_tests_file
