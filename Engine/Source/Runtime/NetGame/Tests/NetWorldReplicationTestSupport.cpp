#include "NetWorldReplicationTestSupport.h"
#include "NetGameTestSupport.h"

#include <Core/Move.h>
#include <ModuleLoader/ModuleLoader.h>
#include <NetGame/NetGame.module.generated.h>
#include <NetReplication/NetReplicationStats.h>
#include <NetReplication/NetRpcOutbox.h>
#include <NetTransport/NetPacketWriter.h>
#include <NetTransport/NetSendLedger.h>
#include <Object/PropertyPath.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/ActorReplication.generated.h>
#include <WorldTestFixtures/ReplicatedActorFixture.generated.h>
#include <WorldTestFixtures/WorldTestFixtures.module.generated.h>

namespace rocks::net::test {

namespace {

constexpr double WorldStep = 1.0 / 60.0;

LogSystemConfig ImmediateLogs() noexcept {
    LogSystemConfig config;
    config.mode = LogMode::Sync;
    return config;
}

// 길면 자른다.
void Keep(StringView message, char (&text)[320]) noexcept {
    const usize size =
        message.ByteCount() < sizeof(text) - 1 ? message.ByteCount() : sizeof(text) - 1;
    for (usize index = 0; index < size; ++index) {
        text[index] = message.Data()[index];
    }

    text[size] = '\0';
}

} // namespace

GameLogCounter::GameLogCounter(Allocator& allocator) noexcept : logs_(allocator, ImmediateLogs()) {
    REQUIRE(logs_.AddSink(*this));
    REQUIRE(logs_.Start());
}

Result<void> GameLogCounter::Write(const LogEvent& event) noexcept {
    const bool ours = event.category == StringView("NetGame");
    const bool isProblem = event.level == LogLevel::Warning || event.level == LogLevel::Error;
    if (ours && isProblem && !expectedText.IsEmpty() &&
        event.message.Contains(expectedText, StringComparison::CaseSensitive)) {
        ++expected;
        Keep(event.message, lastExpected);
        return Result<void>::Success();
    }

    const auto has = [&event](StringView text) noexcept {
        return event.message.Contains(text, StringComparison::CaseSensitive);
    };
    if (ours && event.level == LogLevel::Warning &&
        (has("Pawn replicates by distance but has no place") || has("looks at nothing"))) {
        ++placeless;
        return Result<void>::Success();
    }

    if (transcript != nullptr &&
        (event.category == StringView("Gameplay") || event.category == StringView("NetAudit"))) {
        CHECK((transcript->TryAppend(event.category) && transcript->TryAppend(": ") &&
               transcript->TryAppend(event.message) && transcript->TryAppend("\n")));
    }

    notes += ours && event.level == LogLevel::Info && !noteText.IsEmpty() &&
             event.message.Contains(noteText, StringComparison::CaseSensitive);
    warnings += ours && event.level == LogLevel::Warning;
    errors += ours && event.level == LogLevel::Error;
    const bool below = event.category == StringView("NetRepl");
    if (infos != nullptr && (ours || below) && event.level == LogLevel::Info) {
        CHECK((infos->TryAppend(event.message) && infos->TryAppend("\n")));
    }

    replicationErrors += below && event.level == LogLevel::Error;
    replicationWarnings += below && event.level == LogLevel::Warning;
    replicationNotes += below && event.level == LogLevel::Info;
    if ((ours || below) && (event.level == LogLevel::Warning || event.level == LogLevel::Error)) {
        Keep(event.message, last);
    }

    return Result<void>::Success();
}

WorldTypeSet::WorldTypeSet(TypeRegistry& types, ModuleRegistration& modules, Allocator& allocator,
                           WorldTypes set) noexcept
    : types_(types), modules_(modules), registrations_(types, allocator) {
    if (set == WorldTypes::Fixtures) {
        REQUIRE(RegisterWorldTypes(modules));
        REQUIRE(generated::NetGame::RegisterModuleTypes(modules));
        REQUIRE(generated::WorldTestFixtures::RegisterModuleTypes(modules));
        return;
    }

    // Engine::Initialize와 같은 차례다.
    ModuleLoader& loader = rocks::test::ProcessModules();
    REQUIRE(loader.AttachTypeRegistrar(registrations_).IsOk());
    attached_ = true;
    REQUIRE(loader.StartEngineGroup().IsOk());
    REQUIRE(net_game::RegisterTestModules(modules));
    REQUIRE(net_game::RegisterTestTypes(types));
}

void WorldTypeSet::Hold(Result<TypeRegistrationToken> token) noexcept {
    REQUIRE((token && lateCount_ < MaxLate));
    late_[lateCount_++] = token.Value();
}

WorldTypeSet::~WorldTypeSet() {
    while (lateCount_ != 0) {
        CHECK(types_.Unregister(*late_[--lateCount_]));
    }

    CHECK(modules_.Unregister());
    if (attached_) {
        ModuleLoader& loader = rocks::test::ProcessModules();
        loader.DetachTypeRegistrar(registrations_);
        loader.ShutdownEngineGroup();
    }
}

ServerWorld::ServerWorld(const NetServerReplicationDesc& options, bool open,
                         Span<const WorldSubsystemType> subsystems, WorldTypes set,
                         WorldSaveSource* save) noexcept
    : types(allocator), modules(types, allocator), typeSet(types, modules, allocator, set),
      desc(options) {
    REQUIRE(TryRegisterNetReplicationStats());
    REQUIRE(names.Initialize());
    WorldDesc worldDesc;
    worldDesc.name = "Server";
    worldDesc.context = {0x4e57523100000000ull, 1};
    worldDesc.timeStep = {WorldStep, 0.25, 8};
    worldDesc.objects.names = &names;
    worldDesc.subsystems = subsystems;
    auto made = UniquePtr<World>::TryMake(allocator, objects, types, worldDesc);
    REQUIRE(made);
    world = Move(made.Value());
    REQUIRE(world->Initialize());
    REQUIRE(world->SetSaveSource(save));
    REQUIRE(world->BeginPlay());
    if (open) {
        REQUIRE(Open());
    }
}

ServerWorld::~ServerWorld() {
    failing.DisableFailure();
    objects.DisableFailure();
    replication.Reset();
    if (world) {
        CHECK(world->Shutdown());
    }

    world.Reset();
    CHECK(names.Shutdown());
}

Result<void> ServerWorld::Open() noexcept {
    auto made = UniquePtr<NetWorldReplication>::TryMake(NetAllocator(), *world, &stats);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    if (auto opened = made.Value()->TryOpen(desc); !opened) {
        return opened;
    }

    replication = Move(made.Value());
    return Result<void>::Success();
}

void ServerWorld::Frame() noexcept {
    CHECK(world->Tick(WorldStep));
}

void ServerWorld::Send() noexcept {
    replication->Prepare();
    ++tick;
    replication->Capture(tick, {.nowMs = uint64{tick} * 100, .tickMs = 100.0});
    Server().Rpcs().BeginPass(0); // 부른 때도 0이라 쥔 것이 낡지 않는다
}

void ServerWorld::Deliver(uint32 connection) noexcept {
    Send();
    uint8 body[NetMaxBodyBytes]{};
    NetPacketWriter packet(Span<uint8>(body), 64);
    CHECK(!replication->WriteState(connection, packet));
    NetPacketFate fate;
    fate.number = ++packet_;
    fate.delivered = true;
    fate.eliciting = true;
    fate.items = packet.Items();
    Server().OnPacketFate(connection, fate);
}

ObjectHandle ServerWorld::Spawn(TypeId type, bool replicated, ObjectHandle owner) noexcept {
    const ObjectHandle actor = SpawnDeferred(type, replicated, owner);
    CHECK(world->FinishSpawning(actor));
    return actor;
}

ObjectHandle ServerWorld::SpawnDeferred(TypeId type, bool replicated, ObjectHandle owner) noexcept {
    SpawnParams params;
    params.owner = owner;
    auto actor = world->SpawnActorDeferred(type, params);
    CHECK(actor);
    if (!actor) {
        return {};
    }

    if (replicated) {
        CHECK(SetFilter(actor.Value(), NetFilterKind::Always));
        CHECK(SetReplicated(actor.Value(), true));
    }

    return actor.Value();
}

Result<void> ServerWorld::SetReplicated(ObjectHandle actor, bool replicated) noexcept {
    return world->With<Actor>(
        actor, [replicated](Actor& value) noexcept { return value.SetReplicated(replicated); });
}

Result<void> ServerWorld::Stop(ObjectHandle actor, bool keepOnClients) noexcept {
    return world->With<Actor>(actor, [keepOnClients](Actor& value) noexcept {
        return value.StopReplication(keepOnClients);
    });
}

Result<void> ServerWorld::SetOwner(ObjectHandle actor, ObjectHandle owner) noexcept {
    return world->With<Actor>(actor,
                              [owner](Actor& value) noexcept { return value.SetOwner(owner); });
}

Result<void> ServerWorld::WriteOwner(ObjectHandle actor, ObjectHandle owner) noexcept {
    auto type = types.Acquire(ObjectTypeIdOf<Actor>());
    PropertyPathBuffer path;
    CHECK(type && ParsePropertyPath(type.Value(), StringView("owner"), path));
    FieldValue value(allocator);
    value.kind = ValueKind::WeakObjectReference;
    value.reference = owner;
    return PathWrite(world->Objects(), world->Access(), actor, path.View(), value);
}

ObjectHandle ServerWorld::OwnerOf(ObjectHandle actor) noexcept {
    auto owner = world->With<Actor>(actor, [](Actor& value) noexcept { return value.Owner(); });
    return owner ? owner.Value() : ObjectHandle{};
}

Result<void> ServerWorld::Configure(ObjectHandle actor, NetFilterKind filter, bool keep) noexcept {
    auto type = types.Acquire(ObjectTypeIdOf<Actor>());
    PropertyPathBuffer path;
    // 남길지를 먼저 정한다. filter를 먼저 쓰면 그 자리에서 범위를 나가 없어진다.
    CHECK(type &&
          ParsePropertyPath(type.Value(), StringView("replication.keepWhenOutOfScope"), path));
    FieldValue kept(allocator);
    kept.kind = ValueKind::Bool;
    kept.boolean = keep;
    if (auto written = PathWrite(world->Objects(), world->Access(), actor, path.View(), kept);
        !written) {
        return written;
    }

    return SetFilter(actor, filter);
}

Result<void> ServerWorld::SetFilter(ObjectHandle actor, NetFilterKind filter) noexcept {
    auto type = types.Acquire(ObjectTypeIdOf<Actor>());
    PropertyPathBuffer path;
    CHECK(type && ParsePropertyPath(type.Value(), StringView("replication.filter"), path));
    FieldValue kind(allocator);
    kind.kind = ValueKind::Enum;
    kind.type = TypeIdOf<NetFilterKind>();
    kind.signedInteger = static_cast<int64>(filter);
    return PathWrite(world->Objects(), world->Access(), actor, path.View(), kind);
}

RootRef<Object> ServerWorld::Item(ObjectHandle actor) noexcept {
    // 한 Actor 안에서 이름이 달라야 한다.
    char name[] = "Item0000";
    uint32 number = itemCount_++;
    for (usize index = sizeof(name) - 2; index >= 4; --index, number /= 10) {
        name[index] = static_cast<char>('0' + number % 10);
    }

    auto made = world->Objects().NewObject<Object>(
        world->Access(), ObjectTypeIdOf<world_fixture::ReplicatedItem>(), actor, name);
    CHECK(made);
    return made ? Move(made.Value()) : RootRef<Object>();
}

Result<void> ServerWorld::AddItem(ObjectHandle actor, ObjectHandle item) noexcept {
    return world->With<Actor>(
        actor, [item](Actor& value) noexcept { return value.AddReplicatedSubobject(item); });
}

Result<void> ServerWorld::RemoveItem(ObjectHandle actor, ObjectHandle item) noexcept {
    return world->With<Actor>(
        actor, [item](Actor& value) noexcept { return value.RemoveReplicatedSubobject(item); });
}

uint32 ServerWorld::Connect() noexcept {
    auto connection = replication->AddConnection(1);
    CHECK(connection);
    return connection ? connection.Value() : 0;
}

} // namespace rocks::net::test
