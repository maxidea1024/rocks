#include "NetLevelTestSupport.h"

#include <Core/Assert.h>

namespace rocks::net::test {

using namespace reflection_fixture;

namespace {

constexpr uint32 ListedEntities = 100;

NetLevelPlace PlaceOf(const LevelOptions& options) noexcept {
    return options.place != nullptr ? *options.place : NetLevelPlace{};
}

} // namespace

LevelRig::LevelRig(ReplicationTypes& types_, const NetServerReplicationDesc& desc,
                   const NetClientReplicationDesc& clientDesc) noexcept
    : types(types_), server(types_, desc), client(types_, clientDesc), up(types_.allocator),
      down(types_.allocator), levels(types_.allocator), plain(types_.allocator),
      loaded_(types_.allocator) {
    auto added = server.replication.AddConnection(0);
    REQUIRE(added);
    connection = added.Value();
}

Span<const TypeId> LevelRig::PartsOf(uint32 member) noexcept {
    static const TypeId Writer[] = {TypeIdOf<ReplicatedWriter>()};
    static const TypeId Inventory[] = {TypeIdOf<ReplicatedInventory>(),
                                       TypeIdOf<ReplicatedWriter>()};
    static const TypeId References[] = {TypeIdOf<ReplicatedReferences>()};
    return member % 3 == 0   ? Span<const TypeId>(Writer)
           : member % 3 == 1 ? Span<const TypeId>(Inventory)
                             : Span<const TypeId>(References);
}

LevelMember LevelRig::MakeMember(uint32 member) noexcept {
    LevelMember made;
    made.entity = member;
    if (member % 3 != 2) {
        made.writer = server.Make<ReplicatedWriter>();
        CHECK(server.Get(made.writer).SetSpeed(static_cast<int32>(member) + 1));
    }

    if (member % 3 == 1) {
        made.inventory = server.Make<ReplicatedInventory>();
    } else if (member % 3 == 2) {
        made.references = server.Make<ReplicatedReferences>();
    }

    return made;
}

ServerLevel* LevelRig::TryOpen(uint64 key, const LevelOptions& options) noexcept {
    auto made = UniquePtr<ServerLevel>::TryMake(types.allocator, types.allocator);
    CHECK(made);
    ServerLevel& level = *made.Value();
    level.key = key;
    NetServerLevels& replicated = server.replication.Levels();
    auto added = replicated.TryAdd(NetServerLevelDesc{.key = KeyOf(key),
                                                      .name = "TestLevel",
                                                      .memberCount = options.members,
                                                      .rosterHash = options.hash,
                                                      .placed = options.place != nullptr,
                                                      .place = PlaceOf(options)});
    if (!added) {
        CHECK((added.Error() == ErrorCode::OutOfMemory ||
               added.Error() == ErrorCode::CapacityExceeded));
        return nullptr;
    }

    level.id = added.Value();
    for (uint32 member = 0; member < options.members; ++member) {
        CHECK(level.members.TryPushBack(MakeMember(member)));
        const LevelMember& object = level.members.Last();
        NetBasePart parts[1];
        NetObjectDesc desc{.root = object.Root()};
        if (member % 3 == 1) {
            parts[0] =
                NetBasePart{.object = object.writer.Handle(), .type = TypeIdOf<ReplicatedWriter>()};
            desc.subobjects = parts;
        }

        auto registered = replicated.Register(level.id, member, desc, server.context);
        if (!registered) {
            CHECK(registered.Error() == ErrorCode::OutOfMemory);
            // 실패한 구성원만 등록되지 않은 채 남는다. 다시 부르면 된다.
            registered = replicated.Register(level.id, member, desc, server.context);
        }

        CHECK(registered);
        if ((options.untouched >> member & 1u) != 0) {
            server.replication.SetFirstTouch(replicated.MemberId(level.id, member),
                                             NetTouch::None);
        }
    }

    if (options.publish) {
        CHECK(replicated.Publish(level.id));
    }

    CHECK(levels.TryPushBack(Move(made.Value())));
    return levels.Last().Get();
}

ServerLevel& LevelRig::Open(uint64 key, const LevelOptions& options) noexcept {
    ServerLevel* level = TryOpen(key, options);
    ROCKS_ASSERT(level != nullptr);
    return *level;
}

ServerLevel* LevelRig::FindOpen(uint64 key) noexcept {
    for (const UniquePtr<ServerLevel>& level : levels) {
        if (level->key == key) {
            return level.Get();
        }
    }

    return nullptr;
}

void LevelRig::Shut(uint64 key) noexcept {
    for (usize at = 0; at < levels.Size(); ++at) {
        if (levels[at]->key == key) {
            server.replication.Levels().Remove(levels[at]->id);
            CHECK(levels.TryRemoveAt(at));
            return;
        }
    }
}

NetObjectId LevelRig::AddLate(ServerLevel& level, uint32 entity) noexcept {
    const bool listed = entity < ListedEntities;
    if (!listed) {
        CHECK(level.lates.TryPushBack(MakeMember(entity)));
    }

    const LevelMember& object = listed ? level.members[entity] : level.lates.Last();
    NetBasePart parts[1];
    NetObjectDesc desc{.root = object.Root()};
    if (entity % 3 == 1) {
        parts[0] =
            NetBasePart{.object = object.writer.Handle(), .type = TypeIdOf<ReplicatedWriter>()};
        desc.subobjects = parts;
    }

    auto added = server.replication.Levels().AddLate(
        level.id,
        NetLateMemberDesc{.entity = EntityOf(level.key, entity),
                          .partsHash = 0x99,
                          .member = listed ? entity : NetLateMemberDesc::NotInRoster,
                          .object = desc},
        server.context);
    if (!added && !listed) {
        CHECK(level.lates.TryPopBack());
    }

    return added ? added.Value() : NetObjectId{};
}

uint32 LevelRig::Announce(uint64 key, const LevelOptions& options) noexcept {
    Array<NetClientLevelMember> members(types.allocator);
    for (uint32 member = 0; member < options.members; ++member) {
        CHECK(members.TryPushBack(NetClientLevelMember{.parts = PartsOf(member)}));
    }

    auto added =
        client.replication.Levels().TryAdd(NetClientLevelDesc{.key = KeyOf(key),
                                                              .name = "TestLevel",
                                                              .rosterHash = options.hash,
                                                              .members = members.View(),
                                                              .placed = options.place != nullptr,
                                                              .place = PlaceOf(options)});
    if (!added) {
        CHECK(added.Error() == ErrorCode::OutOfMemory);
        return 0;
    }

    for (Loaded& loaded : loaded_) {
        if (loaded.key == key) {
            loaded.serial = added.Value();
            return added.Value();
        }
    }

    CHECK(loaded_.TryPushBack(Loaded{.key = key, .serial = added.Value()}));
    return added.Value();
}

uint32 LevelRig::TryLoad(uint64 key, const LevelOptions& options) noexcept {
    const uint32 serial = Announce(key, options);
    for (uint32 member = 0; serial != 0 && member < options.members; ++member) {
        CHECK(!client.host
                   .MakePlaced(NetPlacedObject{.level = serial,
                                               .member = member,
                                               .entity = EntityOf(key, member)},
                               PartsOf(member))
                   .IsNull());
    }

    return serial;
}

uint32 LevelRig::Load(uint64 key, const LevelOptions& options) noexcept {
    const uint32 serial = TryLoad(key, options);
    CHECK(serial != 0);
    return serial;
}

ObjectHandle LevelRig::Place(uint64 key, uint32 serial, uint32 entity) noexcept {
    return client.host.MakePlaced(NetPlacedObject{.level = serial, .entity = EntityOf(key, entity)},
                                  PartsOf(entity));
}

void LevelRig::Unload(uint32 serial) noexcept {
    client.replication.Levels().Remove(serial);
    client.host.DropLevel(serial);
}

bool LevelRig::HearReport() noexcept {
    if (up.Count() == 0) {
        return false;
    }

    const NetFrameOutcome outcome =
        server.replication.Levels().ReadReport(connection, up.Front(), &server.stats);
    CHECK(outcome == NetFrameOutcome::Accepted);
    up.Pop();
    return true;
}

void LevelRig::Speak() noexcept {
    server.Pass();
    server.replication.Levels().SendMessages(connection, down, &server.stats);
    (void)server.replication.SendLargeRecords(connection, down, server.context);
}

bool LevelRig::HearMessage() noexcept {
    const bool heard = down.DeliverNext(server, client, connection);
    CHECK((heard || down.Count() == 0));
    return heard;
}

uint32 LevelRig::PassPackets(usize capacity) noexcept {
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

void LevelRig::Exchange(uint32 rounds) noexcept {
    for (uint32 round = 0; round < rounds; ++round) {
        Report();
        while (HearReport()) {
        }

        Speak();
        while (HearMessage()) {
        }

        (void)PassPackets();
        (void)client.replication.ApplyPending(client.context, 0);
    }
}

void LevelRig::ExchangeWith(LevelRig& guest, uint32 guestConnection, uint32 rounds) noexcept {
    for (uint32 round = 0; round < rounds; ++round) {
        guest.Report();
        while (guest.up.Count() != 0) {
            CHECK(server.replication.Levels().ReadReport(guestConnection, guest.up.Front(),
                                                         &server.stats) ==
                  NetFrameOutcome::Accepted);
            guest.up.Pop();
        }

        server.Pass();
        server.replication.Levels().SendMessages(guestConnection, guest.down, &server.stats);
        (void)server.replication.SendLargeRecords(guestConnection, guest.down, server.context);
        while (guest.down.DeliverNext(server, guest.client, guestConnection)) {
        }

        CHECK(guest.down.Count() == 0);
        TestPacket packet;
        do {
            WritePacket(server, guestConnection, packet);
            if (packet.bytes != 0) {
                CHECK(ReadPacket(guest.client, packet.Body()) == ErrorCode::None);
                Resolve(server, guestConnection, packet, true);
            }
        } while (packet.bytes != 0 && packet.more);
        (void)guest.client.replication.ApplyPending(guest.client.context, 0);
    }
}

NetObjectId LevelRig::IdOf(uint64 key, uint32 member) noexcept {
    const ServerLevel* level = FindOpen(key);
    return level != nullptr ? server.replication.Levels().MemberId(level->id, member)
                            : NetObjectId{};
}

bool LevelRig::IsPlacedHere(const ServerLevel& level, uint32 entity) const noexcept {
    for (const Loaded& loaded : loaded_) {
        if (loaded.key == level.key) {
            const NetPlacedObject placed{.level = loaded.serial,
                                         .entity = EntityOf(level.key, entity)};
            return !client.host.FindPlaced(placed).IsNull();
        }
    }

    return false;
}

bool LevelRig::HasConverged() noexcept {
    Array<NetObjectId> ids(types.allocator);
    const auto add = [&](NetObjectId id) noexcept {
        if (!id.IsNull()) {
            CHECK(ids.TryPushBack(id));
        }
    };
    for (const NetObjectId id : plain) {
        add(id);
    }

    for (const UniquePtr<ServerLevel>& level : levels) {
        if (LinkOf(level->key) != NetLevelLink::Open) {
            continue;
        }

        for (const LevelMember& member : level->members) {
            add(server.replication.Find(member.Root()));
        }

        for (const LevelMember& late : level->lates) {
            const NetObjectId id = server.replication.Find(late.Root());
            if (IsPlacedHere(*level, late.entity)) {
                add(id);
            } else if (!client.replication.Find(id).IsNull() ||
                       client.replication.PartCount(id) != 0) {
                return false;
            }
        }
    }

    return test::HasConverged(server, client, connection, ids.View()) &&
           server.replication.IsSettled(connection);
}

} // namespace rocks::net::test
