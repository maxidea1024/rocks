#include "NetGameTestSupport.h"

#include <NetReplication/NetServerReplication.h>
#include <WorldTestFixtures/ReplicatedActorFixture.generated.h>
#include <WorldTestFixtures/WorldTestFixtures.module.generated.h>

namespace rocks::net::test::net_game {

Result<void> RegisterTestModules(ModuleRegistration& modules) noexcept {
    return generated::WorldTestFixtures::RegisterModuleTypes(modules);
}

ObjectHandle SpawnReplicated(Table& table, ObjectHandle owner) noexcept {
    SpawnParams params;
    params.owner = owner;
    auto made = table.Current()->SpawnActor<world_fixture::ReplicatedActor>(params);
    CHECK(made);
    CHECK(made && table.Current()->With<Actor>(made.Value(), [](Actor& value) noexcept {
        return value.SetReplicated(true);
    }));
    return made ? made.Value() : ObjectHandle{};
}

uint32 LinkAt(Table& table, uint32 index) noexcept {
    uint32 link = 0;
    table.WithNetPlayer(index, [&](NetPlayer& player) noexcept {
        link = table.Host().ReplicationLinkOf(player.ConnectionId());
    });
    return link;
}

ObjectHandle ControllerAt(Table& table, uint32 index) noexcept {
    ObjectHandle controller;
    table.WithNetPlayer(
        index, [&](NetPlayer& player) noexcept { controller = player.PlayerControllerHandle(); });
    return controller;
}

bool RunUntilSettled(Table& table, uint32 link) noexcept {
    table.Step();
    return link != 0 && table.RunUntil([&]() noexcept {
        return table.Host().ServerReplication()->IsSettled(link);
    });
}

} // namespace rocks::net::test::net_game
