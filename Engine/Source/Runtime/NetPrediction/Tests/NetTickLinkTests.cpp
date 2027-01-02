#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Time/GameClock.h>
#include <NetBase/NetMemory.h>
#include <NetPrediction/NetClientTicks.h>
#include <NetPrediction/NetServerTicks.h>
#include <NetTransport/NetFrameReader.h>
#include <Platform/Memory.h>
#include <TestSupport/Test.h>

// Input과 Clock frame, 그것으로 tick을 맞추는 두 쪽의 시험이다(Docs/Design/GameNetworking
// 9.16–9.18절).
namespace rocks::net::test {
namespace net_tick_link_tests_file {

namespace {

constexpr uint64 Ms = 1'000'000;
constexpr uint64 TickNs = 10 * Ms;
constexpr uint64 Second = 1'000 * Ms;
constexpr uint8 Epoch = 0x13; // 아래 4 bit만 간다

// 보낸 패킷 하나다.
struct Packet {
    uint8 bytes[1'200]{};
    usize size = 0;
    NetPacketItem items[4]{};
    usize itemCount = 0;
    uint32 frames = 0;
};

template <class Write>
bool Build(Packet& packet, Write&& write, usize capacity = 64, usize itemLimit = 4) noexcept {
    NetPacketWriter writer(Span<uint8>(packet.bytes, capacity), itemLimit);
    const bool more = write(writer);
    packet.size = writer.Body().Size();
    packet.frames = writer.FrameCount();
    packet.itemCount = writer.Items().Size();
    for (usize index = 0; index < packet.itemCount; ++index) {
        packet.items[index] = writer.Items()[index];
    }

    return more;
}

// 더 쓸 것이 없을 때까지 쓰고 마지막 패킷을 남긴다.
template <class Write>
void BuildLast(Packet& packet, Write&& write) noexcept {
    bool more = true;
    for (uint32 attempt = 0; more && attempt < 8; ++attempt) {
        packet = {};
        more = Build(packet, write);
    }

    CHECK(!more);
}

template <class Read>
NetFrameOutcome Open(const Packet& packet, NetFrameKind kind, Read&& read) noexcept {
    NetFrameReader frames(Span<const uint8>(packet.bytes, packet.size));
    NetFrameView frame;
    NetFrameOutcome outcome = NetFrameOutcome::Accepted;
    while (frames.Next(frame)) {
        CHECK(frame.kind == kind);
        NetBitReader reader(frame.content);
        outcome = read(reader);
    }

    CHECK(!frames.HasFailed());
    return outcome;
}

NetFrameOutcome ToServer(NetServerTicks& server, const Packet& packet, uint64 nowNs) noexcept {
    return Open(packet, NetFrameKind::Input,
                [&](NetBitReader& reader) noexcept { return server.ReadInput(reader, nowNs, {}); });
}

NetFrameOutcome ToClient(NetClientTicks& client, const Packet& packet, uint64 nowNs) noexcept {
    return Open(packet, NetFrameKind::Clock, [&](NetBitReader& reader) noexcept {
        return client.ReadClock(reader, nowNs, nowNs);
    });
}

void Settle(NetClientTicks& client, const Packet& packet, bool delivered,
            uint64 number = 10) noexcept {
    client.OnPacketFate({.number = number,
                         .delivered = delivered,
                         .items = Span<const NetPacketItem>(packet.items, packet.itemCount)});
}

NetClientTicks Client() noexcept {
    return NetClientTicks({.clock = {.tickNs = TickNs}, .worldEpoch = Epoch, .firstPacket = 10});
}

NetServerTicks Server() noexcept {
    return NetServerTicks({.tickNs = TickNs, .worldEpoch = Epoch});
}

// 손으로 쓴 frame 하나를 준다.
template <class Write>
NetFrameOutcome GiveClock(NetClientTicks& client, Write&& write, uint64 nowNs = Second) noexcept {
    uint8 bytes[128]{};
    NetBitWriter writer{Span<uint8>(bytes)};
    write(writer);
    NetBitReader reader(writer.View());
    return client.ReadClock(reader, nowNs, nowNs);
}

template <class Write>
NetFrameOutcome GiveInput(NetServerTicks& server, Write&& write, uint64 nowNs = Second) noexcept {
    uint8 bytes[64]{};
    NetBitWriter writer{Span<uint8>(bytes)};
    write(writer);
    NetBitReader reader(writer.View());
    return server.ReadInput(reader, nowNs, {});
}

// Input 하나가 싣는 것을 (newest, count)로 본다.
bool Carries(const Packet& packet, uint64 newest, uint32 count) noexcept {
    return packet.itemCount == 1 && packet.items[0].first == newest &&
           packet.items[0].second == count;
}

} // namespace

TEST(NetClientTicks_NumbersTheStepsOfTheWorld) {
    NetClientTicks client = Client();
    CHECK((!client.CanStart() && !client.HasStarted() && client.TickAt(7) == NetTick{}));
    CHECK(client.Update(0, 0, Second).held);
    client.OnServerTick(NetTick(100), Second);
    client.OnServerTick(NetTick(99), 2 * Second); // 뒤늦게 온 것은 무시한다
    CHECK((client.CanStart() && client.NewestServerTick() == NetTick(100)));
    // 20 ms가 지났고 왕복이 30 ms다: 100 + 2 + 3 + 1.
    client.Start(30 * Ms, 0, 7, Second + 20 * Ms);
    CHECK((client.HasStarted() && client.TickAt(7) == NetTick(105)));
    CHECK(client.TickAt(8) == NetTick(106));
    CHECK(!client.Update(0, 0, Second).held);

    // 스텝을 많이 돌린 World에서도 번호가 작을 수 있다.
    NetClientTicks late = Client();
    late.OnServerTick(NetTick(3), Second);
    late.Start(0, 0, 1'000'000, Second);
    CHECK((late.TickAt(1'000'000) == NetTick(3) && late.TickAt(1'000'001) == NetTick(4)));
}

TEST(NetClientTicks_SendsEveryTickOnceAndRepeatsWhatMayBeLost) {
    NetClientTicks client = Client();
    client.OnServerTick(NetTick(100), Second);
    client.Start(0, 0, 0, Second);
    Packet packet;
    const auto write = [&](uint64 steps, uint32 redundancy = 3) noexcept {
        client.Advance(steps, 0.0);
        BuildLast(packet, [&](NetPacketWriter& writer) noexcept {
            return client.WriteInput(writer, Second + steps * TickNs, redundancy);
        });
    };

    // 아직 돈 스텝이 없다.
    write(0);
    CHECK(packet.frames == 0);
    write(1);
    CHECK(Carries(packet, 101, 1)); // 시작하기 전의 것은 겹쳐 싣지 않는다
    write(1);
    CHECK(packet.frames == 0); // 새 tick이 없으면 보내지 않는다
    write(3);
    CHECK(Carries(packet, 103, 3));
    write(4);
    CHECK(Carries(packet, 104, 4));
    const Packet upTo104 = packet;
    write(5);
    CHECK(Carries(packet, 105, 4));
    const Packet lost = packet;

    // 104까지 도착했다. 105는 모른다.
    Settle(client, upTo104, true);
    write(6);
    CHECK(Carries(packet, 106, 2));
    Settle(client, lost, false);
    write(7);
    CHECK(Carries(packet, 107, 3));
    // 105를 모르면 도착한 것이 사이에 있어도 이어서 싣는다.
    write(8, 0);
    CHECK(Carries(packet, 108, 1));
    Settle(client, packet, true);
    write(9, 6);
    CHECK(Carries(packet, 109, 5));
    Settle(client, packet, true);
    write(10, 6);
    CHECK(Carries(packet, 110, 1));

    // 앞 월드에서 보낸 패킷의 결말은 이쪽의 것이 아니다.
    Settle(client, packet, true, 9);
    write(11);
    CHECK(Carries(packet, 111, 2));

    // 패킷 하나에 16개까지다. 나머지는 낡은 것부터 다음 패킷에 잇는다.
    const auto next = [&](uint64 steps) noexcept {
        client.Advance(steps, 0.0);
        packet = {};
        return Build(packet, [&](NetPacketWriter& writer) noexcept {
            return client.WriteInput(writer, Second, 3);
        });
    };
    CHECK((next(40) && Carries(packet, 127, 16)));
    CHECK((!next(40) && Carries(packet, 140, 16)));
    write(41, 100);
    CHECK(Carries(packet, 141, 16));

    // 자리가 없으면 다음 패킷에 그대로 쓴다.
    client.Advance(42, 0.0);
    CHECK(Build(
        packet,
        [&](NetPacketWriter& writer) noexcept { return client.WriteInput(writer, Second, 3); }, 4));
    CHECK(packet.frames == 0);
    write(42);
    CHECK(Carries(packet, 142, 4));
    const Packet old = packet;

    // 장부가 가득 찼으면 다음 frame을 기다린다. 같은 패킷의 다른 것을 막지 않는다.
    client.Advance(43, 0.0);
    CHECK(!Build(
        packet,
        [&](NetPacketWriter& writer) noexcept { return client.WriteInput(writer, Second, 3); }, 64,
        0));
    CHECK(packet.frames == 0);
    write(43);
    CHECK(Carries(packet, 143, 4));

    // 기억하는 것보다 오래된 결말은 아무것도 알려 주지 않는다.
    write(106);
    Settle(client, old, true);
    write(107, 1);
    CHECK(Carries(packet, 207, 2));

    // 32 tick보다 낡은 것은 닿아도 쓰지 못하므로 싣지 않는다.
    CHECK((next(200) && Carries(packet, 284, 16)));
    CHECK((!next(200) && Carries(packet, 300, 16)));
}

// 서버가 잰 여유를 손으로 알린다. 보낸 입력은 그 자리에서 재어진다.
struct Told {
    Told() noexcept {
        client.OnServerTick(NetTick(100), Second);
        client.Start(0, 0, 0, Second);
    }

    NetClientTickState Frame(int32 margin, bool paused = false) noexcept {
        now += TickNs;
        client.Advance(++steps, 0.0);
        BuildLast(packet, [&](NetPacketWriter& writer) noexcept {
            return client.WriteInput(writer, now, 0);
        });
        Tell(margin, paused);
        return client.Update(0, 0, now);
    }

    void Tell(int32 margin, bool paused = false) noexcept {
        const uint64 sent = client.TickAt(steps).value;
        CHECK(GiveClock(
                  client,
                  [&](NetBitWriter& bits) noexcept {
                      bits.WriteBits(3, 4);
                      bits.WriteBits(serverTick, 32);
                      bits.WriteBool(paused);
                      bits.WriteBool(false);
                      bits.WriteBool(true);
                      bits.WriteBits(static_cast<uint64>(2'048 + margin * 16), 12);
                      bits.WriteBits(sent, 32);
                  },
                  now) == NetFrameOutcome::Accepted);
    }

    NetClientTicks client = Client();
    Packet packet;
    uint64 now = Second;
    uint64 steps = 0;
    uint64 serverTick = 100;
};

TEST(NetClientTicks_JumpsOverTheTicksItLacks) {
    Told told;
    for (uint32 index = 0; index < 60 && told.client.Counts().jumps == 0; ++index) {
        const uint64 before = told.client.TickAt(told.steps).value;
        (void)told.Frame(-5);
        CHECK(told.client.TickAt(told.steps).value ==
              before + 1 + told.client.Counts().jumpedTicks);
    }

    CHECK((told.client.Counts().jumps == 1 && told.client.Counts().jumpedTicks == 6));
    // 건너뛴 것과 새 스텝의 것을 함께 싣는다.
    (void)told.Frame(1);
    CHECK(Carries(told.packet, told.client.TickAt(told.steps).value, 7));
}

TEST(NetClientTicks_HoldsOnceAndForgetsWhatCameBeforeAPause) {
    Told told;
    CHECK(told.Frame(20).held);
    CHECK(told.client.Update(0, 0, told.now).held);
    CHECK(told.client.Counts().holds == 1);

    // 멈춘 서버를 따르는 동안에는 기다리지 않는다. 멈춤이 풀리면 처음부터 다시 잰다.
    NetClientTickState state = told.Frame(20, true);
    CHECK((state.paused && !state.held));
    state = told.Frame(20, true);
    CHECK((state.paused && !state.held && told.client.Counts().holds == 1));
    told.Tell(20);
    state = told.client.Update(0, 0, told.now);
    CHECK((!state.paused && !state.held));
}

TEST(NetServerTicks_CountsWhatArrives) {
    NetClientTicks client = Client();
    client.OnServerTick(NetTick(100), Second);
    client.Start(0, 0, 0, Second);
    client.Advance(2, 0.0);
    Packet packet;
    CHECK(!Build(packet, [&](NetPacketWriter& writer) noexcept {
        return client.WriteInput(writer, Second, 3);
    }));

    NetServerTicks server = Server();
    // 시작하기 전의 것은 세지 않는다.
    CHECK(ToServer(server, packet, Second) == NetFrameOutcome::Accepted);
    server.Run(NetTick(99), Second, {});
    CHECK((server.Counts().missed == 0 && server.SmallestMargin(Second) == nullptr));
    server.Start(NetTick(100));
    CHECK(ToServer(server, packet, Second) == NetFrameOutcome::Accepted);
    server.Run(NetTick(101), Second + 5 * Ms, {});
    REQUIRE(server.SmallestMargin(Second + 5 * Ms) != nullptr);
    CHECK(server.SmallestMargin(Second + 5 * Ms)->value == 0.5);
    server.Run(NetTick(102), Second + 15 * Ms, {});
    server.Run(NetTick(103), Second + 25 * Ms, {});
    CHECK((server.Counts().missed == 1 && server.Counts().gaps == 0));

    client.Advance(40, 0.0);
    BuildLast(packet, [&](NetPacketWriter& writer) noexcept {
        return client.WriteInput(writer, Second, 3);
    });
    CHECK(ToServer(server, packet, Second) == NetFrameOutcome::Accepted); // 125–140
    CHECK((server.Counts().tooEarly == 16 && server.Counts().late == 0));
    server.Run(NetTick(104), Second + 35 * Ms, {});
    CHECK(GiveInput(server, [](NetBitWriter& bits) noexcept {
              bits.WriteBits(Epoch & 0xF, 4);
              bits.WriteBits(105, 32);
              bits.WriteBits(1, 4);
              bits.WriteBits(0, 2 * 5);
          }) == NetFrameOutcome::Accepted);
    CHECK(server.Counts().late == 1);

    // 다른 월드의 것은 보지 않는다.
    CHECK(GiveInput(server, [](NetBitWriter& bits) noexcept {
              bits.WriteBits(4, 4);
              bits.WriteBits(103, 32);
              bits.WriteBits(0, 4);
              bits.WriteBits(0, 5);
          }) == NetFrameOutcome::Accepted);
    CHECK(server.Counts().late == 1);

    // 첫 사본인지 모를 만큼 낡은 것도 늦은 것이다.
    server.Run(NetTick(300), Second + 45 * Ms, {});
    CHECK(GiveInput(server, [](NetBitWriter& bits) noexcept {
              bits.WriteBits(Epoch & 0xF, 4);
              bits.WriteBits(200, 32);
              bits.WriteBits(0, 4 + 5);
          }) == NetFrameOutcome::Accepted);
    CHECK(server.Counts().late == 2);
}

TEST(NetTickLink_RejectsMalformedFrames) {
    NetServerTicks server = Server();
    const auto input = [&](uint64 newest, uint32 countBits, uint32 extraBits) noexcept {
        return GiveInput(server, [&](NetBitWriter& bits) noexcept {
            bits.WriteBits(3, 4);
            bits.WriteBits(newest, 32);
            bits.WriteBits(countBits, 4);
            for (uint32 entry = 0; entry <= countBits; ++entry) {
                bits.WriteBits(0, 5); // 조각이 없다
            }

            bits.WriteBits(0, extraBits);
        });
    };
    // 시작하기 전에도 틀린 것은 틀린 것이다.
    CHECK(input(1, 0, 0) == NetFrameOutcome::Accepted);
    CHECK(input(16, 15, 0) == NetFrameOutcome::Accepted);
    CHECK(input(0, 0, 0) == NetFrameOutcome::Rejected);
    CHECK(input(15, 15, 0) == NetFrameOutcome::Rejected);
    CHECK(input(50, 0, 8) == NetFrameOutcome::Rejected);
    CHECK(GiveInput(server, [](NetBitWriter& bits) noexcept { bits.WriteBits(1, 32); }) ==
          NetFrameOutcome::Rejected);

    // 조각의 수, 길이, 겹친 자리다.
    const auto pieces = [&](uint32 pieceCount, uint32 slotStep, uint32 length,
                            uint32 bodyBits) noexcept {
        return GiveInput(server, [&](NetBitWriter& bits) noexcept {
            bits.WriteBits(3, 4);
            bits.WriteBits(50, 32);
            bits.WriteBits(0, 4);
            bits.WriteBits(pieceCount, 5);
            for (uint32 piece = 0; piece < pieceCount; ++piece) {
                bits.WriteBits(piece * slotStep, 8);
                bits.WriteBits(length, 10);
                bits.WriteBits(0, bodyBits);
            }
        });
    };
    CHECK(pieces(16, 1, 3, 3) == NetFrameOutcome::Accepted);
    CHECK(pieces(17, 1, 3, 3) == NetFrameOutcome::Rejected);
    CHECK(pieces(2, 0, 3, 3) == NetFrameOutcome::Rejected);
    CHECK(pieces(1, 1, 30, 3) == NetFrameOutcome::Rejected);
    CHECK(pieces(1, 1, 0, 0) == NetFrameOutcome::Accepted);

    NetClientTicks client = Client();
    const auto clock = [&](uint64 tick, bool hasScale, float scale, bool hasMargin,
                           uint64 marginTick, uint32 extraBits) noexcept {
        return GiveClock(client, [&](NetBitWriter& bits) noexcept {
            bits.WriteBits(3, 4);
            bits.WriteBits(tick, 32);
            bits.WriteBool(false);
            bits.WriteBool(hasScale);
            if (hasScale) {
                bits.WriteFloat(scale);
            }

            bits.WriteBool(hasMargin);
            if (hasMargin) {
                bits.WriteBits(2'048, 12);
                bits.WriteBits(marginTick, 32);
            }

            bits.WriteBits(0, extraBits);
        });
    };
    CHECK(clock(0, false, 0.0F, false, 0, 0) == NetFrameOutcome::Rejected);
    CHECK(clock(9, false, 0.0F, true, 0, 0) == NetFrameOutcome::Rejected);
    CHECK(clock(9, false, 0.0F, false, 0, 9) == NetFrameOutcome::Rejected);
    CHECK(clock(9, true, -0.5F, false, 0, 0) == NetFrameOutcome::Rejected);
    CHECK(clock(9, true, 1'000.5F, false, 0, 0) == NetFrameOutcome::Rejected);
    CHECK(clock(9, true, platform::BitCast<float>(uint32{0x7FC00000}), false, 0, 0) ==
          NetFrameOutcome::Rejected);
    CHECK(!client.CanStart());
    CHECK(clock(9, true, 1'000.0F, true, 1, 0) == NetFrameOutcome::Accepted);
    CHECK(client.NewestServerTick() == NetTick(9));
}

TEST(NetTickLink_ClockFollowsThePauseAndTheTimeScale) {
    NetServerTicks server = Server();
    NetClientTicks client = Client();
    Packet packet;
    const auto write = [&](uint64 nowNs) noexcept {
        packet = {};
        CHECK(!Build(packet, [&](NetPacketWriter& writer) noexcept {
            return server.WriteClock(writer, nowNs, 50 * Ms);
        }));
        return packet.frames == 1;
    };
    // 아직 돌린 tick이 없으면 알릴 것이 없다.
    CHECK(!write(Second));
    server.SetState(NetTick(100), false, 1.0F);
    CHECK(Build(
        packet,
        [&](NetPacketWriter& writer) noexcept { return server.WriteClock(writer, Second, 0); }, 4));
    CHECK(write(Second));
    CHECK(ToClient(client, packet, Second) == NetFrameOutcome::Accepted);
    CHECK((client.NewestServerTick() == NetTick(100) && !client.Update(0, 0, Second).paused));
    // 간격마다 한 번이다.
    CHECK(!write(Second + 49 * Ms));
    CHECK(write(Second + 50 * Ms));
    CHECK(!write(Second + 51 * Ms));

    // 바뀐 것은 기다리지 않는다.
    server.SetState(NetTick(105), true, 1.0F);
    CHECK(write(Second + 52 * Ms));
    const Packet paused = packet;
    CHECK(ToClient(client, packet, Second + 52 * Ms) == NetFrameOutcome::Accepted);
    CHECK(client.Update(0, 0, Second).paused);
    CHECK(!write(Second + 53 * Ms));
    server.SetState(NetTick(106), false, 0.5F);
    CHECK(write(Second + 54 * Ms));
    CHECK(ToClient(client, packet, Second + 54 * Ms) == NetFrameOutcome::Accepted);
    NetClientTickState state = client.Update(0, 0, Second);
    CHECK((!state.paused && state.timeScale == 0.5F));
    // 낡은 것과 다른 월드의 것은 보지 않는다.
    CHECK(ToClient(client, paused, Second) == NetFrameOutcome::Accepted);
    CHECK(GiveClock(client, [](NetBitWriter& bits) noexcept {
              bits.WriteBits(4, 4);
              bits.WriteBits(900, 32);
              bits.WriteBool(true);
              bits.WriteBits(0, 2);
          }) == NetFrameOutcome::Accepted);
    state = client.Update(0, 0, Second);
    CHECK((!state.paused && state.timeScale == 0.5F));
    CHECK(client.NewestServerTick() == NetTick(106));

    // 배율이 절반이면 tick은 20 ms다: 40 ms가 지났고 왕복이 20 ms면 106 + 2 + 1 + 1.
    client.Start(20 * Ms, 0, 0, Second + 94 * Ms);
    CHECK(client.TickAt(1) == NetTick(110));

    // 서버도 그 길이로 잰다.
    server.Start(NetTick(106));
    CHECK(GiveInput(server, [](NetBitWriter& bits) noexcept {
              bits.WriteBits(3, 4);
              bits.WriteBits(107, 32);
              bits.WriteBits(0, 4);
              bits.WriteBits(0, 5);
          }) == NetFrameOutcome::Accepted);
    server.Run(NetTick(107), Second + 20 * Ms, {});
    REQUIRE(server.SmallestMargin(Second + 20 * Ms) != nullptr);
    CHECK(math::Abs(server.SmallestMargin(Second + 20 * Ms)->value - 1.0) < 1.0e-6);
    // 바뀌면 앞서 잰 것을 버린다. 배율 0은 길이를 바꾸지 않는다.
    server.SetState(NetTick(107), false, 0.0F);
    CHECK(server.SmallestMargin(Second + 20 * Ms) == nullptr);
    CHECK(write(Second + 60 * Ms));
    CHECK(ToClient(client, packet, Second + 60 * Ms) == NetFrameOutcome::Accepted);
    CHECK((client.Update(0, 0, Second).timeScale == 0.0F && !client.Update(0, 0, Second).held));
}

// 구성은 상대가 받을 때까지 되풀이해 가고, 그 뒤로는 번호만 간다.
TEST(NetTickLink_TellsTheLayoutUntilItArrives) {
    NetServerTicks server({.tickNs = TickNs, .worldEpoch = Epoch, .firstPacket = 5});
    NetClientTicks client = Client();
    server.SetState(NetTick(100), false, 1.0F);
    uint64 now = Second;
    Packet packet;
    const auto write = [&](usize ledger = 8) noexcept {
        packet = {};
        CHECK(!Build(
            packet,
            [&](NetPacketWriter& writer) noexcept {
                return server.WriteClock(writer, now, 50 * Ms);
            },
            1'200, ledger));
        return packet.frames == 1;
    };
    const auto settle = [&](const Packet& sent, bool delivered, uint64 number) noexcept {
        server.OnPacketFate({.number = number,
                             .delivered = delivered,
                             .items = Span<const NetPacketItem>(sent.items, sent.itemCount)});
    };
    // 묶음이 없었으면 아무것도 싣지 않는다.
    server.SetLayout({});
    CHECK((write() && packet.itemCount == 0));
    const usize plainSize = packet.size;

    NetControlMember members[NetMaxInputMembers];
    for (uint32 index = 0; index < NetMaxInputMembers; ++index) {
        members[index] = {
            .slot = static_cast<uint8>(250 + index),
            .input = static_cast<uint16>(65'535 - index),
            .object = {.object = NetObjectId(NetObjectId::MaxIndex - index, 9),
                       .part = index % 2 == 0 ? index : NetObjectReference::AddedPart + index}};
    }

    const Span<const NetControlMember> all(members);
    server.SetLayout(all);
    CHECK((write() && packet.itemCount == 1)); // 간격을 기다리지 않는다
    const Packet first = packet;
    server.SetLayout(all);
    CHECK(!write());
    settle(first, false, 20);
    CHECK((write() && packet.itemCount == 1));
    CHECK(ToClient(client, packet, now) == NetFrameOutcome::Accepted);
    CHECK((client.LayoutRevision() == 1 && client.Layout().count == NetMaxInputMembers));
    for (uint32 index = 0; index < NetMaxInputMembers; ++index) {
        CHECK(client.Layout().members[index] == members[index]);
    }

    now += 50 * Ms;
    CHECK((write() && packet.itemCount == 1)); // 아직 확인되지 않았다
    settle(packet, true, 4);                   // 앞 월드의 결말이다
    now += 50 * Ms;
    CHECK((write() && packet.itemCount == 1));
    CHECK(ToClient(client, packet, now) == NetFrameOutcome::Accepted);
    CHECK(client.LayoutRevision() == 1); // 같은 것이다
    settle(packet, true, 22);
    settle(first, false, 20);
    CHECK(!write());
    now += 50 * Ms;
    CHECK((write() && packet.itemCount == 0 && packet.size == plainSize + 2));
    CHECK(ToClient(client, packet, now) == NetFrameOutcome::Accepted);
    CHECK(client.Layout().count == NetMaxInputMembers);

    // 수가 같아도 대상이 다르면 다른 구성이다.
    members[3].object.part += 1;
    server.SetLayout(all);
    CHECK((write() && packet.itemCount == 1));
    CHECK(ToClient(client, packet, now) == NetFrameOutcome::Accepted);
    CHECK((client.LayoutRevision() == 2 && client.Layout().members[3] == members[3]));
    settle(packet, true, 23);

    // 차례도 구성이다. 장부에 자리가 없으면 다음 Clock에 싣는다.
    const NetControlMember swapped[] = {members[1], members[0]};
    server.SetLayout(Span<const NetControlMember>(swapped));
    CHECK((write(0) && packet.itemCount == 0));
    CHECK(ToClient(client, packet, now) == NetFrameOutcome::Accepted);
    CHECK(client.LayoutRevision() == 2);
    CHECK((write() && packet.itemCount == 1));
    const Packet two = packet;
    settle(first, true, 23); // 앞 구성의 것이 이제 확인됐다
    now += 50 * Ms;
    CHECK((write() && packet.itemCount == 1));

    // 묶음이 없어진 것도 닿을 때까지 알린다. 낡은 구성이 뒤에 와도 되돌리지 않는다.
    server.SetLayout({});
    CHECK((write() && packet.itemCount == 1));
    CHECK(ToClient(client, packet, now) == NetFrameOutcome::Accepted);
    CHECK((client.LayoutRevision() == 3 && client.Layout().count == 0));
    CHECK(ToClient(client, two, now) == NetFrameOutcome::Accepted);
    CHECK((client.LayoutRevision() == 3 && client.Layout().count == 0));
    settle(packet, true, 30);
    now += 50 * Ms;
    CHECK((write() && packet.itemCount == 0 && packet.size == plainSize));

    // 번호가 한 바퀴 돌아도 새것을 안다.
    for (uint32 change = 0; change < 300; ++change) {
        server.SetLayout(Span<const NetControlMember>(members, 1 + change % 2));
        CHECK(write());
        CHECK(ToClient(client, packet, now) == NetFrameOutcome::Accepted);
        CHECK(client.LayoutRevision() == 4 + change);
    }
}

// 구성을 실은 Clock보다 뒤에 나간 Clock이 먼저 와도 구성을 버리지 않는다. 서버는 닿은 것으로 센다.
TEST(NetTickLink_KeepsALayoutThatIsOvertaken) {
    NetServerTicks server = Server();
    NetClientTicks client = Client();
    uint64 now = Second;
    const auto write = [&](uint64 tick, uint32 count, usize ledger) noexcept {
        now += 50 * Ms;
        NetControlMember members[2];
        members[0] = {.slot = 1, .object = {.object = NetObjectId(4, 1)}};
        members[1] = {.slot = 2, .object = {.object = NetObjectId(5, 1)}};
        server.SetState(NetTick(tick), false, 1.0F);
        server.SetLayout(Span<const NetControlMember>(members, count));
        Packet packet;
        CHECK(!Build(
            packet,
            [&](NetPacketWriter& writer) noexcept {
                return server.WriteClock(writer, now, 50 * Ms);
            },
            1'200, ledger));
        CHECK(packet.frames == 1);
        return packet;
    };
    const Packet older = write(100, 1, 8);
    const Packet carrying = write(101, 2, 8);
    const Packet again = write(102, 2, 8);
    const Packet bare = write(103, 2, 0);
    CHECK((carrying.itemCount == 1 && bare.itemCount == 0));
    CHECK(ToClient(client, bare, now) == NetFrameOutcome::Accepted);
    CHECK((client.LayoutRevision() == 0 && client.Layout().count == 0));
    CHECK(ToClient(client, carrying, now) == NetFrameOutcome::Accepted);
    CHECK((client.LayoutRevision() == 1 && client.Layout().count == 2));
    CHECK(ToClient(client, older, now) == NetFrameOutcome::Accepted);
    CHECK((client.LayoutRevision() == 1 && client.Layout().count == 2));

    CHECK(ToClient(client, again, now) == NetFrameOutcome::Accepted);
    CHECK(client.LayoutRevision() == 1); // 다시 알린 같은 것이다

    // 닿지 못한 동안 번호가 반 바퀴 넘게 돌았다.
    for (uint64 change = 0; change < 200; ++change) {
        (void)write(104 + change, 1 + static_cast<uint32>(change % 2), 8);
    }

    CHECK(ToClient(client, write(400, 1, 8), now) == NetFrameOutcome::Accepted);
    CHECK((client.LayoutRevision() == 2 && client.Layout().count == 1));
    // 번호만 보면 새것으로 보이는 아주 낡은 것이다.
    CHECK(ToClient(client, carrying, now) == NetFrameOutcome::Accepted);
    CHECK((client.LayoutRevision() == 2 && client.Layout().count == 1));
}

// 조종하는 것이 있으면 송신마다 알리고, 상태가 완전한지를 tick과 함께 전한다.
TEST(NetTickLink_ReportsWhatThePacketHolds) {
    NetServerTicks server = Server();
    NetClientTicks client = Client();
    Packet packet;
    const auto write = [&](uint64 tick, bool isComplete) noexcept {
        server.SetState(NetTick(tick), false, 1.0F);
        packet = {};
        CHECK(!Build(packet, [&](NetPacketWriter& writer) noexcept {
            return server.WriteClock(writer, Second, 50 * Ms, isComplete);
        }));
        return packet.frames == 1;
    };
    CHECK(write(100, true));
    CHECK(ToClient(client, packet, Second) == NetFrameOutcome::Accepted);
    CHECK(client.NewestServerTick() == NetTick(100));
    CHECK(!client.Control().tick.IsValid()); // 조종하는 것이 없다
    CHECK(!write(101, true));                // 간격을 기다린다
    const NetControlMember member{.slot = 1, .object = {.object = NetObjectId(4, 1)}};
    server.SetLayout(Span<const NetControlMember>(&member, 1));
    CHECK(server.IsClockDue(Second, 50 * Ms));
    CHECK(write(102, true));
    CHECK(!server.IsClockDue(Second, 50 * Ms)); // 송신마다 한 번이다
    const Packet complete = packet;
    CHECK(ToClient(client, complete, Second) == NetFrameOutcome::Accepted);
    CHECK((client.Control().tick == NetTick(102) && client.Control().isComplete));
    CHECK((client.Control().version == client.Layout().version && !client.Control().usedInput));
    CHECK(write(103, false));
    CHECK(ToClient(client, packet, Second) == NetFrameOutcome::Accepted);
    CHECK((client.Control().tick == NetTick(103) && !client.Control().isComplete));
    CHECK(ToClient(client, complete, Second) == NetFrameOutcome::Accepted);
    CHECK((client.Control().tick == NetTick(103) && !client.Control().isComplete)); // 낡은 것이다
    server.SetLayout({});
    CHECK(write(104, true));
    CHECK(ToClient(client, packet, Second) == NetFrameOutcome::Accepted);
    CHECK(!client.Control().isComplete);
}

// 남겨 둔 자리에는 가장 큰 Clock도 들어간다.
TEST(NetServerTicks_KnowsHowBigAClockGets) {
    NetServerTicks server = Server();
    NetControlMember members[NetMaxInputMembers];
    for (uint32 index = 0; index < NetMaxInputMembers; ++index) {
        members[index] = {.slot = static_cast<uint8>(index),
                          .object = {.object = NetObjectId(NetObjectId::MaxIndex - index, 9),
                                     .part = NetObjectReference::AddedPart + index}};
    }

    server.SetState(NetTick(100), false, 0.5F);
    for (const uint32 count : {uint32{0}, uint32{1}, NetMaxInputMembers}) {
        server.SetLayout(Span<const NetControlMember>(members, count));
        uint8 bytes[512]{};
        NetPacketWriter writer(Span<uint8>(bytes, server.MostClockBytes()), 4);
        CHECK(!server.WriteClock(writer, Second + count * Second, 0));
    }
}

TEST(NetClientTicks_RejectsABrokenLayout) {
    NetClientTicks client = Client();
    const auto give = [&](uint32 count, uint32 written, uint8 second, bool isNull) noexcept {
        return GiveClock(client, [&](NetBitWriter& bits) noexcept {
            bits.WriteBits(3, 4);
            bits.WriteBits(50, 32);
            bits.WriteBits(0, 3); // 멈춤, 배율, 여유
            bits.WriteBool(true);
            bits.WriteBits(1, 8);
            bits.WriteBool(true);
            bits.WriteBits(count, 5);
            for (uint32 index = 0; index < written; ++index) {
                bits.WriteBits(index == 1 ? second : 7 + index, 8);
                bits.WriteBits(0, 16);
                WriteObjectReference(bits,
                                     isNull ? NetObjectReference{}
                                            : NetObjectReference{.object = NetObjectId(4, 1)},
                                     NetObjectId::IndexBits);
            }

            bits.WriteBits(0, 2); // 완전한지, 입력을 썼는지
        });
    };
    CHECK(give(17, 17, 8, false) == NetFrameOutcome::Rejected);
    CHECK(give(2, 2, 7, false) == NetFrameOutcome::Rejected);
    CHECK(give(1, 1, 8, true) == NetFrameOutcome::Rejected);
    CHECK(give(3, 2, 8, false) == NetFrameOutcome::Rejected); // 모자란다
    CHECK((client.LayoutRevision() == 0 && !client.CanStart()));
    CHECK(give(2, 2, 8, false) == NetFrameOutcome::Accepted);
    CHECK((client.LayoutRevision() == 1 && client.Layout().Members()[1].slot == 8));
}

// 멈춘 서버에 들어오면 멈춘 동안 지난 시간을 더하지 않는다.
TEST(NetClientTicks_StartsAtAPausedServer) {
    NetServerTicks server = Server();
    server.SetState(NetTick(100), true, 1.0F);
    NetClientTicks client = Client();
    Packet packet;
    CHECK(!Build(packet, [&](NetPacketWriter& writer) noexcept {
        return server.WriteClock(writer, Second, 0);
    }));
    CHECK(ToClient(client, packet, Second) == NetFrameOutcome::Accepted);
    client.Start(30 * Ms, 0, 0, 60 * Second);
    CHECK(client.TickAt(1) == NetTick(104));
}

// 서버가 잰 여유가 1/16 tick 안에서 그대로 간다.
TEST(NetTickLink_TheMarginSurvivesTheWire) {
    for (const int64 early : {-5'000, -320, -7, 0, 9, 158}) {
        NetServerTicks server = Server();
        NetClientTicks client = Client();
        client.OnServerTick(NetTick(1), Second);
        client.Start(0, 0, 0, Second);
        client.Advance(1, 0.0);
        Packet input;
        CHECK(!Build(input, [&](NetPacketWriter& writer) noexcept {
            return client.WriteInput(writer, 100 * Second, 0);
        }));
        const uint64 arrival = 100 * Second;
        const auto run = static_cast<uint64>(static_cast<int64>(arrival) + early * int64{Ms});
        server.Start(NetTick(1));
        if (early >= 0) {
            CHECK(ToServer(server, input, arrival) == NetFrameOutcome::Accepted);
            server.Run(NetTick(2), run, {});
        } else {
            server.Run(NetTick(2), run, {});
            CHECK(ToServer(server, input, arrival) == NetFrameOutcome::Accepted);
        }

        const uint64 now = math::Max(arrival, run);
        server.SetState(NetTick(2), false, 1.0F);
        Packet clock;
        CHECK(!Build(clock, [&](NetPacketWriter& writer) noexcept {
            return server.WriteClock(writer, now, 0);
        }));
        CHECK(ToClient(client, clock, arrival) == NetFrameOutcome::Accepted);
        (void)client.Update(0, 0, arrival);
        const double wanted = math::Max(static_cast<double>(early) / 10.0, -64.0);
        CHECK((client.ExpectedMargin() <= wanted + 1.0e-6 &&
               client.ExpectedMargin() > wanted - 0.0626));
    }
}

// 진짜 frame으로 둘을 잇는다. 패킷을 잃고, 서버가 멈췄다 풀리고, 지연이 크게 늘어도 입력이 다시
// 제때 온다.
TEST(NetTickLink_KeepsInputsOnTimeThroughLossPauseAndDelay) {
    struct Sent {
        uint64 arrivalNs = 0;
        Packet packet{};
    };

    NetServerTicks server = Server();
    NetClientTicks client = Client();
    Array<Sent> up(NetAllocator());
    Array<Sent> down(NetAllocator());
    GameClock world;
    REQUIRE(world.SetPolicy({.fixedStepSeconds = 0.01}));
    world.SetFixedAccumulationHeld(true);
    NetTick serverTick(500);
    server.Start(serverTick);
    uint64 now = Second;
    uint64 delay = 30 * Ms;
    uint32 packets = 0;
    bool paused = false;
    uint64 pausedSteps = 0;
    const auto run = [&](uint64 length) noexcept {
        for (const uint64 end = now + length; now < end; now += Ms) {
            for (const Sent& sent : up) {
                if (sent.arrivalNs == now) {
                    CHECK(ToServer(server, sent.packet, now) == NetFrameOutcome::Accepted);
                }
            }

            for (const Sent& sent : down) {
                if (sent.arrivalNs == now) {
                    CHECK(ToClient(client, sent.packet, now) == NetFrameOutcome::Accepted);
                }
            }

            if (now % (10 * Ms) == 0) {
                if (!paused) {
                    ++serverTick;
                    server.Run(serverTick, now, {});
                }

                server.SetState(serverTick, paused, 1.0F);
                Sent sent{.arrivalNs = now + delay};
                CHECK(!Build(sent.packet, [&](NetPacketWriter& writer) noexcept {
                    return server.WriteClock(writer, now, 50 * Ms);
                }));
                if (sent.packet.frames != 0 && ++packets % 10 != 0) {
                    CHECK(down.TryPushBack(sent));
                }
            }

            if (now % (7 * Ms) == 0) {
                if (client.CanStart() && !client.HasStarted()) {
                    client.Start(2 * delay, 0, world.FixedStepCount(), now);
                }

                const auto plan = world.Advance(0.007);
                REQUIRE(plan);
                pausedSteps += paused && world.IsNetPaused() ? plan.Value().fixedSteps : 0;
                client.Advance(world.FixedStepCount(), plan.Value().interpolationAlpha);
                Sent sent{.arrivalNs = now + delay};
                CHECK(!Build(sent.packet, [&](NetPacketWriter& writer) noexcept {
                    return client.WriteInput(writer, now, 3);
                }));
                const bool lost = ++packets % 10 == 0;
                Settle(client, sent.packet, !lost);
                if (sent.packet.frames != 0 && !lost) {
                    CHECK(up.TryPushBack(sent));
                }

                const NetClientTickState next = client.Update(2 * delay, 0, now);
                REQUIRE(world.SetFixedAccumulationScale(next.scale));
                world.SetFixedAccumulationHeld(next.held);
                world.SetNetPaused(next.paused);
            }
        }
    };

    run(5 * Second);
    const uint64 missed = server.Counts().missed;
    run(5 * Second);
    CHECK((server.Counts().missed == missed && client.Counts().jumps == 0));

    paused = true;
    run(3 * Second);
    CHECK((world.IsNetPaused() && pausedSteps == 0));
    paused = false;
    run(Second);
    CHECK(!world.IsNetPaused());
    const uint64 resumed = server.Counts().missed;
    run(5 * Second);
    CHECK((server.Counts().missed == resumed && client.Counts().jumps == 0));
    CHECK(client.Counts().holds == 0);

    // 멈춘다는 알림을 잃으면 클라이언트가 몇 tick 더 간다. 그만큼을 천천히 되돌린다.
    run(10 * Second);
    REQUIRE(server.SmallestMargin(now) != nullptr);
    CHECK(server.SmallestMargin(now)->value < 2.5);
    delay = 130 * Ms;
    run(3 * Second);
    CHECK((client.Counts().jumps >= 1 && client.Counts().jumpedTicks >= 5));
    const uint64 slower = server.Counts().missed;
    run(5 * Second);
    CHECK(server.Counts().missed == slower);
    REQUIRE(server.SmallestMargin(now) != nullptr);
    CHECK(server.SmallestMargin(now)->value < 6.0);

    delay = 30 * Ms;
    run(3 * Second);
    CHECK(client.Counts().holds >= 1);
    const uint64 faster = server.Counts().missed;
    run(5 * Second);
    CHECK(server.Counts().missed == faster);
}

// 클라이언트만 오래 멈췄으면 건너뛰기로 따라잡지 않고 tick을 다시 놓는다.
TEST(NetClientTicks_StartsAnewWhenFarBehind) {
    NetClientTicks client = Client();
    client.OnServerTick(NetTick(100), Second);
    client.Start(0, 0, 0, Second);
    uint64 steps = 0;
    Packet packet;
    const auto frame = [&](uint64 nowNs, uint64 serverTick, int32 margin) noexcept {
        client.Advance(++steps, 0.0);
        packet = {};
        CHECK(!Build(packet, [&](NetPacketWriter& writer) noexcept {
            return client.WriteInput(writer, nowNs, 3);
        }));
        const uint64 sent = client.TickAt(steps).value;
        CHECK(GiveClock(
                  client,
                  [&](NetBitWriter& bits) noexcept {
                      bits.WriteBits(3, 4);
                      bits.WriteBits(serverTick, 32);
                      bits.WriteBits(0, 2);
                      bits.WriteBool(true);
                      bits.WriteBits(static_cast<uint64>(2'048 + margin * 16), 12);
                      bits.WriteBits(sent, 32);
                  },
                  nowNs) == NetFrameOutcome::Accepted);
        (void)client.Update(30 * Ms, 0, nowNs);
    };
    uint64 now = Second;
    uint64 serverTick = 1'000;
    for (uint32 index = 0; index < 60 && client.Counts().restarts == 0; ++index) {
        now += TickNs;
        frame(now, ++serverTick, -64);
    }

    // 서버의 지금 tick에 왕복 3과 여유 1을 더한 것이 다음 스텝이다.
    CHECK((client.Counts().restarts == 1 && client.Counts().jumps == 0));
    CHECK(client.ExpectedMargin() == 0.0); // 앞서 잰 것은 잊는다
    CHECK(client.TickAt(steps + 1) == NetTick(serverTick + 4));
    CHECK(client.TickAt(steps) == NetTick(serverTick + 3));
    // 그사이의 입력은 싣지 않는다.
    now += TickNs;
    frame(now, ++serverTick, 1);
    CHECK(Carries(packet, serverTick + 3, 1));
    CHECK(client.Counts().restarts == 1);
}

// 서버의 tick을 오래 듣지 못했어도 번호는 줄지 않는다.
TEST(NetClientTicks_NeverStartsAnewInThePast) {
    Told told;
    told.steps = 1'000;
    for (uint32 index = 0; index < 60 && told.client.Counts().restarts == 0; ++index) {
        (void)told.Frame(-64);
    }

    CHECK(told.client.Counts().restarts == 1);
    CHECK(told.client.TickAt(told.steps + 1) == NetTick(100 + told.steps + 1));
}

// 거의 멈춘 배율도 셀 수 있는 길이가 된다.
TEST(NetTickLink_TakesAnyTimeScale) {
    NetClientTicks client = Client();
    CHECK(GiveClock(client, [](NetBitWriter& bits) noexcept {
              bits.WriteBits(3, 4);
              bits.WriteBits(9, 32);
              bits.WriteBits(0b10, 2);
              bits.WriteFloat(1.0e-30F);
              bits.WriteBool(false);
          }) == NetFrameOutcome::Accepted);
    client.Start(30 * Ms, 30 * Ms, 0, Second);
    CHECK(client.TickAt(1) == NetTick(11));
    NetServerTicks server = Server();
    server.SetState(NetTick(9), false, 1.0e-30F);
    server.Start(NetTick(9));
    server.Run(NetTick(10), Second, {});
    CHECK(server.Counts().missed == 1);
}

// 보고 사이가 창보다 길면 클라이언트가 모두 낡은 것으로 본다.
TEST(NetServerTicks_ReportsAtLeastTwiceAWindow) {
    NetServerTicks server = Server();
    server.SetState(NetTick(9), false, 1.0F);
    const auto writes = [&](uint64 nowNs) noexcept {
        Packet packet;
        CHECK(!Build(packet, [&](NetPacketWriter& writer) noexcept {
            return server.WriteClock(writer, nowNs, Second);
        }));
        return packet.frames == 1;
    };
    CHECK(writes(Second));
    CHECK(!writes(Second + 124 * Ms));
    CHECK(writes(Second + 125 * Ms));
}

} // namespace net_tick_link_tests_file
} // namespace rocks::net::test
