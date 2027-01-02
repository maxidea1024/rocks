#include "NetReportDiff.h"
#include "NetReportItems.h"
#include "NetReportModel.h"
#include "NetReportNotes.h"
#include "NetReportWriting.h"

#include <NetBase/NetMemory.h>
#include <NetCommandlets/NetReportCommandlet.h>
#include <NetTransport/NetFrameReader.h>
#include <NetTransport/NetMessageHead.h>

namespace rocks::net {
namespace {

constexpr usize SentIndex = static_cast<usize>(NetCaptureDirection::Sent);
constexpr usize ReceivedIndex = static_cast<usize>(NetCaptureDirection::Received);
double MeanRtt(const NetReportSecond& second) noexcept {
    return second.rttCount == 0 ? 0.0 : second.rttSumMs / second.rttCount;
}

// 아무 일도 없던 초다. 보고에서 건너뛴다.
bool IsEmptySecond(const NetReportSecond& second) noexcept {
    return second.packets[SentIndex] + second.packets[ReceivedIndex] + second.delivered +
               second.lost + second.rttCount ==
           0;
}

void WriteSummaryText(NetReportModel& model, TextReport& report) noexcept {
    report.Line("protocol {} tick rate {} build {}", model.info.protocolVersion,
                model.info.tickRate, Printable(model.info.buildId));
    report.Line("duration {:.3f} s, {} packets, {} malformed", model.Seconds(),
                model.packets.Size(), model.malformedPackets);
    report.Line("");
    report.Line("connections");
    for (const NetReportConnection& connection : model.connections) {
        report.Line("  #{} {} close {} sent {} ({} B) received {} ({} B) delivered {} lost {} "
                    "({:.2f}%)",
                    connection.info.id, Printable(connection.info.address),
                    NetCloseReasonName(connection.info.closeReason), connection.packets[SentIndex],
                    connection.bytes[SentIndex], connection.packets[ReceivedIndex],
                    connection.bytes[ReceivedIndex], connection.delivered, connection.lost,
                    PercentOf(connection.lost, connection.lost + connection.delivered));
    }

    report.Line("");
    report.Line("frames (sent count, bytes; received count, bytes)");
    for (usize kind = 1; kind < NetFrameKindCount; ++kind) {
        if (model.frameCounts[SentIndex][kind] + model.frameCounts[ReceivedIndex][kind] == 0) {
            continue;
        }

        report.Line("  {} {} {} {} {}", NetFrameKindName(static_cast<NetFrameKind>(kind)),
                    model.frameCounts[SentIndex][kind], model.frameBytes[SentIndex][kind],
                    model.frameCounts[ReceivedIndex][kind], model.frameBytes[ReceivedIndex][kind]);
    }

    report.Line("");
    report.Line("datagram sizes (from byte, sent, received)");
    for (uint32 bucket = 0; bucket < NetReportModel::SizeBucketCount; ++bucket) {
        if (model.sizeBuckets[SentIndex][bucket] + model.sizeBuckets[ReceivedIndex][bucket] != 0) {
            report.Line("  {} {} {}", bucket * NetReportModel::SizeBucketBytes,
                        model.sizeBuckets[SentIndex][bucket],
                        model.sizeBuckets[ReceivedIndex][bucket]);
        }
    }

    report.Line("");
    report.Line("seconds (second, sent packets, sent B, received packets, received B, loss %, rtt "
                "ms)");
    for (usize index = 0; index < model.seconds.Size(); ++index) {
        const NetReportSecond& second = model.seconds[index];
        if (IsEmptySecond(second)) {
            continue;
        }

        report.Line(
            "  {} {} {} {} {} {:.2f} {:.2f}", index, second.packets[SentIndex],
            second.bytes[SentIndex], second.packets[ReceivedIndex], second.bytes[ReceivedIndex],
            PercentOf(second.lost, uint64{second.lost} + second.delivered), MeanRtt(second));
    }
}

void WriteSummaryCsv(const NetReportModel& model, TextReport& report) noexcept {
    report.Line("second,sent_packets,sent_bytes,received_packets,received_bytes,delivered,lost,"
                "rtt_ms");
    for (usize index = 0; index < model.seconds.Size(); ++index) {
        const NetReportSecond& second = model.seconds[index];
        if (IsEmptySecond(second)) {
            continue;
        }

        report.Line("{},{},{},{},{},{},{},{:.3f}", index, second.packets[SentIndex],
                    second.bytes[SentIndex], second.packets[ReceivedIndex],
                    second.bytes[ReceivedIndex], second.delivered, second.lost, MeanRtt(second));
    }
}

void WriteTraffic(JsonWriter& json, const uint64 (&packets)[2], const uint64 (&bytes)[2]) noexcept {
    Field(json, "sentPackets", packets[SentIndex]);
    Field(json, "sentBytes", bytes[SentIndex]);
    Field(json, "receivedPackets", packets[ReceivedIndex]);
    Field(json, "receivedBytes", bytes[ReceivedIndex]);
}

void WriteSummaryJson(const NetReportModel& model, const NetReportNotes& notes,
                      JsonWriter& json) noexcept {
    (void)json.BeginObject();
    Field(json, "protocol", uint64{model.info.protocolVersion});
    Field(json, "tickRate", uint64{model.info.tickRate});
    Field(json, "build", model.info.buildId);
    Field(json, "seconds", model.Seconds());
    Field(json, "malformedPackets", model.malformedPackets);
    (void)json.Key("connections");
    (void)json.BeginArray();
    for (const NetReportConnection& connection : model.connections) {
        (void)json.BeginObject();
        Field(json, "id", uint64{connection.info.id});
        Field(json, "address", connection.info.address);
        Field(json, "close", StringView(NetCloseReasonName(connection.info.closeReason)));
        WriteTraffic(json, connection.packets, connection.bytes);
        Field(json, "delivered", connection.delivered);
        Field(json, "lost", connection.lost);
        (void)json.EndObject();
    }

    (void)json.EndArray();
    (void)json.Key("frames");
    (void)json.BeginObject();
    for (usize kind = 1; kind < NetFrameKindCount; ++kind) {
        const uint64 counts[2] = {model.frameCounts[SentIndex][kind],
                                  model.frameCounts[ReceivedIndex][kind]};
        const uint64 bytes[2] = {model.frameBytes[SentIndex][kind],
                                 model.frameBytes[ReceivedIndex][kind]};
        if (counts[SentIndex] + counts[ReceivedIndex] == 0) {
            continue;
        }

        (void)json.Key(NetFrameKindName(static_cast<NetFrameKind>(kind)));
        (void)json.BeginObject();
        Field(json, "sentCount", counts[SentIndex]);
        Field(json, "sentBytes", bytes[SentIndex]);
        Field(json, "receivedCount", counts[ReceivedIndex]);
        Field(json, "receivedBytes", bytes[ReceivedIndex]);
        (void)json.EndObject();
    }

    (void)json.EndObject();
    (void)json.Key("datagramSizes");
    (void)json.BeginArray();
    for (uint32 bucket = 0; bucket < NetReportModel::SizeBucketCount; ++bucket) {
        (void)json.BeginObject();
        Field(json, "fromByte", uint64{bucket} * NetReportModel::SizeBucketBytes);
        Field(json, "sent", model.sizeBuckets[SentIndex][bucket]);
        Field(json, "received", model.sizeBuckets[ReceivedIndex][bucket]);
        (void)json.EndObject();
    }

    (void)json.EndArray();
    (void)json.Key("timeline");
    (void)json.BeginArray();
    for (usize index = 0; index < model.seconds.Size(); ++index) {
        const NetReportSecond& second = model.seconds[index];
        if (IsEmptySecond(second)) {
            continue;
        }

        (void)json.BeginObject();
        Field(json, "second", uint64{index});
        WriteTraffic(json, second.packets, second.bytes);
        Field(json, "delivered", uint64{second.delivered});
        Field(json, "lost", uint64{second.lost});
        Field(json, "rttMs", MeanRtt(second));
        (void)json.EndObject();
    }

    (void)json.EndArray();
    (void)json.Key("notes");
    notes.Write(json);
    (void)json.EndObject();
}

// frame 하나의 내용을 한 줄로 덧붙인다.
void DescribeFrame(ReportText& out, const NetFrameView& frame, bool isGuarded) noexcept {
    switch (frame.kind) {
    case NetFrameKind::Ack: {
        out.Add("largest {} late {} delay {} us mask", frame.ack.largest, frame.ack.late,
                frame.ack.delayUs);
        for (uint32 word = 0; word < frame.ack.maskWords; ++word) {
            out.Add(" {:016x}", frame.ack.mask[word]);
        }

        break;
    }
    case NetFrameKind::Open:
        out.Add("receiver index {:08x} protocol {}", frame.receiverIndex, frame.protocolVersion);
        break;
    case NetFrameKind::Close: {
        out.Add("{} '", NetCloseReasonName(static_cast<NetCloseReason>(frame.closeReason)));
        out.Add("{}", Printable(StringView(reinterpret_cast<const char*>(frame.closeText.Data()),
                                           frame.closeText.Size())));
        out.Append("'");
        break;
    }
    case NetFrameKind::Message: {
        NetBitReader content(frame.content);
        NetMessageHead head;
        if (!head.Read(content)) {
            out.Add("{} content bytes, malformed head", frame.content.Size());
        } else {
            out.Add("sequence {} part {}/{}, {} content bytes", head.sequence, head.fragment + 1,
                    head.fragmentCount, content.RemainingBits() / NetBitsPerByte);
        }

        // 캡처가 지운 0을 상대가 보낸 0으로 읽지 않게 한다.
        out.Append(isGuarded || head.isSecret ? ", hidden" : "");
        break;
    }
    case NetFrameKind::Ping:
    case NetFrameKind::Pong:
        out.Add("nonce {:016x}", frame.nonce);
        break;
    default:
        out.Add("{} content bytes", frame.content.Size());
        break;
    }
}

// frame 아래에 그 쪽지의 항목을 쓴다.
void WriteFrameNotes(const NetReportModel& model, const NetCapturedPacket& packet,
                     const NetReportFrames& frames, NetReportFormat format, TextReport& report,
                     JsonWriter& json) noexcept {
    if (!frames.hasNote && !frames.isNoteBad) {
        return;
    }

    const bool asJson = format == NetReportFormat::Json;
    if (asJson) {
        (void)json.Key("notes");
        (void)json.BeginArray();
    }

    const NetSchemaNames* names = model.NamesOf(packet);
    NetStateNoteReader items(frames.hasNote ? frames.note : Span<const uint8>(),
                             frames.contentBits);
    for (NetStateNote item; items.Next(item);) {
        if (asJson) {
            WriteNoteItem(names, frames, item, json, report);
            continue;
        }

        ReportText detail;
        DescribeNoteItem(names, frames, item, detail);
        report.Check(detail);
        if (format == NetReportFormat::Csv) {
            report.Line("{},{},{},{},,{},\"{}+{} {}\"", packet.connection,
                        DirectionName(packet.direction), packet.number, frames.frame.byteOffset,
                        NoteKindName(item.kind), item.start, item.bits, detail.View());
        } else {
            report.Line("    {}+{} {}: {}", item.start, item.bits, NoteKindName(item.kind),
                        detail.View());
        }
    }

    const bool isDamaged = frames.isNoteBad || items.HasFailed();
    if (asJson) {
        (void)json.EndArray();
        BoolField(json, "notesUnreadable", isDamaged);
    } else if (isDamaged && format == NetReportFormat::Text) {
        report.Line("    {}", DamagedNotesText);
    } else if (isDamaged) {
        report.Line("{},{},{},{},,damaged,\"{}\"", packet.connection,
                    DirectionName(packet.direction), packet.number, frames.frame.byteOffset,
                    DamagedNotesText);
    }
}

Result<void> WritePacket(const NetReportModel& model, const NetReportOptions& options,
                         StringBuilderBase& out) noexcept {
    TextReport report(out);
    JsonWriter json(out);
    const bool asJson = options.format == NetReportFormat::Json;
    if (asJson) {
        (void)json.BeginArray();
    } else if (options.format == NetReportFormat::Csv) {
        report.Line("connection,direction,number,offset,bytes,frame,detail");
    }

    bool found = false;
    for (const NetCapturedPacket& packet : model.packets) {
        if (packet.number != options.packetNumber) {
            continue;
        }

        found = true;
        const char* direction = DirectionName(packet.direction);
        if (asJson) {
            (void)json.BeginObject();
            Field(json, "connection", uint64{packet.connection});
            Field(json, "direction", StringView(direction));
            Field(json, "number", packet.number);
            Field(json, "tick", uint64{packet.tick});
            Field(json, "second", RelativeSeconds(packet.timeNs, model.StartNs()));
            Field(json, "datagramBytes", uint64{packet.datagramBytes});
            // 읽지 못한 frame부터 0으로 지웠을 수 있다. 그러면 malformed가 거짓으로 나온다.
            BoolField(json, "guarded", packet.isGuarded);
            BoolField(json, "notesCut", packet.isNotesCut);
            (void)json.Key("frames");
            (void)json.BeginArray();
        } else if (options.format == NetReportFormat::Text) {
            report.Line("#{} {} packet {} at {:.3f} s tick {} datagram {} B body {} B{}{}",
                        packet.connection, direction, packet.number,
                        RelativeSeconds(packet.timeNs, model.StartNs()), packet.tick,
                        packet.datagramBytes, packet.body.Size(),
                        packet.isGuarded ? " guarded (received before the join, contents hidden)"
                                         : "",
                        packet.isNotesCut ? " (the notes did not fit)" : "");
        }

        NetReportFrames frames(packet);
        const NetFrameView& frame = frames.frame;
        while (frames.Next()) {
            ReportText detail;
            DescribeFrame(detail, frame, packet.isGuarded);
            report.Check(detail);
            const char* name = NetFrameKindName(frame.kind);
            if (asJson) {
                (void)json.BeginObject();
                Field(json, "kind", StringView(name));
                Field(json, "offset", uint64{frame.byteOffset});
                Field(json, "bytes", uint64{frame.byteCount});
                Field(json, "detail", detail.View());
                WriteFrameNotes(model, packet, frames, options.format, report, json);
                (void)json.EndObject();
            } else if (options.format == NetReportFormat::Csv) {
                // 닫기 문구에 쉼표가 있을 수 있다. 큰따옴표는 Printable이 바꿨다.
                report.Line("{},{},{},{},{},{},\"{}\"", packet.connection, direction, packet.number,
                            frame.byteOffset, frame.byteCount, name, detail.View());
            } else {
                report.Line("  @{} {} {} B: {}", frame.byteOffset, name, frame.byteCount,
                            detail.View());
            }

            if (!asJson) {
                WriteFrameNotes(model, packet, frames, options.format, report, json);
            }
        }

        if (asJson) {
            (void)json.EndArray();
            BoolField(json, "malformed", frames.HasFailed());
            (void)json.EndObject();
        } else if (frames.HasFailed() && options.format == NetReportFormat::Csv) {
            report.Line("{},{},{},,,malformed,\"after {}\"", packet.connection, direction,
                        packet.number, NetFrameKindName(frame.kind));
        } else if (frames.HasFailed()) {
            report.Line("  malformed after {}", NetFrameKindName(frame.kind));
        }
    }

    if (!found) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (asJson) {
        (void)json.EndArray();
        if (auto written = json.Finish(); !written) {
            return written;
        }

        return report.Finish();
    }

    return report.Finish();
}

Result<void> WriteEvents(const NetReportModel& model, NetReportFormat format,
                         StringBuilderBase& out) noexcept {
    if (format == NetReportFormat::Json) {
        JsonWriter json(out);
        (void)json.BeginArray();
        for (const NetReportEvent& entry : model.events) {
            (void)json.BeginObject();
            Field(json, "connection", uint64{entry.connection});
            Field(json, "second", RelativeSeconds(entry.event.timeNs, model.StartNs()));
            Field(json, "tick", uint64{entry.event.tick});
            Field(json, "event", StringView(NetConnectionEventName(entry.event.kind)));
            Field(json, "firstValue", uint64{entry.event.first});
            Field(json, "secondValue", uint64{entry.event.second});
            (void)json.EndObject();
        }

        (void)json.EndArray();
        return json.Finish();
    }

    TextReport report(out);
    if (format == NetReportFormat::Csv) {
        report.Line("connection,second,tick,event,first_value,second_value");
    }

    for (const NetReportEvent& entry : model.events) {
        const double seconds = RelativeSeconds(entry.event.timeNs, model.StartNs());
        const char* name = NetConnectionEventName(entry.event.kind);
        if (format == NetReportFormat::Csv) {
            report.Line("{},{:.3f},{},{},{},{}", entry.connection, seconds, entry.event.tick, name,
                        entry.event.first, entry.event.second);
        } else {
            report.Line("#{} {:.3f} s tick {} {} {} {}", entry.connection, seconds,
                        entry.event.tick, name, entry.event.first, entry.event.second);
        }
    }

    return report.Finish();
}

} // namespace

Result<void> WriteNetReport(Span<const uint8> file, const NetReportOptions& options,
                            StringBuilderBase& out) noexcept {
    if (options.showDiff) {
        return WriteDiff(options.before, file, options, out);
    }

    NetReportModel model(options.connection);
    if (auto read = model.TryRead(file); !read) {
        return read;
    }

    if (options.showEvents) {
        return WriteEvents(model, options.format, out);
    }

    TextReport report(out);
    if (options.format == NetReportFormat::Csv && !options.showNotes && !options.showPacket &&
        !options.showObject) {
        WriteSummaryCsv(model, report);
        return report.Finish();
    }

    // 나머지는 쪽지를 이름으로 보인다.
    if (auto read = model.TryReadNames(); !read) {
        return read;
    }

    if (options.showPacket) {
        return WritePacket(model, options, out);
    }

    if (options.showObject) {
        return WriteObject(model, options, out);
    }

    NetReportNotes notes;
    if (auto collected = notes.TryCollect(model); !collected) {
        return collected;
    }

    if (options.format == NetReportFormat::Json) {
        JsonWriter json(out);
        if (options.showNotes) {
            (void)json.BeginObject();
            (void)json.Key("notes");
            notes.Write(json);
            (void)json.EndObject();
        } else {
            WriteSummaryJson(model, notes, json);
        }

        return json.Finish();
    }

    if (options.format == NetReportFormat::Csv) {
        WriteNoteCsv(notes, report);
        return report.Finish();
    }

    if (!options.showNotes) {
        WriteSummaryText(model, report);
        report.Line("");
    }

    WriteNoteTables(notes, options.top, report);
    return report.Finish();
}

} // namespace rocks::net
