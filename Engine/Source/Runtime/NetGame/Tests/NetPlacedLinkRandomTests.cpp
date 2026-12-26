#include "NetPlacedLinkTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Diagnostics/Log.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <WorldTestFixtures/PlacedActorFixture.generated.h>
#include <WorldTestFixtures/PlacedSwitchFixture.generated.h>

// 레벨을 올리고 내리고, 대상을 없애고 다시 만들고, 복제를 켜고 끄는 일을 섞어 돌린다. 잠잠해질
// 때마다 모든 참조가 서버와 같은 것을 가리켜야 한다(Docs/Design/GameNetworking 6.58절).
namespace rocks::net::test::net_placed_link_random_tests_file {

using world_fixture::PlacedActor;
using world_fixture::PlacedSwitch;

namespace {

class Simulation {
public:
    explicit Simulation(uint64 seed) noexcept : random_(seed), loss_(seed + 1) {
        link_.loss = &loss_;
        CHECK(!link_.OpenNear(Side::Server).IsNull());
        CHECK(!link_.OpenNear(Side::Client).IsNull());
        spawned_ = link_.server.Spawn(ObjectTypeIdOf<PlacedActor>(), true);
    }

    // 어긋나면 거기서 멈추고 거짓이다.
    bool Run(uint32 rounds) noexcept {
        for (uint32 round = 0; round < rounds; ++round) {
            const uint32 changes = 1 + random_.NextUInt32Below(4);
            for (uint32 change = 0; change < changes; ++change) {
                ChangeOne();
                if (random_.NextUInt32Below(3) == 0) {
                    link_.lossPercent = random_.NextUInt32Below(3) * 40;
                    link_.sendsMessages = random_.NextUInt32Below(3) != 0;
                    CHECK(link_.Step());
                }
            }

            if (random_.NextUInt32Below(3) == 0) {
                link_.sendsMessages = true;
                link_.lossPercent = 0;
                link_.Sync(5);
                const bool same =
                    link_.Agrees() && link_.logs.errors == 0 && link_.logs.replicationErrors == 0;
                CHECK(same);
                if (!same) {
                    Log::Error(LogCategory{"NetTest"}, "The references differ after round {Round}",
                               round);
                    return false;
                }

                resolved += link_.Target().IsNull() ? 0u : 1u;
                empty += link_.Target().IsNull() ? 1u : 0u;
            }
        }

        return true;
    }

    uint32 resolved = 0;
    uint32 empty = 0;

private:
    bool IsOpen(Side side) noexcept {
        return !Level(side).IsNull();
    }

    ObjectHandle& Level(Side side) noexcept {
        return levels_[side == Side::Server ? 0 : 1];
    }

    ObjectHandle AnyTarget() noexcept {
        World& world = link_.Server();
        const uint32 member = random_.NextUInt32Below(LevelMemberCount);
        ObjectHandle actor = link_.Member(Side::Server, member);
        switch (random_.NextUInt32Below(6)) {
        case 0:
            actor = spawned_;
            break;
        case 1:
            actor = world.FindActorByEntityId(link_.near.entities[member]);
            break;
        case 2:
            actor = link_.Door(Side::Server);
            break;
        default:
            break;
        }

        const uint32 part = random_.NextUInt32Below(4);
        return part == 0   ? BaseOf(world, actor)
               : part == 1 ? ArmOf(world, actor)
               : part == 2 ? MountOf(world, actor)
                           : actor;
    }

    void Write() noexcept {
        PlacedSwitch& there = link_.Get(Side::Server);
        const WeakObjectRef<Object> target(AnyTarget());
        const uint32 field = random_.NextUInt32Below(4);
        if (field == 0) {
            there.wire.target = target;
        } else if (field == 1) {
            there.doors[random_.NextUInt32Below(SwitchLink::DoorCount)] = target;
        } else {
            there.door = target;
        }

        MarkField(link_.Server(), link_.Switch(Side::Server),
                  field == 0   ? "wire"
                  : field == 1 ? "doors"
                               : "door");
    }

    void ChangeOne() noexcept {
        const Side side = random_.NextUInt32Below(2) == 0 ? Side::Server : Side::Client;
        World& world = link_.In(side);
        switch (random_.NextUInt32Below(12)) {
        case 0:
        case 1:
            if (IsOpen(side)) {
                REQUIRE(world.DestroyLevel(Level(side)));
                Level(side) = {};
                break;
            }

            [[fallthrough]];
        case 2:
        case 3:
            if (!IsOpen(side)) {
                Level(side) = link_.OpenFar(side);
            }

            break;
        case 4: {
            const ObjectHandle door = link_.Door(side);
            if (!door.IsNull() && !link_.server.Has(link_.Door(Side::Server))) {
                REQUIRE(world.DestroyActor(door));
            }

            break;
        }
        case 5: {
            const ObjectHandle arm = ArmOf(world, link_.Door(side));
            if (!arm.IsNull() && !world.IsPendingDestroy(arm)) {
                REQUIRE(world.DestroyComponent(arm));
            }

            break;
        }
        case 6:
            if (const ObjectHandle door = link_.Door(Side::Server); !door.IsNull()) {
                REQUIRE(link_.server.SetReplicated(door, !link_.server.Has(door)));
            }

            break;
        case 7: {
            const ObjectHandle door = link_.Door(side);
            const ObjectHandle arm = ArmOf(world, door);
            // 없앤 component는 다시 만드는 시험 도구가 다루지 못한다.
            if (!door.IsNull() && !arm.IsNull() && !world.IsPendingDestroy(arm) &&
                !link_.server.Has(link_.Door(Side::Server))) {
                Allocator& memory =
                    side == Side::Server ? link_.server.allocator : link_.client.allocator;
                CHECK(!Regenerate(world, memory, door).IsNull());
            }

            break;
        }
        default:
            Write();
            break;
        }
    }

    SwitchLink link_;
    RandomStream random_;
    RandomStream loss_;
    ObjectHandle levels_[2];
    ObjectHandle spawned_;
};

} // namespace

TEST(NetPlacedLink_RandomChangesConverge) {
    uint32 resolved = 0;
    uint32 empty = 0;
    for (uint64 seed = 1; seed <= 24; ++seed) {
        Simulation simulation(seed);
        const bool same = simulation.Run(80);
        resolved += simulation.resolved;
        empty += simulation.empty;
        if (!same) {
            Log::Error(LogCategory{"NetTest"}, "seed {Seed}", seed);
            break;
        }
    }

    // 찾은 때도 찾지 못한 때도 넉넉히 보았다.
    CHECK((resolved > 100 && empty > 100));
}

} // namespace rocks::net::test::net_placed_link_random_tests_file
