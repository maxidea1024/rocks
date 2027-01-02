#include "NetSendLineTestSupport.h"

#include "NetStateNoteChecks.h"

#include "../Private/NetStateWire.h"

#include <NetTransport/NetReliableChannel.h>

#include <TestSupport/Test.h>

namespace rocks::net::test {

using namespace reflection_fixture;

SendLine::SendLine(ReplicationTypes& types, const LineDesc& desc) noexcept
    : bed(types, desc.bed), line(desc), objects_(types.allocator), flights_(types.allocator),
      messages_(types.allocator), random_(desc.seed), told_(types.allocator) {
    bed.Client().host.firstPart = TypeIdOf<RpcEvents>();
}

usize SendLine::Add(const LineObjectDesc& desc) noexcept {
    Object object{.root = bed.server.Make<ReplicatedBulk>(),
                  .part = bed.server.Make<RpcEvents>(),
                  .bytes = desc.bytes};
    const NetBasePart parts[] = {{.object = object.part.Handle()}};
    const auto numberOf = [&](int32 at) noexcept {
        return at < 0 ? 0 : bed.Connection(static_cast<uint32>(at));
    };
    auto made = bed.server.replication.Register({.root = object.root.Handle(),
                                                 .subobjects = parts,
                                                 .filter = desc.filter,
                                                 .required = desc.required,
                                                 .schedule = desc.schedule,
                                                 .owner = numberOf(desc.owner),
                                                 .controller = numberOf(desc.controller)},
                                                bed.server.context);
    CHECK(made);
    object.id = made ? made.Value() : NetObjectId{};
    object.lastPacket = packets;
    object.lastPass = passes;
    CHECK(objects_.TryPushBack(Move(object)));
    Touch(objects_.Size() - 1);
    return objects_.Size() - 1;
}

void SendLine::Touch(usize at) noexcept {
    Object& object = objects_[at];
    ReplicatedBulk& root = bed.server.Get(object.root);
    root.stamp = ++object.stamp;
    bed.server.Mark(object.root.Handle(), "stamp");
    if (object.bytes == 0) {
        return;
    }

    root.load.Clear();
    for (usize byte = 0; byte < object.bytes; ++byte) {
        REQUIRE(root.load.TryPushBack(static_cast<uint8>(byte * 13 + object.stamp)));
    }

    bed.server.Mark(object.root.Handle(), "load");
}

void SendLine::Call(usize at, usize bytes) noexcept {
    Array<uint8> load(NetAllocator());
    for (usize byte = 0; byte < bytes; ++byte) {
        REQUIRE(load.TryPushBack(static_cast<uint8>(byte * 7 + 1)));
    }

    bed.server.Get(objects_[at].part).SendLoad(load);
    CHECK(bed.last.drop == NetRpcDrop::None);
}

void SendLine::Spray(usize at, usize bytes) noexcept {
    Array<uint8> load(NetAllocator());
    REQUIRE(load.TryResize(bytes));
    bed.server.Get(objects_[at].part).SendSpray(load);
    CHECK(bed.last.drop == NetRpcDrop::None);
}

void SendLine::Whisper(usize at) noexcept {
    ++bed.server.Get(objects_[at].root).secret;
    bed.server.Mark(objects_[at].root.Handle(), "secret");
}

void SendLine::Tell(usize bytes) noexcept {
    CHECK(told_.TryPushBack(bytes));
    told += bytes;
}

void SendLine::Destroy(usize at) noexcept {
    bed.server.replication.Unregister(objects_[at].id);
}

usize SendLine::Heard(usize at) noexcept {
    const RpcEvents* part = bed.Client().Get<RpcEvents>(objects_[at].id, 1);
    CHECK((part == nullptr || !part->failed));
    return part != nullptr ? part->log.Size() : 0;
}

uint32 SendLine::HeardOf(usize at, usize bytes) noexcept {
    const RpcEvents* part = bed.Client().Get<RpcEvents>(objects_[at].id, 1);
    uint32 count = 0;
    for (usize entry = 0; part != nullptr && entry < part->log.Size(); ++entry) {
        count += part->log[entry] == static_cast<int32>(bytes) ? 1 : 0;
    }

    return count;
}

void SendLine::Settle() noexcept {
    ResolveUntil(passes + line.lag + 1);
    for (uint32 round = 0; round < 8; ++round) {
        bed.Pass();
        ++passes;
        (void)Deliver(bed.server, bed.Client(), bed.Connection(), LinePacketBytes);
    }

    Look();
    for (const Object& object : objects_) {
        CHECK(object.seen == object.stamp);
    }

    Restart();
}

void SendLine::Restart() noexcept {
    for (Object& object : objects_) {
        object.lastPacket = packets;
        object.lastPass = passes;
        object.arrivals = 0;
        object.worstPackets = 0;
        object.worstPasses = 0;
    }

    large = 0;
}

void SendLine::Look() noexcept {
    for (Object& object : objects_) {
        const auto* mine = bed.Client().Get<ReplicatedBulk>(object.id);
        if (mine == nullptr || mine->stamp == object.seen) {
            continue;
        }

        object.seen = mine->stamp;
        // 큰 값이 정말 갔는지도 본다. 상한을 넘으면 필드가 복제되지 않아 시험이 뜻을 잃는다.
        CHECK(mine->load.Size() == object.bytes);
        CHECK((object.bytes == 0 || mine->load[0] == static_cast<uint8>(object.seen)));
        ++object.arrivals;
        const uint32 inPackets = packets - object.lastPacket;
        const uint32 inPasses = passes - object.lastPass;
        object.worstPackets = inPackets > object.worstPackets ? inPackets : object.worstPackets;
        object.worstPasses = inPasses > object.worstPasses ? inPasses : object.worstPasses;
        object.lastPacket = packets;
        object.lastPass = passes;
    }
}

void SendLine::WriteLine() noexcept {
    NetServerReplication& replication = bed.server.replication;
    NetPacketWriter writer(Span<uint8>(packet.body, LinePacketBytes), line.items);
    NetPacketNotes notes;
    writer.SetNotes(&notes);
    writer.BeginFrame(NetFrameKind::Ping).WriteBits(0, 64);
    CHECK(writer.EndFrame());
    messageBytes = 0;
    const auto tell = [&](bool isLimited) noexcept {
        // 메시지나 그 조각은 통째로만 간다(NetReliableChannel::WriteNext). 5는 그 머리다.
        while (!told_.IsEmpty() && (!isLimited || share_ > 0)) {
            const usize bytes =
                told_[0] < NetReliableFragmentBytes ? told_[0] : NetReliableFragmentBytes;
            if (writer.RemainingContentBytes() < bytes + 5) {
                return;
            }

            NetBitWriter& bits = writer.BeginFrame(NetFrameKind::Message);
            for (usize byte = 0; byte < bytes; ++byte) {
                bits.WriteBits(0x5A, 8);
            }

            CHECK(writer.EndFrame());
            told -= bytes;
            told_[0] -= bytes;
            if (told_[0] == 0) {
                CHECK(told_.TryRemoveAt(0));
            }

            messageBytes += bytes;
            share_ -= static_cast<int64>(bytes);
        }
    };
    const bool isWhole = replication.WantsWholePacket(bed.Connection());
    wholePackets += isWhole ? 1 : 0;
    constexpr auto Most = static_cast<int64>(LinePacketBytes);
    share_ += Most * line.messageShare / 100;
    share_ = share_ < Most ? share_ : Most;
    bool hasMore = isWhole && replication.WriteState(bed.Connection(), writer, bed.server.context);
    tell(true);
    if (!isWhole) {
        hasMore = replication.WriteState(bed.Connection(), writer, bed.server.context);
    }

    if (!hasMore) {
        tell(false);
    }

    CHECK(!notes.IsCut());
    CheckPacketNotes(replication.Table(), bed.server.schemaNames, writer.Body(), notes);
    packet.more = hasMore || told != 0;
    packet.bytes = writer.FrameCount() == 1 ? 0 : writer.Body().Size();
    packet.itemCount = 0;
    for (const NetPacketItem& item : writer.Items()) {
        packet.items[packet.itemCount++] = item;
    }

    stateItems = packet.itemCount;
}

void SendLine::SendPacket() noexcept {
    WriteLine();
    if (packet.bytes == 0) {
        return;
    }

    ++packets;
    Flight flight{.packet = packet, .pass = passes, .arrived = random_.NextDouble01() >= line.loss};
    for (usize item = 0; dropWith != NoObject && item < packet.itemCount; ++item) {
        if (packet.items[item].kind <= static_cast<uint32>(NetRecordKind::Update) &&
            packet.items[item].id % (1u << NetObjectId::IndexBits) ==
                objects_[dropWith].id.Index()) {
            flight.arrived = false;
            dropWith = NoObject;
        }
    }

    if (flight.arrived) {
        CHECK(bed.Read(packet) == ErrorCode::None);
    }

    CHECK(flights_.TryPushBack(Move(flight)));
}

void SendLine::SendPackets() noexcept {
    const auto send = [&]() noexcept {
        SendPacket();
        if (line.lag == 0) {
            ResolveUntil(passes);
        }
    };
    if (line.rate == 0) {
        for (uint32 number = 0;
             passes % line.gap == 0 && number < line.packets && (number == 0 || packet.more);
             ++number) {
            send();
        }

        return;
    }

    constexpr int64 Header = 64;
    constexpr auto Most = static_cast<int64>(LinePacketBytes) + Header;
    budget_ += line.rate;
    budget_ = budget_ < Most ? budget_ : Most;
    while (budget_ > 0) {
        send();
        budget_ -= static_cast<int64>(packet.bytes) + Header;
        if (packet.bytes == 0 || !packet.more) {
            return;
        }
    }
}

void SendLine::ResolveUntil(uint32 pass) noexcept {
    while (!flights_.IsEmpty() && flights_[0].pass + line.lag <= pass) {
        bed.Resolve(flights_[0].packet, flights_[0].arrived);
        CHECK(flights_.TryRemoveAt(0));
    }
}

void SendLine::Step() noexcept {
    ++passes;
    bed.now += 16 * RpcEventBed::MsNs;
    ResolveUntil(passes);
    bed.Pass();
    SendPackets();
    (void)bed.server.replication.SendLargeRecords(bed.Connection(), messages_, bed.server.context);
    large += static_cast<uint32>(messages_.Count());
    while (messages_.DeliverNext(bed.server, bed.Client(), bed.Connection())) {
    }

    Look();
}

} // namespace rocks::net::test
