#pragma once

#include <Core/Containers/Array.h>
#include <NetTransport/NetCapture.h>
#include <NetTransport/NetFrameReader.h>

namespace rocks::net {

// 보고가 쓰는 연결 하나다.
struct NetReportConnection {
    NetCaptureConnection info; // address는 파일 byte를 빌린다
    uint64 packets[2] = {};    // NetCaptureDirection 순서
    uint64 bytes[2] = {};
    uint64 delivered = 0;          // 보낸 것 가운데 ACK로 확인된 수
    uint64 lost = 0;               // 뒤의 것이 확인됐는데 끝내 확인되지 않은 수
    uint8 stallCount = 0;          // 받은 마지막 ACK의 것(NetAckFrame::stallCount)
    uint8 startsWithoutSample = 0; // 표본 없이 이어서 시작한 재는 구간의 수
    uint64 measuredFromNs = 0;     // 이보다 먼저 보낸 것은 왕복 시간을 재는 데 쓰지 않는다
};

struct NetReportEvent {
    uint32 connection = 0;
    NetConnectionEvent event;
};

// 1초 구간 하나다.
struct NetReportSecond {
    uint64 packets[2] = {};
    uint64 bytes[2] = {};
    uint32 delivered = 0;
    uint32 lost = 0;
    double rttSumMs = 0.0;
    uint32 rttCount = 0;
};

// 캡처 하나를 읽어 모은 것이다. 파일 byte를 빌린다.
class NetReportModel final : public NetCaptureVisitor {
public:
    static constexpr uint32 SizeBucketBytes = 100;
    static constexpr uint32 SizeBucketCount = 12;

    explicit NetReportModel(uint32 connectionFilter) noexcept;

    // 오류는 TryReadNetCapture와 같고, OutOfMemory.
    Result<void> TryRead(Span<const uint8> file) noexcept;

    uint64 StartNs() const noexcept {
        return startNs_;
    }

    double Seconds() const noexcept;

    NetReportConnection* FindConnection(uint32 id) noexcept;

    NetCaptureInfo info;
    Array<NetReportConnection> connections;
    Array<NetCapturedPacket> packets;
    Array<NetReportEvent> events;
    Array<NetReportSecond> seconds;
    uint64 frameBytes[2][NetFrameKindCount] = {};
    uint64 frameCounts[2][NetFrameKindCount] = {};
    uint64 sizeBuckets[2][SizeBucketCount] = {};
    uint64 malformedPackets = 0;

private:
    // 보낸 패킷 하나의 결말이다.
    struct Sent {
        uint32 connection = 0;
        uint64 number = 0;
        uint64 timeNs = 0;
        bool eliciting = false;
        bool delivered = false;
    };

    void OnBegin(const NetCaptureInfo& value) noexcept override;
    void OnConnection(const NetCaptureConnection& connection) noexcept override;
    void OnPacket(const NetCapturedPacket& packet) noexcept override;
    void OnEvent(uint32 connection, const NetConnectionEvent& event) noexcept override;

    bool Accepts(uint32 connection) const noexcept {
        return filter_ == 0 || filter_ == connection;
    }

    void ReadFrames(const NetCapturedPacket& packet) noexcept;
    void ApplyAck(uint32 connection, const NetAckFrame& ack, uint64 timeNs) noexcept;
    void FinishLosses() noexcept;
    NetReportSecond* SecondAt(uint64 timeNs) noexcept;
    void Check(bool stored) noexcept;

    Array<Sent> sent_;
    uint64 startNs_ = 0;
    uint64 endNs_ = 0;
    uint32 filter_ = 0;
    bool hasTime_ = false;
    bool outOfMemory_ = false;
};

} // namespace rocks::net
