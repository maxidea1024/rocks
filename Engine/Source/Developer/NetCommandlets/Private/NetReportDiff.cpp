#include "NetReportDiff.h"

#include "NetReportNotes.h"

#include <Base/InitializerList.h>
#include <Core/Algorithms.h>
#include <NetBase/NetMemory.h>

namespace rocks::net {
namespace {

constexpr double FarApart = 1.5;
constexpr double ShortestSeconds = 1.0;
constexpr double PercentScale = 100.0;
constexpr usize Before = 0;
constexpr usize Now = 1;

// 견주는 한쪽이다. 이름이 document나 읽은 파일의 글을 빌리므로 옮기지 않는다.
struct Side {
    Side() noexcept : document(NetAllocator()) {
    }

    Result<void> TryLoad(Span<const uint8> bytes, uint32 connection) noexcept {
        const StringView text(reinterpret_cast<const char*>(bytes.Data()), bytes.Size());
        if (!text.TrimAsciiStart().StartsWith("{")) {
            NetReportModel model(connection);
            if (auto read = model.TryRead(bytes); !read) {
                return read;
            }

            return notes.TryCollect(model);
        }

        if (connection != 0) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (const JsonError error = document.Parse(text); !error.Succeeded()) {
            return Result<void>::Failure(error.code == JsonErrorCode::OutOfMemory
                                             ? ErrorCode::OutOfMemory
                                             : ErrorCode::CorruptData);
        }

        const JsonValue found = document.Root().Find("notes");
        return found.IsValid() && found.IsObject() ? notes.TryRead(found)
                                                   : Result<void>::Failure(ErrorCode::CorruptData);
    }

    bool HasRate() const noexcept {
        return notes.totals.connectionSeconds >= ShortestSeconds;
    }

    // 연결·초마다의 byte다.
    double RateOf(uint64 bits) const noexcept {
        return HasRate()
                   ? static_cast<double>(bits) / NetBitsPerByte / notes.totals.connectionSeconds
                   : 0.0;
    }

    double CreateShare() const noexcept {
        uint64 records = 0;
        uint64 creates = 0;
        for (const NetReportType& type : notes.types) {
            records += type.records;
            creates += type.creates;
        }

        return PercentOf(creates, records);
    }

    JsonDocument document;
    NetReportNotes notes;
};

struct Row {
    StringView type{};
    StringView name{};
    bool isRpc = false;
    bool has[2] = {};
    double rate[2] = {};
    double each[2] = {};
};

double Magnitude(double left, double right) noexcept {
    return left < right ? right - left : left - right;
}

class Diff {
public:
    Diff(const Side& before, const Side& now) noexcept
        : types_(NetAllocator()), members_(NetAllocator()), before_(before), now_(now),
          hasRate_(before.HasRate() && now.HasRate()) {
    }

    Result<void> TryMatch() noexcept {
        const NetReportNotes& before = before_.notes;
        const NetReportNotes& now = now_.notes;
        for (const NetReportType& type : now.types) {
            Add(types_, {}, type.name, false, before.FindType(type.name), &type);
        }

        for (const NetReportType& type : before.types) {
            if (now.FindType(type.name) == nullptr) {
                Add(types_, {}, type.name, false, &type,
                    static_cast<const NetReportType*>(nullptr));
            }
        }

        for (const NetReportMember& member : now.members) {
            Add(members_, member.type, member.name, member.isRpc, before.FindMember(member),
                &member);
        }

        for (const NetReportMember& member : before.members) {
            if (now.FindMember(member) == nullptr) {
                Add(members_, member.type, member.name, member.isRpc, &member,
                    static_cast<const NetReportMember*>(nullptr));
            }
        }

        for (Array<Row>* rows : {&types_, &members_}) {
            SortRows(*rows);
        }

        return isOutOfMemory_ ? Result<void>::Failure(ErrorCode::OutOfMemory)
                              : Result<void>::Success();
    }

    void WriteText(uint32 top, TextReport& report) const noexcept;
    void WriteCsv(TextReport& report) const noexcept;
    void WriteJson(JsonWriter& json) const noexcept;

private:
    template <class Counted>
    void Add(Array<Row>& rows, StringView type, StringView name, bool isRpc, const Counted* before,
             const Counted* now) noexcept {
        Row row;
        row.type = type;
        row.name = name;
        row.isRpc = isRpc;
        const Counted* counted[] = {before, now};
        for (const usize side : {Before, Now}) {
            if (counted[side] != nullptr) {
                row.has[side] = true;
                row.rate[side] = (side == Before ? before_ : now_).RateOf(counted[side]->bits);
                row.each[side] = counted[side]->BitsEach();
            }
        }

        isOutOfMemory_ = isOutOfMemory_ || !rows.TryPushBack(row);
    }

    void SortRows(Array<Row>& rows) const noexcept {
        algo::Sort(rows.View(), [this](const Row& left, const Row& right) noexcept {
            const double first = hasRate_ ? Magnitude(left.rate[Before], left.rate[Now])
                                          : Magnitude(left.each[Before], left.each[Now]);
            const double second = hasRate_ ? Magnitude(right.rate[Before], right.rate[Now])
                                           : Magnitude(right.each[Before], right.each[Now]);
            if (first != second) {
                return first > second;
            }

            const int type = StringView::CompareBytes(left.type, right.type);
            const int name = StringView::CompareBytes(left.name, right.name);
            return type != 0 ? type < 0 : name != 0 ? name < 0 : left.isRpc < right.isRpc;
        });
    }

    // 견주기 앞에 알아야 할 것을 하나씩 넘긴다.
    template <class Warn>
    void ForEachWarning(Warn&& warn) const noexcept;

    void WriteRows(StringView title, const Array<Row>& rows, uint32 top,
                   TextReport& report) const noexcept;
    void WriteSide(JsonWriter& json, StringView key, const Side& side) const noexcept;
    void WriteRows(JsonWriter& json, StringView key, const Array<Row>& rows) const noexcept;

    Array<Row> types_;
    Array<Row> members_;
    const Side& before_;
    const Side& now_;
    bool hasRate_ = false;
    bool isOutOfMemory_ = false;
};

bool IsFarApart(double left, double right) noexcept {
    const double least = left < right ? left : right;
    const double most = left < right ? right : left;
    return most > least * FarApart;
}

template <class Warn>
void Diff::ForEachWarning(Warn&& warn) const noexcept {
    const NetReportNoteTotals& before = before_.notes.totals;
    const NetReportNoteTotals& now = now_.notes.totals;
    if (before.notedPackets == 0 || now.notedPackets == 0) {
        warn(before.notedPackets == 0 ? "the earlier capture has no notes"
                                      : "the later capture has no notes");
        return;
    }

    if (!hasRate_) {
        warn("a capture is shorter than one connection second: bytes per second are not compared");
    }

    if (IsFarApart(static_cast<double>(before.connections), static_cast<double>(now.connections))) {
        warn("the connection counts are far apart");
    }

    if (IsFarApart(PercentOf(before.notedPackets, before.sentPackets),
                   PercentOf(now.notedPackets, now.sentPackets))) {
        warn("the shares of packets with notes are far apart");
    }

    if (IsFarApart(before_.CreateShare(), now_.CreateShare())) {
        warn("the shares of create records are far apart: one of them may hold joining players");
    }
}

// "+12.5%"나 "new"나 "gone"이다.
void AppendChange(StringBuilderBase& out, const Row& row, const double (&values)[2]) noexcept {
    if (!row.has[Before] || !row.has[Now]) {
        (void)out.TryAppend(row.has[Now] ? "new" : "gone");
    } else if (values[Before] == values[Now]) {
        (void)out.TryAppend("same");
    } else if (values[Before] == 0.0) {
        (void)out.TryAppend("from 0");
    } else {
        const double change = (values[Now] / values[Before] - 1.0) * PercentScale;
        (void)out.TryAppendFormat("{}{:.1f}%", change < 0.0 ? "" : "+", change);
    }
}

void Diff::WriteRows(StringView title, const Array<Row>& rows, uint32 top,
                     TextReport& report) const noexcept {
    report.Line("");
    report.Line("{} ({}bits each: earlier, later, change)", title,
                hasRate_ ? "B per connection second: earlier, later, change; " : "");
    for (usize index = 0; index < rows.Size() && index < top; ++index) {
        const Row& row = rows[index];
        StringBuilder<> text(NetAllocator());
        if (!row.type.IsEmpty()) {
            AppendPrintable(text, row.type);
            (void)text.TryAppend(" ");
        }

        AppendPrintable(text, row.name);
        if (hasRate_) {
            (void)text.TryAppendFormat(" {:.1f} {:.1f} ", row.rate[Before], row.rate[Now]);
            AppendChange(text, row, row.rate);
            (void)text.TryAppend(";");
        }

        (void)text.TryAppendFormat(" {:.1f} {:.1f} ", row.each[Before], row.each[Now]);
        AppendChange(text, row, row.each);
        report.Line("  {}", text.View());
    }

    if (rows.Size() > top) {
        report.Line("  and {} more", rows.Size() - top);
    }
}

void Diff::WriteText(uint32 top, TextReport& report) const noexcept {
    for (const Side* side : {&before_, &now_}) {
        const NetReportNoteTotals& totals = side->notes.totals;
        report.Line("{}: {} connections, {:.3f} connection seconds, notes on {:.2f}% of sent "
                    "packets, {:.2f}% of records create",
                    side == &before_ ? "earlier" : "later", totals.connections,
                    totals.connectionSeconds, PercentOf(totals.notedPackets, totals.sentPackets),
                    side->CreateShare());
    }

    ForEachWarning([&](const char* warning) noexcept { report.Line("warning: {}", warning); });
    WriteRows("types", types_, top, report);
    WriteRows("fields and RPCs", members_, top, report);
}

void Diff::WriteCsv(TextReport& report) const noexcept {
    report.Line("kind,type,name,earlier_bytes_per_second,later_bytes_per_second,earlier_bits_each,"
                "later_bits_each");
    for (const Array<Row>* rows : {&types_, &members_}) {
        const bool isType = rows == &types_;
        for (const Row& row : *rows) {
            // 그 쪽에 없거나 낼 수 없는 값은 빈 칸이다.
            StringBuilder<> cells(NetAllocator());
            for (const usize side : {Before, Now}) {
                if (row.has[side] && hasRate_) {
                    (void)cells.TryAppendFormat(",{:.3f}", row.rate[side]);
                } else {
                    (void)cells.TryAppend(",");
                }
            }

            for (const usize side : {Before, Now}) {
                if (row.has[side]) {
                    (void)cells.TryAppendFormat(",{:.3f}", row.each[side]);
                } else {
                    (void)cells.TryAppend(",");
                }
            }

            const StringView type = isType ? row.name : row.type;
            const StringView name = isType ? StringView() : row.name;
            report.Line("{},\"{}\",\"{}\"{}",
                        isType      ? "type"
                        : row.isRpc ? "rpc"
                                    : "field",
                        Printable(type), Printable(name), cells.View());
        }
    }
}

void Diff::WriteSide(JsonWriter& json, StringView key, const Side& side) const noexcept {
    const NetReportNoteTotals& totals = side.notes.totals;
    (void)json.Key(key);
    (void)json.BeginObject();
    Field(json, "connections", totals.connections);
    Field(json, "connectionSeconds", totals.connectionSeconds);
    Field(json, "notedPercent", PercentOf(totals.notedPackets, totals.sentPackets));
    Field(json, "createPercent", side.CreateShare());
    (void)json.EndObject();
}

void Diff::WriteRows(JsonWriter& json, StringView key, const Array<Row>& rows) const noexcept {
    (void)json.Key(key);
    (void)json.BeginArray();
    for (const Row& row : rows) {
        (void)json.BeginObject();
        if (&rows == &members_) {
            Field(json, "type", row.type);
            BoolField(json, "rpc", row.isRpc);
        }

        Field(json, "name", row.name);
        // 그 쪽에 없거나 낼 수 없는 값은 적지 않는다.
        if (row.has[Before]) {
            if (hasRate_) {
                Field(json, "earlierBytesPerSecond", row.rate[Before]);
            }

            Field(json, "earlierBitsEach", row.each[Before]);
        }

        if (row.has[Now]) {
            if (hasRate_) {
                Field(json, "laterBytesPerSecond", row.rate[Now]);
            }

            Field(json, "laterBitsEach", row.each[Now]);
        }

        (void)json.EndObject();
    }

    (void)json.EndArray();
}

void Diff::WriteJson(JsonWriter& json) const noexcept {
    (void)json.BeginObject();
    WriteSide(json, "earlier", before_);
    WriteSide(json, "later", now_);
    (void)json.Key("warnings");
    (void)json.BeginArray();
    ForEachWarning([&](const char* warning) noexcept { (void)json.String(warning); });
    (void)json.EndArray();
    WriteRows(json, "types", types_);
    WriteRows(json, "members", members_);
    (void)json.EndObject();
}

} // namespace

Result<void> WriteDiff(Span<const uint8> before, Span<const uint8> now,
                       const NetReportOptions& options, StringBuilderBase& out) noexcept {
    Side earlier;
    Side later;
    if (auto loaded = earlier.TryLoad(before, 0); !loaded) {
        return loaded;
    }

    if (auto loaded = later.TryLoad(now, options.connection); !loaded) {
        return loaded;
    }

    Diff diff(earlier, later);
    if (auto matched = diff.TryMatch(); !matched) {
        return matched;
    }

    if (options.format == NetReportFormat::Json) {
        JsonWriter json(out);
        diff.WriteJson(json);
        return json.Finish();
    }

    TextReport report(out);
    if (options.format == NetReportFormat::Csv) {
        diff.WriteCsv(report);
    } else {
        diff.WriteText(options.top, report);
    }

    return report.Finish();
}

} // namespace rocks::net
