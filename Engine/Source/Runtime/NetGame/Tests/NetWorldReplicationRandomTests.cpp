#include "NetWorldReplicationTestSupport.h"

#include <Core/Containers/Array.h>
#include <Core/Math/RandomStream.h>
#include <Core/Move.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <WorldTestFixtures/ReplicatedActorFixture.generated.h>

// 부분을 아무 순서로 더하고 빼며 할당을 실패시켜도, 한 번 온전히 보내고 나면 살아 있는 것과 등록한
// 것이 같아야 한다(Docs/Design/GameNetworking 6.23절).
namespace rocks::net::test::net_world_replication_random_tests_file {

using world_fixture::ReplicatedComponent;
using world_fixture::ReplicatedPairActor;

namespace {

struct ComponentModel {
    ObjectHandle object;
    // 더하기를 끝냈다.
    bool finished = false;
    // 파괴를 요청했다. 정리되는 frame까지는 있던 등록이 남는다.
    bool ending = false;
};

struct ItemModel {
    RootRef<Object> object;
    // 지금 게임이 더해 두었다.
    bool added = false;
};

struct ActorModel {
    ObjectHandle actor;
    bool replicated = false;
    Array<ComponentModel> components;
    Array<ItemModel> items;

    explicit ActorModel(Allocator& allocator) noexcept : components(allocator), items(allocator) {
    }
};

// 등록한 부분 가운데 이 객체의 수다. 둘이면 겹쳐 등록했다.
usize Registered(ServerWorld& server, ObjectHandle actor, ObjectHandle object) noexcept {
    usize count = 0;
    for (const NetObjectPart& part : server.Server().Parts(server.Find(actor))) {
        count += part.object == object;
    }

    return count;
}

void Compare(ServerWorld& server, const ActorModel& model) noexcept {
    CHECK(server.Has(model.actor) == model.replicated);
    if (!server.Has(model.actor)) {
        for (const ComponentModel& component : model.components) {
            CHECK(!server.Has(component.object));
        }

        return;
    }

    usize expected = 2; // 루트와 NetTransform
    for (const ComponentModel& component : model.components) {
        const usize count = Registered(server, model.actor, component.object);
        CHECK(component.ending ? count <= 1 : count == (component.finished ? 1u : 0u));
        expected += count;
    }

    for (const ItemModel& item : model.items) {
        CHECK(Registered(server, model.actor, item.object.Handle()) == (item.added ? 1u : 0u));
        expected += item.added;
    }

    usize live = 0;
    for (const NetObjectPart& part : server.Server().Parts(server.Find(model.actor))) {
        live += !part.object.IsNull();
    }

    CHECK(live == expected);
}

// frame이 정리한 component를 모델에서 뺀다.
void ForgetEnded(ServerWorld& server, Array<ActorModel>& models) noexcept {
    for (ActorModel& model : models) {
        for (usize index = model.components.Size(); index > 0; --index) {
            if (model.components[index - 1].ending) {
                CHECK(!server.Has(model.components[index - 1].object));
                REQUIRE(model.components.TryRemoveAt(index - 1));
            }
        }
    }
}

void ChangeOne(ServerWorld& server, RandomStream& random, ActorModel& model) noexcept {
    World& world = *server.world;
    switch (random.NextUInt32Below(7)) {
    case 0:
        model.replicated = !model.replicated;
        REQUIRE(server.SetReplicated(model.actor, model.replicated));
        break;
    case 1:
    case 2: {
        if (model.components.Size() > 6) {
            break;
        }

        const bool finished = random.NextUInt32Below(2) == 0;
        auto added = finished ? world.AddComponent<ReplicatedComponent>(model.actor)
                              : world.AddComponentDeferred<ReplicatedComponent>(model.actor);
        REQUIRE(added);
        REQUIRE(model.components.TryPushBack({added.Value(), finished}));
        break;
    }
    case 3: {
        if (model.components.IsEmpty()) {
            break;
        }

        const usize at = random.NextUInt32Below(static_cast<uint32>(model.components.Size()));
        ComponentModel& component = model.components[at];
        if (!component.finished && !component.ending && random.NextUInt32Below(2) == 0) {
            REQUIRE(world.FinishAddingComponent(component.object));
            component.finished = true;
            break;
        }

        if (!component.ending) {
            REQUIRE(world.DestroyComponent(component.object));
            component.ending = true;
        }

        break;
    }
    case 4: {
        if (model.items.Size() > 4) {
            break;
        }

        ItemModel item;
        item.object = server.Item(model.actor);
        item.added = true;
        REQUIRE(server.AddItem(model.actor, item.object.Handle()));
        REQUIRE(model.items.TryPushBack(Move(item)));
        break;
    }
    default: {
        if (model.items.IsEmpty()) {
            break;
        }

        ItemModel& item =
            model.items[random.NextUInt32Below(static_cast<uint32>(model.items.Size()))];
        REQUIRE(item.added ? server.RemoveItem(model.actor, item.object.Handle())
                           : server.AddItem(model.actor, item.object.Handle()));
        item.added = !item.added;
        break;
    }
    }
}

} // namespace

TEST(NetWorldReplication_RandomPartsMatchTheWorld) {
    constexpr uint32 Rounds = 6;
    constexpr uint32 Steps = 200;
    for (uint32 round = 0; round < Rounds; ++round) {
        RandomStream random(0x50415254 + round);
        ServerWorld server;
        Array<ActorModel> models(server.allocator);
        for (uint32 index = 0; index < 4; ++index) {
            ActorModel model(server.allocator);
            // 절반은 처음부터 두 부분을 갖는 클래스다.
            const bool pair = index % 2 == 0;
            model.actor = server.Spawn(
                pair ? ObjectTypeIdOf<ReplicatedPairActor>() : ObjectTypeIdOf<Actor>(), false);
            if (pair) {
                auto parts = server.world->With<ReplicatedPairActor>(
                    model.actor, [&](ReplicatedPairActor& value) noexcept {
                        return model.components.TryPushBack({value.first.Handle(), true}) &&
                               model.components.TryPushBack({value.second.Handle(), true});
                    });
                REQUIRE(parts && parts.Value());
            }

            REQUIRE(models.TryPushBack(Move(model)));
        }

        server.Frame();
        for (uint32 step = 0; step < Steps; ++step) {
            if (random.NextUInt32Below(3) == 0) {
                const uint64 at = 1 + random.NextUInt32Below(5);
                if (random.NextUInt32Below(2) == 0) {
                    server.failing.FailOnAttempt(at);
                } else {
                    server.failing.FailFromAttempt(at);
                }
            }

            for (uint32 change = 1 + random.NextUInt32Below(5); change > 0; --change) {
                ChangeOne(server, random, models[random.NextUInt32Below(4)]);
            }

            if (random.NextUInt32Below(3) == 0) {
                server.Frame();
                ForgetEnded(server, models);
            }

            if (random.NextUInt32Below(4) == 0) {
                server.Send();
            }

            server.failing.DisableFailure();
            server.Send();
            for (const ActorModel& model : models) {
                Compare(server, model);
            }
        }

        // World보다 먼저 놓는다.
        models.Clear();
    }
}

} // namespace rocks::net::test::net_world_replication_random_tests_file
