#include <Base/Compiler.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <NetBase/NetBitWriter.h>
#include <NetBase/NetMemory.h>
#include <NetLoad/NetLoadBot.h>
#include <NetReplication/NetReplicationMessages.h>
#include <NetReplication/NetServerLevels.h>
#include <NetSession/NetSessionServer.h>
#include <NetSocket/NetConditionSimulator.h>
#include <NetSocket/NetSocketStats.h>

namespace rocks::net {
namespace {

// 레벨 하나의 보고다. 자리까지 실으면 120 byte쯤이다.
constexpr usize MaxReportBytes = 160;

} // namespace

Result<void> NetLoadBot::TryJoin(const NetLoadBotDesc& desc) noexcept {
    StringBuilder<32> name(NetAllocator());
    if (auto written = name.TryAppendFormat("Bot {}", desc.number); !written) {
        return written;
    }

    NetSessionClientDesc session;
    session.endpoint.socket.memoryNetwork = desc.network;
    session.endpoint.stats.role = NetStatRole::Client;
    session.address = desc.server->Endpoint().LocalAddress();
    session.serverPublicKey = desc.server->Endpoint().PublicKey();
    session.request.schemaHash = desc.server->SchemaHash();
    session.request.contentHash = desc.server->ContentHash();
    session.request.playerName = name.View();
    session.request.platform = NetLocalPlatform();
    if (auto started = session_.TryConnect(Move(session), *this); !started) {
        return started;
    }

#if ROCKS_WITH_NET_SIMULATION
    NetConditionSimulator& simulator = *session_.Endpoint().Simulator();
    simulator.SetSeed(desc.seed + desc.number);
    simulator.SetConditions(desc.conditions);
#else
    if (desc.conditions != NetSimulationConditions{}) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }
#endif

    return Result<void>::Success();
}

Result<void> NetLoadBot::Step(NetTick tick) noexcept {
    if (isClosed_) {
        return Result<void>::Failure(ErrorCode::Destroyed);
    }

    if (auto received = session_.Receive(tick); !received) {
        return Result<void>::Failure(received.Error());
    }

    auto sent = session_.Send(tick);
    return sent ? Result<void>::Success() : Result<void>::Failure(sent.Error());
}

uint64 NetLoadBot::DroppedDatagrams() noexcept {
    return session_.Endpoint().LaneStats().Total(StatSocketSimDropped);
}

void NetLoadBot::OnJoinAccepted(const NetJoinAccepted& accepted) noexcept {
    // 실패하면 서버가 시한으로 내보내고, 그 까닭이 EndReason에 남는다.
    if (session_.TryReportWorldReady()) {
        ReportLevels(accepted.worldNumber);
    }
}

void NetLoadBot::ReportLevels(uint32 worldNumber) noexcept {
    uint8 bytes[8]{};
    NetBitWriter writer{Span<uint8>(bytes)};
    writer.WriteBits(NetLevelReportMessageKind, 8);
    writer.WriteBits(worldNumber & NetWorldEpochMask, 8);
    writer.WriteBool(true);
    writer.WriteBits(0, 16); // 레벨의 수
    writer.AlignToByte();
    (void)session_.Connection()->TrySendMessage(writer.View());
}

bool NetLoadBot::TrySendReport(const NetBitWriter& writer) noexcept {
    NetConnection* const connection = session_.Connection();
    return connection != nullptr && connection->TrySendMessage(writer.View()).IsOk();
}

bool NetLoadBot::TryReportLevel(const NetServerLevels& levels, const Guid& key) noexcept {
    uint8 bytes[MaxReportBytes]{};
    NetBitWriter writer{Span<uint8>(bytes)};
    if (!levels.WriteMatchingReport(key, levelSerial_ + 1, writer) || !TrySendReport(writer)) {
        return false;
    }

    ++levelSerial_;
    return true;
}

bool NetLoadBot::TryReportUnload(const NetServerLevels& levels) noexcept {
    uint8 bytes[MaxReportBytes]{};
    NetBitWriter writer{Span<uint8>(bytes)};
    return levels.WriteUnloadReport(levelSerial_, writer) && TrySendReport(writer);
}

void NetLoadBot::OnSessionClosed(const NetSessionEnd& end) noexcept {
    isClosed_ = true;
    endReason_ = end.reason;
}

NetFrameOutcome NetLoadBot::OnFrame(NetConnection&, NetFrameKind kind,
                                    NetBitReader& reader) noexcept {
    const usize bits = reader.RemainingBits();
    Mix(static_cast<uint64>(kind));
    Mix(bits);
    receivedBytes_ += bits / 8;
    for (usize left = bits; left > 0;) {
        const uint32 taken = left < 32 ? static_cast<uint32>(left) : 32;
        Mix(reader.ReadBits(taken));
        left -= taken;
    }

    return NetFrameOutcome::Accepted;
}

NetFrameOutcome NetLoadBot::OnMessage(NetConnection&, Span<const uint8> message) noexcept {
    Mix(message.Size());
    receivedBytes_ += message.Size();
    for (const uint8 value : message) {
        Mix(value);
    }

    return NetFrameOutcome::Accepted;
}

void NetLoadBot::Mix(uint64 value) noexcept {
    hash_ = (hash_ ^ value) * 0x0000'0100'0000'01b3;
    hash_ ^= hash_ >> 32;
}

} // namespace rocks::net
