#include "NetSendOrder.h"
#include "NetStateWire.h"
#include "NetStateWriter.h"
#include "NetTrafficMeter.h"

#include <Base/InitializerList.h>
#include <Core/Assert.h>
#include <Core/Math/MathUtility.h>
#include <NetBase/NetJobRunner.h>
#include <NetReplication/NetReplicationMessages.h>
#include <NetReplication/NetReplicationStats.h>
#include <NetReplication/NetRpcOutbox.h>
#include <NetReplication/NetServerReplication.h>
#include <Platform/Fatal.h>
#include <Platform/PlatformMath.h>

// 패킷 하나에 무엇을 어떤 차례로 싣는지다(Docs/Design/GameNetworking 7.18·7.19절): 미룬 것, 필수
// 객체, 파괴, 점수 순의 나머지, 남은 파괴, 남은 RPC.
namespace rocks::net {

namespace net_pack_detail {

constexpr uint32 WordBits = 64;
constexpr usize EmptyPacketBits = NetGuaranteedContentBytes * NetBitsPerByte;
// 미룬 차례에 한 단계가 쓰는 몫이다.
constexpr usize DeferredShare = EmptyPacketBits / 4;
// 한 갈래에서 이만큼 들어가지 않으면 이 패킷은 다 찬 것으로 친다.
constexpr uint32 MaxMisses = 4;
constexpr uint32 MaxWaited = 32'767;

// first부터 끝까지, 이어서 처음부터 first 앞까지 켜진 bit를 준다. fn이 거짓을 답하면 멈춘다. fn은
// bit를 끌 수 있다. 켜진 것이 없으면 훑지 않는다. 그 수는 불린 때에 읽는다. 앞 단계를 쓰는 동안
// 생긴 것도 보아야 한다.
template <typename Pending, typename Fn>
void VisitFrom(const Pending& pending, uint32 first, uint32 count, Fn&& fn) noexcept {
    if (pending.count == 0) {
        return;
    }

    const Array<uint64>& bits = pending.bits;
    const uint32 start = first < count ? first : 0;
    for (uint32 pass = 0; pass < 2; ++pass) {
        uint32 index = pass == 0 ? start : 0;
        const uint32 end = pass == 0 ? count : start;
        while (index < end) {
            const uint64 rest = bits[index / WordBits] >> (index % WordBits);
            if (rest == 0) {
                index = (index / WordBits + 1) * WordBits;
                continue;
            }

            index += platform::PlatformMath::CountTrailingZeros64(rest);
            if (index < end && !fn(index)) {
                return;
            }

            ++index;
        }
    }
}

} // namespace net_pack_detail

bool NetServerReplication::IsPending(const Connection& connection, Phase phase,
                                     uint32 index) noexcept {
    using namespace net_pack_detail;
    const Array<uint64>& bits = connection.pending[static_cast<usize>(phase)].bits;
    return (bits[index / WordBits] >> (index % WordBits) & 1) != 0;
}

uint32 NetServerReplication::IntervalOf(const Connection& connection, uint32 index) const noexcept {
    return IntervalOf(connection, index, *FindRecord(connection, index),
                      interest_.DistanceOf(connection.number, index));
}

uint32 NetServerReplication::IntervalOf(const Connection& connection, uint32 index,
                                        const Record& record, uint8 distance) const noexcept {
    const Slot& slot = slots_[index];
    // 만들기와 없애기, 아직 싣지 않은 역할이나 구성, RPC, 끝내는 객체의 마지막 값이다.
    if (record.state != NetRecordState::Present || record.sent == 0 ||
        slot.structure > record.sent || (record.rpcs && !record.rpcsStalled) ||
        slot.state != SlotState::Live) {
        return 1;
    }

    const bool usesDistance = slot.schedule.usesDistance && slot.owner != connection.number &&
                              !IsRequired(slot, connection, index);
    return sendTable_.IntervalOf(slot.schedule.minInterval, distance, usesDistance);
}

uint32 NetServerReplication::WaitedOf(const Connection& connection, uint32 index) const noexcept {
    const uint32 waited = static_cast<uint16>(
        revision_ - connection.pages.Read(index).waitingSince[index % NetRecordPageSlots]);
    return math::Min(waited, net_pack_detail::MaxWaited);
}

NetSendScore NetServerReplication::SendScoreOf(const Connection& connection, uint32 index,
                                               uint32 waited, uint32 interval) const noexcept {
    return SendScoreOf(connection, index, *FindRecord(connection, index),
                       interest_.DistanceOf(connection.number, index), waited, interval);
}

NetSendScore NetServerReplication::SendScoreOf(const Connection& connection, uint32 index,
                                               const Record& record, uint8 distance, uint32 waited,
                                               uint32 interval) const noexcept {
    const Slot& slot = slots_[index];
    return NetSendScore{.priority = slot.schedule.priority,
                        .distance = distance,
                        .isOwned = slot.owner == connection.number,
                        .isNew = record.state == NetRecordState::Creating,
                        .hasReliable = record.rpcs && !record.rpcsStalled &&
                                       rpcs_->HasReliable(connection.number, index),
                        .waited = waited,
                        .interval = interval};
}

bool NetServerReplication::IsSendTurn(const Connection& connection, uint32 index) const noexcept {
    return IsSendTurn(index, *FindRecord(connection, index), IntervalOf(connection, index));
}

bool NetServerReplication::IsSendTurn(uint32 index, const Record& record,
                                      uint32 interval) const noexcept {
    if (interval == 1) {
        return true;
    }

    const uint32 root = interest_.RootOf(index);
    return NetIsSendTurn(revision_, record.sent, root != 0 ? root : index, interval);
}

bool NetServerReplication::HasRequiredTurn(const Connection& connection) const noexcept {
    bool isFound = false;
    net_pack_detail::VisitFrom(connection.pending[static_cast<usize>(Phase::Required)], 0,
                               static_cast<uint32>(slots_.Size()), [&](uint32 index) noexcept {
                                   isFound = IsSendTurn(connection, index);
                                   return !isFound;
                               });
    return isFound;
}

void NetServerReplication::BuildQueue(NetStateWriter& writer,
                                      Connection& connection) const noexcept {
    writer.queue.Start(static_cast<uint32>(slots_.Size()), revision_);
    // 같은 패스에 다시 정하는 것이면 앞의 패킷이 이미 가져간 뒤다. 수는 처음의 것을 둔다.
    NetLinkCounts& counts = connection.counts;
    const bool isFirst = connection.queuedRevision != revision_;
    connection.queuedRevision = revision_;
    connection.hasQueued = true;
    if (isFirst) {
        counts.pending = 0;
        counts.starved = 0;
        counts.longestWait = 0;
        net_pack_detail::VisitFrom(connection.pending[static_cast<usize>(Phase::Required)], 0,
                                   static_cast<uint32>(slots_.Size()), [&](uint32 index) noexcept {
                                       counts.skipped += IsSendTurn(connection, index) ? 0 : 1;
                                       return true;
                                   });
    }

    net_pack_detail::VisitFrom(
        connection.pending[static_cast<usize>(Phase::Rest)], 0, static_cast<uint32>(slots_.Size()),
        [&](uint32 index) noexcept {
            // 객체마다 여러 번 찾으면 붐비는 곳에서는 이 순서를 정하는 일이 쓰는 일보다 크다.
            const Record& record = *FindRecord(connection, index);
            const uint8 distance = interest_.DistanceOf(connection.number, index);
            const uint32 interval = IntervalOf(connection, index, record, distance);
            if (!IsSendTurn(index, record, interval)) {
                counts.skipped += isFirst ? 1 : 0;
                return true;
            }

            const uint32 waited = WaitedOf(connection, index);
            if (waited == net_pack_detail::MaxWaited) {
                // 16 bit가 한 바퀴 돌지 않게 당긴다.
                connection.pages.Find(index)->waitingSince[index % NetRecordPageSlots] =
                    static_cast<uint16>(revision_ - waited);
            }

            // Weigh가 게임 코드를 부르므로 객체마다 다시 본다.
            if (isFirst && (AreAllWritable() || IsWritable(slots_[index]))) {
                const uint32 passes = NetWaitedPasses(waited, interval);
                ++counts.pending;
                counts.starved += passes > sendTable_.Settings().starvePasses ? 1 : 0;
                counts.longestWait = math::Max(counts.longestWait, passes);
            }

            const NetSendScore of =
                SendScoreOf(connection, index, record, distance, waited, interval);
            double weight = sendTable_.WeightOf(of);
            if (prioritizer_ != nullptr) {
                weight = Weigh(connection, index,
                               {.object = FilterObjectOf(index),
                                .engineWeight = weight,
                                .priority = of.priority,
                                .distance = of.distance / 255.0f,
                                .isOwned = of.isOwned,
                                .isNew = of.isNew,
                                .hasReliableRpc = of.hasReliable});
            }

            writer.queue.Add(index, sendTable_.ScoreOf(of, weight));
            return true;
        });
    writer.queue.Build();
}

bool NetServerReplication::IsInPacket(const NetStateWriter& writer, uint32 index) noexcept {
    for (const Written& written : writer.records) {
        if (written.index == index) {
            return true;
        }
    }

    return false;
}

usize NetServerReplication::PickDeferred(Connection& connection) const noexcept {
    const auto keep = [&](Deferred kind, bool isKept) noexcept {
        uint32& index = connection.deferred[static_cast<usize>(kind)];
        index = isKept ? index : 0;
    };
    const uint32 destroy = connection.deferred[static_cast<usize>(Deferred::Destroy)];
    const uint32 rest = connection.deferred[static_cast<usize>(Deferred::Rest)];
    const uint32 call = connection.deferred[static_cast<usize>(Deferred::RequiredRpc)];
    keep(Deferred::Destroy, destroy != 0 && IsPending(connection, Phase::Destroy, destroy));
    keep(Deferred::Rest,
         rest != 0 && IsPending(connection, Phase::Rest, rest) && IsSendTurn(connection, rest));
    keep(Deferred::RequiredRpc, call != 0 && IsPending(connection, Phase::Required, call) &&
                                    FindRecord(connection, call)->rpcs);
    for (usize step = 0; step < DeferredCount; ++step) {
        const usize kind = (connection.nextDeferred + step) % DeferredCount;
        if (connection.deferred[kind] != 0) {
            return kind;
        }
    }

    return DeferredCount;
}

void NetServerReplication::Defer(Connection& connection, Deferred kind, uint32 index) noexcept {
    uint32& kept = connection.deferred[static_cast<usize>(kind)];
    kept = kept == 0 ? index : kept; // 실리거나 잊을 때까지 바꾸지 않는다
}

void NetServerReplication::Forget(Connection& connection, Deferred kind, uint32 index) noexcept {
    uint32& kept = connection.deferred[static_cast<usize>(kind)];
    kept = kept == index ? 0 : kept;
}

NetServerReplication::Attempt NetServerReplication::TryRecord(Packing& packing, uint32 index,
                                                              usize maxBits,
                                                              usize maxRpcBits) const noexcept {
    NetStateWriter& writer = packing.writer;
    Connection& connection = packing.connection;
    NetPacketWriter& packet = packing.packet;
    if (packet.RemainingItems() == 0) {
        packing.hasMore = true;
        return Attempt{.fit = Fit::NoItems};
    }

    NetBitWriter& bits = packet.Bits();
    Record& record = RecordOf(connection, index);
    // 여기에 들어가지 않으면 어느 패킷에도 들어가지 않는다.
    const bool isAlone = packing.isRoomy && writer.records.IsEmpty();
    const NetBitMark mark = bits.Mark();
    const usize start = bits.BitPosition();
    // 항목 하나는 레코드의 것이다.
    writer.tokens.BeginRecord(packet.RemainingItems() - 1);
    const usize fields = connection.traffic.FieldCount();
    const usize firstRpc = writer.calls.Size();
    RpcSpace rpcs{
        .items = packet.RemainingItems() - 1, .wanted = record.rpcs, .maxBits = maxRpcBits};
    const WriteOutcome outcome =
        WriteRecord(writer, connection, record, index, bits, rpcs, packing.context);
    const bool isWritten = outcome == WriteOutcome::Written;
    const bool isPresent = record.state == NetRecordState::Present;
    Attempt result{.bits = bits.BitPosition() - start,
                   .rpcBits = rpcs.bits,
                   .isFirst = !packing.hasTried,
                   .isRpcHeadLeft = rpcs.isHeadLeft,
                   .isReliableLeft = rpcs.headLeft};
    // RPC만 남은 객체다. 하나도 들어가지 않은 레코드는 되풀이해도 나아가지 않는다.
    const bool isIdle = isWritten && isPresent && rpcs.left && rpcs.count == 0 &&
                        slots_[index].revision <= record.sent;
    // 필드가 자리를 다 썼다. 이어지면 메시지로 함께 보낸다. 몫에 걸린 것은 자리가 없던 것이 아니다.
    const bool isCrowded = isWritten && isPresent && !isIdle && rpcs.headLeft &&
                           maxRpcBits == NoLimit &&
                           rpcs_->NoteCrowded(connection.number, index, isAlone);
    const bool isOver = isWritten && result.bits > maxBits;
    if (isWritten && !isIdle && !isCrowded && !isOver) {
        packet.Track(
            NetPacketItem{.kind = static_cast<uint32>(
                              record.state == NetRecordState::Destroying ? NetRecordKind::Destroy
                              : record.state == NetRecordState::Creating ? NetRecordKind::Create
                                                                         : NetRecordKind::Update),
                          .id = (index | uint32{record.epoch} << NetObjectId::IndexBits),
                          .first = record.sent,
                          .second = revision_});
        for (const uint32 token : writer.tokens.RecordDefinitions()) {
            packet.Track(NetPacketItem{.kind = NetTokenItemKind, .id = token});
        }

        rpcs_->Track(connection.number, packet,
                     writer.calls.View().Slice(firstRpc, writer.calls.Size() - firstRpc));
        (void)writer.records.TryPushBack(Written{.index = index,
                                                 .start = static_cast<uint32>(start),
                                                 .bits = static_cast<uint32>(result.bits),
                                                 .fieldsEnd = connection.traffic.FieldCount(),
                                                 .callsEnd = writer.calls.Size(),
                                                 .delta = writer.delta});
        packing.hasTried = true;
        packing.hasMore = packing.hasMore || (rpcs.left && isPresent);
        result.fit = Fit::Written;
        return result;
    }

    bits.RollBack(mark);
    writer.tokens.RollBackRecord();
    connection.traffic.DropFields(fields);
    (void)writer.calls.TryResize(firstRpc);
    if (outcome == WriteOutcome::Nothing) {
        SettleNothing(connection, index);
        return result;
    }

    if (outcome == WriteOutcome::NotReady) {
        return result;
    }

    if (isCrowded) {
        record.large = true;
        SetPending(connection, index, true);
        return result;
    }

    if (isIdle && rpcs.isCut) {
        packing.hasMore = true;
        result.fit = Fit::RpcsCut;
        return result;
    }

    if (isOver || !isAlone) {
        packing.hasTried = true;
        packing.hasMore = true;
        result.fit = Fit::Missed;
        return result;
    }

    if (isIdle) {
        // 가는 중인 것이 구성을 확정하면 자리가 난다. 없으면 다음 패스에 다시 한다.
        record.rpcsStalled = record.inFlight != 0;
        SetPending(connection, index, !record.rpcsStalled);
        return result;
    }

    // SendLargeRecords가 보낸다.
    record.large = true;
    SetPending(connection, index, true);
    return result;
}

bool NetServerReplication::WriteDeferred(Packing& packing, usize kind) const noexcept {
    constexpr usize Share = net_pack_detail::DeferredShare;
    Connection& connection = packing.connection;
    const auto deferred = static_cast<Deferred>(kind);
    const uint32 index = connection.deferred[kind];
    const Attempt done = TryRecord(packing, index, NoLimit, NoLimit);
    const bool isWritten = done.fit == Fit::Written;
    if (done.fit == Fit::NoItems) {
        return false;
    }

    if (done.fit == Fit::Missed) {
        packing.isBlocked = !packing.isRoomy; // 다음 패킷의 맨 앞에 다시 온다
        return false;
    }

    if (deferred == Deferred::RequiredRpc && done.isRpcHeadLeft && !packing.isRoomy) {
        packing.isBlocked = true; // 상태는 갔지만 RPC의 자리를 메시지가 썼다
        return isWritten;
    }

    connection.nextDeferred = static_cast<uint8>((kind + 1) % DeferredCount);
    // 상태만 나간 필수 객체의 신뢰 RPC는 아직 가지 못했다. 이어지면 상태와 함께 메시지로 간다.
    // 비신뢰는 그 길이 없으므로 놓는다. 쥐고 있으면 다른 객체의 큰 RPC가 차례를 얻지 못한다.
    if (deferred != Deferred::RequiredRpc || !isWritten || !done.isReliableLeft) {
        Forget(connection, deferred, index);
    }

    // 하나씩만 실으면 필수 객체가 패킷을 채우는 동안 작은 것이 쌓인다.
    const usize used = isWritten ? done.bits : 0;
    const usize rest = used < Share ? Share - used : 0;
    if (deferred == Deferred::Destroy) {
        WriteDestroys(packing, NoLimit, rest);
    } else if (deferred == Deferred::Rest) {
        WriteRest(packing, rest);
    }

    return isWritten;
}

void NetServerReplication::WriteRequired(Packing& packing, usize maxRpcBits) const noexcept {
    using namespace net_pack_detail;
    Connection& connection = packing.connection;
    PendingObjects& pending = connection.pending[static_cast<usize>(Phase::Required)];
    const auto count = static_cast<uint32>(slots_.Size());
    usize share = maxRpcBits;
    uint32 misses = 0;
    uint32 next = 0;   // 다음 패킷의 첫 객체다
    uint32 caller = 0; // 앞에 미룬 것의 다음 차례다
    const auto turnOf = [&](uint32 index) noexcept {
        return (index + count - connection.lastCaller - 1) % count;
    };
    VisitFrom(pending, pending.cursor, count, [&](uint32 index) noexcept {
        if (IsInPacket(packing.writer, index) || !IsSendTurn(connection, index)) {
            return true;
        }

        // 앞의 것이 몫을 쓰지 않았다. 그래도 들어가지 않은 RPC는 맨 앞에 두어도 같다.
        const bool isAmple = share == maxRpcBits;
        const Attempt done = TryRecord(packing, index, NoLimit, share);
        if (done.fit == Fit::Settled) {
            return true;
        }

        if (done.fit == Fit::Written) {
            share -= done.rpcBits;
            if (!done.isRpcHeadLeft) {
                Forget(connection, Deferred::RequiredRpc, index);
                return true;
            }
        }

        const bool isMissed = done.fit == Fit::Missed || done.fit == Fit::NoItems;
        // 몫을 걸지 않는 차례가 있어야 하는 것이다. 몫이 모자랐던 것도, 레코드가 들어가지 않은 것도
        // 후보여야 한다. 빼면 그럴 때마다 다른 객체가 뽑혀 그것은 영영 뽑히지 않는다.
        const Record& record = RecordOf(connection, index);
        if (done.isRpcHeadLeft || (done.fit == Fit::Missed && record.rpcs && !record.rpcsStalled)) {
            caller = caller == 0 || turnOf(index) < turnOf(caller) ? index : caller;
        }

        // 맨 앞이면 나아지는 것만 시작으로 삼는다. 큰 RPC를 이어 부르는 객체가 시작을
        // 붙들면 그 뒤의 상태가 늦는다.
        next = next == 0 && (isMissed || !isAmple) ? index : next;
        // 맨 앞의 레코드가 메시지에 자리를 빼앗겼다. 그대로 두면 시작이 여기 머물러 뒤의 것도 맨
        // 앞에 오지 못한다. 상태는 실리고 RPC만 남은 것은 미룬 차례가 맡는다.
        packing.isBlocked =
            packing.isBlocked || (done.isFirst && !packing.isRoomy && done.fit == Fit::Missed);
        misses += done.fit == Fit::Missed ? 1 : 0;

        return done.fit != Fit::NoItems && misses < MaxMisses;
    });
    pending.cursor = next != 0 ? next : pending.cursor;
    if (caller != 0 && connection.deferred[static_cast<usize>(Deferred::RequiredRpc)] == 0) {
        Defer(connection, Deferred::RequiredRpc, caller);
        connection.lastCaller = caller;
    }
}

void NetServerReplication::WriteDestroys(Packing& packing, usize maxBits,
                                         usize stopBits) const noexcept {
    using namespace net_pack_detail;
    Connection& connection = packing.connection;
    PendingObjects& pending = connection.pending[static_cast<usize>(Phase::Destroy)];
    usize used = 0;
    uint32 misses = 0;
    uint32 next = 0;
    if (stopBits == 0) {
        return;
    }

    VisitFrom(pending, pending.cursor, static_cast<uint32>(slots_.Size()),
              [&](uint32 index) noexcept {
                  if (IsInPacket(packing.writer, index)) {
                      return true;
                  }

                  if (used >= stopBits) {
                      next = next == 0 ? index : next;
                      return false;
                  }

                  const Attempt done = TryRecord(packing, index, maxBits - used, NoLimit);
                  if (done.fit == Fit::Written) {
                      used += done.bits;
                      packing.destroyedBits += done.bits;
                      Forget(connection, Deferred::Destroy, index);
                      return true;
                  }

                  if (done.fit == Fit::Settled) {
                      return true;
                  }

                  next = next == 0 ? index : next;
                  // 하나라도 실렸는지로 가르면, 필수 객체가 몇 byte만 남기는 동안 패킷마다 하나씩
                  // 새어 나가며 쌓인다.
                  if (done.fit == Fit::Missed && packing.destroyedBits < DeferredShare) {
                      Defer(connection, Deferred::Destroy, index);
                  }

                  return done.fit == Fit::Missed && ++misses < MaxMisses;
              });
    pending.cursor = next != 0 ? next : pending.cursor;
}

void NetServerReplication::WriteRest(Packing& packing, usize stopBits) const noexcept {
    Connection& connection = packing.connection;
    NetSendQueue& queue = packing.writer.queue;
    usize used = 0;
    while (!queue.IsEmpty() && packing.restMisses < net_pack_detail::MaxMisses && used < stopBits) {
        if (packing.packet.RemainingItems() == 0) {
            return; // 꺼내면 잊는다
        }

        const uint32 index = queue.Pop();
        // 순서를 정한 뒤에 보낼 것이 없어졌을 수 있다.
        if (!IsPending(connection, Phase::Rest, index) || IsInPacket(packing.writer, index)) {
            continue;
        }

        const Attempt done = TryRecord(packing, index, NoLimit, NoLimit);
        if (done.fit == Fit::Written) {
            used += done.bits;
            Forget(connection, Deferred::Rest, index);
        } else if (done.fit == Fit::Missed) {
            queue.SetAside();
            ++packing.restMisses;
            Defer(connection, Deferred::Rest, index);
        }
    }
}

void NetServerReplication::WriteLeftRpcs(Packing& packing) const noexcept {
    using namespace net_pack_detail;
    const NetSendQueue& queue = packing.writer.queue;
    if (!queue.IsEmpty() || queue.SetAsideCount() != 0) {
        return; // 아직 상태를 싣지 못한 것이 먼저다
    }

    Connection& connection = packing.connection;
    for (const Phase phase : {Phase::Required, Phase::Rest}) {
        PendingObjects& pending = connection.pending[static_cast<usize>(phase)];
        uint32 misses = 0;
        uint32 firstMissed = 0;
        uint32 firstCut = 0; // 하나라도 실은 뒤에 들어가지 않은 첫째다
        bool hasWritten = false;
        VisitFrom(pending, pending.cursor, static_cast<uint32>(slots_.Size()),
                  [&](uint32 index) noexcept {
                      const Record& record = RecordOf(connection, index);
                      if (!record.rpcs || record.rpcsStalled || IsInPacket(packing.writer, index)) {
                          return true;
                      }

                      const Attempt done = TryRecord(packing, index, NoLimit, NoLimit);
                      if (done.fit == Fit::Written) {
                          hasWritten = true;
                          if (phase == Phase::Required && !done.isRpcHeadLeft) {
                              Forget(connection, Deferred::RequiredRpc, index);
                          }
                      } else if (done.fit != Fit::Settled) {
                          firstMissed = firstMissed == 0 ? index : firstMissed;
                          firstCut = firstCut == 0 && hasWritten ? index : firstCut;
                          ++misses;
                      }

                      return done.fit != Fit::NoItems && misses < MaxMisses;
                  });
        // 언제나 같은 객체부터면 많이 부르는 하나가 나머지를 굶긴다. 실은 것보다 앞에서 들어가지
        // 않은 것은 여기에 들지 않는 큰 RPC일 수 있다. 그것을 시작으로 삼으면 바로 뒤의 객체가
        // 언제나 자리를 얻는다. 필수 객체의 시작은 WriteRequired가 정한다.
        if (phase == Phase::Rest && firstMissed != 0) {
            pending.cursor = firstCut != 0 ? firstCut : firstMissed;
        }
    }
}

bool NetServerReplication::WriteState(uint32 connection, NetPacketWriter& packet,
                                      const NetValueContext& context) noexcept {
    RequireNotSending();
    const Sending sending(*this);
    const bool hasMore = WriteStateAs(0, connection, packet, context);
    TakeCounts(*writers_[0]);
    TakeStats(*writers_[0], context.stats);
    if (Connection* target = ConnectionOf(connection); target != nullptr) {
        TakeNotes(*target);
    }

    return hasMore;
}

Result<void> NetServerReplication::TryReserveWriters(uint32 workers) noexcept {
    RequireNotSending();
    while (writers_.Size() < workers) {
        auto made = TryMakeWriter(*references_, maxTokens_);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        if (auto reserved = made.Value()->queue.TryReserve(queueSlots_); !reserved) {
            return reserved;
        }

        if (auto added = writers_.TryPushBack(Move(made.Value())); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

void NetServerReplication::FinishWrites(NetStatBlock* stats) noexcept {
    RequireNotSending();
    for (const UniquePtr<NetStateWriter>& writer : writers_) {
        TakeCounts(*writer);
        TakeStats(*writer, stats);
        // 다음 송신은 정해 둔 순서를 이어 쓰지 않는다. 이어 쓰면 같은 worker가 다시 맡았는지에
        // 따라 결과가 달라진다.
        writer->queueConnection = 0;
    }

    for (const UniquePtr<Connection>& connection : connections_) {
        if (connection) {
            TakeNotes(*connection);
        }
    }
}

bool NetServerReplication::WriteStateAs(uint32 worker, uint32 connection, NetPacketWriter& packet,
                                        const NetValueContext& given) const noexcept {
    NetJobRunner::RequireWorker(
        worker, "NetServerReplication::WriteStateAs was given the number of another worker");
    Connection* target = ConnectionOf(connection);
    if (target == nullptr || revision_ == 0 || HasFailed(connection)) {
        return false;
    }

    target->claim.Take("Two jobs of one send wrote the state of the same connection");
    if (worker >= writers_.Size()) {
        platform::Fatal("NetServerReplication::WriteStateAs needs TryReserveWriters first");
    }

    NetStateWriter& writer = *writers_[worker];
    NetValueContext context = WithReferences(given, writer);
    context.stats = &writer.stats;
    writer.tokens.BeginFrame(target->knownTokens);
    // 같은 패스의 다음 패킷은 정해 둔 순서를 이어 쓴다.
    if (writer.queueConnection != connection || writer.queueRevision != revision_ ||
        target->isQueueStale) {
        BuildQueue(writer, *target);
    }

    // 메시지가 앞을 차지한 패킷에서는 들어가지 않아도 다음 패킷에 들어갈 수 있다.
    const bool isRoomy = packet.RemainingContentBytes() >= NetGuaranteedContentBytes;
    NetBitWriter& bits = packet.BeginFrame(NetFrameKind::State);
    const usize contentStart = bits.BitPosition();
    target->traffic.BeginNotes(packet.WantsNote());
    WriteStateHeader(bits, NetStateHeader{.worldEpoch = worldEpoch_,
                                          .revision = revision_,
                                          .serverTick = serverTick_,
                                          .indexBits = indexBits_});
    writer.records.Clear();
    Packing packing{.writer = writer,
                    .connection = *target,
                    .packet = packet,
                    .context = context,
                    .isRoomy = isRoomy};
    constexpr usize Half = net_pack_detail::EmptyPacketBits / 2;
    const usize deferred = PickDeferred(*target);
    const bool isDeferredTurn =
        deferred != DeferredCount && (target->isDeferredTurn || !HasRequiredTurn(*target));
    const bool hasDeferred = isDeferredTurn && WriteDeferred(packing, deferred);

    WriteRequired(packing, Half);
    if (!writer.queue.IsEmpty()) {
        // 한꺼번에 많이 없어져도 가까운 것의 갱신이 멈추지 않는다.
        WriteDestroys(packing, Half, NoLimit);
        WriteRest(packing, NoLimit);
    }

    WriteDestroys(packing, NoLimit, NoLimit);
    WriteLeftRpcs(packing);
    writer.queue.ReturnSetAside();
    const bool hasMore = packing.hasMore || !writer.queue.IsEmpty();
    const bool isEmpty = writer.records.IsEmpty();
    const bool isKept = !isEmpty && packet.EndFrame();
    if (!isKept) {
        if (isEmpty) {
            packet.CancelFrame();
        }

        writer.records.Clear();
        writer.calls.Clear();
    } else {
        context.stats->Add(StatReplTokenBytes, writer.tokens.DefinitionBits() / NetBitsPerByte);
        if (packet.WantsNote()) {
            NoteFrame(writer, *target, contentStart, packet);
        }
    }

    target->counts.deferred += isKept && hasDeferred ? 1 : 0;

    CommitWritten(writer, *target, context);
    // 메시지가 앞을 차지한 패킷에 아무것도 들어가지 않았으면 다음 것도 같다. 무엇이 막혔는지와
    // 무관하게 빈 패킷이 있어야 나아간다.
    target->wantsWholePacket = packing.isBlocked || (isEmpty && !isRoomy && hasMore);
    if (isKept && !packing.isBlocked) {
        target->isDeferredTurn = !isDeferredTurn;
    }

    // 닫지 못했으면 꺼낸 것이 순서에 없다.
    writer.queueConnection = isKept || isEmpty ? connection : 0;
    writer.queueRevision = revision_;
    target->isQueueStale = false;
    // 앞에서 들어가지 않은 것을 뒤의 단계가 실었을 수 있다.
    return hasMore && packet.HasLedgerSpace() && HasUnsent(writer, *target);
}

void NetServerReplication::SetControlled(uint32 connection,
                                         Span<const NetObjectId> objects) noexcept {
    RequireNotSending();
    ROCKS_ASSERT(objects.Size() <= NetMaxControlledObjects);
    if (Connection* target = ConnectionOf(connection); target != nullptr) {
        target->controlledCount = static_cast<uint32>(objects.Size());
        for (usize at = 0; at < objects.Size(); ++at) {
            target->controlled[at] = objects[at];
        }
    }
}

bool NetServerReplication::WriteControlledAs(uint32 worker, uint32 connection,
                                             NetPacketWriter& packet, const NetValueContext& given,
                                             usize reservedBytes) const noexcept {
    NetJobRunner::RequireWorker(
        worker, "NetServerReplication::WriteControlledAs was given the number of another worker");
    Connection* target = ConnectionOf(connection);
    if (target == nullptr || revision_ == 0 || HasFailed(connection)) {
        return false;
    }

    target->claim.Take("Two jobs of one send wrote the state of the same connection");
    if (worker >= writers_.Size()) {
        platform::Fatal("NetServerReplication::WriteControlledAs needs TryReserveWriters first");
    }

    NetStateWriter& writer = *writers_[worker];
    NetValueContext context = WithReferences(given, writer);
    context.stats = &writer.stats;
    writer.tokens.BeginFrame(target->knownTokens);
    const usize space = packet.RemainingContentBytes();
    const usize mostBits = (space - math::Min(space, reservedBytes)) * NetBitsPerByte;
    const bool isRoomy = packet.RemainingContentBytes() >= NetGuaranteedContentBytes;
    NetBitWriter& bits = packet.BeginFrame(NetFrameKind::State);
    const usize contentStart = bits.BitPosition();
    target->traffic.BeginNotes(packet.WantsNote());
    WriteStateHeader(bits, NetStateHeader{.worldEpoch = worldEpoch_,
                                          .revision = revision_,
                                          .serverTick = serverTick_,
                                          .indexBits = indexBits_});
    writer.records.Clear();
    Packing packing{.writer = writer,
                    .connection = *target,
                    .packet = packet,
                    .context = context,
                    .isRoomy = isRoomy};
    bool isComplete = true;
    for (uint32 at = 0; at < target->controlledCount; ++at) {
        const NetObjectId id = target->controlled[at];
        const uint32 index = id.Index();
        if (!IsRegistered(id) || slots_[index].controller != connection) {
            isComplete = false;
            continue;
        }

        const Record& record = *FindRecord(*target, index);
        const bool isKnown = record.state == NetRecordState::Present;
        const bool isOpen = isKnown && HasUnconfirmed(*target, record, index);
        const NoSend why = WhyNotSend(record, index);
        // 이 패스에 이미 쓴 것은 다른 패킷에 있다.
        const bool mustWrite =
            why == NoSend::None || (why == NoSend::Nothing && isOpen && record.sent != revision_);
        const bool isWritten =
            mustWrite && !IsInPacket(writer, index) &&
            TryRecord(packing, index,
                      mostBits - math::Min(mostBits, bits.BitPosition() - contentStart), NoLimit)
                    .fit == Fit::Written;
        isComplete = isComplete && (isWritten || (isKnown && !isOpen));
    }

    const bool isEmpty = writer.records.IsEmpty();
    const bool isKept = !isEmpty && packet.EndFrame();
    if (isEmpty) {
        packet.CancelFrame();
    } else if (!isKept) {
        writer.records.Clear();
        writer.calls.Clear();
    } else {
        context.stats->Add(StatReplTokenBytes, writer.tokens.DefinitionBits() / NetBitsPerByte);
        if (packet.WantsNote()) {
            NoteFrame(writer, *target, contentStart, packet);
        }
    }

    CommitWritten(writer, *target, context);
    return isComplete && (isKept || isEmpty);
}

bool NetServerReplication::HasUnsent(const NetStateWriter& writer,
                                     const Connection& connection) const noexcept {
    const auto count = static_cast<uint32>(slots_.Size());
    bool isFound = !writer.queue.IsEmpty() || HasRequiredTurn(connection);
    const auto visit = [&](Phase phase, bool needsRpcs) noexcept {
        if (isFound) {
            return;
        }

        net_pack_detail::VisitFrom(connection.pending[static_cast<usize>(phase)], 0, count,
                                   [&](uint32 index) noexcept {
                                       const Record& record = *FindRecord(connection, index);
                                       isFound = !needsRpcs || (record.rpcs && !record.rpcsStalled);
                                       return !isFound;
                                   });
    };
    visit(Phase::Destroy, false);
    visit(Phase::Rest, true);
    return isFound;
}

bool NetServerReplication::WantsWholePacket(uint32 connection) const noexcept {
    const Connection* target = ConnectionOf(connection);
    return target != nullptr && target->wantsWholePacket;
}

} // namespace rocks::net
