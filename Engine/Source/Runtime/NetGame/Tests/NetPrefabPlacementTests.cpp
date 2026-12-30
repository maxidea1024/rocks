#include "NetPrefabTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Math/Rotator.h>
#include <Core/Move.h>
#include <NetBase/NetMemory.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/SceneComponent.generated.h>
#include <WorldTestFixtures/PlacedActorFixture.generated.h>
#include <WorldTestFixtures/ReplicatedActorFixture.generated.h>

// prefab으로 만든 Actor의 자리와 신원의 시험이다(Docs/Design/GameNetworking 6.59절).
namespace rocks::net::test::net_prefab_placement_tests_file {

using world_fixture::PlacedActor;
using world_fixture::PlacedMount;
using world_fixture::ReplicatedActor;
using world_fixture::ReplicatedLinkActor;

namespace {

constexpr Guid Links{0x4e505245'46414203ull, 1};
constexpr Guid Inner{0x4e505245'46414203ull, 2};
constexpr Guid Outer{0x4e505245'46414203ull, 3};
constexpr Guid OtherConvoy{0x4e505245'46414203ull, 4};
constexpr Guid NestedInstance{0x4e505245'46414203ull, 5};
constexpr Guid SharedInstance{0x4e505245'46414203ull, 6};
constexpr Guid Islands[] = {{0x4e505245'46414203ull, 7}, {0x4e505245'46414203ull, 8}};

struct EntityLinks {
    Guid target;
    Guid saved;
};

bool IsLinkActor(World& world, ObjectHandle actor) noexcept {
    return world.With<ReplicatedLinkActor>(actor, [](ReplicatedLinkActor&) noexcept {}).IsOk();
}

EntityLinks LinksOf(World& world, ObjectHandle actor) noexcept {
    auto links = world.With<ReplicatedLinkActor>(actor, [](ReplicatedLinkActor& value) noexcept {
        return EntityLinks{value.target.entity, value.saved.entity};
    });
    CHECK(links);
    return links ? links.Value() : EntityLinks{};
}

// 첫째가 나머지 둘을 가리키는 prefab이다. target은 복제하고 saved는 하지 않는다.
void PublishLinks(PrefabLink& link) noexcept {
    const ObjectHandle roots[] = {link.Author<ReplicatedLinkActor>(),
                                  link.Author<ReplicatedActor>(), link.Author<ReplicatedActor>()};
    CHECK(link.Source().With<ReplicatedLinkActor>(roots[0], [&](ReplicatedLinkActor& v) noexcept {
        v.target.entity = link.Source().GetEntityId(roots[1]);
        v.saved.entity = link.Source().GetEntityId(roots[2]);
    }));
    link.Publish(Links, roots);
}

// 두 쪽의 루트와 그 아래 component의 월드 자리가 같은지다.
bool HasSamePose(PrefabLink& link, ObjectHandle actor) noexcept {
    const ObjectHandle mine = link.Remote(actor);
    if (!link.client.IsLive(mine)) {
        return false;
    }

    const auto at = [](World& world, ObjectHandle owner) noexcept {
        return ComponentLocationOf(world, MountOf(world, owner));
    };
    return IsNear(LocationOf(link.Server(), actor), LocationOf(link.Client(), mine),
                  WorldTolerance) &&
           IsNear(at(link.Server(), actor), at(link.Client(), mine), WorldTolerance);
}

} // namespace

// 레벨 인스턴스에 만든 것도 서버와 같은 Entity ID를 갖는다. 같은 인스턴스 Guid를 두 레벨에 주어도
// 섞이지 않는다.
TEST(NetPrefab_LevelInstancesKeepApart) {
    GameLogCounter logs(NetAllocator());
    PrefabLink link;
    PublishConvoy(link);
    SavedLevel saved(link.server.allocator, link.server.types, nullptr, nullptr);
    ObjectHandle made[2][ConvoySize];
    for (uint32 index = 0; index < 2; ++index) {
        SpawnPrefabParams params;
        params.level =
            saved.Open(link.Server(), link.server.types,
                       LevelOpening{.instance = Islands[index], .offset = {0.0, 0.0, 900.0}});
        params.instanceGuid = SharedInstance;
        auto spawned = link.TrySpawn(Convoy, params);
        REQUIRE((spawned && spawned.Value().actors.Size() == ConvoySize));
        for (uint32 root = 0; root < ConvoySize; ++root) {
            made[index][root] = spawned.Value().actors[root];
        }
    }

    link.Settle();
    for (const auto& island : made) {
        for (const ObjectHandle actor : island) {
            CHECK((link.Matches(actor) && link.HasSameParts(actor)));
            const Guid entity = link.Server().GetEntityId(actor);
            CHECK(link.Client().FindActorByEntityId(entity) == link.Remote(actor));
        }
    }

    CHECK(link.Server().GetEntityId(made[0][0]) != link.Server().GetEntityId(made[1][0]));
    CHECK((logs.errors == 0 && logs.warnings == 0 && link.error == ErrorCode::None));
}

// 서로 다른 prefab에 같은 인스턴스 Guid를 주어도 저마다 온다.
TEST(NetPrefab_PrefabsMayShareAnInstance) {
    GameLogCounter logs(NetAllocator());
    PrefabLink link;
    PublishConvoy(link);
    PublishConvoy(link, true, OtherConvoy);
    SpawnPrefabParams params;
    params.instanceGuid = SharedInstance;
    auto first = link.TrySpawn(Convoy, params);
    auto second = link.TrySpawn(OtherConvoy, params);
    REQUIRE((first && second));
    link.Settle();
    for (const auto* spawned : {&first.Value(), &second.Value()}) {
        for (const ObjectHandle actor : spawned->actors) {
            CHECK((link.Matches(actor) && link.HasSameParts(actor)));
            CHECK(link.Client().GetEntityId(link.Remote(actor)) ==
                  link.Server().GetEntityId(actor));
        }
    }

    CHECK((IsQuiet(logs) && link.error == ErrorCode::None));
}

// 인스턴스 안을 가리키는 SoftEntityId는 복제하지 않는 것도 서버와 같은 Actor를 찾는다.
TEST(NetPrefab_EntityReferencesInsideTheInstance) {
    GameLogCounter logs(NetAllocator());
    PrefabLink link;
    PublishLinks(link);
    auto spawned = link.TrySpawn(Links);
    REQUIRE((spawned && spawned.Value().actors.Size() == 3));
    const Array<ObjectHandle>& actors = spawned.Value().actors;
    link.Settle();
    ObjectHandle pointer;
    for (const ObjectHandle actor : actors) {
        pointer = IsLinkActor(link.Server(), actor) ? actor : pointer;
    }

    REQUIRE(link.client.IsLive(link.Remote(pointer)));
    const EntityLinks there = LinksOf(link.Server(), pointer);
    const EntityLinks here = LinksOf(link.Client(), link.Remote(pointer));
    CHECK((there.target != Guid{} && there.target == here.target && there.saved == here.saved));
    for (const Guid& entity : {here.target, here.saved}) {
        const ObjectHandle named = link.Server().FindActorByEntityId(entity);
        REQUIRE((!named.IsNull() && named != pointer));
        CHECK(link.Client().FindActorByEntityId(entity) == link.Remote(named));
    }

    CHECK((IsQuiet(logs) && link.error == ErrorCode::None));
}

// override가 지운 루트를 가리키던 값은 두 쪽 모두 비어 있다.
TEST(NetPrefab_ReferencesToRemovedRootsAreEmpty) {
    PrefabLink link;
    PublishLinks(link);
    const SharedPtr<const PrefabArchetype> archetype = link.serverShelf.Get(Links);
    prefab_expand_test_support::SetBuilder set(link.scene.allocator);
    for (const uint32 node : archetype->Roots()) {
        if (archetype->NodeType(node).type != GeneratedType<ReplicatedLinkActor>::Id()) {
            REQUIRE(set.set.removed.TryPushBack(set.Archetype(archetype->NodeInfo()[node].node)));
        }
    }

    set.Sort();
    SpawnPrefabParams params;
    params.overrides = &set.set;
    const ObjectHandle actor = link.SpawnOne(Links, params);
    link.Settle();
    REQUIRE(link.client.IsLive(link.Remote(actor)));
    const EntityLinks there = LinksOf(link.Server(), actor);
    const EntityLinks here = LinksOf(link.Client(), link.Remote(actor));
    CHECK((there.target == Guid{} && there.saved == Guid{}));
    CHECK((here.target == Guid{} && here.saved == Guid{}));
    CHECK(link.error == ErrorCode::None);
}

// 레벨 인스턴스에서 SoftEntityId를 복제하는 것은 타입마다 한 번 경고한다.
TEST(NetPrefab_EntityFieldsInLevelInstancesAreTold) {
    PrefabLink link;
    PublishLinks(link);
    SavedLevel saved(link.server.allocator, link.server.types, nullptr, nullptr);
    SpawnPrefabParams params;
    params.level =
        saved.Open(link.Server(), link.server.types, LevelOpening{.instance = Islands[0]});
    link.Settle();
    GameLogCounter logs(NetAllocator());
    for (uint32 round = 0; round < 2; ++round) {
        auto spawned = link.TrySpawn(Links, params);
        REQUIRE(spawned);
        link.Settle();
        CHECK(link.client.IsLive(link.Remote(spawned.Value().actors[0])));
        CHECK((logs.warnings == 1 && logs.errors == 0));
    }

    // 레벨 인스턴스가 아니면 알릴 것이 없다.
    REQUIRE(link.TrySpawn(Links));
    link.Settle();
    CHECK(logs.warnings == 1);
}

// 원점의 회전과 크기, 앵커, 중첩 prefab의 변환이 모두 곱해진 자리에 온다.
TEST(NetPrefab_ComposedTransforms) {
    for (const bool tracked : {false, true}) {
        GameLogCounter logs(NetAllocator());
        PrefabLink link;
        const ObjectHandle inner = link.Author<PlacedActor>();
        const ObjectHandle outer = link.Author<PlacedActor>();
        MoveActor(link.Source(), inner, Vec3d(30.0, 0.0, 0.0));
        MoveActor(link.Source(), outer, Vec3d(0.0, 60.0, 0.0));
        // 앵커가 있으면 비균일 크기 아래의 회전도 만든다. 없으면 만들 수 없는 모양이다.
        const Transform nested(Rotator<double>(0.0, tracked ? 30.0 : 90.0, 0.0).ToQuaternion(),
                               Vec3d(100.0, 20.0, 3.0),
                               tracked ? Vec3d(1.0, 2.0, 1.0) : Vec3d(2.0, 2.0, 2.0));
        link.PublishNested(Outer, Span<const ObjectHandle>(&outer, 1), NestedInstance, Inner,
                           Span<const ObjectHandle>(&inner, 1), nested);
        SpawnPrefabParams params;
        params.tracked = tracked;
        params.transform = Transform(Rotator<double>(0.0, 45.0, 0.0).ToQuaternion(),
                                     Vec3d(-300.0, 40.0, 7.0), Vec3d::One());
        auto spawned = link.TrySpawn(Outer, params);
        REQUIRE((spawned && spawned.Value().actors.Size() == 2));
        link.Settle();
        for (const ObjectHandle actor : spawned.Value().actors) {
            CHECK((HasSamePose(link, actor) && link.HasSameParts(actor)));
            MoveActor(link.Server(), actor, Vec3d(11.0, 12.0, 13.0));
        }

        link.Settle();
        for (const ObjectHandle actor : spawned.Value().actors) {
            CHECK(HasSamePose(link, actor));
        }

        CHECK((IsQuiet(logs) && link.error == ErrorCode::None));
    }
}

// 한 수신 단계에 앞의 것이 나가고 다시 들어와도 하나만 있다.
TEST(NetPrefab_LeavesAndReturnsAtOnce) {
    GameLogCounter logs(NetAllocator());
    PrefabLink link;
    PublishConvoy(link);
    auto spawned = link.TrySpawn(Convoy);
    REQUIRE(spawned);
    const ObjectHandle actor = spawned.Value().actors[0];
    link.Settle();
    const Guid entity = link.Server().GetEntityId(actor);
    const ObjectHandle before = link.Remote(actor);
    REQUIRE(link.client.IsLive(before));
    CHECK(link.server.Configure(actor, NetFilterKind::OwnerOnly, false));
    link.server.Frame();
    HeldPacket leaves;
    link.Hold(leaves);
    CHECK(link.server.Configure(actor, NetFilterKind::Always, false));
    link.server.Frame();
    HeldPacket returns;
    link.Hold(returns);
    CHECK((link.Resolve(leaves, true) && link.Resolve(returns, true)));
    link.client.receiver->Settle(nullptr, link.client.nowNs);
    link.Settle();
    CHECK(!link.client.IsLive(before));
    CHECK(link.Client().FindActorByEntityId(entity) == link.Remote(actor));
    for (const ObjectHandle each : spawned.Value().actors) {
        CHECK(link.Matches(each));
    }

    CHECK((IsQuiet(logs) && link.error == ErrorCode::None));
}

// 늦게 들어온 연결도 지금 있는 것만 받는다.
TEST(NetPrefab_LateConnections) {
    GameLogCounter logs(NetAllocator());
    PrefabLink link;
    const ConvoyRoots roots = PublishConvoy(link);
    auto spawned = link.TrySpawn(Convoy);
    REQUIRE(spawned);
    const Array<ObjectHandle>& actors = spawned.Value().actors;
    link.Settle();
    MoveActor(link.Server(), actors[1], Vec3d(5.0, 6.0, 7.0));
    REQUIRE(link.Server().DestroyActor(actors[0]));
    link.Settle();
    OtherClient late(link.server);
    PrefabShelf shelf(*late.client.world, late.client.types, late.client.names,
                      late.client.objects);
    late.client.receiver->SetPrefabSource(shelf);
    link.Fill(shelf, Convoy, roots.View());
    link.server.Frame();
    link.server.Send();
    late.Receive();
    link.Settle();
    late.Receive();
    CHECK(late.client.world->FindActorByEntityId(link.Server().GetEntityId(actors[0])).IsNull());
    for (const ObjectHandle actor : {actors[1], actors[2]}) {
        const ObjectHandle mine = late.Remote(actor);
        REQUIRE(late.client.IsLive(mine));
        CHECK(IsNear(LocationOf(*late.client.world, mine), LocationOf(link.Server(), actor),
                     WorldTolerance));
        CHECK(late.client.world->GetEntityId(mine) == link.Server().GetEntityId(actor));
    }

    CHECK((IsQuiet(logs) && link.error == ErrorCode::None));
}

// 저장할 때 다른 Actor에 붙어 있던 것이 클라이언트에서 붙지 않으면 prefab마다 한 번 알린다.
TEST(NetPrefab_UnattachedPartsAreTold) {
    enum class Shape : uint8 {
        RootFollows,
        RootStays,
        PartReplicates,
        PartStays
    };
    for (const Shape shape :
         {Shape::RootFollows, Shape::RootStays, Shape::PartReplicates, Shape::PartStays}) {
        PrefabLink link;
        World& source = link.Source();
        ObjectHandle roots[] = {link.Author<PlacedActor>(), link.Author<PlacedActor>()};
        link.Sort(roots);
        MoveActor(source, roots[0], Vec3d(0.0, 0.0, 200.0));
        const bool byRoot = shape == Shape::RootFollows || shape == Shape::RootStays;
        if (byRoot) {
            AttachActor(source, roots[1], ArmOf(source, roots[0]));
            REQUIRE(source.With<Actor>(roots[1], [shape](Actor& value) noexcept {
                return value.SetReplicateTransform(shape == Shape::RootFollows);
            }));
        } else {
            (void)AddArm(source, roots[1], ArmOf(source, roots[0]), Vec3d(4.0, 0.0, 0.0),
                         shape == Shape::PartReplicates);
        }

        link.Publish(Convoy, roots);
        GameLogCounter logs(NetAllocator());
        for (uint32 round = 0; round < 2; ++round) {
            auto spawned = link.TrySpawn(Convoy);
            REQUIRE(spawned);
            const ObjectHandle second = spawned.Value().actors[1];
            link.Settle();
            CHECK(link.HasSameParts(second));
            CHECK(IsNear(LocationOf(link.Server(), second),
                         LocationOf(link.Client(), link.Remote(second)), WorldTolerance));
            const usize count = ComponentCountOf(link.Server(), second);
            for (usize index = 0; index < count; ++index) {
                const ObjectHandle part = ComponentAt(link.Server(), second, index);
                CHECK((!link.IsSent(part) || link.MatchesPart(part)));
            }

            const bool told = shape == Shape::RootStays || shape == Shape::PartStays;
            CHECK((logs.warnings == (told ? 1u : 0u) && logs.errors == 0));
        }

        CHECK(link.error == ErrorCode::None);
    }
}

// 자리를 복제하지 않는 것도 만든 때의 자리에 온다. 원형의 자리와 달라도 같다.
TEST(NetPrefab_FixedPartsStartWhereTheServerHasThem) {
    GameLogCounter logs(NetAllocator());
    PrefabLink link;
    World& source = link.Source();
    const ObjectHandle author = link.Author<PlacedActor>();
    const ObjectHandle fixed =
        AddMount(source, author, RootOf(source, author), Vec3d(0.0, 0.0, 10.0));
    REQUIRE(source.With<SceneComponent>(
        fixed, [](SceneComponent& scene) noexcept { return scene.SetReplicateTransform(false); }));
    REQUIRE(source.With<Actor>(
        author, [](Actor& value) noexcept { return value.SetReplicateTransform(false); }));
    link.Publish(Links, Span<const ObjectHandle>(&author, 1));
    SpawnPrefabParams params;
    params.transform.translation = Vec3d(400.0, 0.0, 0.0);
    const ObjectHandle actor = link.SpawnOne(Links, params);
    ObjectHandle part;
    for (usize index = 0; index < ComponentCountOf(link.Server(), actor); ++index) {
        const ObjectHandle each = ComponentAt(link.Server(), actor, index);
        if (link.Server().With<PlacedMount>(each, [](PlacedMount&) noexcept {}) &&
            each != MountOf(link.Server(), actor)) {
            part = each;
        }
    }

    REQUIRE(!part.IsNull());
    MoveComponent(link.Server(), part, Vec3d(0.0, 0.0, 70.0));
    link.Settle();
    const ObjectHandle mine = link.Remote(actor);
    REQUIRE(link.client.IsLive(mine));
    CHECK(IsNear(LocationOf(link.Client(), mine), Vec3d(400.0, 0.0, 0.0), WorldTolerance));
    CHECK(IsNear(RelativeOf(link.Client(), link.RemoteOf(part)).translation, Vec3d(0.0, 0.0, 70.0),
                 LocalTolerance));
    CHECK((IsQuiet(logs) && link.error == ErrorCode::None));
}

// 등록하기 전에 OnAwake가 없앤 기본 부분은 클라이언트에서도 없어진다. 뒤의 것이 밀리지 않는다.
TEST(NetPrefab_PartsDestroyedInAwake) {
    PrefabLink link;
    World& source = link.Source();
    const ObjectHandle author = link.Author<PlacedActor>();
    (void)AddMount(source, author, RootOf(source, author), Vec3d(0.0, 0.0, 10.0));
    (void)AddArm(source, author, RootOf(source, author), Vec3d(0.0, 0.0, 20.0));
    link.Publish(Links, Span<const ObjectHandle>(&author, 1));
    GameLogCounter logs(NetAllocator());
    PlacedActor::SetHook(
        [](PlacedActor& actor, PlacedActor::Moment moment, void*) noexcept {
            World& world = actor.GetWorld();
            return moment == PlacedActor::Moment::Awake && world.HasAuthority()
                       ? world.DestroyComponent(actor.mount.Handle())
                       : Result<void>::Success();
        },
        nullptr);
    const ObjectHandle actor = link.SpawnOne(Links);
    link.Settle();
    PlacedActor::SetHook(nullptr, nullptr);
    const ObjectHandle mine = link.Remote(actor);
    REQUIRE(link.client.IsLive(mine));
    CHECK(!link.client.IsLiveComponent(MountOf(link.Client(), mine)));
    CHECK(link.HasSameParts(actor));
    for (usize index = 0; index < ComponentCountOf(link.Server(), actor); ++index) {
        const ObjectHandle part = ComponentAt(link.Server(), actor, index);
        CHECK((!link.IsSent(part) || link.MatchesPart(part)));
    }

    CHECK((IsQuiet(logs) && link.error == ErrorCode::None));
}

// 쓸 수 없는 prefab의 Actor에 붙은 것은 보이지 않은 채 남고, 떼면 나타난다.
TEST(NetPrefab_ChildrenOfUnusableAssets) {
    PrefabLink link;
    PublishConvoy(link);
    link.clientShelf.Answer(Convoy, ErrorCode::NotFound);
    auto spawned = link.TrySpawn(Convoy);
    REQUIRE(spawned);
    const ObjectHandle child = link.Add();
    AttachActor(link.Server(), child, RootOf(link.Server(), spawned.Value().actors[0]));
    link.Settle();
    link.client.nowNs += 6'000'000'000;
    link.Settle();
    CHECK(link.Remote(spawned.Value().actors[0]).IsNull());
    DetachActor(link.Server(), child);
    MoveActor(link.Server(), child, Vec3d(8.0, 9.0, 10.0));
    link.Settle();
    CHECK(link.Matches(child));
    CHECK(link.error == ErrorCode::None);
}

} // namespace rocks::net::test::net_prefab_placement_tests_file
