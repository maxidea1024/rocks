#include "NetReportModel.h"

#include <Core/Algorithms.h>
#include <NetBase/NetMemory.h>

namespace rocks::net {
namespace {

constexpr uint64 ReportNanosecondsPerSecond = 1'000'000'000;
constexpr uint64 ReportNanosecondsPerMicrosecond = 1000;
constexpr double ReportNanosecondsPerMillisecond = 1e6;
// 이보다 긴 캡처의 뒤쪽은 마지막 구간에 모은다.
constexpr uint64 ReportMaxSeconds = 86'400;
constexpr uint64 AckSearchNs = 60'000'000'000;
constexpr uint64 AckNumberSpan = uint64{1} << 16;

} // namespace

NetReportModel::NetReportModel(uint32 connectionFilter) noexcept
    : connections(NetAllocator()), packets(NetAllocator()), events(NetAllocator()),
      seconds(NetAllocator()), sent_(NetAllocator()), nameTables_(NetAllocator()),
      names_(NetAllocator()), filter_(connectionFilter) {
}

Result<void> NetReportModel::TryRead(Span<const uint8> file) noexcept {
    if (auto read = TryReadNetCapture(file, *this); !read) {
        return read;
    }

    // ring과 여러 연결이 섞이므로 시각 순으로 다시 놓는다.
    algo::Sort(packets.View(),
               [](const NetCapturedPacket& left, const NetCapturedPacket& right) noexcept {
                   if (left.timeNs != right.timeNs) {
                       return left.timeNs < right.timeNs;
                   }

                   if (left.direction != right.direction) {
                       return left.direction < right.direction;
                   }

                   return left.connection != right.connection ? left.connection < right.connection
                                                              : left.number < right.number;
               });
    if (!packets.IsEmpty()) {
        startNs_ = packets[0].timeNs;
        endNs_ = packets.Last().timeNs;
        hasTime_ = true;
    } else if (!connections.IsEmpty()) {
        startNs_ = connections[0].info.startNs;
        endNs_ = startNs_;
    }

    for (const NetCapturedPacket& packet : packets) {
        ReadFrames(packet);
    }

    FinishLosses();
    return outOfMemory_ ? Result<void>::Failure(ErrorCode::OutOfMemory) : Result<void>::Success();
}

Result<void> NetReportModel::TryReadNames() noexcept {
    HashMap<StringView, uint32> slots(NetAllocator());
    usize total = 0;
    for (const NetCapturedPacket& packet : packets) {
        if (packet.namesNumber == 0 || packet.namesNumber > nameTables_.Size() ||
            nameTables_[packet.namesNumber - 1].isSeen) {
            continue;
        }

        NameTable& table = nameTables_[packet.namesNumber - 1];
        table.isSeen = true;
        const StringView content(reinterpret_cast<const char*>(table.content.Data()),
                                 table.content.Size());
        auto known = slots.FindOrAdd(content, 0u);
        if (!known) {
            return Result<void>::Failure(known.Error());
        }

        uint32& slot = *known.Value().value;
        if (known.Value().outcome == InsertOutcome::Inserted &&
            table.content.Size() <= MaxNamesBytes - total) {
            total += table.content.Size();
            NetSchemaNames names;
            if (auto read = names.TryRead(table.content); read) {
                if (auto added = names_.TryPushBack(Move(names)); !added) {
                    return added;
                }

                slot = static_cast<uint32>(names_.Size());
            } else if (read.Error() == ErrorCode::OutOfMemory) {
                return read;
            }
        }

        table.slot = slot;
        unreadableNames += slot == 0 ? 1 : 0;
    }

    return Result<void>::Success();
}

double NetReportModel::Seconds() const noexcept {
    return static_cast<double>(endNs_ - startNs_) / static_cast<double>(ReportNanosecondsPerSecond);
}

NetReportConnection* NetReportModel::FindConnection(uint32 id) noexcept {
    for (NetReportConnection& connection : connections) {
        if (connection.info.id == id) {
            return &connection;
        }
    }

    return nullptr;
}

void NetReportModel::Check(bool stored) noexcept {
    outOfMemory_ = outOfMemory_ || !stored;
}

void NetReportModel::OnBegin(const NetCaptureInfo& value) noexcept {
    info = value;
}

void NetReportModel::OnConnection(const NetCaptureConnection& connection) noexcept {
    if (!Accepts(connection.id)) {
        return;
    }

    // 같은 연결이 다시 오면 뒤의 것이 종료 사유까지 안다.
    if (NetReportConnection* known = FindConnection(connection.id)) {
        known->info = connection;
        return;
    }

    NetReportConnection added;
    added.info = connection;
    Check(static_cast<bool>(connections.TryPushBack(added)));
}

void NetReportModel::OnNames(uint32, Span<const uint8> content) noexcept {
    Check(static_cast<bool>(nameTables_.TryPushBack(NameTable{.content = content})));
}

void NetReportModel::OnPacket(const NetCapturedPacket& packet) noexcept {
    if (Accepts(packet.connection)) {
        Check(static_cast<bool>(packets.TryPushBack(packet)));
    }
}

void NetReportModel::OnEvent(uint32 connection, const NetConnectionEvent& event) noexcept {
    if (Accepts(connection)) {
        Check(static_cast<bool>(events.TryPushBack(NetReportEvent{connection, event})));
    }
}

NetReportSecond* NetReportModel::SecondAt(uint64 timeNs) noexcept {
    uint64 index = timeNs > startNs_ ? (timeNs - startNs_) / ReportNanosecondsPerSecond : 0;
    index = index < ReportMaxSeconds ? index : ReportMaxSeconds - 1;
    if (index >= seconds.Size() && !seconds.TryResize(static_cast<usize>(index) + 1)) {
        outOfMemory_ = true;
        return nullptr;
    }

    return &seconds[static_cast<usize>(index)];
}

void NetReportModel::ReadFrames(const NetCapturedPacket& packet) noexcept {
    const usize direction = static_cast<usize>(packet.direction);
    if (NetReportConnection* connection = FindConnection(packet.connection)) {
        ++connection->packets[direction];
        connection->bytes[direction] += packet.datagramBytes;
    }

    if (NetReportSecond* second = SecondAt(packet.timeNs)) {
        ++second->packets[direction];
        second->bytes[direction] += packet.datagramBytes;
    }

    const uint32 bucket = packet.datagramBytes / SizeBucketBytes;
    ++sizeBuckets[direction][bucket < SizeBucketCount ? bucket : SizeBucketCount - 1];

    bool eliciting = false;
    NetFrameReader frames(packet.body);
    NetFrameView frame;
    while (frames.Next(frame)) {
        const usize kind = static_cast<usize>(frame.kind);
        ++frameCounts[direction][kind];
        frameBytes[direction][kind] += frame.byteCount;
        eliciting = eliciting || IsAckEliciting(frame.kind);
        if (frame.kind == NetFrameKind::Ack && packet.direction == NetCaptureDirection::Received) {
            ApplyAck(packet.connection, frame.ack, packet.timeNs);
        }
    }

    malformedPackets += frames.HasFailed() ? 1 : 0;
    if (packet.direction == NetCaptureDirection::Sent) {
        Sent record;
        record.connection = packet.connection;
        record.number = packet.number;
        record.timeNs = packet.timeNs;
        record.eliciting = eliciting;
        Check(static_cast<bool>(sent_.TryPushBack(record)));
    }
}

void NetReportModel::ApplyAck(uint32 connection, const NetAckFrame& ack, uint64 timeNs) noexcept {
    // 횟수가 바뀌었으면 상대가 멈췄다 풀렸다. 이 ACK보다 먼저 보낸 것은 상대의 소켓에서 기다렸을 수
    // 있어 왕복 시간이 아니다. NetConnection이 재는 규칙과 같다.
    NetReportConnection* measured = FindConnection(connection);
    if (measured != nullptr && ack.stallCount != measured->stallCount) {
        measured->stallCount = ack.stallCount;
        if (measured->startsWithoutSample < NetAckMaxStartsWithoutSample) {
            ++measured->startsWithoutSample;
            measured->measuredFromNs = timeNs;
        }
    }

    // 뒤에서부터 본다. 하위 16 bit가 같은 가장 최근 것이 largest다.
    uint64 largest = 0;
    bool found = false;
    for (usize index = sent_.Size(); index-- != 0;) {
        Sent& packet = sent_[index];
        if (packet.connection != connection) {
            continue;
        }

        // 이보다 오래된 것은 연결이 이미 결말을 냈다. 캡처 앞의 패킷을 가리키는 ACK가 전체를 훑지
        // 않게도 한다.
        if (timeNs - packet.timeNs > AckSearchNs) {
            break;
        }

        if (!found) {
            if (static_cast<uint16>(packet.number) != ack.largest) {
                continue;
            }

            found = true;
            largest = packet.number;
        }

        const uint64 distance = largest - packet.number;
        if (distance > uint64{ack.maskWords} * NetAckMaskWordBits || distance >= AckNumberSpan) {
            break;
        }

        packet.isCovered = true;
        const uint64 bit = distance - 1;
        const bool received =
            distance == 0 ||
            ((ack.mask[bit / NetAckMaskWordBits] >> (bit % NetAckMaskWordBits)) & 1) != 0;
        if (!received || packet.delivered) {
            continue;
        }

        packet.delivered = true;
        if (distance == 0 && packet.eliciting &&
            (measured == nullptr || packet.timeNs >= measured->measuredFromNs)) {
            if (measured != nullptr) {
                measured->startsWithoutSample = 0;
            }

            const uint64 delay = uint64{ack.delayUs} * ReportNanosecondsPerMicrosecond;
            const uint64 elapsed = timeNs - packet.timeNs;
            if (NetReportSecond* second = SecondAt(timeNs)) {
                second->rttSumMs +=
                    static_cast<double>(elapsed > delay ? elapsed - delay : elapsed) /
                    ReportNanosecondsPerMillisecond;
                ++second->rttCount;
            }
        }
    }
}

void NetReportModel::FinishLosses() noexcept {
    // 연결마다 마지막으로 확인된 번호보다 앞의 것 가운데 ACK가 말한 것만 센다. 그 뒤의 것과, 그것을
    // 덮은 ACK가 캡처에서 빠진 것은 결말을 모른다.
    for (NetReportConnection& connection : connections) {
        uint64 largest = 0;
        bool found = false;
        for (usize index = sent_.Size(); index-- != 0;) {
            const Sent& packet = sent_[index];
            if (packet.connection != connection.info.id) {
                continue;
            }

            if (packet.delivered && !found) {
                found = true;
                largest = packet.number;
            }

            if (!found || packet.number > largest || !packet.eliciting || !packet.isCovered) {
                continue;
            }

            connection.delivered += packet.delivered ? 1 : 0;
            connection.lost += packet.delivered ? 0 : 1;
            if (NetReportSecond* second = SecondAt(packet.timeNs)) {
                second->delivered += packet.delivered ? 1 : 0;
                second->lost += packet.delivered ? 0 : 1;
            }
        }
    }
}

} // namespace rocks::net
