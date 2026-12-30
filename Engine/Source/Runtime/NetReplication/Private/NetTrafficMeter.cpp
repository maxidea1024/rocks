#include "NetTrafficMeter.h"

#include "NetStateTextParts.h"

#include <Base/InitializerList.h>
#include <Core/Assert.h>
#include <Core/Move.h>
#include <NetBase/NetMemory.h>

namespace rocks::net {
namespace {

constexpr double BitsPerKilobit = 1000.0;
constexpr double Percent = 100.0;

double PerRecord(uint64 bits, uint64 records) noexcept {
    return records != 0 ? static_cast<double>(bits) / static_cast<double>(records) : 0.0;
}

} // namespace

NetTrafficMeter::Window::Window() noexcept : entries(NetAllocator()), schemas(NetAllocator()) {
}

NetTrafficMeter::NetTrafficMeter() noexcept : base_(NetAllocator()), pending_(NetAllocator()) {
}

Result<void> NetTrafficMeter::TryInitialize(uint32 schemas) noexcept {
    for (Array<NetSchemaTraffic>* counts : {&current_.schemas, &closed_.schemas, &base_}) {
        if (auto sized = counts->TryResize(schemas); !sized) {
            return sized;
        }
    }

    return Result<void>::Success();
}

void NetTrafficMeter::Advance(uint64 nowNs, Span<const NetSchemaTraffic> totals) noexcept {
    if (started_ && nowNs - startNs_ < WindowNs) {
        return;
    }

    if (started_) {
        current_.durationNs = nowNs - startNs_;
        for (usize schema = 0; schema < totals.Size(); ++schema) {
            const NetSchemaTraffic& now = totals[schema];
            const NetSchemaTraffic& before = base_[schema];
            current_.schemas[schema] = NetSchemaTraffic{.records = now.records - before.records,
                                                        .creates = now.creates - before.creates,
                                                        .bits = now.bits - before.bits,
                                                        .resent = now.resent - before.resent,
                                                        .large = now.large - before.large};
        }

        Window last = Move(closed_);
        closed_ = Move(current_);
        current_ = Move(last);
        hasClosed_ = true;
    }

    for (usize schema = 0; schema < totals.Size(); ++schema) {
        base_[schema] = totals[schema];
    }

    startNs_ = nowNs;
    started_ = true;
    current_.detailed = wanted_;
    current_.incomplete = false;
    if (wanted_) {
        current_.entries.Clear();
    } else {
        current_.entries.Reset();
        pending_.Empty();
    }
}

void NetTrafficMeter::AddField(uint32 schema, uint32 field, usize bits) noexcept {
    // 적지 못하면 그 bit는 header의 것으로 남는다.
    if (current_.detailed && !pending_.TryPushBack(PendingField{
                                 .schema = schema,
                                 .field = field,
                                 .bits = static_cast<uint32>(bits),
                             })) {
        current_.incomplete = true;
    }
}

void NetTrafficMeter::DropFields(usize first) noexcept {
    if (first < pending_.Size()) {
        (void)pending_.TryResize(first);
    }
}

void NetTrafficMeter::Add(const Key& key, const Entry& entry) noexcept {
    Entry* found = current_.entries.Find(key);
    if (found == nullptr) {
        const bool full = current_.entries.Count() >= MaxEntries && !IsUnlisted(key.kind);
        const Key place =
            full ? Key{.connection = key.connection,
                       .kind = key.kind == EntryKind::Object ? EntryKind::UnlistedObjects
                                                             : EntryKind::UnlistedFields}
                 : key;
        auto added = current_.entries.FindOrAdd(place, Entry{});
        if (!added) {
            current_.incomplete = true;
            return;
        }

        found = added.Value().value;
    }

    found->bits += entry.bits;
    found->records += entry.records;
    found->creates += entry.creates;
    found->schema = entry.schema;
}

void NetTrafficMeter::Commit(const Record& record, usize first, usize end) noexcept {
    if (!current_.detailed) {
        return;
    }

    Add(Key{.connection = record.connection,
            .kind = EntryKind::Object,
            .first = record.object.value},
        Entry{.bits = record.bits,
              .records = 1,
              .creates = record.create ? uint64{1} : uint64{0},
              .schema = record.schema});
    uint64 header = record.bits;
    for (usize at = first; at < end; ++at) {
        const PendingField& field = pending_[at];
        ROCKS_ASSERT(field.bits <= header);
        header -= field.bits;
        Add(Key{.connection = record.connection,
                .kind = EntryKind::Field,
                .first = field.schema,
                .second = field.field},
            Entry{.bits = field.bits, .records = 1});
    }

    Add(Key{.connection = record.connection,
            .kind = EntryKind::RecordHeader,
            .first = record.schema},
        Entry{.bits = header, .records = 1});
}

bool NetTrafficMeter::IsBefore(const Line& left, const Line& right) noexcept {
    if (left.entry.bits != right.entry.bits) {
        return left.entry.bits > right.entry.bits;
    }

    if (left.key.first != right.key.first) {
        return left.key.first < right.key.first;
    }

    return left.key.second != right.key.second ? left.key.second < right.key.second
                                               : left.key.kind < right.key.kind;
}

Result<void> NetTrafficMeter::Describe(NetTrafficView view, uint32 connection,
                                       const NetSchemaTable& table,
                                       StringBuilderBase& out) const noexcept {
    if (!hasClosed_) {
        return out.TryAppend("nothing has been measured yet; try again in a second\n");
    }

    if (view == NetTrafficView::Schemas && connection == 0) {
        return DescribeSchemaTotals(table, out);
    }

    if (!closed_.detailed) {
        return out.TryAppend(current_.detailed || wanted_
                                 ? "the first second is still being measured; try again\n"
                                 : "objects, fields and single connections are only measured while "
                                   "net.stats.fields is on\n");
    }

    return DescribeEntries(view, connection, table, out);
}

Result<void> NetTrafficMeter::DescribeSchemaTotals(const NetSchemaTable& table,
                                                   StringBuilderBase& out) const noexcept {
    const double seconds = static_cast<double>(closed_.durationNs) / NanosecondsPerSecond;
    Array<uint32> order(NetAllocator());
    uint64 total = 0;
    for (uint32 schema = 0; schema < closed_.schemas.Size(); ++schema) {
        const NetSchemaTraffic& counts = closed_.schemas[schema];
        total += counts.bits;
        if (counts.records != 0 || counts.resent != 0) {
            if (auto pushed = order.TryPushBack(schema); !pushed) {
                return pushed;
            }
        }
    }

    order.Sort([this](uint32 left, uint32 right) noexcept {
        const uint64 first = closed_.schemas[left].bits;
        const uint64 second = closed_.schemas[right].bits;
        return first != second ? first > second : left < right;
    });

    out.AppendFormat("{:.1f} kbps of records over {:.2f} s\n",
                     static_cast<double>(total) / BitsPerKilobit / seconds, seconds);
    out.Append("     kbps  share  records/s  bits/record  creates/s  resent/s  large/s  class\n");
    for (usize line = 0; line < order.Size() && line < MaxLines; ++line) {
        const NetSchemaTraffic& counts = closed_.schemas[order[line]];
        const auto rate = [seconds](uint64 count) noexcept {
            return static_cast<double>(count) / seconds;
        };
        out.AppendFormat(
            "{:>9.1f} {:>5.1f}% {:>10.1f} {:>12.1f} {:>10.1f} {:>9.1f} {:>8.1f}  {}\n",
            rate(counts.bits) / BitsPerKilobit,
            total != 0 ? static_cast<double>(counts.bits) * Percent / static_cast<double>(total)
                       : 0.0,
            rate(counts.records), PerRecord(counts.bits, counts.records), rate(counts.creates),
            rate(counts.resent), rate(counts.large), table.At(order[line])->Schema().Name());
    }

    if (order.Size() > MaxLines) {
        out.AppendFormat("{} more\n", order.Size() - MaxLines);
    }

    return out.Status();
}

Result<void> NetTrafficMeter::DescribeEntries(NetTrafficView view, uint32 connection,
                                              const NetSchemaTable& table,
                                              StringBuilderBase& out) const noexcept {
    // 연결을 나누지 않고 다시 묶는다.
    Entries grouped(NetAllocator());
    auto failed = ErrorCode::None;
    uint64 total = 0;
    closed_.entries.ForEach([&](const Key& key, const Entry& entry) noexcept {
        const bool isObject =
            key.kind == EntryKind::Object || key.kind == EntryKind::UnlistedObjects;
        if ((connection != 0 && key.connection != connection) ||
            isObject != (view != NetTrafficView::Fields)) {
            return;
        }

        total += entry.bits;
        Key place = key;
        place.connection = 0;
        if (view == NetTrafficView::Schemas && key.kind == EntryKind::Object) {
            place.first = entry.schema;
        }

        auto added = grouped.FindOrAdd(place, Entry{});
        if (!added) {
            failed = added.Error();
            return;
        }

        Entry& sum = *added.Value().value;
        sum.bits += entry.bits;
        sum.records += entry.records;
        sum.creates += entry.creates;
        sum.schema = entry.schema;
    });

    Array<Line> lines(NetAllocator());
    if (failed == ErrorCode::None) {
        if (auto reserved = lines.TryReserve(grouped.Count()); !reserved) {
            failed = reserved.Error();
        }
    }

    if (failed != ErrorCode::None) {
        return Result<void>::Failure(failed);
    }

    grouped.ForEach([&lines](const Key& key, const Entry& entry) noexcept {
        (void)lines.TryPushBack(Line{.key = key, .entry = entry});
    });
    lines.Sort(&IsBefore);

    const double seconds = static_cast<double>(closed_.durationNs) / NanosecondsPerSecond;
    const bool fields = view == NetTrafficView::Fields;
    out.AppendFormat("{:.1f} kbps of records over {:.2f} s\n",
                     static_cast<double>(total) / BitsPerKilobit / seconds, seconds);
    out.Append(fields ? "     kbps  share   writes/s   bits/write  field\n"
                      : "     kbps  share  records/s  bits/record  creates/s  ");
    if (!fields) {
        out.Append(view == NetTrafficView::Schemas ? "class\n" : "object\n");
    }

    for (usize at = 0; at < lines.Size() && at < MaxLines; ++at) {
        const Key& key = lines[at].key;
        const Entry& entry = lines[at].entry;
        out.AppendFormat(
            "{:>9.1f} {:>5.1f}% {:>10.1f} {:>12.1f}  ",
            static_cast<double>(entry.bits) / BitsPerKilobit / seconds,
            total != 0 ? static_cast<double>(entry.bits) * Percent / static_cast<double>(total)
                       : 0.0,
            static_cast<double>(entry.records) / seconds, PerRecord(entry.bits, entry.records));
        if (!fields) {
            out.AppendFormat("{:>9.1f}  ", static_cast<double>(entry.creates) / seconds);
        }

        switch (key.kind) {
        case EntryKind::Object:
            if (view == NetTrafficView::Objects) {
                NetObjectId object;
                object.value = key.first;
                AppendObjectId(out, object);
                out.Append(" ");
            }

            out.Append(table.At(entry.schema)->Schema().Name());
            break;
        case EntryKind::Field: {
            const NetSchema& schema = table.At(key.first)->Schema();
            out.AppendFormat("{}.{}", schema.Name(), schema.Fields()[key.second].name);
            break;
        }
        case EntryKind::RecordHeader:
            out.AppendFormat("{} (record header)", table.At(key.first)->Schema().Name());
            break;
        case EntryKind::UnlistedObjects:
        case EntryKind::UnlistedFields:
            out.Append("(not listed)");
            break;
        }

        out.Append("\n");
    }

    if (lines.Size() > MaxLines) {
        out.AppendFormat("{} more\n", lines.Size() - MaxLines);
    }

    if (closed_.incomplete) {
        out.Append("memory ran out while measuring; some bits are missing or counted as record "
                   "headers\n");
    }

    return out.Status();
}

} // namespace rocks::net
