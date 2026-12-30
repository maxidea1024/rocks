#include "NetHostTextTestSupport.h"
#include "NetPrefabTestSupport.h"

#include <Base/InitializerList.h>
#include <NetBase/NetMemory.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/PrefabOrigins.h>
#include <WorldTestFixtures/PlacedActorFixture.generated.h>
#include <WorldTestFixtures/ReplicatedActorFixture.generated.h>

// override를 주어 만든 prefab Actor의 복제 시험이다(Docs/Design/GameNetworking 6.59절).
namespace rocks::net::test::net_prefab_override_tests_file {

using prefab_expand_test_support::SetBuilder;
using prefab_expand_test_support::VersionOf;
using world_fixture::PlacedActor;
using world_fixture::PlacedMount;
using world_fixture::ReplicatedActor;
using world_fixture::ReplicatedComponent;

namespace {

constexpr Guid Tank{0x4e505245'46414202ull, 1};
constexpr Guid Pair{0x4e505245'46414202ull, 2};
constexpr Guid Extra{0x4e505245'46414202ull, 3};

// 선언하지 않은 component 셋이 있는 Actor의 prefab이다. 앞에서부터 표지만 켠 arm, 복제하지 않는
// arm, mount다.
void PublishTank(PrefabLink& link) noexcept {
    World& source = link.Source();
    const ObjectHandle actor = link.Author<PlacedActor>();
    const ObjectHandle root = RootOf(source, actor);
    AddArm(source, actor, root, Vec3d(0.0, 0.0, 40.0));
    AddArm(source, actor, root, Vec3d(0.0, 0.0, 60.0), false);
    AddMount(source, actor, root, Vec3d(0.0, 0.0, 80.0));
    link.Publish(Tank, Span<const ObjectHandle>(&actor, 1));
}

// 원형에서 그 배치 번호(1부터)의 component를 지우는 집합이다.
void RemovePart(SetBuilder& set, const PrefabArchetype& archetype, uint32 root,
                uint32 number) noexcept {
    const uint32 node = archetype.RootComponents(root)[number - 1];
    REQUIRE(set.set.removed.TryPushBack(set.Archetype(archetype.NodeInfo()[node].node)));
}

} // namespace

// override가 지운 component는 클라이언트에도 없다. 뒤의 것이 앞으로 밀리지 않는다.
TEST(NetPrefab_RemovedComponentsAreGoneOnClients) {
    PrefabLink link;
    PublishTank(link);
    const SharedPtr<const PrefabArchetype> archetype = link.serverShelf.Get(Tank);
    const auto total = static_cast<uint32>(archetype->RootComponents(0).Size());
    REQUIRE(total == 6);
    // 선언한 셋은 지울 수 없다. 더한 셋의 모든 조합이다.
    for (uint32 mask = 1; mask < 8; ++mask) {
        GameLogCounter logs(NetAllocator());
        SetBuilder set(link.scene.allocator);
        for (uint32 bit = 0; bit < 3; ++bit) {
            uint32 number = 0;
            uint32 seen = 0;
            for (uint32 at = 1; at <= total && number == 0; ++at) {
                const uint32 node = archetype->RootComponents(0)[at - 1];
                if (archetype->NodeInfo()[node].kind == PrefabNodeKind::Object && seen++ == bit) {
                    number = at;
                }
            }

            REQUIRE(number != 0);
            if ((mask >> bit & 1) != 0) {
                RemovePart(set, *archetype, 0, number);
            }
        }

        set.Sort();
        SpawnPrefabParams params;
        params.overrides = &set.set;
        const ObjectHandle actor = link.SpawnOne(Tank, params);
        const PrefabActorOrigin* origin = link.Server().FindPrefabOrigin(actor);
        REQUIRE(origin != nullptr);
        CHECK(origin->instance->overridden);
        link.Settle();
        CHECK((link.HasSameParts(actor) && link.Matches(actor)));
        const usize count = ComponentCountOf(link.Server(), actor);
        for (usize index = 0; index < count; ++index) {
            const ObjectHandle part = ComponentAt(link.Server(), actor, index);
            CHECK((!link.IsSent(part) || link.MatchesPart(part)));
        }

        // override를 준 것은 prefab마다 한 번 경고한다.
        CHECK((logs.errors == 0 && logs.warnings == (mask == 1 ? 1u : 0u)));
        CHECK(link.error == ErrorCode::None);
    }
}

// override가 더한 component는 실행 중에 더한 것처럼 하나만 온다.
TEST(NetPrefab_AddedComponentsArriveOnce) {
    PrefabLink link;
    const ObjectHandle author = link.Author<ReplicatedActor>();
    link.Publish(Tank, Span<const ObjectHandle>(&author, 1));
    const SharedPtr<const PrefabArchetype> archetype = link.serverShelf.Get(Tank);
    SetBuilder set(link.scene.allocator);
    const uint32 owner = set.Archetype(archetype->NodeInfo()[archetype->Roots()[0]].node);
    auto name = link.server.names.TryIntern("Extra");
    REQUIRE(name);
    set.Add(PrefabAddedNodeKind::Object, owner, GeneratedType<ReplicatedComponent>::Id(),
            name.Value(), Extra, GeneratedType<ReplicatedComponent>::Schema().version);
    set.Version(VersionOf<ReplicatedComponent>());
    set.Sort();
    SpawnPrefabParams params;
    params.overrides = &set.set;
    const ObjectHandle actor = link.SpawnOne(Tank, params);
    link.Settle();
    const ObjectHandle mine = link.Remote(actor);
    REQUIRE(link.client.IsLive(mine));
    CHECK(link.HasSameParts(actor));
    uint32 added = 0;
    for (usize index = 0; index < ComponentCountOf(link.Client(), mine); ++index) {
        const ObjectHandle part = ComponentAt(link.Client(), mine, index);
        added += link.Client().With<ReplicatedComponent>(part, [](ReplicatedComponent&) noexcept {})
                     ? 1
                     : 0;
    }

    CHECK((added == 1 && link.error == ErrorCode::None));
}

// override가 지운 루트를 뺀 나머지만 오고, 더한 루트는 까닭을 알리며 거절한다.
TEST(NetPrefab_RemovedAndAddedRoots) {
    GameLogCounter logs(NetAllocator());
    PrefabLink link;
    const ObjectHandle roots[] = {link.Author<ReplicatedActor>(), link.Author<ReplicatedActor>()};
    link.Publish(Pair, roots);
    const SharedPtr<const PrefabArchetype> archetype = link.serverShelf.Get(Pair);
    SetBuilder set(link.scene.allocator);
    REQUIRE(set.set.removed.TryPushBack(
        set.Archetype(archetype->NodeInfo()[archetype->Roots()[0]].node)));
    set.Add(PrefabAddedNodeKind::Object, 0, GeneratedType<ReplicatedActor>::Id(), Name{}, Extra,
            GeneratedType<ReplicatedActor>::Schema().version);
    set.Version(VersionOf<ReplicatedActor>());
    set.Sort();
    SpawnPrefabParams params;
    params.overrides = &set.set;
    auto spawned = link.TrySpawn(Pair, params);
    REQUIRE(spawned && spawned.Value().actors.Size() == 2);
    ObjectHandle kept;
    ObjectHandle added;
    for (const ObjectHandle actor : spawned.Value().actors) {
        const PrefabActorOrigin* origin = link.Server().FindPrefabOrigin(actor);
        REQUIRE(origin != nullptr);
        (origin->root == NoPrefabRoot ? added : kept) = actor;
    }

    REQUIRE((!kept.IsNull() && !added.IsNull()));
    REQUIRE(link.server.SetReplicated(added, true));
    link.Settle();
    CHECK(link.client.IsLive(link.Remote(kept)));
    CHECK((!link.server.Has(added) && logs.errors == 1));
    StringBuilder<> text(NetAllocator());
    link.server.replication->WhyNotReplicated(added, text);
    CHECK(Has(text.View(), "an override added it"));
}

} // namespace rocks::net::test::net_prefab_override_tests_file
