#include "NetSendOrder.h"
#include "NetStateTextParts.h"

#include <Core/Math/MathUtility.h>
#include <NetReplication/NetRpcOutbox.h>
#include <NetReplication/NetServerLevels.h>
#include <NetReplication/NetServerReplication.h>

// 연결이 객체를 왜 받거나 받지 않는지를 글로 쓴다(net.why — Docs/Design/GameNetworking 7.31절).
// 판정이 쓰는 함수로 구하므로 판정과 다른 답을 하지 않는다. 읽기만 하고 게임 코드를 부르지 않는다.
namespace rocks::net {

namespace net_why_detail {

// 줄의 이름과 그 뒤의 빈칸이다. 값이 한 칸에 맞춰 선다.
StringBuilderBase& BeginLine(StringBuilderBase& out, StringView name) noexcept {
    constexpr StringView Spaces = "             ";
    out.Append("  ").Append(name);
    return out.Append(Spaces.SliceBytes(
        0, name.ByteCount() < Spaces.ByteCount() ? Spaces.ByteCount() - name.ByteCount() : 1));
}

// 글에 적을 cm다. 셈이 넘치지 않게 자른다.
uint64 ShownCm(double value) noexcept {
    return static_cast<uint64>(math::Min(value, 1.0e15) + 0.5);
}

double LimitOf(const NetInterestWhy& why) noexcept {
    return why.reach * (why.isKept ? NetInterestKeepScale : 1.0);
}

StringView CauseText(NetScopeCause cause) noexcept {
    switch (cause) {
    case NetScopeCause::Judged:
        return "judged by distance, owner, pins and dependencies";
    case NetScopeCause::Cells:
        return "its cell is not loaded there";
    case NetScopeCause::Filter:
        return "its filter answered";
    case NetScopeCause::Gates:
        return "its owner, group or filter changed";
    }

    return "judged";
}

} // namespace net_why_detail

void AppendScopeChange(StringBuilderBase& out, const NetScopeChange& change,
                       uint32 revision) noexcept {
    out.AppendFormat("{} {} passes ago: {}", change.entered ? "entered" : "left",
                     revision - change.pass, net_why_detail::CauseText(change.cause));
}

uint32 NetServerReplication::BlocksOf(uint32 connection, uint32 index,
                                      const NetInterestWhy& why) const noexcept {
    const Slot& slot = slots_[index];
    const bool isOwned = slot.owner == connection;
    const bool isLive = slot.state == SlotState::Live;
    uint32 blocks = 0;
    const auto add = [&blocks](Block block, bool isOn) noexcept {
        blocks |= uint32{isOn} << static_cast<uint32>(block);
    };
    add(Block::OwnerOnly, slot.filter == NetObjectFilter::OwnerOnly && !isOwned);
    if (isLive && slot.filter == NetObjectFilter::Spatial && !isOwned && !why.isNear) {
        blocks |= DistanceBlocksOf(connection, index, why);
    }

    if (isLive && slot.filter == NetObjectFilter::Custom && !isOwned &&
        !IsAllowed(*ConnectionOf(connection), index)) {
        const bool hasFilter = filters_.At(slot.custom).filter != nullptr;
        const bool isJudged = IsJudged(index);
        const bool isHeld = interest_.IsHeld(index);
        add(Block::NoFilter, !hasFilter);
        add(Block::FilterWaits, hasFilter && !isJudged && isHeld);
        add(Block::FilterNotAsked, hasFilter && !isJudged && !isHeld);
        add(Block::Refused, hasFilter && isJudged);
    }

    add(Block::OutsideGroup, !slot.group.IsNull() && !groups_.IsMember(slot.group, connection));
    return blocks;
}

uint32 NetServerReplication::DistanceBlocksOf(uint32 connection, uint32 index,
                                              const NetInterestWhy& why) const noexcept {
    const auto bit = [](Block block, bool isOn) noexcept {
        return uint32{isOn} << static_cast<uint32>(block);
    };
    if (why.root == 0) {
        return bit(Block::NoRoot, true);
    }

    if (why.isPending || !interest_.IsJudged(index) || !interest_.HasJudged(connection)) {
        return bit(Block::NotJudged, true);
    }

    const bool isHeld = why.owned != 0 || why.pinned != 0;
    return bit(Block::TooFar, !isHeld && !why.isInRange && why.source == 0) |
           bit(Block::NoCell, !isHeld && why.isBlocked) | bit(Block::Later, why.isWanted);
}

NetServerReplication::Reason
NetServerReplication::ReasonOf(uint32 connection, uint32 index,
                               const NetInterestWhy& why) const noexcept {
    const Slot& slot = slots_[index];
    if (slot.filter == NetObjectFilter::Always) {
        return Reason::Always;
    }

    if (slot.owner == connection) {
        return Reason::Owned;
    }

    if (why.isLeaving) {
        return Reason::Leaving;
    }

    if (slot.filter == NetObjectFilter::Custom) {
        return IsJudged(index) && filters_.At(slot.custom).filter != nullptr ? Reason::Filter
                                                                             : Reason::Carried;
    }

    if (why.root == 0 || why.isPending || !interest_.IsJudged(index)) {
        return Reason::Carried;
    }

    return why.pinned != 0  ? Reason::Pinned
           : why.owned != 0 ? Reason::Owned
           : !why.isWanted  ? Reason::Stale
           : why.isInRange  ? Reason::InRange
                            : Reason::Brought;
}

StringView NetServerReplication::BlockName(Block block) noexcept {
    switch (block) {
    case Block::OwnerOnly:
        return "owner only";
    case Block::NotJudged:
        return "not judged yet";
    case Block::NoRoot:
        return "no group root";
    case Block::TooFar:
        return "too far";
    case Block::NoCell:
        return "cell not loaded there";
    case Block::Later:
        return "about to come in";
    case Block::NoFilter:
        return "filter not registered";
    case Block::FilterWaits:
        return "filter waits for a place";
    case Block::FilterNotAsked:
        return "filter not asked yet";
    case Block::Refused:
        return "refused by a filter";
    case Block::OutsideGroup:
        return "not in the group";
    }

    return "blocked";
}

StringView NetServerReplication::ReasonName(Reason reason) noexcept {
    switch (reason) {
    case Reason::Always:
        return "always";
    case Reason::Owned:
        return "owned";
    case Reason::Filter:
        return "filter";
    case Reason::Carried:
        return "judged again soon";
    case Reason::Pinned:
        return "pinned";
    case Reason::InRange:
        return "near";
    case Reason::Brought:
        return "brought";
    case Reason::Leaving:
        return "leaving";
    case Reason::Stale:
        return "about to leave";
    }

    return "in scope";
}

void NetServerReplication::AppendBlock(StringBuilderBase& out, Block block, uint32 connection,
                                       uint32 index, const NetInterestWhy& why) const noexcept {
    const Slot& slot = slots_[index];
    switch (block) {
    case Block::OwnerOnly:
        out.Append("owner only");
        break;
    case Block::NotJudged:
        out.Append("its distance has not been judged yet");
        break;
    case Block::NoRoot:
        out.Append("it has no group root yet");
        break;
    case Block::TooFar: {
        const usize views = interest_.ViewsOf(connection).Size();
        if (views == 0) {
            out.Append("too far: this connection looks at nothing");
            break;
        }

        usize nearest = 0;
        for (usize view = 1; view < views; ++view) {
            nearest = why.distances[view] < why.distances[nearest] ? view : nearest;
        }

        out.AppendFormat("too far: {} cm from view {}, limit {} cm",
                         net_why_detail::ShownCm(why.distances[nearest]), nearest,
                         net_why_detail::ShownCm(net_why_detail::LimitOf(why)));
        break;
    }
    case Block::NoCell:
        if (const CellList* cells = CellsOf(slots_[why.root]); cells != nullptr) {
            levels_->AppendMissingCells(out, connection, cells->levels.View(), why.isKept);
        } else {
            out.Append("the cells at its place are not known yet");
        }

        break;
    case Block::Later:
        out.Append("it comes in at the next full judgement");
        break;
    case Block::NoFilter:
        AppendFilterName(out.Append("no filter is registered as "), *registry_,
                         filters_.At(slot.custom).name);
        break;
    case Block::FilterWaits:
        out.Append("its filter waits for its place");
        break;
    case Block::FilterNotAsked:
        out.Append("its filter has not been asked yet");
        break;
    case Block::Refused:
        AppendFilterName(out.Append("refused by filter "), *registry_,
                         filters_.At(slot.custom).name);
        break;
    case Block::OutsideGroup:
        AppendQuoted(out.Append("not in group "), groups_.Name(slot.group));
        break;
    }
}

void NetServerReplication::AppendBlocks(StringBuilderBase& out, uint32 blocks, uint32 connection,
                                        uint32 index, const NetInterestWhy& why) const noexcept {
    bool isFirst = true;
    for (uint32 number = 0; number < BlockCount; ++number) {
        if ((blocks >> number & 1) != 0) {
            out.Append(isFirst ? "" : "; ");
            isFirst = false;
            AppendBlock(out, static_cast<Block>(number), connection, index, why);
        }
    }
}

void NetServerReplication::AppendLeaveLeft(StringBuilderBase& out,
                                           const NetInterestWhy& why) const noexcept {
    const uint32 delay = interest_.LeaveDelayMs();
    out.AppendFormat("kept by the leave delay, {} ms left",
                     delay > why.leavingMs ? delay - why.leavingMs : 0u);
}

void NetServerReplication::AppendReason(StringBuilderBase& out, uint32 connection, uint32 index,
                                        const NetInterestWhy& why) const noexcept {
    const Slot& slot = slots_[index];
    const auto idOf = [this](uint32 number) noexcept {
        return NetObjectId(number, slots_[number].generation);
    };
    switch (ReasonOf(connection, index, why)) {
    case Reason::Always:
        out.Append("every connection receives it");
        break;
    case Reason::Owned:
        if (slot.owner == connection) {
            out.Append("owned");
        } else {
            AppendObjectId(out.Append("it owns "), idOf(why.owned));
            out.Append(" of the same group");
        }

        break;
    case Reason::Filter:
        AppendFilterName(out.Append("allowed by filter "), *registry_,
                         filters_.At(slot.custom).name);
        break;
    case Reason::Carried:
        out.Append("received so far; the next pass judges it again");
        break;
    case Reason::Pinned:
        AppendObjectId(out.Append("pinned as "), idOf(why.pinned));
        break;
    case Reason::InRange:
        out.Append(why.isEverywhere ? "its place is not known" : "in range");
        break;
    case Reason::Brought:
        AppendObjectId(out.Append("brought by "), idOf(why.source));
        break;
    case Reason::Leaving:
        AppendLeaveLeft(out, why);
        break;
    case Reason::Stale:
        out.Append("near when it was judged last, but not any more: ");
        AppendBlocks(out, DistanceBlocksOf(connection, index, why), connection, index, why);
        break;
    }
}

void NetServerReplication::NoteLevelWait(uint32 connection, uint32 index,
                                         NetTextNotes& notes) const noexcept {
    const Slot& slot = slots_[index];
    const Record* record = FindRecord(*ConnectionOf(connection), index);
    const bool isKnown = record != nullptr && record->state != NetRecordState::None &&
                         record->state != NetRecordState::Binding;
    if (slot.level == 0 || slot.state != SlotState::Live || isKnown) {
        return;
    }

    if (record != nullptr && record->state == NetRecordState::Binding) {
        notes.Next().Append("its number is on the way");
    } else if (levels_->IsOpen(connection, slot.level)) {
        // 껐다가 다시 켠 것은 앞 번호의 끝이 도착한 뒤에 새 번호를 보낸다.
        notes.Next().Append("its number has not been sent there yet");
    } else {
        notes.Next().Append("its level is not open there: ");
        notes.Append(levels_->LinkTextOf(connection, slot.level));
    }
}

void NetServerReplication::NoteWhyUnknown(uint32 index, uint32 connection,
                                          NetTextNotes& notes) const noexcept {
    if (sending_) {
        notes.Next().Append("being judged now");
        return;
    }

    notes.AddIf(slots_[index].state != SlotState::Live, "the object has ended");
    NoteLevelWait(connection, index, notes);
    const NetInterestWhy why = ExplainInterest(connection, index);
    const uint32 blocks = BlocksOf(connection, index, why);
    for (uint32 number = 0; number < BlockCount; ++number) {
        if ((blocks >> number & 1) != 0) {
            AppendBlock(notes.Next(), static_cast<Block>(number), connection, index, why);
        }
    }
}

void NetServerReplication::AppendVerdict(StringBuilderBase& out, uint32 connection, uint32 index,
                                         const NetInterestWhy& why) const noexcept {
    if (Reaches(index, connection)) {
        AppendReason(out.Append("in scope: "), connection, index, why);
        NetTextNotes notes(out);
        NoteLevelWait(connection, index, notes);
    } else {
        out.Append("out of scope: ");
        AppendBlocks(out, BlocksOf(connection, index, why), connection, index, why);
    }

    if (!MatchesScope(connection, NetObjectId(index, slots_[index].generation))) {
        out.Append(" BUG: the record does not match");
    }

    out.Append("\n");
}

void NetServerReplication::DescribeGates(uint32 connection, uint32 index, const NetInterestWhy& why,
                                         const NetObjectTextOptions& options,
                                         StringBuilderBase& out) const noexcept {
    using net_why_detail::BeginLine;
    const Slot& slot = slots_[index];
    BeginLine(out, "level");
    if (slot.level == 0) {
        out.Append("ok (not placed in one)\n");
    } else if (levels_->IsOpen(connection, slot.level)) {
        out.Append(levels_->IsPersistent(slot.level) ? "ok (main level)\n" : "ok (open there)\n");
    } else {
        out.Append("not open there: ")
            .Append(levels_->LinkTextOf(connection, slot.level))
            .Append("\n");
    }

    BeginLine(out, "group");
    if (slot.group.IsNull()) {
        out.Append("ok (none)\n");
    } else {
        out.Append(groups_.IsMember(slot.group, connection) ? "ok (in " : "not a member (");
        AppendQuoted(out, groups_.Name(slot.group));
        out.Append(")\n");
    }

    BeginLine(out, "filter");
    switch (slot.filter) {
    case NetObjectFilter::Always:
        out.Append("Always");
        break;
    case NetObjectFilter::OwnerOnly:
        out.Append("OwnerOnly");
        break;
    case NetObjectFilter::Spatial:
        out.Append("Spatial");
        break;
    case NetObjectFilter::Custom:
        DescribeFilterAnswer(connection, index, why, out);
        break;
    }

    BeginLine(out.Append("\n"), "owned");
    if (slot.owner == connection) {
        out.Append("yes\n");
    } else if (slot.owner == 0) {
        out.Append("no (no owner)\n");
    } else {
        out.AppendFormat("no (owner {})\n", ShownConnection(options, slot.owner));
    }
}

void NetServerReplication::DescribeFilterAnswer(uint32 connection, uint32 index,
                                                const NetInterestWhy& why,
                                                StringBuilderBase& out) const noexcept {
    const Slot& slot = slots_[index];
    const NetFilterSet::Entry& entry = filters_.At(slot.custom);
    const bool isAllowed = IsAllowed(*ConnectionOf(connection), index);
    AppendFilterName(out.Append("Custom "), *registry_, entry.name);
    if (entry.filter == nullptr) {
        out.Append(": not registered");
        return;
    }

    if (!(slot.judgeAs.Index() == index)) {
        AppendObjectId(out.Append(" with the answer of "), slot.judgeAs);
    }

    if (why.isLeaving) {
        AppendLeaveLeft(out.Append(": refused, but "), why);
    } else if (interest_.IsHeld(index)) {
        out.Append(isAllowed ? ": waits for its place; received so far" : ": waits for its place");
    } else if (!IsJudged(index)) {
        out.Append(isAllowed ? ": not asked yet; received so far" : ": not asked yet");
    } else {
        out.Append(isAllowed ? ": allowed" : ": refused");
    }

    const uint32 judge = CanBorrow(slot) ? slot.judgeAs.Index() : index;
    if (IsJudged(index)) {
        const uint32 passes =
            1 + SlicePassesLeft(uint64{filterPass_} + 1, connection, judge, entry.slicePasses);
        out.AppendFormat(", asked again in {} {}", passes, passes == 1 ? "pass" : "passes");
    }
}

void NetServerReplication::DescribeDistance(uint32 connection, uint32 index,
                                            const NetInterestWhy& why,
                                            StringBuilderBase& out) const noexcept {
    using net_why_detail::BeginLine;
    using net_why_detail::ShownCm;
    const auto idOf = [this](uint32 number) noexcept {
        return NetObjectId(number, slots_[number].generation);
    };
    BeginLine(out, "group root");
    if (why.root == 0) {
        out.Append("none yet; it is not judged\n");
        return;
    }

    AppendObjectId(out, idOf(why.root));
    if (why.isPending) {
        out.Append(", changed; the next pass judges it\n");
        return;
    }

    if (why.isEverywhere) {
        out.Append(", its place is not known, so it is near everyone\n");
    } else {
        AppendObjectId(out.AppendFormat(", radius {} cm (set by ", ShownCm(why.reach)),
                       idOf(why.widest));
        out.Append(")\n");
    }

    BeginLine(out, "pinned");
    if (why.pinned != 0) {
        AppendObjectId(out.Append("yes ("), idOf(why.pinned));
        out.Append(")\n");
    } else {
        out.Append("no\n");
    }

    BeginLine(out, "distance");
    const usize views = interest_.ViewsOf(connection).Size();
    if (why.isEverywhere) {
        out.Append("ok (not measured)\n");
    } else if (views == 0) {
        out.Append("too far: this connection looks at nothing\n");
    } else {
        out.AppendFormat("{}, limit {} cm{}:", why.isInRange ? "ok" : "too far",
                         ShownCm(net_why_detail::LimitOf(why)),
                         why.isKept ? " (1.1 times the radius, because it is near already)" : "");
        for (usize view = 0; view < views; ++view) {
            out.AppendFormat("{} {} cm from view {}", view == 0 ? "" : ",",
                             ShownCm(why.distances[view]), view);
        }

        out.Append("\n");
    }

    BeginLine(out, "depends");
    if (why.source == 0) {
        out.Append("nothing in scope brings it\n");
    } else {
        AppendObjectId(out.Append("brought by "), idOf(why.source));
        if (why.target != index) {
            AppendObjectId(out.Append(" through "), idOf(why.target));
        }

        out.Append("\n");
    }

    BeginLine(out, "cells");
    const CellList* cells = CellsOf(slots_[why.root]);
    if (!interest_.IsCellRequired(why.root)) {
        out.Append("not required\n");
    } else if (why.isEverywhere) {
        out.Append("not looked at; its place is not known\n");
    } else if (cells == nullptr) {
        out.Append("not known yet\n");
    } else {
        levels_->DescribeCells(out, connection, cells->levels.View());
    }
}

NetServerReplication::NoSend NetServerReplication::WhyNotSend(const Record& record,
                                                              uint32 index) const noexcept {
    if (record.held) {
        return NoSend::OldPackets;
    }

    if (record.paused) {
        return NoSend::OutOfScope;
    }

    if (record.messageInFlight) {
        return NoSend::Message;
    }

    switch (record.state) {
    case NetRecordState::Creating:
    case NetRecordState::Destroying:
        // 하나만 보내고 결말을 기다린다.
        return record.inFlight == 0 ? NoSend::None : NoSend::Answer;
    case NetRecordState::Present:
        if (slots_[index].revision > record.sent) {
            return NoSend::None;
        }

        if (!record.rpcs) {
            return NoSend::Nothing;
        }

        // 처음 상태를 담지 않은 객체는 받는 쪽이 회차를 모른다.
        return slots_[index].revision == 0 ? NoSend::NoState
               : record.blocked            ? NoSend::TooLarge
               : record.rpcsStalled        ? NoSend::Structure
                                           : NoSend::None;
    case NetRecordState::None:
    case NetRecordState::Paused: // record.paused로만 나타낸다
        break;
    case NetRecordState::Binding:
        return NoSend::Number;
    }

    return NoSend::OutOfScope;
}

bool NetServerReplication::CanSend(const Record& record, uint32 index) const noexcept {
    return WhyNotSend(record, index) == NoSend::None;
}

StringView NetServerReplication::NoSendText(NoSend why) noexcept {
    switch (why) {
    case NoSend::None:
        return "waits for its next change";
    case NoSend::OldPackets:
        return "waits until its old packets are settled";
    case NoSend::OutOfScope:
        return "not sent while it is out of scope";
    case NoSend::Message:
        return "waits until its large message is confirmed";
    case NoSend::Answer:
        return "waits to hear whether its start or end arrived";
    case NoSend::Nothing:
        return "nothing to send";
    case NoSend::NoState:
        return "its RPCs wait for its first state";
    case NoSend::TooLarge:
        return "too large to send";
    case NoSend::Structure:
        return "its RPCs wait until its new components are confirmed";
    case NoSend::Number:
        return "waits until its number is confirmed";
    }

    return "nothing to send";
}

void NetServerReplication::DescribeSending(uint32 number, uint32 index,
                                           StringBuilderBase& out) const noexcept {
    using net_why_detail::BeginLine;
    const Connection& connection = *ConnectionOf(number);
    const Slot& slot = slots_[index];
    const Record* record = FindRecord(connection, index);
    BeginLine(out, "record");
    if (record == nullptr || record->state == NetRecordState::None) {
        out.Append("None\n");
        return;
    }

    out.AppendFormat("{}, sent {}, acked {}, epoch {}, in flight {}\n",
                     RecordStateName(record->paused ? NetRecordState::Paused : record->state),
                     record->sent, record->acked, record->epoch, record->inFlight);
    BeginLine(out, "queue");
    usize phase = 0;
    while (phase < PhaseCount && !IsPending(connection, static_cast<Phase>(phase), index)) {
        ++phase;
    }

    if (phase == PhaseCount) {
        out.Append(record->blocked ? NoSendText(NoSend::TooLarge)
                                   : NoSendText(WhyNotSend(*record, index)));
        out.Append("\n");
    } else {
        constexpr StringView Names[PhaseCount] = {"Destroy", "Required", "Rest", "Large"};
        const uint32 interval = IntervalOf(connection, index);
        const uint32 waited = WaitedOf(connection, index);
        out.AppendFormat("{}, waited {} passes, sent every {}", Names[phase], waited, interval);
        if (interval > 1) {
            const uint32 root = interest_.RootOf(index);
            uint32 left = 1;
            while (left < interval && !NetIsSendTurn(revision_ + left, record->sent,
                                                     root != 0 ? root : index, interval)) {
                ++left;
            }

            out.AppendFormat(", next in {}", left);
        }

        if (phase == static_cast<usize>(Phase::Rest)) {
            const NetSendScore of = SendScoreOf(connection, index, waited, interval);
            out.AppendFormat(", score {:.3f}", ScoreOf(sendSettings_, of));
            out.Append(prioritizer_ != nullptr ? " before the NetPrioritizer of the game" : "");
        }

        if (record->state != NetRecordState::Destroying && !IsWritable(slot)) {
            out.Append("; waits for its first state");
        }

        if (phase == static_cast<usize>(Phase::Large)) {
            if (connection.waitingBytes != 0 && connection.waitingIndex == index) {
                out.AppendFormat("; waits for {} bytes of room for messages",
                                 connection.waitingBytes);
            } else {
                out.Append("; goes as a message after those in front of it");
            }
        }

        constexpr StringView Kinds[DeferredCount] = {"its end", "it", "its first reliable RPC"};
        for (usize kind = 0; kind < DeferredCount; ++kind) {
            if (connection.deferred[kind] == index) {
                out.Append("; ")
                    .Append(Kinds[kind])
                    .Append(" did not fit in a packet and goes first in a later one");
            }
        }

        out.Append("\n");
    }

    const NetLinkCounts& counts = connection.counts;
    BeginLine(out, "connection");
    out.AppendFormat("ordered its updates {} passes ago: {} were due, {} of them waited longer "
                     "than {} passes, the longest {}",
                     revision_ - connection.queuedRevision, counts.pending, counts.starved,
                     sendSettings_.starvePasses, counts.longestWait);
    out.Append(counts.unsentPasses != 0 ? "; its line is full, look at net.conn\n" : "\n");
    if (HasConfirmed(connection, index)) {
        out.AppendFormat("  the client confirmed this state; if it does not show there, run "
                         "net.object {} on that client\n",
                         index);
    }
}

Result<void> NetServerReplication::DescribeWhy(NetObjectId id, const NetObjectTextOptions& options,
                                               StringBuilderBase& out) const noexcept {
    const uint32 index = id.Index();
    const uint32 number = options.connection;
    if (id.IsNull() || !(IdAt(index) == id) || (number != 0 && ConnectionOf(number) == nullptr)) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (sending_) {
        return out.TryAppend(NetJudgingText);
    }

    const Slot& slot = slots_[index];
    AppendObjectName(out, index, options);
    if (number != 0) {
        out.AppendFormat(" -> connection {}", ShownConnection(options, number));
    }

    out.AppendFormat(" (server pass {})\n", revision_);
    if (slot.state != SlotState::Live) {
        out.Append(slot.state == SlotState::Held ? "  not replicated; its level keeps the number\n"
                   : slot.state == SlotState::Stopping
                       ? "  ending: only the connections that had it get its last values and its "
                         "end\n"
                       : "  ended: only the connections that had it are told\n");
        if (number != 0) {
            DescribeSending(number, index, out);
        }

        return out.Status();
    }

    if (number == 0) {
        for (uint32 each = 1; each <= connections_.Size() && !out.HasFailed(); ++each) {
            if (connections_[each - 1]) {
                out.AppendFormat("  conn {}: ", ShownConnection(options, each));
                AppendVerdict(out, each, index, ExplainInterest(each, index));
            }
        }

        return out.Status();
    }

    const NetInterestWhy why = ExplainInterest(number, index);
    DescribeGates(number, index, why, options, out);
    if (slot.filter == NetObjectFilter::Spatial) {
        DescribeDistance(number, index, why, out);
    }

    const NetScopeHistory& history = ConnectionOf(number)->history;
    net_why_detail::BeginLine(out, "recent");
    uint32 age = 0;
    while (age < history.Count() && !(history.At(age).object == id)) {
        ++age;
    }

    if (age < history.Count()) {
        AppendScopeChange(out, history.At(age), revision_);
        out.Append("\n");
    } else {
        out.AppendFormat("not among the last {} changes\n", history.Count());
    }

    AppendVerdict(out.Append("  => "), number, index, why);
    DescribeSending(number, index, out);
    return out.Status();
}

} // namespace rocks::net
