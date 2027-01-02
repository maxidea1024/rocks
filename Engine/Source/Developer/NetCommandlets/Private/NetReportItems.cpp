#include "NetReportItems.h"

#include <Core/Algorithms.h>
#include <NetBase/NetMemory.h>
#include <NetReplication/NetObjectReference.h>

namespace rocks::net {
namespace {

const char* ActionName(NetNotedAction action) noexcept {
    return action == NetNotedAction::Create    ? "create"
           : action == NetNotedAction::Destroy ? "destroy"
                                               : "update";
}

const char* FateName(NetReportFate fate) noexcept {
    return fate == NetReportFate::Delivered ? "delivered"
           : fate == NetReportFate::Lost    ? "lost"
                                            : "unknown";
}

// "0", 실행 중에 더한 것이면 "added 5", 모르면 "?"다.
void AppendPart(ReportText& out, uint32 part) noexcept {
    if (part == NetStateNote::Unknown) {
        out.Append("?");
    } else if (part >= NetObjectReference::AddedPart) {
        out.Add("added {}", part - NetObjectReference::AddedPart);
    } else {
        out.Add("{}", part);
    }
}

// 필드의 값이다. 이 조각에 없으면 거짓이고 아무것도 쓰지 않는다.
bool AppendValue(const NetSchemaNames* names, const NetReportFrames& frames,
                 const NetStateNote& item, ReportText& out) noexcept {
    const usize heldBits = frames.content.Size() * NetBitsPerByte;
    if (item.kind != NetNoteKind::Field || frames.fragment != 0 || item.start > heldBits ||
        item.bits > heldBits - item.start) {
        return false;
    }

    const NetNamedType* type = names == nullptr ? nullptr : names->TypeAt(item.schema);
    if (type != nullptr && item.number < type->fields.Size()) {
        out.Take(
            DescribeNetNoteValue(type->fields[item.number], item, frames.content, out.Builder()));
    } else {
        out.Take(DescribeNetNoteBits(item, frames.content, out.Builder()));
    }

    return true;
}

// 이 객체의 것이 든 패킷이다.
struct Hit {
    uint32 connection = 0;
    uint32 world = 0;
    usize packet = 0;
    NetReportFate fate = NetReportFate::Unknown;
};

bool IsAsked(const NetReportOptions& options, NetObjectId object) noexcept {
    return object.Index() == options.objectIndex &&
           (!options.hasGeneration || object.Generation() == options.objectGeneration);
}

// 그 객체의 항목이 하나라도 있는지다.
bool HasObject(const NetReportOptions& options, const NetReportFrames& frames) noexcept {
    NetStateNoteReader items(frames.note, frames.contentBits);
    for (NetStateNote item; items.Next(item);) {
        if (IsAsked(options, item.object)) {
            return true;
        }
    }

    return false;
}

Result<void> FindHits(const NetReportModel& model, const NetReportOptions& options,
                      Array<Hit>& hits) noexcept {
    usize sent = 0;
    for (usize index = 0; index < model.packets.Size(); ++index) {
        const NetCapturedPacket& packet = model.packets[index];
        if (packet.direction != NetCaptureDirection::Sent) {
            continue;
        }

        const NetReportFate fate = model.FateOfSent(sent++);
        bool isHit = false;
        NetReportFrames frames(packet);
        while (!isHit && frames.Next()) {
            isHit = frames.hasNote && HasObject(options, frames);
        }

        if (isHit) {
            if (auto added =
                    hits.TryPushBack(Hit{packet.connection, packet.namesNumber, index, fate});
                !added) {
                return added;
            }
        }
    }

    // 패킷은 시각 차례고, 연결의 월드도 그 차례로 바뀐다. 표의 번호는 시각과 무관하다.
    algo::Sort(hits.View(), [](const Hit& left, const Hit& right) noexcept {
        return left.connection != right.connection ? left.connection < right.connection
                                                   : left.packet < right.packet;
    });
    return Result<void>::Success();
}

// 패킷 하나에서 그 객체의 것만 쓴다.
class ObjectWriter {
public:
    ObjectWriter(const NetReportModel& model, const NetReportOptions& options,
                 StringBuilderBase& out) noexcept
        : model_(model), options_(options), report_(out), json_(out) {
    }

    Result<void> Write(Span<const Hit> hits) noexcept {
        if (options_.format == NetReportFormat::Json) {
            (void)json_.BeginArray();
        } else if (options_.format == NetReportFormat::Csv) {
            report_.Line("connection,world,second,tick,packet,fate,message,part,parts,kind,"
                         "start_bit,bits,detail");
        }

        const Hit* last = nullptr;
        for (const Hit& hit : hits) {
            if (options_.format == NetReportFormat::Text &&
                (last == nullptr || last->connection != hit.connection ||
                 last->world != hit.world)) {
                report_.Line("connection #{} world {}", hit.connection, hit.world);
            }

            last = &hit;
            WriteHit(hit);
        }

        if (options_.format == NetReportFormat::Json) {
            (void)json_.EndArray();
            if (auto written = json_.Finish(); !written) {
                return written;
            }

            return report_.Finish();
        }

        return report_.Finish();
    }

private:
    void WriteHit(const Hit& hit) noexcept {
        const NetCapturedPacket& packet = model_.packets[hit.packet];
        NetReportFrames frames(packet);
        while (frames.Next()) {
            if (frames.hasNote && HasObject(options_, frames)) {
                WriteFrame(hit, packet, frames);
            }
        }
    }

    void WriteFrame(const Hit& hit, const NetCapturedPacket& packet,
                    const NetReportFrames& frames) noexcept {
        const double second = RelativeSeconds(packet.timeNs, model_.StartNs());
        const bool isMessage = frames.IsMessage();
        ReportText message;
        if (options_.format == NetReportFormat::Json) {
            (void)json_.BeginObject();
            Field(json_, "connection", uint64{hit.connection});
            Field(json_, "world", uint64{hit.world});
            Field(json_, "second", second);
            Field(json_, "tick", uint64{packet.tick});
            Field(json_, "packet", packet.number);
            Field(json_, "fate", StringView(FateName(hit.fate)));
            if (isMessage) {
                Field(json_, "message", uint64{frames.message.sequence});
                Field(json_, "part", uint64{frames.fragment} + 1);
                Field(json_, "parts", uint64{frames.fragmentCount});
            }

            (void)json_.Key("notes");
            (void)json_.BeginArray();
        } else if (options_.format == NetReportFormat::Text) {
            if (isMessage) {
                message.Add(", message {} part {}/{}", frames.message.sequence, frames.fragment + 1,
                            frames.fragmentCount);
            }

            report_.Line("  {:.3f} s tick {} packet {} {}{}", second, packet.tick, packet.number,
                         FateName(hit.fate), message.View());
        } else if (isMessage) {
            message.Add("{},{},{}", frames.message.sequence, frames.fragment + 1,
                        frames.fragmentCount);
        } else {
            message.Append(",,");
        }

        report_.Check(message);
        const NetSchemaNames* names = model_.NamesOf(packet);
        NetStateNoteReader items(frames.note, frames.contentBits);
        for (NetStateNote item; items.Next(item);) {
            if (!IsAsked(options_, item.object)) {
                continue;
            }

            if (options_.format == NetReportFormat::Json) {
                WriteNoteItem(names, frames, item, json_, report_);
                continue;
            }

            ReportText detail;
            DescribeNoteItem(names, frames, item, detail);
            report_.Check(detail);
            if (options_.format == NetReportFormat::Text) {
                report_.Line("    {}+{} {}", item.start, item.bits, detail.View());
            } else {
                report_.Line("{},{},{:.3f},{},{},{},{},{},{},{},\"{}\"", hit.connection, hit.world,
                             second, packet.tick, packet.number, FateName(hit.fate), message.View(),
                             NoteKindName(item.kind), item.start, item.bits, detail.View());
            }
        }

        if (options_.format == NetReportFormat::Json) {
            (void)json_.EndArray();
            BoolField(json_, "notesUnreadable", items.HasFailed());
            (void)json_.EndObject();
        } else if (items.HasFailed() && options_.format == NetReportFormat::Text) {
            report_.Line("    {}", DamagedNotesText);
        } else if (items.HasFailed()) {
            report_.Line("{},{},{:.3f},{},{},{},{},damaged,,,\"{}\"", hit.connection, hit.world,
                         second, packet.tick, packet.number, FateName(hit.fate), message.View(),
                         DamagedNotesText);
        }
    }

    const NetReportModel& model_;
    const NetReportOptions& options_;
    TextReport report_;
    JsonWriter json_;
};

} // namespace

const char* NoteKindName(NetNoteKind kind) noexcept {
    switch (kind) {
    case NetNoteKind::Record:
        return "record";
    case NetNoteKind::Part:
        return "part";
    case NetNoteKind::Field:
        return "field";
    default:
        return "rpc";
    }
}

void DescribeNoteItem(const NetSchemaNames* names, const NetReportFrames& frames,
                      const NetStateNote& item, ReportText& out) noexcept {
    switch (item.kind) {
    case NetNoteKind::Record:
        out.Add("{} {}.{} ", ActionName(item.action), item.object.Index(),
                item.object.Generation());
        out.Add("{}", Printable(NetReportTypeName(names, item.schema)));
        out.Append(item.isController ? ", to its controller" : "");
        break;
    case NetNoteKind::Part:
        out.Append("part ");
        AppendPart(out, item.part);
        out.Append(" ");
        out.Add("{}", Printable(NetReportTypeName(names, item.schema)));
        break;
    case NetNoteKind::Field: {
        out.Add("{}", Printable(NetReportMemberName(names, item)));
        ReportText value;
        if (AppendValue(names, frames, item, value)) {
            out.Add(" = {}", Printable(value.View()));
            out.Take(value.Error() == ErrorCode::None ? Result<void>::Success()
                                                      : Result<void>::Failure(value.Error()));
        }

        break;
    }
    default:
        out.Append(item.isReliable ? "reliable " : "unreliable ");
        out.Add("{}", Printable(NetReportMemberName(names, item)));
        if (item.isLoose) {
            out.Add(" on {}.{}", item.object.Index(), item.object.Generation());
            if (!item.isEmpty) {
                out.Append(" part ");
                AppendPart(out, item.part);
            }
        }

        break;
    }
}

void WriteNoteItem(const NetSchemaNames* names, const NetReportFrames& frames,
                   const NetStateNote& item, JsonWriter& json, TextReport& report) noexcept {
    (void)json.BeginObject();
    Field(json, "kind", StringView(NoteKindName(item.kind)));
    Field(json, "startBit", uint64{item.start});
    Field(json, "bits", uint64{item.bits});
    Field(json, "object", uint64{item.object.Index()});
    Field(json, "generation", uint64{item.object.Generation()});

    if (!item.isEmpty) {
        Field(json, "type", NetReportTypeName(names, item.schema));
    }

    if (item.kind == NetNoteKind::Record) {
        Field(json, "action", StringView(ActionName(item.action)));
        BoolField(json, "controller", item.isController);
    } else if (item.part != NetStateNote::Unknown) {
        // 실행 중에 더한 부분의 번호는 등록 때의 자리와 다른 수다.
        const bool isAdded = item.part >= NetObjectReference::AddedPart;
        Field(json, isAdded ? "addedPart" : "part",
              uint64{isAdded ? item.part - NetObjectReference::AddedPart : item.part});
    }

    if (item.kind == NetNoteKind::Field || item.kind == NetNoteKind::Rpc) {
        Field(json, "name", NetReportMemberName(names, item));
    }

    if (item.kind == NetNoteKind::Rpc) {
        BoolField(json, "reliable", item.isReliable);
    }

    ReportText value;
    if (AppendValue(names, frames, item, value)) {
        Field(json, "value", value.View());
    }

    report.Check(value);

    (void)json.EndObject();
}

Result<void> WriteObject(const NetReportModel& model, const NetReportOptions& options,
                         StringBuilderBase& out) noexcept {
    Array<Hit> hits(NetAllocator());
    if (auto found = FindHits(model, options, hits); !found) {
        return found;
    }

    if (hits.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    ObjectWriter writer(model, options, out);
    return writer.Write(hits.View());
}

} // namespace rocks::net
