#include "NetWorldLevelTestSupport.h"

#include <Core/Move.h>
#include <ObjectSerialization/ObjectGraph.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Level.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/Tests/WorldPlacedNetActorTestSupport.h>
#include <World/WorldCreationPermit.h>
#include <WorldTestFixtures/PlacedActorFixture.generated.h>
#include <WorldTestFixtures/ReplicatedActorFixture.generated.h>
#include <stdio.h>

namespace rocks::net::test {

using world_fixture::FlaggedArmActor;
using world_fixture::PlacedActor;
using world_fixture::ReplicatedActor;
using world_placed_net_actor_test::RosterRemap;

namespace {

constexpr AssetId SavedMap{Guid{0x4e574c564c000000ull, 1}};

} // namespace

SavedLevel::SavedLevel(Allocator& memory, TypeRegistry& types, Edit edit, Edit clientEdit,
                       uint64 context, WorldKind kind, TypeId settings) noexcept
    : allocator(memory), bytes(memory), clientBytes(memory) {
    WorldDesc desc;
    desc.name = "Author";
    desc.context = {0x4e574c5600000000ull, context};
    desc.timeStep = {1.0 / 60.0, 0.25, 8};
    desc.kind = kind;
    desc.worldSettingsType = settings;
    World author(allocator, types, desc);
    REQUIRE(author.Initialize());
    auto level = author.CreateLevel("Placed");
    REQUIRE(level);
    SpawnParams params;
    params.level = level.Value();
    const TypeId kinds[LevelMemberCount] = {
        ObjectTypeIdOf<PlacedActor>(), ObjectTypeIdOf<FlaggedArmActor>(),
        ObjectTypeIdOf<ReplicatedActor>(), ObjectTypeIdOf<PlacedActor>(),
        ObjectTypeIdOf<ReplicatedActor>()};
    for (uint32 member = 0; member < LevelMemberCount; ++member) {
        auto actor = author.SpawnActorDeferred(kinds[member], params);
        REQUIRE((actor && author.FinishSpawning(actor.Value())));
        entities[member] = author.GetEntityId(actor.Value());
        const bool replicated = member != LevelDormant && member != LevelIdle;
        REQUIRE(author.With<Actor>(actor.Value(), [&](Actor& value) noexcept -> Result<void> {
            if (auto set = value.SetReplicateTransform(member != LevelFlagged); !set) {
                return set;
            }

            return replicated ? value.SetReplicated(true) : Result<void>::Success();
        }));
        if (!RootOf(author, actor.Value()).IsNull()) {
            MoveActor(author, actor.Value(), Vec3d(1000.0 * member, 0.0, 0.0));
        }

        if (member == LevelFlagged) {
            REQUIRE(author.With<SceneComponent>(
                ArmOf(author, actor.Value()),
                [](SceneComponent& arm) noexcept { return arm.SetReplicateTransform(true); }));
        }
    }

    const auto save = [&](Edit change, Array<uint8>& out) noexcept {
        if (change != nullptr) {
            change(author, *this, level.Value());
        }

        auto graph = SaveObjectGraph(allocator, author.Objects(), author.Access(), level.Value());
        REQUIRE(graph);
        out = Move(graph.Value());
    };
    save(edit, bytes);
    save(clientEdit, clientBytes);
    REQUIRE(author.Shutdown());
}

ObjectHandle SavedLevel::Adopt(World& world, TypeRegistry& types,
                               const LevelOpening& opening) noexcept {
    auto permit = world.BeginExternalCreation();
    CHECK(permit);
    if (!permit) {
        return {};
    }

    ObjectGraphLoadOptions load;
    load.worldOnlyCreationKey = permit.Value().CreationKey();
    const Array<uint8>& content =
        world.HasAuthority() || opening.serverContent ? bytes : clientBytes;
    auto root =
        LoadObjectGraph(allocator, world.Objects(), types, world.Access(), content.View(), load);
    CHECK(root);
    if (!root) {
        return {};
    }

    LevelAdoptOptions options;
    options.levelAsset = SavedMap;
    options.levelInstanceGuid = opening.instance;
    options.levelTransform = Transform(Quatd::Identity(), opening.offset, Vec3d::One());
    options.streamingCell = opening.cell;
    options.hasNetKey = opening.hasNetKey;
    auto adopted = world.AdoptLevel(Move(root.Value()), Move(options));
    CHECK(adopted);
    return adopted ? adopted.Value().level : ObjectHandle{};
}

ObjectHandle SavedLevel::Open(World& world, TypeRegistry& types,
                              const LevelOpening& opening) noexcept {
    const ObjectHandle level = Adopt(world, types, opening);
    CHECK(world.NotifyLevelAdoptionFinished(level));
    return level;
}

LevelLink::LevelLink(SavedLevel::Edit edit, SavedLevel::Edit clientEdit, WorldSaveSource* save,
                     const NetServerReplicationDesc& desc, WorldKind author) noexcept
    : PlacementLink(true, {}, save, desc),
      saved(server.allocator, server.types, edit, clientEdit, 1, author) {
}

bool LevelLink::IsJoined(uint32 member) noexcept {
    const ObjectHandle there = There(member);
    const ObjectHandle here = Here(member);
    const NetObjectId id = server.Find(there);
    const bool joined = !id.IsNull() && !here.IsNull() && client.Find(id) == here &&
                        client.receiver->Find(here) == id && Client().IsActorHeldByServer(here) &&
                        !client.HasAuthority(here);
    if (!joined) {
        printf("  member %u: server object %u, client actor %u, joined to %u\n", member, id.Index(),
               here.slot, client.Find(id).slot);
    }

    return joined;
}

bool LevelLink::Follows(uint32 member) noexcept {
    if (!IsJoined(member)) {
        return false;
    }

    const ObjectHandle there = There(member);
    const ObjectHandle here = Here(member);
    score_ += 1;
    if (member == LevelScored || member == LevelIdle) {
        SetScore(Server(), there, score_);
        Settle();
        return ScoreOf(Client(), here) == score_;
    }

    if (member == LevelFlagged) {
        MoveComponent(Server(), ArmOf(Server(), there), Vec3d(score_, 20.0, 0.0));
        Settle();
        return MatchesPart(ArmOf(Server(), there)) && MatchesPart(MountOf(Server(), there));
    }

    MoveActor(Server(), there, Vec3d(score_, 50.0, 0.0));
    Settle();
    return Matches(there) && MatchesPart(MountOf(Server(), there));
}

usize LevelLink::ActorCount(World& world) noexcept {
    usize count = 0;
    world.ForEachActor(
        [&](ObjectHandle actor) noexcept { count += world.IsPendingDestroy(actor) ? 0u : 1u; });
    return count;
}

ObjectHandle Regenerate(World& world, Allocator& allocator, ObjectHandle old) noexcept {
    ActorRegenerationRecord record(allocator);
    const ObjectHandle parts[] = {BaseOf(world, old), ArmOf(world, old), MountOf(world, old)};
    if (!world.CaptureActorRegeneration(old, record) ||
        !world.EndActorsForRegeneration(Span<const ObjectHandle>(&old, 1))) {
        return {};
    }

    auto fresh = world.SpawnActorForRegeneration(record.type, record);
    if (!fresh) {
        return {};
    }

    RosterRemap remap;
    remap.Add(old, fresh.Value());
    remap.Add(parts[0], BaseOf(world, fresh.Value()));
    remap.Add(parts[1], ArmOf(world, fresh.Value()));
    remap.Add(parts[2], MountOf(world, fresh.Value()));
    const bool made =
        world.RestoreActorRegeneration(fresh.Value(), record, &RosterRemap::Map, &remap) &&
        world.RemapRegeneratedHandles(&RosterRemap::Map, &remap) &&
        world.FinishSpawning(fresh.Value());
    world.ReleaseRegenerationSlot(old);
    return made ? fresh.Value() : ObjectHandle{};
}

bool IsQuiet(const GameLogCounter& logs) noexcept {
    const bool quiet = logs.warnings == 0 && logs.errors == 0 && logs.replicationErrors == 0 &&
                       logs.replicationWarnings == 0;
    if (!quiet) {
        printf("  %u warnings and %u errors, %u and %u below. The last: %s\n", logs.warnings,
               logs.errors, logs.replicationWarnings, logs.replicationErrors, logs.last);
    }

    return quiet;
}

} // namespace rocks::net::test
