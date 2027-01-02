#include <Base/Compiler.h>
#include <Core/Move.h>
#include <NetBase/NetBitWriter.h>
#include <NetBase/NetTime.h>
#include <NetBots/NetBot.h>
#include <NetReplication/NetReplicationMessages.h>
#include <NetSocket/NetConditionSimulator.h>
#include <NetSocket/NetSocketStats.h>

namespace rocks::net {
namespace {

// 봇이 패킷에 적는 항목은 이것 하나다.
constexpr uint32 ProbeItem = 1;

} // namespace

NetBot::NetBot() noexcept = default;

NetBot::~NetBot() noexcept = default;

Result<void> NetBot::TryJoin(NetSessionClientDesc session, const NetBotDesc& desc) noexcept {
#if !ROCKS_WITH_NET_SIMULATION
    if (desc.conditions != NetSimulationConditions{}) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }
#endif

    // 한 프로세스에서 수백 개가 돈다. 이력은 아무도 읽지 않고, Trace에서는 서로 덮는다.
    session.endpoint.stats.historyCount = 0;
    session.endpoint.stats.usesTrace = false;
    levels_ = desc.levels;
    feed_ = desc.feed;
    probeNs_ = NetMsToNs(desc.probeMs);
    if (auto started = session_.TryConnect(Move(session), *this); !started) {
        return started;
    }

#if ROCKS_WITH_NET_SIMULATION
    NetConditionSimulator& simulator = *session_.Endpoint().Simulator();
    simulator.SetSeed(desc.seed);
    simulator.SetConditions(desc.conditions);
#endif

    return Result<void>::Success();
}

Result<void> NetBot::Step(NetTick tick) noexcept {
    if (isClosed_) {
        return Result<void>::Failure(ErrorCode::Destroyed);
    }

    stepNs_ = session_.Endpoint().NowNs();
    if (auto received = session_.Receive(tick); !received) {
        return Result<void>::Failure(received.Error());
    }

    AdvanceLevels();
    auto sent = session_.Send(tick);
    return sent ? Result<void>::Success() : Result<void>::Failure(sent.Error());
}

void NetBot::FollowLevels(SharedPtr<const NetLevelRoster> roster) noexcept {
    if (levels_ == NetBotLevels::None || !roster || !roster->isComplete || roster == roster_) {
        return;
    }

    // 다른 월드의 것이면 쓰기 앞에서 거른다. 접속하기 전에 온 것도 있기 때문이다.
    roster_ = Move(roster);
    isPlanStale_ = true;
}

uint64 NetBot::DroppedDatagrams() noexcept {
    return session_.Endpoint().LaneTotal(StatSocketSimDropped);
}

void NetBot::OnJoinAccepted(const NetJoinAccepted&) noexcept {
    if (levels_ != NetBotLevels::None) {
        return; // 명단이 오면 월드를 다 올린 것으로 한다
    }

    // 실패하면 서버가 시한으로 내보내고, 그 까닭이 EndReason에 남는다.
    if (session_.TryReportWorldReady()) {
        uint8 bytes[NetLevelReportBytes]{};
        NetBitWriter writer{Span<uint8>(bytes)};
        isReadySent_ = WriteLevelsReadyReport(WorldNumber(), writer) && TrySend(writer);
    }
}

void NetBot::OnSessionClosed(const NetSessionEnd& end) noexcept {
    isClosed_ = true;
    endReason_ = end.reason;
}

bool NetBot::TrySend(const NetBitWriter& writer) noexcept {
    NetConnection* const connection = session_.Connection();
    // 대기열이 넘치면 연결이 닫힌다. 자리가 없으면 넣지 않고 다음 tick에 다시 한다.
    return connection != nullptr && writer.View().Size() <= connection->MessageRoom().now &&
           connection->TrySendMessage(writer.View()).IsOk();
}

bool NetBot::TryReportLoaded(const NetLevelRosterItem& level) noexcept {
    if (session_.Accepted() == nullptr || loaded_.Contains(level.key) ||
        !loaded_.Reserve(loaded_.Count() + 1)) {
        return false;
    }

    uint8 bytes[NetLevelReportBytes]{};
    NetBitWriter writer{Span<uint8>(bytes)};
    if (!WriteLevelLoadedReport(WorldNumber(), levelSerial_ + 1, level, writer) ||
        !TrySend(writer)) {
        return false;
    }

    // 자리는 앞에서 잡았다.
    (void)loaded_.Insert(Guid(level.key), Loaded{.serial = ++levelSerial_,
                                                 .memberCount = level.memberCount,
                                                 .rosterHash = level.rosterHash,
                                                 .seen = planCount_});
    return true;
}

bool NetBot::TryReportUnloaded(const Guid& key) noexcept {
    const Loaded* const found = loaded_.Find(key);
    if (session_.Accepted() == nullptr || found == nullptr) {
        return false;
    }

    uint8 bytes[NetLevelReportBytes]{};
    NetBitWriter writer{Span<uint8>(bytes)};
    if (!WriteLevelUnloadedReport(WorldNumber(), found->serial, writer) || !TrySend(writer)) {
        return false;
    }

    loaded_.Erase(key);
    return true;
}

bool NetBot::TryPlanLevels() noexcept {
    work_.Clear();
    workDone_ = 0;
    skippedLevels_ = 0;
    ++planCount_;
    const Array<NetLevelRosterItem>& levels = roster_->levels;
    if (!work_.TryReserve(loaded_.Count() + levels.Size())) {
        return false;
    }

    const auto wants = [this](const NetLevelRosterItem& level) noexcept {
        return levels_ == NetBotLevels::All || level.isPersistent;
    };
    for (const NetLevelRosterItem& level : levels) {
        Loaded* const loaded = wants(level) ? loaded_.Find(level.key) : nullptr;
        // 서버가 같은 레벨을 다른 내용으로 다시 올렸으면 이쪽도 다시 올린다.
        if (loaded != nullptr && !loaded->isReloadAsked &&
            loaded->memberCount == level.memberCount && loaded->rosterHash == level.rosterHash) {
            loaded->seen = planCount_;
        }
    }

    // 내리는 것이 먼저다. 같은 레벨을 두 번 올렸다고 하면 서버가 연결을 닫는다. 자리는 앞에서
    // 잡았다.
    usize kept = 0;
    loaded_.ForEach([&](const Guid& key, const Loaded& loaded) noexcept {
        if (loaded.seen == planCount_) {
            ++kept;
        } else {
            (void)work_.TryPushBack(Work{.key = key});
        }
    });
    for (usize index = 0; index < levels.Size(); ++index) {
        const Loaded* const loaded = loaded_.Find(levels[index].key);
        if (loaded != nullptr && loaded->seen == planCount_) {
            continue;
        }

        if (!wants(levels[index]) || kept == NetMaxLoadedLevels) {
            ++skippedLevels_;
            continue;
        }

        ++kept;
        (void)work_.TryPushBack(Work{.item = static_cast<uint32>(index)});
    }

    return true;
}

void NetBot::AdvanceLevels() noexcept {
    if (!roster_ || isClosed_ || session_.Accepted() == nullptr ||
        roster_->worldNumber != WorldNumber()) {
        return;
    }

    if (session_.State() == NetSessionClientState::Loading && !session_.TryReportWorldReady()) {
        return;
    }

    if (isPlanStale_) {
        if (!TryPlanLevels()) {
            return; // 다음 tick에 다시 만든다
        }

        isPlanStale_ = false;
    }

    for (; workDone_ < work_.Size(); ++workDone_) {
        const Work& work = work_[workDone_];
        const NetLevelRosterItem* const level =
            work.item == NoItem ? nullptr : &roster_->levels[work.item];
        const bool isDone = level != nullptr
                                ? loaded_.Contains(level->key) || TryReportLoaded(*level)
                                : !loaded_.Contains(work.key) || TryReportUnloaded(work.key);
        if (!isDone) {
            return; // 보낼 자리가 없다. 다음 tick에 잇는다
        }
    }

    if (!isReadySent_) {
        uint8 bytes[NetLevelReportBytes]{};
        NetBitWriter writer{Span<uint8>(bytes)};
        isReadySent_ = WriteLevelsReadyReport(WorldNumber(), writer) && TrySend(writer);
    }
}

void NetBot::NoteState() noexcept {
    ++received_.stateFrames;
    // 한 번에 여러 패킷이 왔으면 하나로 센다.
    if (lastStateNs_ != 0 && stepNs_ != lastStateNs_) {
        received_.stateGapMs.Record(static_cast<double>(stepNs_ - lastStateNs_) * 1e-6);
    }

    lastStateNs_ = stepNs_;
}

bool NetBot::WriteFrames(NetConnection&, NetPacketWriter& packet, uint32) noexcept {
    if (feed_ != nullptr && feed_->WriteFrames(packet)) {
        return true;
    }

    if (probeNs_ == 0 || stepNs_ < nextProbeNs_) {
        return false;
    }

    // 난수 0은 답을 바라지 않는다. 서버가 보내는 것은 ACK뿐이다.
    packet.BeginFrame(NetFrameKind::Ping).WriteBits(0, NetPingNonceBits);
    packet.Track({.kind = ProbeItem});
    if (!packet.EndFrame()) {
        return true; // 다음 패킷에 쓴다
    }

    nextProbeNs_ = stepNs_ + probeNs_;
    return false;
}

void NetBot::OnPacketFate(NetConnection&, const NetPacketFate& fate) noexcept {
    if (feed_ != nullptr) {
        feed_->OnPacketFate(fate);
    }

    for (const NetPacketItem& item : fate.items) {
        if (item.kind == ProbeItem && fate.isMeasured) {
            ++received_.probes;
            received_.lostProbes += fate.delivered ? 0 : 1;
        }
    }
}

NetFrameOutcome NetBot::OnFrame(NetConnection&, NetFrameKind kind, NetBitReader& reader) noexcept {
    const usize bits = reader.RemainingBits();
    if (kind == NetFrameKind::Clock) {
        // 보내는 때가 실제 시각을 따른다. 섞으면 같은 것을 받고도 해시가 달라진다.
        received_.bytes += bits / 8;
        reader.SkipBits(bits);
        return NetFrameOutcome::Accepted;
    }

    Mix(static_cast<uint64>(kind));
    Mix(bits);
    received_.bytes += bits / 8;
    if (kind == NetFrameKind::State) {
        NoteState();
    } else if (kind == NetFrameKind::Rpc) {
        ++received_.rpcFrames;
    }

    for (usize left = bits; left > 0;) {
        const uint32 taken = left < 32 ? static_cast<uint32>(left) : 32;
        Mix(reader.ReadBits(taken));
        left -= taken;
    }

    return NetFrameOutcome::Accepted;
}

NetFrameOutcome NetBot::OnMessage(NetConnection&, Span<const uint8> message) noexcept {
    Mix(message.Size());
    received_.bytes += message.Size();
    for (const uint8 value : message) {
        Mix(value);
    }

    if (!message.IsEmpty() && message[0] == NetRpcMessageKind) {
        ++received_.rpcFrames;
    }

    uint32 serial = 0;
    if (roster_ && session_.Accepted() != nullptr &&
        ReadLevelReload(message, WorldNumber(), serial)) {
        loaded_.ForEach([&](const Guid&, Loaded& loaded) noexcept {
            if (loaded.serial == serial) {
                loaded.isReloadAsked = true;
                isPlanStale_ = true;
            }
        });
    }

    return NetFrameOutcome::Accepted;
}

void NetBot::Mix(uint64 value) noexcept {
    hash_ = (hash_ ^ value) * 0x0000'0100'0000'01b3;
    hash_ ^= hash_ >> 32;
}

} // namespace rocks::net
