#include "NetStateTextParts.h"

#include <Core/Algorithms.h>
#include <Core/Math/MathUtility.h>
#include <NetBase/NetMemory.h>
#include <NetReplication/NetServerReplication.h>

// 여러 객체를 모아 글로 쓴다(net.scope, net.grid, net.filters — Docs/Design/GameNetworking 7.31절).
// 객체 하나의 까닭은 NetServerReplicationWhy.cpp가 쓴다. 읽기만 하고 게임 코드를 부르지 않는다.
namespace rocks::net {

namespace net_lists_detail {

struct Ranked {
    double value = 0.0;
    uint32 index = 0;
};

// 값이 큰 것부터 Capacity개만 남긴다. 같은 값이면 먼저 넣은 것이 앞이다.
template <uint32 Capacity>
class Top {
public:
    void Add(double value, uint32 index) noexcept {
        uint32 at = count_;
        while (at != 0 && entries_[at - 1].value < value) {
            --at;
        }

        if (at == Capacity) {
            return;
        }

        count_ += count_ < Capacity ? 1 : 0;
        for (uint32 later = count_ - 1; later > at; --later) {
            entries_[later] = entries_[later - 1];
        }

        entries_[at] = Ranked{.value = value, .index = index};
    }

    Span<const Ranked> View() const noexcept {
        return Span<const Ranked>(entries_, count_);
    }

private:
    Ranked entries_[Capacity];
    uint32 count_ = 0;
};

// 격자에 넣은 묶음 하나다.
struct Placed {
    uint32 layer = 0;
    NetInterestGrid::Cell cell;
    uint32 index = 0;

    bool IsBeside(const Placed& other) const noexcept {
        return layer == other.layer && cell == other.cell;
    }
};

bool ComesBefore(const Placed& left, const Placed& right) noexcept {
    return left.layer != right.layer     ? left.layer < right.layer
           : left.cell.x != right.cell.x ? left.cell.x < right.cell.x
           : left.cell.y != right.cell.y ? left.cell.y < right.cell.y
                                         : left.index < right.index;
}

} // namespace net_lists_detail

Result<void> NetServerReplication::DescribeScope(const NetObjectTextOptions& options,
                                                 StringBuilderBase& out) const noexcept {
    constexpr uint32 MaxWaiting = 20;
    constexpr uint32 MaxRecent = 20;
    const uint32 number = options.connection;
    const Connection* connection = ConnectionOf(number);
    if (connection == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (sending_) {
        return out.TryAppend(NetJudgingText);
    }

    struct TypeCounts {
        uint32 schema = 0;
        uint32 total = 0;
        uint32 reasons[ReasonCount] = {};
    };

    Array<TypeCounts> types(NetAllocator());
    if (auto sized = types.TryResize(table_->Count()); !sized) {
        return sized;
    }

    for (uint32 schema = 0; schema < types.Size(); ++schema) {
        types[schema].schema = schema;
    }

    uint32 blocks[BlockCount] = {};
    uint32 reached = 0;
    uint32 unopened = 0;
    uint32 mismatched = 0;
    net_lists_detail::Top<MaxWaiting> waiting;
    for (uint32 index = 1; index < slots_.Size(); ++index) {
        for (usize phase = 0; phase < PhaseCount; ++phase) {
            if (IsPending(*connection, static_cast<Phase>(phase), index)) {
                waiting.Add(WaitedOf(*connection, index), index);
            }
        }

        const Slot& slot = slots_[index];
        if (slot.state != SlotState::Live) {
            continue;
        }

        const NetInterestWhy why = ExplainInterest(number, index);
        mismatched += MatchesScope(number, NetObjectId(index, slot.generation)) ? 0 : 1;
        if (Reaches(index, number)) {
            TypeCounts& type = types[slot.parts[0].schema];
            ++type.total;
            ++type.reasons[static_cast<usize>(ReasonOf(number, index, why))];
            ++reached;
            const Record* record = FindRecord(*connection, index);
            unopened += record == nullptr || !IsReceiving(*record) ? 1 : 0;
        } else {
            const uint32 found = BlocksOf(number, index, why);
            for (uint32 block = 0; block < BlockCount; ++block) {
                blocks[block] += found >> block & 1;
            }
        }
    }

    out.AppendFormat("connection {} (server pass {}): {} of {} objects are in scope\n",
                     ShownConnection(options, number), revision_, reached, liveCount_);
    if (unopened != 0) {
        out.AppendFormat("  {} of them wait until their level is open there\n", unopened);
    }

    if (mismatched != 0) {
        out.AppendFormat("  BUG: {} records do not match\n", mismatched);
    }

    algo::Sort(types.View(), [](const TypeCounts& left, const TypeCounts& right) noexcept {
        return left.total != right.total ? left.total > right.total : left.schema < right.schema;
    });
    for (const TypeCounts& type : types) {
        if (type.total == 0) {
            break;
        }

        out.AppendFormat("  {} {}:", type.total, table_->At(type.schema)->Schema().Name());
        bool isFirst = true;
        for (uint32 reason = 0; reason < ReasonCount; ++reason) {
            if (type.reasons[reason] != 0) {
                out.AppendFormat("{} {} {}", isFirst ? "" : ",", type.reasons[reason],
                                 ReasonName(static_cast<Reason>(reason)));
                isFirst = false;
            }
        }

        out.Append("\n");
    }

    out.AppendFormat("{} are out of scope", liveCount_ - reached);
    out.Append(liveCount_ == reached ? "\n" : "; one with two reasons counts in both:\n");
    for (uint32 block = 0; block < BlockCount; ++block) {
        if (blocks[block] != 0) {
            out.AppendFormat("  {} {}\n", blocks[block], BlockName(static_cast<Block>(block)));
        }
    }

    out.Append(waiting.View().IsEmpty() ? "nothing waits to be sent\n"
                                        : "waiting longest to be sent:\n");
    for (const net_lists_detail::Ranked& entry : waiting.View()) {
        const Record* record = FindRecord(*connection, entry.index);
        AppendObjectName(out.Append("  "), entry.index, options);
        out.AppendFormat(": {} passes, sent every {}", static_cast<uint32>(entry.value),
                         IntervalOf(*connection, entry.index));
        {
            NetTextNotes notes(out);
            notes.AddIf(record->state == NetRecordState::Creating, "its start");
            notes.AddIf(record->state == NetRecordState::Destroying, "its end");
            notes.AddIf(record->large, "large");
        }

        out.Append("\n");
    }

    const NetScopeHistory& history = connection->history;
    out.Append(history.Count() == 0 ? "nothing came in or left since it joined\n"
                                    : "last changes:\n");
    for (uint32 age = 0; age < history.Count() && age < MaxRecent; ++age) {
        const NetScopeChange& change = history.At(age);
        const uint32 index = change.object.Index();
        out.Append("  ");
        if (IdAt(index) == change.object) {
            AppendObjectName(out, index, options);
        } else {
            AppendObjectId(out, change.object);
            out.Append(" (gone)");
        }

        AppendScopeChange(out.Append(" "), change, revision_);
        out.Append("\n");
    }

    return out.Status();
}

Result<void> NetServerReplication::DescribeGrid(const NetObjectTextOptions& options,
                                                StringBuilderBase& out) const noexcept {
    using net_lists_detail::Placed;
    using net_lists_detail::Ranked;
    constexpr uint32 MaxListed = 10;
    if (sending_) {
        return out.TryAppend(NetJudgingText);
    }

    const NetInterestGrid& grid = interest_.Grid();
    struct TypeReach {
        double reach = 0.0;
        uint32 count = 0;
    };

    Array<TypeReach> types(NetAllocator());
    Array<Placed> placed(NetAllocator());
    usize total = 0;
    for (uint32 layer = 0; layer < NetInterestGrid::LayerCount; ++layer) {
        total += grid.CountIn(layer);
    }

    if (auto sized = types.TryResize(table_->Count()); !sized) {
        return sized;
    }

    if (auto reserved = placed.TryEnsureCapacity(total); !reserved) {
        return reserved;
    }

    uint32 ungrouped = 0;
    uint32 firstUngrouped[MaxListed] = {};
    uint32 cut = 0;
    uint32 unplaced = 0;
    for (uint32 index = 1; index < slots_.Size(); ++index) {
        const Slot& slot = slots_[index];
        if (slot.state != SlotState::Live || slot.filter != NetObjectFilter::Spatial) {
            continue;
        }

        const uint32 root = interest_.RootOf(index);
        if (root == 0) {
            if (ungrouped < MaxListed) {
                firstUngrouped[ungrouped] = index;
            }

            ++ungrouped;
        }

        if (root == index && !grid.Contains(index)) {
            ++unplaced;
        }

        if (root != index || !grid.Contains(index) || grid.IsEverywhere(index)) {
            continue;
        }

        (void)placed.TryPushBack(
            Placed{.layer = grid.LayerOf(index), .cell = grid.CellOf(index), .index = index});
        cut += interest_.IsReachCut(index) ? 1 : 0;
        // 넓은 것이 뿌리에 붙은 부속일 수 있다.
        TypeReach& type = types[slots_[interest_.WidestOf(index)].parts[0].schema];
        type.reach = math::Max(type.reach, grid.ReachOf(index));
        ++type.count;
    }

    const auto list = [&](Span<const uint32> indices, uint32 count) noexcept {
        for (uint32 at = 0; at < indices.Size() && at < count; ++at) {
            AppendObjectName(out.Append(at == 0 ? ": " : ", "), indices[at], options);
        }

        if (count > MaxListed) {
            out.AppendFormat(" and {} more", count - MaxListed);
        }

        out.Append("\n");
    };
    out.AppendFormat("{} groups have a place (server pass {})\n", placed.Size(), revision_);
    algo::Sort(placed.View(), net_lists_detail::ComesBefore);
    net_lists_detail::Top<MaxListed> crowded; // 칸의 첫 묶음의 자리다
    for (usize begin = 0; begin < placed.Size();) {
        const uint32 layer = placed[begin].layer;
        usize at = begin;
        usize cells = 0;
        usize most = 0;
        while (at < placed.Size() && placed[at].layer == layer) {
            const usize first = at;
            while (at < placed.Size() && placed[at].IsBeside(placed[first])) {
                ++at;
            }

            ++cells;
            most = math::Max(most, at - first);
            crowded.Add(static_cast<double>(at - first), static_cast<uint32>(first));
        }

        out.AppendFormat("  layer {}, cells of {} cm: {} groups in {} cells, at most {} in one\n",
                         layer, static_cast<uint64>(grid.SideOf(layer) + 0.5), at - begin, cells,
                         most);
        begin = at;
    }

    if (!crowded.View().IsEmpty()) {
        out.Append("fullest cells:\n");
    }

    for (const Ranked& entry : crowded.View()) {
        const Placed& first = placed[entry.index];
        const double side = grid.SideOf(first.layer);
        out.AppendFormat("  layer {} around ({}, {}): {} groups, one is ", first.layer,
                         static_cast<int64>((first.cell.x + 0.5) * side),
                         static_cast<int64>((first.cell.y + 0.5) * side),
                         static_cast<uint32>(entry.value));
        AppendObjectName(out, first.index, options);
        out.Append("\n");
    }

    net_lists_detail::Top<MaxListed> widest;
    for (uint32 schema = 0; schema < types.Size(); ++schema) {
        if (types[schema].count != 0) {
            widest.Add(types[schema].reach, schema);
        }
    }

    if (!widest.View().IsEmpty()) {
        out.Append("widest classes:\n");
    }

    for (const Ranked& entry : widest.View()) {
        out.AppendFormat("  {}: sets the radius of {} groups, up to {} cm\n",
                         table_->At(entry.index)->Schema().Name(), types[entry.index].count,
                         static_cast<uint64>(entry.value + 0.5));
    }

    uint32 everywhere = 0;
    uint32 firstEverywhere[MaxListed] = {};
    grid.VisitEverywhere([&](uint32 index) noexcept {
        if (everywhere < MaxListed) {
            firstEverywhere[everywhere] = index;
        }

        ++everywhere;
    });
    out.AppendFormat("{} groups have no known place and are near everyone", everywhere);
    list(Span<const uint32>(firstEverywhere), everywhere);
    out.AppendFormat("{} objects have no group root yet and are not judged", ungrouped);
    list(Span<const uint32>(firstUngrouped), ungrouped);
    if (unplaced != 0) {
        out.AppendFormat("{} groups are placed in the next pass\n", unplaced);
    }

    if (cut != 0) {
        out.AppendFormat("{} groups had their radius cut to fit the largest cell\n", cut);
    }

    for (uint32 number = 1; number <= connections_.Size() && !out.HasFailed(); ++number) {
        if (!connections_[number - 1]) {
            continue;
        }

        out.AppendFormat("  conn {}:", ShownConnection(options, number));
        const Span<const Vec3d> views = interest_.ViewsOf(number);
        for (usize view = 0; view < views.Size(); ++view) {
            uint32 around = 0;
            grid.VisitAround(views[view], [&around](uint32) noexcept { ++around; });
            out.AppendFormat("{} view {} looks through {} groups", view == 0 ? "" : ",", view,
                             around);
        }

        out.Append(views.IsEmpty() ? " looks at nothing\n" : "\n");
    }

    return out.Status();
}

Result<void> NetServerReplication::DescribeFilters(StringBuilderBase& out) const noexcept {
    if (sending_) {
        return out.TryAppend(NetJudgingText);
    }

    // 번호 0은 이름을 적지 못한 객체의 것이다.
    Array<uint32> users(NetAllocator());
    if (auto sized = users.TryResize(math::Max(filters_.End(), 1u)); !sized) {
        return sized;
    }

    for (uint32 index = 1; index < slots_.Size(); ++index) {
        const Slot& slot = slots_[index];
        if (slot.state == SlotState::Live && slot.filter == NetObjectFilter::Custom) {
            ++users[slot.custom];
        }
    }

    if (filters_.End() <= 1 && users[0] == 0) {
        return out.TryAppend("no filter is registered and no actor asks for one\n");
    }

    out.AppendFormat("server pass {}\n", revision_);
    for (uint32 number = 1; number < filters_.End() && !out.HasFailed(); ++number) {
        const NetFilterSet::Entry& entry = filters_.At(number);
        AppendFilterName(out.Append("  "), *registry_, entry.name);
        out.AppendFormat(": {} objects, ", users[number]);
        if (entry.filter == nullptr) {
            out.Append("not registered, so only their owners receive them\n");
            continue;
        }

        out.AppendFormat("asked again every {} passes{}; {} questions, {} in the last pass",
                         entry.slicePasses, entry.usesLeaveDelay ? " with the leave delay" : "",
                         entry.asked, entry.askedPass == filterPass_ ? entry.askedInPass : 0u);
        if (entry.timedAsked != 0) {
            out.AppendFormat(", {} ns for one", entry.timedNs / entry.timedAsked);
        }

        out.Append("\n");
    }

    if (users[0] != 0) {
        out.AppendFormat("  {} objects lost the name of their filter when memory ran out\n",
                         users[0]);
    }

    return out.Status();
}

} // namespace rocks::net
