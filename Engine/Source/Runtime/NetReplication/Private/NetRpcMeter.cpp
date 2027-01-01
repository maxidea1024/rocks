#include <NetReplication/NetRpcMeter.h>

#include <Base/InitializerList.h>
#include <Core/Move.h>
#include <Meta/TypeSchema.h>
#include <NetBase/NetMemory.h>
#include <NetReplication/NetSchemaTable.h>
#include <NetReplication/NetTypeSchema.h>

namespace rocks::net {

namespace {

constexpr double LimitPercent = 100.0;

StringView StageName(NetRpcStage stage) noexcept {
    switch (stage) {
    case NetRpcStage::Call:
        return "not called";
    case NetRpcStage::Send:
        return "not sent";
    case NetRpcStage::Receive:
        return "not run";
    }

    return "";
}

} // namespace

uint64 NetRpcMeter::Row::Dropped(NetRpcStage stage) const noexcept {
    uint64 total = 0;
    for (const uint64 count : drops[static_cast<usize>(stage)]) {
        total += count;
    }

    return total;
}

uint64 NetRpcMeter::Row::Traffic() const noexcept {
    return Of(NetRpcTally::Called) + Of(NetRpcTally::Enqueued) + Of(NetRpcTally::Received);
}

bool NetRpcMeter::Row::IsUsed() const noexcept {
    return Traffic() != 0 || Dropped(NetRpcStage::Receive) != 0;
}

NetRpcSentCounts::NetRpcSentCounts() noexcept : rows_(NetAllocator()) {
}

NetRpcMeter::NetRpcMeter() noexcept : rows_(NetAllocator()), indices_(NetAllocator()) {
}

Result<void> NetRpcMeter::TryInitialize(const NetSchemaTable& table) noexcept {
    if (isReady_) {
        return Result<void>::Success();
    }

    rows_.Clear(); // 앞에서 메모리가 모자랐으면 처음부터 한다
    indices_.Clear();
    for (uint32 number = 0; number < table.Count(); ++number) {
        for (const NetRpcSchema& rpc : table.At(number)->Rpcs()) {
            if (indices_.Find(rpc.function->id) != nullptr) {
                continue; // 앞의 타입에서 상속한 것이다
            }

            if (!rows_.TryPushBack(Row{.rpc = &rpc}) ||
                !indices_.Insert(rpc.function->id, static_cast<uint32>(rows_.Size() - 1))) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }
        }
    }

    isReady_ = true;
    return Result<void>::Success();
}

NetRpcMeter::Row* NetRpcMeter::Find(const Guid& rpc) noexcept {
    const uint32* index = indices_.Find(rpc);
    return index != nullptr ? &rows_[*index] : nullptr;
}

const NetRpcMeter::Row* NetRpcMeter::Find(const Guid& rpc) const noexcept {
    const uint32* index = indices_.Find(rpc);
    return index != nullptr ? &rows_[*index] : nullptr;
}

void NetRpcMeter::Add(const Guid& rpc, NetRpcTally what, uint64 count) noexcept {
    if (Row* row = Find(rpc); row != nullptr) {
        row->counts[static_cast<usize>(what)] += count;
    }
}

Result<void> NetRpcMeter::TryPrepare(NetRpcSentCounts& counts) const noexcept {
    return counts.rows_.TryResize(rows_.Size());
}

void NetRpcMeter::AddTo(NetRpcSentCounts& counts, const Guid& rpc, NetRpcTally what,
                        uint64 count) const noexcept {
    if (const uint32* index = indices_.Find(rpc); index != nullptr) {
        counts.rows_[*index].counts[static_cast<usize>(what)] += count;
        counts.isUsed_ = true;
    }
}

void NetRpcMeter::Take(NetRpcSentCounts& counts) noexcept {
    if (!counts.isUsed_) {
        return;
    }

    counts.isUsed_ = false;
    for (usize index = 0; index < counts.rows_.Size(); ++index) {
        for (usize what = 0; what < static_cast<usize>(NetRpcTally::Count); ++what) {
            rows_[index].counts[what] += counts.rows_[index].counts[what];
        }

        counts.rows_[index] = {};
    }
}

void NetRpcMeter::AddDrop(const Guid& rpc, NetRpcStage stage, NetRpcDrop why,
                          uint64 count) noexcept {
    if (Row* row = Find(rpc); row != nullptr) {
        row->drops[static_cast<usize>(stage)][static_cast<usize>(why)] += count;
    }
}

void NetRpcMeter::NoteRate(const Guid& rpc, double used) noexcept {
    if (Row* row = Find(rpc); row != nullptr && used > row->rate) {
        row->rate = used;
    }
}

uint64 NetRpcMeter::Total(const Guid& rpc, NetRpcTally what) const noexcept {
    const Row* row = Find(rpc);
    return row != nullptr ? row->Of(what) : 0;
}

uint64 NetRpcMeter::Drops(const Guid& rpc, NetRpcStage stage, NetRpcDrop why) const noexcept {
    const Row* row = Find(rpc);
    return row != nullptr ? row->drops[static_cast<usize>(stage)][static_cast<usize>(why)] : 0;
}

uint64 NetRpcMeter::Sum(NetRpcTally what) const noexcept {
    uint64 total = 0;
    for (const Row& row : rows_) {
        total += row.Of(what);
    }

    return total;
}

uint64 NetRpcMeter::SumDrops(NetRpcStage stage, NetRpcDrop why) const noexcept {
    uint64 total = 0;
    for (const Row& row : rows_) {
        total += row.drops[static_cast<usize>(stage)][static_cast<usize>(why)];
    }

    return total;
}

void NetRpcMeter::WriteRow(const Row& row, StringBuilderBase& out) noexcept {
    uint64 dropped = 0;
    uint64 most = 0;
    NetRpcDrop why = NetRpcDrop::None;
    for (const auto& stage : row.drops) {
        for (usize reason = 0; reason < DropCount; ++reason) {
            dropped += stage[reason];
            if (stage[reason] > most) {
                most = stage[reason];
                why = static_cast<NetRpcDrop>(reason);
            }
        }
    }

    out.AppendFormat("{:>8} {:>8} {:>8} {:>8} {:>10} {:>6.0f}%  {}", row.Of(NetRpcTally::Enqueued),
                     row.Of(NetRpcTally::Executed) + row.Of(NetRpcTally::Local),
                     row.Of(NetRpcTally::Resent), dropped, row.Of(NetRpcTally::SentBytes),
                     row.rate * LimitPercent, row.rpc->FullName());
    if (why != NetRpcDrop::None) {
        out.AppendFormat("  ({} {})", most, NetRpcDropName(why));
    }

    out.Append("\n");
}

void NetRpcMeter::WriteDetail(const Row& row, StringBuilderBase& out) noexcept {
    out.AppendFormat("{}\n", row.rpc->FullName());
    out.AppendFormat("  called {}, {} of them here\n", row.Of(NetRpcTally::Called),
                     row.Of(NetRpcTally::Local));
    out.AppendFormat("  to connections: {}, confirmed {}, unreliable sent {}, resent {}, "
                     "{} argument bytes\n",
                     row.Of(NetRpcTally::Enqueued), row.Of(NetRpcTally::Confirmed),
                     row.Of(NetRpcTally::UnreliableSent), row.Of(NetRpcTally::Resent),
                     row.Of(NetRpcTally::SentBytes));
    out.AppendFormat("  received {}, ran {}\n", row.Of(NetRpcTally::Received),
                     row.Of(NetRpcTally::Executed));
    for (const NetRpcStage stage : {NetRpcStage::Call, NetRpcStage::Send, NetRpcStage::Receive}) {
        if (row.Dropped(stage) == 0) {
            continue;
        }

        out.AppendFormat("  {}:", StageName(stage));
        const auto& drops = row.drops[static_cast<usize>(stage)];
        for (usize reason = 0; reason < DropCount; ++reason) {
            if (drops[reason] != 0) {
                out.AppendFormat(" {} {}", NetRpcDropName(static_cast<NetRpcDrop>(reason)),
                                 drops[reason]);
            }
        }

        out.Append("\n");
    }

    if (row.rate != 0.0) {
        out.AppendFormat("  used at most {:.0f}% of its rate limit\n", row.rate * LimitPercent);
    }
}

Result<void> NetRpcMeter::Describe(StringView name, StringBuilderBase& out, Visit visit, void* user,
                                   usize maxLines) const noexcept {
    if (!name.IsEmpty()) {
        bool found = false;
        for (const Row& row : rows_) {
            if (row.rpc->FullName().StartsWith(name)) {
                found = true;
                WriteDetail(row, out);
                if (visit != nullptr) {
                    visit(*row.rpc, out, user);
                }
            }
        }

        return found ? out.Status() : Result<void>::Failure(ErrorCode::NotFound);
    }

    Array<const Row*> used(NetAllocator());
    for (const Row& row : rows_) {
        if (row.IsUsed()) {
            if (auto added = used.TryPushBack(&row); !added) {
                return added;
            }
        }
    }

    used.Sort([](const Row* left, const Row* right) noexcept {
        const uint64 leftTraffic = left->Traffic();
        const uint64 rightTraffic = right->Traffic();
        return leftTraffic != rightTraffic
                   ? leftTraffic > rightTraffic
                   : StringView::CompareBytes(left->rpc->FullName(), right->rpc->FullName()) < 0;
    });
    out.Append("    sent      ran   resent  dropped      bytes    rate  rpc\n");
    for (usize at = 0; at < used.Size() && at < maxLines; ++at) {
        WriteRow(*used[at], out);
    }

    if (used.Size() > maxLines) {
        out.AppendFormat("{} more were used. Name one: net.rpcs Door::Open\n",
                         used.Size() - maxLines);
    }

    out.AppendFormat("{} of {} RPCs of this world were never used\n", rows_.Size() - used.Size(),
                     rows_.Size());
    return out.Status();
}

} // namespace rocks::net
