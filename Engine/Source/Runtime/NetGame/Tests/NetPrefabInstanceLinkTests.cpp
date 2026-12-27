#include "NetPrefabInstanceLinkTestSupport.h"

#include <Base/InitializerList.h>

// prefab의 루트끼리 서로를 가리키던 저장된 참조가 받는 쪽에서도 이어지는
// 시험이다(Docs/Design/GameNetworking 6.59절 "인스턴스 안의 참조"). 자리의 종류마다의 규칙은
// PrefabPartialLinks 시험이 본다.
namespace rocks::net::test::net_prefab_instance_link_tests_file {

using instance_link::HasLinksOf;
using instance_link::InstanceLink;
using instance_link::Truck;

namespace {

// 0번과 1번은 스스로 복제하고 2번은 0번에, 3번은 2번에 붙은 딸린 것이다.
constexpr CrewMember Mixed[] = {Truck, Truck, {.parent = 0}, {.parent = 2}};
constexpr CrewMember Trucks[] = {Truck, Truck, Truck};

// Mixed를 지어 스스로 복제하는 것과 딸린 것이 서로를 가리키게 한다.
void BuildMixed(InstanceLink& link) noexcept {
    link.Build(Mixed);
    link.Aim(0, 1);
    link.Aim(1, 2);
    link.Aim(2, 3);
    link.Aim(3, 0);
    link.Republish();
}

} // namespace

// 스스로 복제하는 것과 딸린 것이 서로를 어떻게 가리켜도 이어진다. 두 인스턴스는 섞이지 않는다.
TEST(NetPrefabInstanceLink_EveryKindOfRoot) {
    GameLogCounter logs(NetAllocator());
    InstanceLink link;
    BuildMixed(link);
    link.Launch();
    ObjectHandle first[MaxCrew];
    for (usize index = 0; index < link.size; ++index) {
        first[index] = link.There(index);
    }

    // 서버는 한꺼번에 만들므로 이을 것이 없다.
    CHECK(link.Server().EntityLinkCount() == 0);
    link.Launch();
    link.Settle();
    CHECK(HasLinksOf(link.Client(), 2 * link.size));
    CHECK(link.AgreesHere());
    CHECK(link.Agrees(link.Client(), [&](usize index) noexcept {
        const ObjectHandle here = link.Remote(first[index]);
        CHECK(link.client.IsLive(here));
        return here;
    }));
    for (usize index = 0; index < link.size; ++index) {
        // door는 서버가 보낸 값이다. 딸린 것도 처음 값은 받는다.
        CHECK(InstanceLink::DoorOf(link.Client(), link.Here(index)) == link.Here(link.aims[index]));
    }

    CHECK((IsQuiet(logs) && link.error == ErrorCode::None));
}

// 가리키는 것과 대상이 어떤 차례로 와도 이어진다. 대상을 더 받지 않으면 비고, 다시 받으면 새 것을
// 가리킨다.
TEST(NetPrefabInstanceLink_TargetsComeAndGo) {
    GameLogCounter logs(NetAllocator());
    InstanceLink link;
    BuildMixed(link);
    link.Launch();
    NetServerReplication& replication = link.server.replication->Replication();
    NetGroupId groups[2];
    for (usize index = 0; index < 2; ++index) {
        auto group = replication.AddGroup(index == 0 ? "Front" : "Back");
        REQUIRE(group);
        groups[index] = group.Value();
        REQUIRE(link.server.replication->SetActorGroup(link.There(index), groups[index]));
    }

    link.Settle();
    CHECK((link.Here(0).IsNull() && link.Here(1).IsNull()));
    // 비트 0은 0번(과 붙은 2번·3번), 비트 1은 1번을 받는지다.
    for (const uint32 step : {1u, 3u, 2u, 3u, 0u, 2u, 3u, 1u, 0u, 3u, 0u}) {
        for (usize index = 0; index < 2; ++index) {
            const bool wanted = (step >> index & 1u) != 0;
            REQUIRE(replication.SetGroupMember(groups[index], link.connection, wanted));
        }

        link.Settle();
        CHECK(link.client.IsLive(link.Here(0)) == ((step & 1u) != 0));
        CHECK(link.client.IsLive(link.Here(3)) == ((step & 1u) != 0));
        CHECK(link.client.IsLive(link.Here(1)) == ((step & 2u) != 0));
        CHECK(link.AgreesHere());
        // 없어진 것의 연결은 남지 않는다.
        CHECK(HasLinksOf(link.Client(), ((step & 1u) != 0 ? 3 : 0) + ((step & 2u) != 0 ? 1 : 0)));
    }

    CHECK((IsQuiet(logs) && link.error == ErrorCode::None));
}

// 복제하는 필드는 서버의 지금 값이 이긴다. 저장된 대상이 뒤에 와도 덮지 않고, 먼저 와 있어 만들 때
// 채웠어도 서버의 값으로 바뀐다. 복제하지 않는 자리는 저장된 대로다.
TEST(NetPrefabInstanceLink_ServerValuesWin) {
    for (uint32 round = 0; round < 8; ++round) {
        const bool cleared = (round & 1u) != 0;
        const bool targetFirst = (round & 2u) != 0;
        // 가리키는 것이 딸린 것이면 처음 값만 받는다.
        const bool companion = (round & 4u) != 0;
        GameLogCounter logs(NetAllocator());
        InstanceLink link;
        constexpr CrewMember Loose[] = {{}, Truck, Truck};
        link.Build(companion ? Span<const CrewMember>(Loose) : Span<const CrewMember>(Trucks));
        link.Aim(0, 1);
        link.Republish();
        link.Launch();
        NetServerReplication& replication = link.server.replication->Replication();
        auto group = replication.AddGroup("Later");
        REQUIRE(group);
        const usize later = targetFirst ? 0 : 1;
        REQUIRE(link.server.replication->SetActorGroup(link.There(later), group.Value()));
        link.PointDoor(0, cleared ? ObjectHandle{} : link.There(2));
        link.Settle();
        REQUIRE((link.Here(later).IsNull() && link.client.IsLive(link.Here(1 - later))));
        const ObjectHandle expected = cleared ? ObjectHandle{} : link.Here(2);
        CHECK((targetFirst || InstanceLink::DoorOf(link.Client(), link.Here(0)) == expected));
        REQUIRE(replication.SetGroupMember(group.Value(), link.connection, true));
        link.Settle();
        REQUIRE((link.client.IsLive(link.Here(0)) && link.client.IsLive(link.Here(1))));
        CHECK(InstanceLink::DoorOf(link.Client(), link.Here(0)) == expected);
        CHECK(link.AgreesHere());
        // 대상을 받지 않다가 다시 받아도 서버의 값이다.
        if (!targetFirst) {
            REQUIRE(replication.SetGroupMember(group.Value(), link.connection, false));
            link.Settle();
            REQUIRE(replication.SetGroupMember(group.Value(), link.connection, true));
            link.Settle();
            CHECK(InstanceLink::DoorOf(link.Client(), link.Here(0)) == expected);
            CHECK(link.AgreesHere());
        }

        // 서버가 되돌리면 따른다. 딸린 것의 뒤 값은 보내지 않는다.
        link.PointDoor(0, link.There(1));
        link.Settle();
        CHECK(InstanceLink::DoorOf(link.Client(), link.Here(0)) ==
              (companion ? expected : link.Here(1)));
        CHECK((IsQuiet(logs) && link.error == ErrorCode::None));
    }
}

// 서버가 없앤 것을 가리키던 자리는 비고, 뒤늦게 붙은 클라이언트도 같다.
TEST(NetPrefabInstanceLink_LateClients) {
    GameLogCounter logs(NetAllocator());
    InstanceLink link;
    BuildMixed(link);
    link.Launch();
    link.Settle();
    REQUIRE(link.Server().DestroyActor(link.There(1)));
    link.Settle();
    CHECK((!link.client.IsLive(link.Here(1)) && link.AgreesHere()));
    CHECK(InstanceLink::DoorOf(link.Client(), link.Here(0)).IsNull());
    LateCrewClient late(link);
    late.Receive();
    CHECK((late.Has(0) && late.Has(2) && late.Has(3) && !late.Has(1)));
    CHECK(link.Agrees(*late.other.client.world, [&](usize index) noexcept {
        return late.Has(index) ? late.Here(index) : ObjectHandle{};
    }));
    CHECK((IsQuiet(logs) && link.error == ErrorCode::None));
}

// 만들고 없애기를 되풀이해도 두 쪽에 연결이 쌓이지 않는다.
TEST(NetPrefabInstanceLink_LinksDoNotPileUp) {
    GameLogCounter logs(NetAllocator());
    InstanceLink link;
    BuildMixed(link);
    for (uint32 round = 0; round < 12; ++round) {
        link.Launch();
        link.Settle();
        CHECK(link.AgreesHere());
        CHECK(HasLinksOf(link.Client(), link.size));
        // 없애는 차례를 바꾼다.
        for (usize step = 0; step < link.size; ++step) {
            REQUIRE(link.Server().DestroyActor(link.There((step + round) % link.size)));
            if (round % 2 != 0) {
                link.Settle();
            }
        }

        link.Settle();
        CHECK((link.Client().EntityLinkCount() == 0 && link.Server().EntityLinkCount() == 0));
        CHECK(CountPlaced(link.Client()) == 0);
    }

    CHECK((IsQuiet(logs) && link.error == ErrorCode::None));
}

} // namespace rocks::net::test::net_prefab_instance_link_tests_file
