#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>
#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <Base/PlacementNew.h>
#include <Core/Move.h>
#include <NetBase/NetMemory.h>
#include <NetTestFixtures/NetConnectionBed.h>
#include <NetTransport/NetCapture.h>
#include <NetTransport/NetFrameReader.h>
#include <NetTransport/NetMessageHead.h>
#include <NetTransport/NetPacketWriter.h>
#include <NetTransport/NetReliableChannel.h>
#include <NetTransport/NetTransportStats.h>

// 캡처의 쪽지를 나르고 담는 규칙이다(Docs/Design/GameNetworking 7.65·7.66절). 쪽지의 뜻은
// NetReplication의 시험이 본다.
namespace rocks::net::test {
namespace net_capture_notes_tests_file {
namespace {

using rocks::test::NFailAllocator;

SharedPtr<const NetCaptureNames> NamesOf(uint8 mark, usize byteCount = 3) noexcept {
    Array<uint8> content(NetAllocator());
    CHECK(content.TryResize(byteCount));
    for (uint8& byte : content) {
        byte = mark;
    }

    auto made = SharedPtr<NetCaptureNames>::TryMake(NetAllocator(), Move(content));
    CHECK(made);
    return made ? SharedPtr<const NetCaptureNames>(Move(made.Value()))
                : SharedPtr<const NetCaptureNames>();
}

bool IsSame(Span<const uint8> left, Span<const uint8> right) noexcept {
    bool isSame = left.Size() == right.Size();
    for (usize at = 0; isSame && at < left.Size(); ++at) {
        isSame = left[at] == right[at];
    }

    return isSame;
}

// 쪽지 하나짜리 주석이다. 패킷마다 내용과 길이가 다르다.
struct Noted {
    explicit Noted(uint64 number) noexcept {
        const usize size = 1 + number * 13 % sizeof(text);
        for (usize at = 0; at < size; ++at) {
            text[at] = static_cast<uint8>(number + at);
        }

        notes.Add(0, Span<const uint8>(text, size));
        packet.number = number;
        packet.body = Span<const uint8>(body, 1 + number * 7 % sizeof(body));
        packet.notes = notes.View();
    }

    uint8 text[50] = {};
    uint8 body[60] = {};
    NetPacketNotes notes;
    NetCapturedPacket packet;
};

constexpr uint8 RecordNote[] = {'r', 'e', 'c'};
constexpr uint8 FirstNote[] = {'f'};

// 나간 조각 하나의 쪽지에서 본 것이다.
struct SeenFragment {
    uint32 sequence = 0;
    uint32 byteCount = 0;
    uint32 wireSequence = 0;
    uint32 fragment = 0;
    bool hasRecord = false;
    bool hasFirst = false;
};

// 패킷 하나에 실을 만큼 싣고 그 쪽지를 읽는다.
struct Sender {
    Sender() noexcept {
        REQUIRE(TryRegisterNetTransportStats());
        REQUIRE(stats.TryInitialize(NetStatScope::Connection));
        REQUIRE(channel.TryInitialize({}));
    }

    void Write(bool arrives) noexcept {
        seen.Clear();
        uint8 bytes[NetMaxBodyBytes] = {};
        NetPacketWriter packet(Span<uint8>(bytes), NetMaxPacketItems);
        packet.SetNotes(&notes);
        notes.Clear();
        while (channel.WriteNext(packet, stats)) {
        }

        NetPacketNoteReader reader(notes.View());
        NetFrameReader frames(packet.Body());
        NetFrameView frame;
        while (!notes.IsCut() && frames.Next(frame)) {
            NetBitReader content(frame.content);
            NetMessageHead wire;
            REQUIRE(wire.Read(content));
            uint32 offset = 0;
            Span<const uint8> note;
            REQUIRE(reader.Next(offset, note));
            CHECK(offset == frame.byteOffset);
            NetMessageNoteHead head;
            REQUIRE(head.Read(note));
            SeenFragment fragment{.sequence = head.sequence,
                                  .byteCount = head.byteCount,
                                  .wireSequence = wire.sequence,
                                  .fragment = wire.fragment};
            fragment.hasRecord = note.Size() >= sizeof(RecordNote) &&
                                 IsSame(note.Slice(0, sizeof(RecordNote)), RecordNote);
            const usize rest = fragment.hasRecord ? sizeof(RecordNote) : 0;
            fragment.hasFirst = IsSame(note.Slice(rest, note.Size() - rest), FirstNote);
            CHECK((fragment.hasFirst || note.Size() == rest));
            CHECK(seen.TryPushBack(fragment));
        }

        for (const NetPacketItem& item : packet.Items()) {
            (void)channel.OnFragmentFate(item, arrives);
        }
    }

    NetReliableChannel channel;
    NetStatBlock stats;
    NetPacketNotes notes;
    Array<SeenFragment> seen{NetAllocator()};
};

} // namespace

TEST(NetCaptureNotes_FramesKeepTheirPlace) {
    NetPacketNotes notes;
    const uint8 text[] = {1, 2, 3, 4};
    notes.Add(0, {});
    CHECK(notes.View().IsEmpty()); // 빈 쪽지는 적지 않는다
    notes.Add(3, Span<const uint8>(text, 1), Span<const uint8>(text + 1, 2),
              Span<const uint8>(text + 3, 1));
    notes.Add(900, Span<const uint8>(text, 2));
    NetPacketNoteReader reader(notes.View());
    uint32 offset = 0;
    Span<const uint8> note;
    REQUIRE(reader.Next(offset, note));
    CHECK((offset == 3 && IsSame(note, text)));
    REQUIRE(reader.Next(offset, note));
    CHECK((offset == 900 && note.Size() == 2));
    CHECK((!reader.Next(offset, note) && !reader.HasFailed()));

    // 잘린 것은 온전한 쪽지까지만 읽고 틀렸다고 한다.
    for (usize size = 1; size < notes.View().Size(); ++size) {
        NetPacketNoteReader cut(notes.View().Slice(0, size));
        uint32 count = 0;
        while (cut.Next(offset, note)) {
            ++count;
        }

        const bool isWhole = size == 2 * sizeof(uint16) + sizeof(text);
        CHECK((cut.HasFailed() == !isWhole && count == (size < 8 ? 0 : 1)));
    }

    // 자리는 늘기만 한다.
    NetPacketNotes same;
    same.Add(3, text);
    same.Add(3, text);
    NetPacketNoteReader repeated(same.View());
    CHECK((repeated.Next(offset, note) && !repeated.Next(offset, note) && repeated.HasFailed()));

    notes.Cut();
    notes.Add(3, text);
    CHECK((notes.IsCut() && notes.View().IsEmpty()));
    notes.Clear();
    CHECK(!notes.IsCut());
}

// 형식에 담기지 않거나 메모리가 없으면 일부를 남기지 않는다.
TEST(NetCaptureNotes_OverflowDropsAll) {
    Array<uint8> large(NetAllocator());
    REQUIRE(large.TryResize(40'000));
    NetPacketNotes notes;
    notes.Add(0, large.View());
    CHECK((!notes.IsCut() && notes.View().Size() == 40'004));
    notes.Add(1, large.View());
    CHECK((notes.IsCut() && notes.View().IsEmpty()));

    SystemAllocator system;
    NFailAllocator failing(system);
    ScopedNetAllocatorOverride scope(failing);
    NetPacketNotes poor;
    failing.FailFromAttempt(1);
    poor.Add(0, RecordNote);
    failing.DisableFailure();
    CHECK((poor.IsCut() && poor.View().IsEmpty()));
}

// 조각마다 메시지의 순번과 레코드가, 첫 조각에는 안의 것까지 붙는다. 다시 보낸 조각도 같다.
TEST(NetCaptureNotes_EveryFragmentCarriesTheMessage) {
    Sender sender;
    Array<uint8> message(NetAllocator());
    REQUIRE(message.TryResize(2 * NetReliableFragmentBytes + 10));
    REQUIRE(sender.channel.TryQueue(message.View(), {.note = RecordNote, .firstNote = FirstNote}));
    REQUIRE(sender.channel.TryQueue(message.View().Slice(0, 20)));
    uint32 counts[3] = {};
    uint32 plain = 0;
    for (uint32 packet = 0; packet < 12; ++packet) {
        sender.Write(packet % 2 == 1);
        CHECK(!sender.notes.IsCut());
        for (const SeenFragment& seen : sender.seen) {
            if (seen.byteCount == 20) {
                CHECK((!seen.hasRecord && !seen.hasFirst));
                ++plain;
                continue;
            }

            REQUIRE(seen.fragment < 3);
            ++counts[seen.fragment];
            CHECK((seen.byteCount == message.Size() && seen.hasRecord));
            CHECK(seen.hasFirst == (seen.fragment == 0));
            CHECK((seen.sequence % 1024 == seen.wireSequence));
        }
    }

    CHECK((counts[0] > 1 && counts[1] > 1 && counts[2] > 1 && plain > 1));
}

// wire의 순번은 10 bit에서 돈다. 쪽지의 것은 돌지 않는다.
TEST(NetCaptureNotes_SequencesDoNotWrap) {
    Sender sender;
    const uint8 message[2] = {1, 2};
    uint32 last = 0;
    bool isOrdered = true;
    for (uint32 index = 0; index < 1100; ++index) {
        auto sequence = sender.channel.TryQueue(message, {.note = RecordNote});
        REQUIRE(sequence);
        sender.Write(true);
        REQUIRE(sender.seen.Size() == 1);
        isOrdered = isOrdered && sender.seen[0].sequence == sequence.Value() &&
                    (index == 0 || sender.seen[0].sequence == last + 1);
        last = sender.seen[0].sequence;
        CHECK(sender.seen[0].wireSequence == last % 1024);
    }

    CHECK((isOrdered && last >= 1024));
}

// 번호의 뜻이 바뀌면 앞서 넣은 것은 순번과 크기만 남고, 뒤에 넣은 것은 온전하다.
TEST(NetCaptureNotes_RetiredMessagesKeepOnlyTheirHead) {
    Sender sender;
    const uint8 message[2] = {1, 2};
    REQUIRE(sender.channel.TryQueue(message, {.note = RecordNote, .firstNote = FirstNote}));
    REQUIRE(sender.channel.TryQueue(message, {.isNoteCut = true}));
    sender.channel.RetireNotes();
    REQUIRE(sender.channel.TryQueue(message, {.note = RecordNote, .firstNote = FirstNote}));
    sender.Write(true);
    // 없던 쪽지도 이제 적지 않을 것이므로 패킷의 주석은 온전하다.
    REQUIRE((!sender.notes.IsCut() && sender.seen.Size() == 3));
    CHECK((!sender.seen[0].hasRecord && !sender.seen[0].hasFirst && !sender.seen[1].hasRecord));
    CHECK((sender.seen[0].byteCount == 2 && sender.seen[2].hasRecord && sender.seen[2].hasFirst));

    REQUIRE(sender.channel.TryQueue(message, {.isNoteCut = true}));
    sender.Write(true);
    CHECK(sender.notes.IsCut());
}

// 대기열에 쪽지를 담을 메모리가 없으면 메시지는 가고 주석은 버렸다고 적는다.
TEST(NetCaptureNotes_MessagesGoWithoutMemoryForNotes) {
    SystemAllocator system;
    uint32 cuts = 0;
    bool hasFailed = true;
    for (uint64 attempt = 1; hasFailed; ++attempt) {
        REQUIRE(attempt < 50);
        NFailAllocator failing(system);
        ScopedNetAllocatorOverride scope(failing);
        Sender sender;
        const uint8 message[2] = {1, 2};
        failing.FailOnAttempt(attempt);
        const auto queued =
            sender.channel.TryQueue(message, {.note = RecordNote, .firstNote = FirstNote});
        hasFailed = failing.Attempts() >= attempt;
        failing.DisableFailure();
        if (!queued) {
            CHECK((hasFailed && queued.Error() == ErrorCode::OutOfMemory));
            continue;
        }

        sender.Write(true);
        CHECK(sender.notes.IsCut() == hasFailed);
        cuts += hasFailed ? 1 : 0;
    }

    CHECK(cuts != 0);
}

#if ROCKS_WITH_NET_CAPTURE

TEST(NetCaptureNotes_RingKeepsThemWithTheirPacket) {
    NetCaptureRing ring;
    ring.SetCapacity(3000);
    for (uint64 number = 0; number < 300; ++number) {
        const Noted added(number);
        ring.Add(added.packet);
        REQUIRE(ring.Count() != 0);
        for (uint32 index = 0; index < ring.Count(); ++index) {
            const NetCapturedPacket packet = ring.At(index);
            const Noted expected(packet.number);
            CHECK(packet.number == number + 1 - ring.Count() + index);
            CHECK((IsSame(packet.notes, expected.packet.notes) && !packet.isNotesCut));
            CHECK((packet.body.Size() == expected.packet.body.Size() && packet.names == nullptr));
        }
    }

    CHECK((ring.Count() > 3 && ring.Count() < 30));
}

// 둘이 함께 들어가지 않으면 본문만 남기고 그렇게 적는다.
TEST(NetCaptureNotes_TooLargeNotesLeaveTheBody) {
    NetCaptureRing ring;
    ring.SetCapacity(1000);
    Array<uint8> text(NetAllocator());
    REQUIRE(text.TryResize(1000));
    NetPacketNotes notes;
    notes.Add(0, text.View());
    Noted added(5);
    added.packet.notes = notes.View();
    const auto names = NamesOf(1);
    ring.Add(added.packet, names);
    REQUIRE(ring.Count() == 1);
    CHECK((ring.At(0).isNotesCut && ring.At(0).notes.IsEmpty() && ring.At(0).names == nullptr));
    CHECK(ring.At(0).body.Size() == added.packet.body.Size());
    CHECK(names.UseCount() == 1);
}

// 설정한 크기는 본문, 주석, 항목 표의 합이다.
TEST(NetCaptureNotes_RingStaysInItsBudget) {
    class Counting final : public Allocator {
    public:
        explicit Counting(Allocator& allocator) noexcept : allocator_(allocator) {
        }

        Result<void*> Allocate(usize bytes, usize alignment, uint32 tag = 0) noexcept override {
            total += bytes;
            return allocator_.Allocate(bytes, alignment, tag);
        }

        Result<void> Deallocate(void* address) noexcept override {
            return allocator_.Deallocate(address);
        }

        usize total = 0;

    private:
        Allocator& allocator_;
    };

    SystemAllocator system;
    for (const usize capacity : {usize{500}, usize{4096}, usize{100'000}}) {
        Counting counting(system);
        ScopedNetAllocatorOverride scope(counting);
        NetCaptureRing ring;
        ring.SetCapacity(capacity);
        const Noted first(1);
        counting.total = 0; // 시험이 만든 쪽지의 것을 뺀다
        ring.Add(first.packet);
        CHECK(ring.Count() == 1);
        CHECK(counting.total <= capacity);
        CHECK(counting.total > capacity * 9 / 10);
    }
}

// 표는 가리키는 패킷이 남는 동안만 산다. 월드를 바꿔 표가 여럿이어도 같다.
TEST(NetCaptureNotes_NamesLiveAsLongAsTheirPackets) {
    SharedPtr<const NetCaptureNames> names[3] = {NamesOf(1), NamesOf(2), NamesOf(3)};
    NetCaptureRing ring;
    ring.SetCapacity(4096);
    uint64 number = 0;
    const auto add = [&](uint32 table, uint32 count) noexcept {
        for (uint32 index = 0; index < count; ++index) {
            ring.Add(Noted(number++).packet, names[table]);
        }
    };
    add(0, 2);
    add(1, 2);
    add(2, 1);
    CHECK((ring.Count() == 5 && names[0].UseCount() == 2 && names[1].UseCount() == 2));
    for (uint32 index = 0; index < 5; ++index) {
        CHECK(ring.At(index).names == names[index / 2].Get());
    }

    // 쪽지가 없는 패킷은 표를 쥐지 않지만 차례를 흩뜨리지도 않는다.
    NetCapturedPacket bare = Noted(number++).packet;
    bare.notes = {};
    bare.body = {};
    ring.Add(bare, names[2]);
    CHECK(ring.At(5).names == nullptr);
    add(2, 200);
    CHECK((names[0].UseCount() == 1 && names[1].UseCount() == 1 && names[2].UseCount() == 2));
    for (uint32 index = 0; index < ring.Count(); ++index) {
        CHECK(ring.At(index).names == names[2].Get());
    }

    ring.SetCapacity(0);
    CHECK(names[2].UseCount() == 1);
}

// 표를 쥘 메모리가 없으면 번호를 읽을 수 없으므로 주석도 버린다.
TEST(NetCaptureNotes_WithoutMemoryForNamesTheNotesGo) {
    const auto names = NamesOf(1);
    SystemAllocator system;
    NFailAllocator failing(system);
    ScopedNetAllocatorOverride scope(failing);
    NetCaptureRing ring;
    ring.SetCapacity(4096);
    const Noted first(1);
    ring.Add(first.packet);
    const Noted second(2);
    failing.FailFromAttempt(1);
    ring.Add(second.packet, names);
    failing.DisableFailure();
    REQUIRE(ring.Count() == 2);
    CHECK((ring.At(1).isNotesCut && ring.At(1).notes.IsEmpty() && names.UseCount() == 1));
    CHECK(ring.At(1).body.Size() == second.packet.body.Size());
    ring.Add(second.packet, names);
    CHECK((!ring.At(2).isNotesCut && ring.At(2).names == names.Get()));
}

// 파일에는 가리키는 표가 저마다 한 번, 첫 패킷보다 먼저 있다.
struct NamesReader final : public NetCaptureVisitor {
    void OnNames(uint32 number, Span<const uint8> content) noexcept override {
        CHECK(number == ++tables);
        CHECK((content.Size() == 3 && content[0] == number));
    }

    void OnPacket(const NetCapturedPacket& packet) noexcept override {
        const Noted expected(packet.number);
        CHECK((packet.namesNumber <= tables && packet.names == nullptr));
        CHECK(packet.namesNumber == (packet.number < 2 ? 1 : packet.number < 4 ? 2 : 0));
        CHECK(packet.isNotesCut == (packet.number == 4));
        CHECK(
            IsSame(packet.notes, packet.number < 4 ? expected.packet.notes : Span<const uint8>()));
        ++packets;
    }

    uint32 tables = 0;
    uint32 packets = 0;
};

TEST(NetCaptureNotes_FilesCarryTheNames) {
    const SharedPtr<const NetCaptureNames> names[2] = {NamesOf(1), NamesOf(2)};
    NetCaptureRing ring;
    ring.SetCapacity(8192);
    for (uint64 number = 0; number < 4; ++number) {
        ring.Add(Noted(number).packet, names[number / 2]);
    }

    NetCapturedPacket cut = Noted(4).packet;
    const uint8 body[3] = {};
    cut.notes = {};
    cut.body = body;
    cut.isNotesCut = true;
    ring.Add(cut, names[1]);

    NetCaptureWriter writer;
    writer.Begin({});
    for (uint32 index = 0; index < ring.Count(); ++index) {
        writer.AddPacket(ring.At(index));
    }

    auto file = writer.TryFinish();
    REQUIRE(file);
    NamesReader reader;
    REQUIRE(TryReadNetCapture(file.Value(), reader));
    CHECK((reader.tables == 2 && reader.packets == 5));

    struct Ignoring final : public NetCaptureVisitor {
    } ignored;
    for (usize size = 0; size < file.Value().Size(); ++size) {
        CHECK(TryReadNetCapture(file.Value().Slice(0, size), ignored).Error() ==
              ErrorCode::CorruptData);
    }

    // 표의 번호는 1부터 하나씩이다.
    const uint8 chunk[] = {1, 0, 0, 0, 1, 1, 1};
    usize found = 0;
    for (usize at = 0; at + sizeof(chunk) <= file.Value().Size(); ++at) {
        if (IsSame(file.Value().Slice(at, sizeof(chunk)), chunk)) {
            Array<uint8> renumbered(NetAllocator());
            REQUIRE(renumbered.TryAppend(file.Value()));
            renumbered[at] = 2;
            CHECK(TryReadNetCapture(renumbered.View(), ignored).Error() == ErrorCode::CorruptData);
            ++found;
        }
    }

    CHECK(found == 1);

    // 바뀐 byte는 읽히거나 틀린 것이다. 읽힌 것의 자리는 모두 본문 안이다.
    struct InsideReader final : public NetCaptureVisitor {
        void OnNames(uint32 number, Span<const uint8>) noexcept override {
            tables = number;
        }

        void OnPacket(const NetCapturedPacket& packet) noexcept override {
            NetPacketNoteReader notes(packet.notes);
            uint32 offset = 0;
            Span<const uint8> note;
            while (notes.Next(offset, note)) {
                CHECK(offset < packet.body.Size());
            }

            CHECK((!notes.HasFailed() && packet.namesNumber <= tables));
        }

        uint32 tables = 0;
    };
    Array<uint8> changed(NetAllocator());
    REQUIRE(changed.TryAppend(file.Value()));
    for (usize at = 0; at < changed.Size(); ++at) {
        for (const uint8 change : {uint8{1}, uint8{0x80}, uint8{0xFF}}) {
            changed[at] = static_cast<uint8>(changed[at] ^ change);
            InsideReader inside;
            const auto read = TryReadNetCapture(changed.View(), inside);
            CHECK((read || read.Error() == ErrorCode::CorruptData ||
                   read.Error() == ErrorCode::Unsupported));
            changed[at] = static_cast<uint8>(changed[at] ^ change);
        }
    }
}

// 연속 캡처는 표보다 오래 산다. 놓은 표의 자리에 생긴 새 표를 앞의 것으로 알지 않는다.
TEST(NetCaptureNotes_FilesTellReusedAddressesApart) {
    Array<uint8> first(NetAllocator());
    Array<uint8> second(NetAllocator());
    REQUIRE((first.TryPushBack(uint8{1}) && first.TryPushBack(uint8{1})));
    REQUIRE((second.TryPushBack(uint8{2}) && second.TryPushBack(uint8{2})));
    alignas(NetCaptureNames) uint8 place[sizeof(NetCaptureNames)];
    NetCaptureWriter writer;
    writer.Begin({});
    for (Array<uint8>* content : {&first, &second}) {
        auto* names = ::new (static_cast<void*>(place)) NetCaptureNames(Move(*content));
        for (uint64 number = 0; number < 2; ++number) {
            const Noted noted(number);
            NetCapturedPacket packet = noted.packet;
            packet.names = names;
            writer.AddPacket(packet);
        }

        names->~NetCaptureNames();
    }

    struct Tables final : public NetCaptureVisitor {
        void OnNames(uint32 number, Span<const uint8> content) noexcept override {
            CHECK((number == ++count && content.Size() == 2 && content[0] == number));
        }

        void OnPacket(const NetCapturedPacket& packet) noexcept override {
            CHECK(packet.namesNumber == packets++ / 2 + 1);
        }

        uint32 count = 0;
        uint32 packets = 0;
    } tables;
    auto file = writer.TryFinish();
    REQUIRE((file && TryReadNetCapture(file.Value(), tables)));
    CHECK((tables.count == 2 && tables.packets == 4));
}

// 아무 일도 하지 않는 세션이다. 메시지는 모두 받는다.
struct Quiet final : public NetConnectionClient {
    NetFrameOutcome OnMessage(NetConnection&, Span<const uint8>) noexcept override {
        return NetFrameOutcome::Accepted;
    }
};

struct RingCount {
    uint32 noted = 0;  // 쪽지가 있는 보낸 패킷
    uint32 record = 0; // 그 가운데 RecordNote가 있는 것
    uint32 named = 0;
    uint32 cut = 0;
};

RingCount CountNotes(const NetCaptureRing& ring, const NetCaptureNames* names) noexcept {
    RingCount count;
    for (uint32 index = 0; index < ring.Count(); ++index) {
        const NetCapturedPacket packet = ring.At(index);
        CHECK((packet.direction == NetCaptureDirection::Sent || packet.notes.IsEmpty()));
        count.cut += packet.isNotesCut ? 1 : 0;
        count.noted += packet.notes.IsEmpty() ? 0 : 1;
        count.named += packet.names != nullptr && packet.names == names ? 1 : 0;
        NetPacketNoteReader notes(packet.notes);
        uint32 offset = 0;
        Span<const uint8> note;
        while (notes.Next(offset, note)) {
            NetMessageNoteHead head;
            count.record += head.Read(note) && IsSame(note, RecordNote) ? 1 : 0;
        }
    }

    return count;
}

// 실제 연결에서 켜고 끈다. 메시지를 넣은 뒤에 시작한 캡처에도 쪽지가 있다.
TEST(NetCaptureNotes_ConnectionsFollowTheSetting) {
    Quiet server;
    Quiet client;
    NetConnectionBed bed;
    NetConnectionBedDesc desc;
    desc.connection.captureNotes = true;
    REQUIRE(bed.TryInitialize(desc, server, client));
    REQUIRE(bed.TryConnectAll());
    REQUIRE(bed.RunUntil([&]() noexcept { return bed.Server().ConnectionCount() == 1; }, 120));
    bed.Run(30);
    NetConnection* connection = bed.ClientConnection(0);
    REQUIRE((connection != nullptr && connection->WantsMessageNotes()));
    const auto names = NamesOf(1);
    connection->SetCaptureNames(names);
    const uint8 message[4] = {1, 2, 3, 4};
    REQUIRE(connection->TrySendMessage(message, {.note = RecordNote}));
    connection->Capture().SetCapacity(64 << 10);
    bed.Run(10);
    RingCount count = CountNotes(connection->Capture(), names.Get());
    CHECK((count.noted == 1 && count.record == 1 && count.named == 1 && count.cut == 0));

    // 같은 표를 다시 주는 것은 아무 일도 아니고, 다른 표는 넣어 둔 것을 물린다.
    REQUIRE(connection->TrySendMessage(message, {.note = RecordNote}));
    connection->SetCaptureNames(names);
    bed.Run(10);
    CHECK(CountNotes(connection->Capture(), names.Get()).record == 2);
    REQUIRE(connection->TrySendMessage(message, {.note = RecordNote}));
    const auto next = NamesOf(2);
    connection->SetCaptureNames(next);
    bed.Run(10);
    count = CountNotes(connection->Capture(), next.Get());
    CHECK((count.noted == 3 && count.record == 2 && count.named == 1));

    // 만들지 못한 쪽지는 그렇게 적힌다.
    REQUIRE(connection->TrySendMessage(message, {.isNoteCut = true}));
    bed.Run(10);
    count = CountNotes(connection->Capture(), next.Get());
    CHECK((count.noted == 3 && count.cut == 1));

    // 끄면 적지 않고, 버렸다고도 하지 않는다.
    bed.Client(0).SetCaptureNotes(false);
    CHECK(!connection->WantsMessageNotes());
    REQUIRE(connection->TrySendMessage(message, {.note = RecordNote}));
    const uint64 before = connection->Capture().TotalCount();
    bed.Run(10);
    CHECK((connection->Capture().TotalCount() > before && !connection->WantsMessageNotes()));
    count = CountNotes(connection->Capture(), next.Get());
    CHECK((count.noted == 3 && count.cut == 1));

    // 다시 켜면 다음 송신을 기다리지 않고 바로 넣는 메시지부터다.
    bed.Client(0).SetCaptureNotes(true);
    CHECK(connection->WantsMessageNotes());
}

#endif

} // namespace net_capture_notes_tests_file
} // namespace rocks::net::test
