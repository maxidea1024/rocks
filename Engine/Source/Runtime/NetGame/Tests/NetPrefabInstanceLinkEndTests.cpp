#include "NetPrefabInstanceLinkTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Text/StringBuilder.h>
#include <World/World.h>

// 서버를 더 따르지 않게 된 Actor가 옛 연결과 만나는 시험이다(Docs/Design/GameNetworking 6.59절
// "인스턴스 안의 참조").
namespace rocks::net::test::net_prefab_instance_link_end_tests_file {

using instance_link::HasLinksOf;
using instance_link::InstanceLink;
using instance_link::LinksPerHolder;
using instance_link::Truck;
using world_fixture::ReplicatedHolderComponent;

namespace {

// 1번은 0번에 붙은 딸린 것이다.
constexpr CrewMember Towed[] = {Truck, {.parent = 0}, Truck, Truck};
constexpr CrewMember Trucks[] = {Truck, Truck, Truck};

// 이쪽에 남았지만 더는 서버를 따르지 않는지다.
bool IsLeft(ClientWorld& client, ObjectHandle mine) noexcept {
    return client.IsLive(mine) && client.receiver->Find(mine).IsNull();
}

// 구성원 하나를 이 연결이 보고 못 보게 한다.
struct Curtain {
    static constexpr StringView Names[] = {"First", "Second", "Third", "Fourth"};

    Curtain(InstanceLink& link, usize index) noexcept : link(link) {
        auto added = link.server.replication->Replication().AddGroup(Names[index]);
        REQUIRE(added);
        group = added.Value();
        REQUIRE(link.server.replication->SetActorGroup(link.There(index), group));
    }

    // 다음 Settle에 닿는다.
    void Set(bool open) noexcept {
        REQUIRE(
            link.server.replication->Replication().SetGroupMember(group, link.connection, open));
    }

    void Open(bool open) noexcept {
        Set(open);
        link.Settle();
    }

    InstanceLink& link;
    NetGroupId group;
};

// 이쪽에서 깨어날 때 구성원이 본 것이다.
struct Awakened {
    explicit Awakened(InstanceLink& link) noexcept : link(link) {
        world_fixture::PlacedActor::SetHook(&See, this);
    }

    ~Awakened() {
        world_fixture::PlacedActor::SetHook(nullptr, nullptr);
    }

    static Result<void> See(world_fixture::PlacedActor& actor,
                            world_fixture::PlacedActor::Moment moment, void* user) noexcept {
        auto& self = *static_cast<Awakened*>(user);
        if (moment == world_fixture::PlacedActor::Moment::Awake &&
            self.link.Client().HasActor(actor.Handle())) {
            CHECK(self.count < MaxCrew);
            self.actors[self.count] = actor.Handle();
            self.filled[self.count] =
                InstanceLink::Filled(self.link.Client(), actor.Handle(), self.target);
            self.doors[self.count++] = InstanceLink::DoorOf(self.link.Client(), actor.Handle());
        }

        return Result<void>::Success();
    }

    InstanceLink& link;
    ObjectHandle target;
    ObjectHandle actors[MaxCrew];
    uint32 filled[MaxCrew] = {};
    ObjectHandle doors[MaxCrew];
    usize count = 0;
};

} // namespace

// 서버가 정한 값은 끝낸 뒤에도 서버의 마지막 값이다. 대상이 뒤늦게 와도 저장된 참조가 덮지 않는다.
// 서버의 값이 바로 그 대상이어도 그렇다. 놓을 때 아는 것은 번호뿐이라, 뒤에 온 것이 그것인지 가릴
// 수 없다. 복제하지 않는 자리는 언제나 채운다.
TEST(NetPrefabInstanceLink_LeftActorsKeepServerValues) {
    enum class Value : uint8 {
        Cleared, // 비웠다
        Hidden,  // 이쪽에 오지 않은 다른 것을 가리킨다
        Saved,   // 저장된 대상 그대로다
    };
    for (const usize holder : {0, 1}) {
        for (const Value value : {Value::Cleared, Value::Hidden, Value::Saved}) {
            GameLogCounter logs(NetAllocator());
            InstanceLink link;
            link.Build(Towed);
            link.Aim(holder, 2);
            link.Republish();
            link.Launch();
            Curtain target(link, 2);
            Curtain hidden(link, 3);
            if (value != Value::Saved) {
                link.PointDoor(holder, value == Value::Hidden ? link.There(3) : ObjectHandle{});
            }

            link.Settle();
            const ObjectHandle mine = link.Here(holder);
            REQUIRE((link.client.IsLive(mine) && link.Here(2).IsNull() && link.Here(3).IsNull()));
            CHECK(InstanceLink::DoorOf(link.Client(), mine).IsNull());

            // 0번을 끝내면 붙은 1번도 함께 남는다.
            REQUIRE(link.server.Stop(link.There(0), true));
            link.Settle();
            REQUIRE(IsLeft(link.client, mine));
            for (uint32 round = 0; round < 2; ++round) {
                target.Open(true);
                const ObjectHandle arrived = link.Here(2);
                REQUIRE(link.client.IsLive(arrived));
                CHECK(InstanceLink::DoorOf(link.Client(), mine).IsNull());
                CHECK(InstanceLink::Filled(link.Client(), mine, arrived) == LinksPerHolder - 1);
                target.Open(false);
                CHECK(InstanceLink::Filled(link.Client(), mine, ObjectHandle{}) == 0);
            }

            hidden.Open(true);
            CHECK(InstanceLink::DoorOf(link.Client(), mine).IsNull());
            CHECK((IsQuiet(logs) && link.error == ErrorCode::None));
        }
    }
}

// component의 복제하는 자리도 같다. 딸린 것의 component는 서버가 보내지 않으므로, 서버가 비웠어도
// 저장된 대상으로 채운다.
TEST(NetPrefabInstanceLink_LeftComponentsKeepServerValues) {
    for (const usize holder : {0, 1}) {
        GameLogCounter logs(NetAllocator());
        InstanceLink link;
        link.Build(Towed);
        link.AimPart(holder, 2);
        link.Republish();
        link.Launch();
        Curtain target(link, 2);
        const ObjectHandle part =
            instance_link::PartOf<ReplicatedHolderComponent>(link.Server(), link.There(holder));
        CHECK(link.Server().With<ReplicatedHolderComponent>(
            part, [](ReplicatedHolderComponent& value) noexcept { value.aim = {}; }));
        MarkField(link.Server(), part, "aim");
        link.Settle();
        const ObjectHandle mine = link.Here(holder);
        REQUIRE((link.client.IsLive(mine) && link.Here(2).IsNull()));
        REQUIRE(link.server.Stop(link.There(0), true));
        link.Settle();
        REQUIRE(IsLeft(link.client, mine));
        target.Open(true);
        const ObjectHandle arrived = link.Here(2);
        REQUIRE(link.client.IsLive(arrived));
        World& client = link.Client();
        CHECK(client.With<ReplicatedHolderComponent>(
            instance_link::PartOf<ReplicatedHolderComponent>(client, mine),
            [&](ReplicatedHolderComponent& value) noexcept {
                CHECK(value.aim.Handle() == (holder == 0 ? ObjectHandle{} : arrived));
                CHECK(value.memo.Handle() == arrived);
            }));
        CHECK((IsQuiet(logs) && link.error == ErrorCode::None));
    }
}

// 서버가 놓은 옛 Actor가 이쪽에 남아 Entity ID를 쥐고 있어도, 저장된 참조는 서버가 다시 보낸 것을
// 가리킨다. 가리키는 것과 어떤 차례로 와도 같다.
TEST(NetPrefabInstanceLink_LeftTargetsAreReplaced) {
    enum class Order : uint8 {
        TargetFirst, // 새것이 와 있을 때 가리키는 것이 온다
        HolderFirst, // 옛것만 남은 때 가리키는 것이 온다
        Together,    // 같은 때 온다
        TargetAway,  // 새것이 왔다가 범위를 나간 사이에 온다
    };
    for (const Order order :
         {Order::TargetFirst, Order::HolderFirst, Order::Together, Order::TargetAway}) {
        GameLogCounter logs(NetAllocator());
        InstanceLink link;
        link.Build(Trucks);
        link.Aim(0, 1);
        link.Aim(2, 1);
        link.Republish();
        link.Launch();
        World& client = link.Client();
        Curtain holder(link, 0);
        Curtain target(link, 1);
        target.Open(true);
        const ObjectHandle old = link.Here(1);
        const ObjectHandle witness = link.Here(2);
        REQUIRE((link.client.IsLive(old) && link.client.IsLive(witness) && link.Here(0).IsNull()));
        constexpr uint32 All = LinksPerHolder - 1;
        CHECK(InstanceLink::Filled(client, witness, old) == All);
        REQUIRE(link.server.Stop(link.There(1), true));
        link.Settle();
        REQUIRE(IsLeft(link.client, old));
        target.Open(false);
        REQUIRE(link.server.SetReplicated(link.There(1), true));
        link.Settle();
        REQUIRE(link.Here(1).IsNull());

        if (order == Order::TargetFirst || order == Order::TargetAway) {
            target.Open(true);
            CHECK(InstanceLink::Filled(client, witness, link.Here(1)) == All);
        }

        if (order == Order::TargetAway) {
            target.Open(false);
            CHECK(InstanceLink::Filled(client, witness, {}) == 0);
        }

        holder.Set(true);
        if (order == Order::Together) {
            target.Set(true);
        }

        link.Settle();
        const ObjectHandle mine = link.Here(0);
        REQUIRE(link.client.IsLive(mine));
        if (order == Order::HolderFirst || order == Order::TargetAway) {
            // 새것을 한 번도 받지 않았으면 그 ID의 Actor는 옛것뿐이다. 받았으면 옛것이 아니다.
            const ObjectHandle known = order == Order::HolderFirst ? old : ObjectHandle{};
            CHECK(InstanceLink::Filled(client, mine, known) == (known.IsNull() ? 0 : All));
            CHECK(InstanceLink::DoorOf(client, mine).IsNull());
            target.Open(true);
        }

        const ObjectHandle fresh = link.Here(1);
        REQUIRE((link.client.IsLive(fresh) && fresh != old && client.HasActor(old)));
        CHECK(client.GetEntityId(fresh) != client.GetEntityId(old));
        for (const ObjectHandle actor : {mine, witness}) {
            CHECK(InstanceLink::Filled(client, actor, fresh) == All);
            CHECK(InstanceLink::DoorOf(client, actor) == fresh);
        }

        // 옛것이 없어진 뒤 다시 받으면 원래의 ID로 온다.
        REQUIRE((client.DestroyActor(old) && client.Settle()));
        CHECK(InstanceLink::Filled(client, mine, fresh) == All);
        target.Open(false);
        CHECK(InstanceLink::Filled(client, mine, {}) == 0);
        target.Open(true);
        const ObjectHandle again = link.Here(1);
        REQUIRE(link.client.IsLive(again));
        for (const ObjectHandle actor : {mine, witness}) {
            CHECK(InstanceLink::Filled(client, actor, again) == All);
            CHECK(InstanceLink::DoorOf(client, actor) == again);
        }

        CHECK((client.EntityStandInCount() == 0 && IsQuiet(logs)));
        CHECK(link.error == ErrorCode::None);
    }
}

// 범위를 드나들고, 놓았다 다시 받고, 남은 것을 이쪽에서 없애기를 아무 차례로 해도, 받은 것은 받은
// 것을 가리킨다.
TEST(NetPrefabInstanceLink_LeftActorsInAnyOrder) {
    for (uint64 seed = 1; seed <= 6; ++seed) {
        GameLogCounter logs(NetAllocator());
        InstanceLink link;
        link.Build(Trucks);
        for (usize index = 0; index < 3; ++index) {
            link.Aim(index, (index + 1) % 3);
        }

        link.Republish();
        link.Launch();
        World& client = link.Client();
        Curtain curtains[] = {{link, 0}, {link, 1}, {link, 2}};
        Array<ObjectHandle> left(NetAllocator());
        uint64 random = seed * 0x9E3779B97F4A7C15ull;
        uint32 replaced = 0;
        for (uint32 step = 0; step < 120; ++step) {
            random ^= random << 13;
            random ^= random >> 7;
            random ^= random << 17;
            const usize index = (random >> 8) % 3;
            const uint32 act = (random >> 16) % 8;
            if (act < 5) {
                curtains[index].Set((random >> 24 & 3) != 0);
            } else if (act < 7) {
                // 범위를 나가는 것이 아직 닿지 않았으면 놓이지 않고 없어진다.
                link.Settle();
                const ObjectHandle mine = link.Here(index);
                if (link.client.IsLive(mine)) {
                    REQUIRE(link.server.Stop(link.There(index), true));
                    link.Settle();
                    REQUIRE((IsLeft(link.client, mine) && left.TryPushBack(mine)));
                    REQUIRE(link.server.SetReplicated(link.There(index), true));
                }
            } else if (!left.IsEmpty()) {
                const usize gone = (random >> 24) % left.Size();
                REQUIRE(client.DestroyActor(left[gone]));
                REQUIRE(left.TryRemoveAt(gone, 1));
            }

            // 몇 가지를 한꺼번에 보내기도 한다.
            if ((random >> 32 & 3) == 0) {
                continue;
            }

            link.Settle();
            for (usize holder = 0; holder < 3; ++holder) {
                const ObjectHandle mine = link.Here(holder);
                const ObjectHandle target = link.Here((holder + 1) % 3);
                if (!link.client.IsLive(mine)) {
                    continue;
                }

                const bool here = link.client.IsLive(target);
                if (here) {
                    CHECK(InstanceLink::Filled(client, mine, target) == LinksPerHolder - 1);
                    CHECK(InstanceLink::DoorOf(client, mine) == target);
                    replaced += left.IsEmpty() ? 0 : 1;
                } else {
                    CHECK(InstanceLink::DoorOf(client, mine).IsNull());
                }
            }
        }

        CHECK(replaced > 10);
        for (const ObjectHandle actor : left) {
            REQUIRE(client.DestroyActor(actor));
        }

        for (usize index = 0; index < 3; ++index) {
            REQUIRE(link.Server().DestroyActor(link.There(index)));
        }

        link.Settle();
        CHECK((client.EntityLinkCount() == 0 && client.EntityStandInCount() == 0));
        CHECK((CountPlaced(client) == 0 && IsQuiet(logs) && link.error == ErrorCode::None));
    }
}

// 대상이 이미 있으면 OnAwake가 채운 참조를 본다. 복제하는 자리에서는 저장된 대상이 아니라 서버의
// 값을 본다. 누가 먼저 와도 같다.
TEST(NetPrefabInstanceLink_AwakeSeesItsTargets) {
    for (uint32 round = 0; round < 4; ++round) {
        const bool targetFirst = (round & 1u) != 0;
        const bool cleared = (round & 2u) != 0;
        InstanceLink link;
        link.Build(Trucks);
        link.Aim(0, 1);
        link.Aim(1, 0);
        link.Aim(2, 1);
        link.Republish();
        link.Launch();
        const usize later = targetFirst ? 0 : 1;
        Curtain curtain(link, later);
        link.PointDoor(later, cleared ? ObjectHandle{} : link.There(2));
        link.Settle();
        REQUIRE((link.Here(later).IsNull() && link.client.IsLive(link.Here(2))));
        Awakened seen(link);
        seen.target = link.Here(1 - later);
        curtain.Open(true);
        REQUIRE(seen.count == 1);
        CHECK(seen.actors[0] == link.Here(later));
        CHECK(seen.filled[0] == LinksPerHolder - 1);
        CHECK(seen.doors[0] == (cleared ? ObjectHandle{} : link.Here(2)));
        CHECK((link.AgreesHere() && link.error == ErrorCode::None));
    }
}

} // namespace rocks::net::test::net_prefab_instance_link_end_tests_file
