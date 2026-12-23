#include "NetReplicationTestSupport.h"

#include <CoreTypeBindings/CoreTypeBindings.module.generated.h>

namespace rocks::net::test {

using namespace reflection_fixture;

ReplicationTypes::ReplicationTypes() noexcept : types(allocator), bindings(types, allocator) {
    REQUIRE(TryRegisterNetReplicationStats());
    REQUIRE(generated::CoreTypeBindings::RegisterModuleTypes(bindings));
    REQUIRE(GeneratedType<ReplicatedStance>::Register(types));
    REQUIRE(GeneratedType<ReplicatedHit>::Register(types));
    REQUIRE(GeneratedType<ReplicatedModel>::Register(types));
    REQUIRE(GeneratedType<ReplicatedWriter>::Register(types));
    auto child = GeneratedType<ReplicatedWriterChild>::Register(types);
    REQUIRE(child);
    childToken = child.Value();
    REQUIRE(GeneratedType<ReplicatedInventory>::Register(types));
    SharedPtr<const NetTypeSchema> found[4];
    const TypeId ids[] = {TypeIdOf<ReplicatedModel>(), TypeIdOf<ReplicatedWriter>(),
                          TypeIdOf<ReplicatedWriterChild>(), TypeIdOf<ReplicatedInventory>()};
    for (usize index = 0; index < 4; ++index) {
        auto lease = types.Acquire(ids[index]);
        REQUIRE(lease);
        auto schema = schemas.Find(lease.Value());
        REQUIRE(schema);
        found[index] = schema.Value();
    }

    auto made = NetSchemaTable::TryMake(found);
    REQUIRE(made);
    table = Move(made.Value());
}

RegistryHost::RegistryHost(ObjectRegistry& registry_, Allocator& allocator) noexcept
    : registry(registry_), access(registry_.OwnerAccess()), allocator_(allocator),
      made_(allocator) {
}

Result<void> RegistryHost::Spawn(const NetSpawnRequest& request,
                                 Span<ObjectHandle> parts) noexcept {
    if (failSpawn) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    Made made(allocator_);
    for (usize part = 0; part < parts.Size(); ++part) {
        const TypeId type = part == 0 ? request.type : TypeIdOf<ReplicatedWriter>();
        auto created = registry.NewObject<Object>(access, type, {}, {});
        if (!created) {
            return Result<void>::Failure(created.Error());
        }

        parts[part] = created.Value().Handle();
        if (auto pushed = made.parts.TryPushBack(Move(created.Value())); !pushed) {
            return pushed;
        }
    }

    made.root = parts[0];
    lastOwned = request.owned;
    ++spawned;
    return made_.TryPushBack(Move(made));
}

void RegistryHost::FinishSpawn(NetObjectId, ObjectHandle) noexcept {
    ++finished;
}

void RegistryHost::Destroy(NetObjectId, ObjectHandle root, NetDestroyReason reason) noexcept {
    ++destroyed;
    lastReason = reason;
    Lose(root);
}

void RegistryHost::Lose(ObjectHandle root) noexcept {
    for (usize index = 0; index < made_.Size(); ++index) {
        if (made_[index].root == root) {
            CHECK(made_.TryRemoveAtSwap(index));
            CHECK(registry.Collect(access));
            return;
        }
    }
}

ServerSide::ServerSide(ReplicationTypes& types, const NetServerReplicationDesc& desc) noexcept
    : registry(types.allocator, types.types, {0x4e525356, 1}), access(registry.OwnerAccess()),
      replication(registry, access, types.schemas, types.table) {
    REQUIRE(stats.TryInitialize(NetStatScope::Host));
    context.references = &references;
    context.stats = &stats;
    REQUIRE(replication.TryInitialize(desc));
}

void ServerSide::Pass() noexcept {
    CHECK(replication.BeginPass(++tick, 0, context));
}

void ServerSide::Mark(ObjectHandle object, StringView field) noexcept {
    auto lease = registry.AcquireType(access, object);
    REQUIRE(lease);
    for (const FieldSchema& candidate : lease.Value().Schema().fields) {
        if (StringView(candidate.name.Data(), candidate.name.Size()) == field) {
            CHECK(registry.MarkNetDirty(access, object, candidate.id));
            return;
        }
    }

    CHECK(false);
}

ClientSide::ClientSide(ReplicationTypes& types, const NetClientReplicationDesc& desc,
                       Allocator* objects) noexcept
    : registry(objects != nullptr ? *objects : types.allocator, types.types, {0x4e52434c, 1}),
      host(registry, types.allocator), replication(registry, host.access, host, types.table, desc) {
    REQUIRE(stats.TryInitialize(NetStatScope::Host));
    context.references = &references;
    context.stats = &stats;
}

void WritePacket(ServerSide& server, uint32 connection, TestPacket& packet, usize capacity,
                 usize ledgerItems) noexcept {
    NetPacketWriter writer(Span<uint8>(packet.body, capacity), ledgerItems);
    writer.BeginFrame(NetFrameKind::Ping).WriteBits(0, 64);
    CHECK(writer.EndFrame() && writer.Body().Size() == TestLeadingBytes);
    packet.more = server.replication.WriteState(connection, writer, server.context);
    packet.bytes = writer.FrameCount() == 1 ? 0 : writer.Body().Size();
    packet.itemCount = 0;
    for (const NetPacketItem& item : writer.Items()) {
        packet.items[packet.itemCount++] = item;
    }
}

ErrorCode ReadPacket(ClientSide& client, Span<const uint8> body) noexcept {
    NetFrameReader frames(body);
    NetFrameView frame;
    while (frames.Next(frame)) {
        if (frame.kind != NetFrameKind::State) {
            continue;
        }

        NetBitReader reader(frame.content);
        if (auto read = client.replication.ReadState(reader, client.context); !read) {
            return read.Error();
        }
    }

    return frames.HasFailed() ? ErrorCode::CorruptData : ErrorCode::None;
}

void Resolve(ServerSide& server, uint32 connection, const TestPacket& packet,
             bool delivered) noexcept {
    NetPacketFate fate;
    fate.number = packet.number;
    fate.delivered = delivered;
    fate.eliciting = true;
    fate.items = Span<const NetPacketItem>(packet.items, packet.itemCount);
    server.replication.OnPacketFate(connection, fate);
}

uint32 Deliver(ServerSide& server, ClientSide& client, uint32 connection, usize capacity) noexcept {
    uint32 count = 0;
    TestPacket packet;
    do {
        WritePacket(server, connection, packet, capacity);
        if (packet.bytes == 0) {
            break;
        }

        CHECK(ReadPacket(client, packet.Body()) == ErrorCode::None);
        Resolve(server, connection, packet, true);
        ++count;
    } while (packet.more && count < 10'000);

    return count;
}

bool HasConverged(ServerSide& server, ClientSide& client, uint32 connection,
                  Span<const NetObjectId> objects, Span<const bool> ownerOnly) noexcept {
    uint32 expected = 0;
    bool same = true;
    for (usize index = 0; index < objects.Size(); ++index) {
        const NetObjectId id = objects[index];
        const bool owner = server.replication.OwnerOf(id) == connection;
        const bool inScope = ownerOnly.IsEmpty() || !ownerOnly[index] || owner;
        if (server.replication.RecordState(connection, id) !=
            (inScope ? NetRecordState::Present : NetRecordState::None)) {
            return false;
        }

        if (!inScope) {
            continue;
        }

        ++expected;
        const Span<const NetObjectPart> parts = server.replication.Parts(id);
        for (usize part = 0; part < parts.Size(); ++part) {
            const NetStateRef mine = server.replication.Capture().Find(parts[part].object);
            const NetStateRef theirs = client.replication.StateOf(id, part);
            if (!mine.IsValid() || !theirs.IsValid()) {
                return false;
            }

            const NetTypeSchema& type = *server.replication.Store().Type(mine);
            const NetSchema& schema = type.Schema();
            for (usize field = 0; field < schema.Fields().Size(); ++field) {
                const bool visible =
                    (owner ? schema.OwnerFields() : schema.OtherFields()).Test(field) &&
                    schema.Fields()[field].group == NetSchemaField::NoGroup;
                if (!visible) {
                    continue;
                }

                same = same && schema.IsSame(field, server.replication.Store().State(mine),
                                             client.replication.Store().State(theirs));
                // 객체에 쓴 값도 다시 양자화하면 같다.
                auto borrow = client.registry.Resolve<Object>(
                    client.host.access, client.replication.Store().Object(theirs));
                if (!borrow) {
                    return false;
                }

                const Object& object = *borrow.Value().Get().Value();
                auto matches =
                    schema.Matches(field, type.Value(object, field),
                                   client.replication.Store().State(theirs), client.context);
                same = same && matches && matches.Value();
            }
        }
    }

    return same && client.replication.ObjectCount() == expected;
}

} // namespace rocks::net::test
