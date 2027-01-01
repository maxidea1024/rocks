#include "NetRpcHold.h"
#include "NetRpcNameCounts.h"
#include "NetRpcOutboxStream.h"
#include "NetStateTextParts.h"

#include <NetReplication/NetServerReplication.h>
#include <NetReplication/NetStateText.h>

// NetRpcOutbox가 무엇을 왜 쥐고 있는지 쓰고 알리는 부분이다(Docs/Design/GameNetworking 8.19절).
namespace rocks::net {

void NetRpcOutbox::SetSilent(uint32 connection, bool silent) noexcept {
    if (Peer* peer = FindPeer(connection); peer != nullptr) {
        peer->silent = silent;
    }
}

NetRpcWait NetRpcOutbox::WaitOf(const Peer& peer, const Stream& stream, usize at) const noexcept {
    const Entry& entry = stream.reliable[at];
    if (stream.sealed) {
        return NetRpcWait::End;
    }

    if (entry.inFlight) {
        return NetRpcWait::Confirm;
    }

    const auto* record =
        NetServerReplication::FindRecord(*replication_->ConnectionOf(peer.number), stream.index);
    if (record != nullptr && record->blocked) {
        return NetRpcWait::Blocked;
    }

    if (record != nullptr && (record->paused || record->state == NetRecordState::Paused)) {
        return NetRpcWait::Paused;
    }

    if (entry.IsLive() && !entry.cleared) {
        // 앞의 것이 기다리는 동안은 뒤의 것을 보지 않는다(Clear).
        for (usize before = 0; before < at; ++before) {
            if (stream.reliable[before].IsLive() && !stream.reliable[before].cleared) {
                return NetRpcWait::Behind;
            }
        }

        return NetRpcWait::Argument;
    }

    if (static_cast<uint16>(entry.sequence - stream.reliable[0].sequence) >= NetRpcWindow) {
        return NetRpcWait::Behind;
    }

    if (record == nullptr || record->state == NetRecordState::Binding) {
        return NetRpcWait::Create;
    }

    if (record->held || record->messageInFlight || record->rpcsStalled) {
        return NetRpcWait::Settle;
    }

    if (!entry.IsLarge()) {
        return NetRpcWait::Send;
    }

    return at != 0                   ? NetRpcWait::Behind
           : IsHeadDue(peer, stream) ? NetRpcWait::LargeTurn
                                     : NetRpcWait::Create;
}

void NetRpcOutbox::NoteStall(Peer& peer, Stream& stream) noexcept {
    // 아무것도 오지 않는 연결은 모두 막힌다. 그 연결의 상태가 알린다.
    if (stream.reliable.IsEmpty() || peer.silent) {
        stream.watch.Reset();
        return;
    }

    const Entry& head = stream.reliable[0];
    uint64 quiet = 0;
    if (!stream.watch.Note(head.sequence, nowNs_) || !peer.stalls.TryTake(nowNs_, quiet)) {
        return;
    }

    WarnNetRpcStall(
        {.object = NetObjectId(stream.index, replication_->slots_[stream.index].generation),
         .rpc = head.IsLive() ? head.call->Name() : StringView(),
         .wait = WaitOf(peer, stream, 0),
         .waitedNs = stream.watch.WaitedNs(head.sequence, nowNs_),
         .count = stream.reliable.Size()},
        replication_->LogNumberOf(peer.number), false, quiet);
}

void NetRpcOutbox::DescribeStream(uint32 connection, uint32 index,
                                  StringBuilderBase& out) const noexcept {
    const Stream* stream = FindStream(connection, index);
    if (stream == nullptr || (stream->IsEmpty() && stream->next == 0)) {
        return; // 부른 적이 없다
    }

    const Peer& peer = *FindPeer(connection);
    out.AppendFormat("    RPCs to it: next {}, ", stream->next);
    NetRpcWaitList list(out);
    for (usize at = 0; at < stream->reliable.Size(); ++at) {
        const Entry& entry = stream->reliable[at];
        list.Add(entry.sequence, entry.IsLive() ? entry.call->Name() : StringView(),
                 WaitOf(peer, *stream, at));
    }

    for (const Entry& entry : stream->unreliable) {
        list.AddUnreliable(entry.call->Name());
    }

    list.Finish();
    const uint64 waited = stream->reliable.IsEmpty()
                              ? 0
                              : stream->watch.WaitedNs(stream->reliable[0].sequence, nowNs_);
    if (waited != 0) {
        out.AppendFormat("; the first for {:.1f} s", static_cast<double>(waited) / 1e9);
    }

    out.Append("\n");
}

Result<void> NetRpcOutbox::DescribeWaiting(const Guid& rpc, const NetObjectTextOptions& options,
                                           StringBuilderBase& out) const noexcept {
    if (replication_->IsSending()) {
        return out.TryAppend(NetJudgingText);
    }

    NetRpcWaitingStreams streams(out);
    for (const UniquePtr<Peer>& peer : peers_) {
        for (usize busy = 0; peer && busy < peer->busy.Size(); ++busy) {
            const Stream& stream = *peer->busy[busy];
            usize count = 0;
            usize first = 0;
            for (usize at = 0; at < stream.reliable.Size(); ++at) {
                const Entry& entry = stream.reliable[at];
                if (entry.IsLive() && entry.call->Schema().function->id == rpc) {
                    first = count++ == 0 ? at : first;
                }
            }

            streams.Add(ShownConnection(options, peer->number),
                        NetObjectId(stream.index, replication_->slots_[stream.index].generation),
                        count, count != 0 ? WaitOf(*peer, stream, first) : NetRpcWait::Send);
        }
    }

    streams.Finish();
    usize held = 0;
    for (usize line = 0; line < hold_->Lines(); ++line) {
        for (const UniquePtr<NetHeldRpc>& call : hold_->At(line).calls) {
            held += call->Schema().function->id == rpc ? 1 : 0;
        }
    }

    if (held != 0) {
        out.AppendFormat("  {} held until their object and the objects in their arguments are "
                         "replicated and the distance of their object is judged\n",
                         held);
    }

    return out.Status();
}

Result<void> NetRpcOutbox::DescribePending(uint32 connection,
                                           StringBuilderBase& out) const noexcept {
    if (replication_->IsSending()) {
        return out.TryAppend(NetJudgingText);
    }

    NetRpcNameCounts names;
    const Peer* peer = FindPeer(connection);
    for (usize at = 0; peer != nullptr && at < peer->busy.Size(); ++at) {
        for (const Entry& entry : peer->busy[at]->reliable) {
            if (entry.IsLive()) {
                names.Add(entry.call->Name());
            }
        }
    }

    return names.Write(out);
}

} // namespace rocks::net
