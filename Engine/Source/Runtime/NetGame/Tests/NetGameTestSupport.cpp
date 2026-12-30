#include "NetGameTestSupport.h"

#include "../Private/NetSchemaDigest.h"

#include <NetReplication/NetServerReplication.h>
#include <WorldTestFixtures/ReplicatedActorFixture.generated.h>
#include <WorldTestFixtures/WorldTestFixtures.module.generated.h>

namespace rocks::net::test::net_game {

Result<void> RegisterTestModules(ModuleRegistration& modules) noexcept {
    return generated::WorldTestFixtures::RegisterModuleTypes(modules);
}

NetSessionHash SchemaHashOf(Engine& engine) noexcept {
    NetSchemaDigest digest;
    CHECK(digest.TryBuild(engine.Objects()));
    return digest.Hash();
}

ObjectHandle SpawnReplicated(Table& table, ObjectHandle owner) noexcept {
    return SpawnReplicated<world_fixture::ReplicatedActor>(table, owner);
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
