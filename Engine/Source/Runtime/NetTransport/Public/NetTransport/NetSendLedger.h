#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <NetTransport/NetAck.h>

namespace rocks::net {

// 패킷에 실어 보낸 것 하나다. 도착·손실이 정해지면 실은 계층에 돌아간다. 값의 뜻은 종류를 정한
// 계층이 안다(예: 객체 레코드는 id = 객체, first·second = from·to 순번).
struct NetPacketItem {
    static constexpr uint32 KindBits = 4;
    static constexpr uint32 IdBits = 28;

    uint32 kind : KindBits = 0;
    uint32 id : IdBits = 0;
    uint32 first = 0;
    uint32 second = 0;
};

static_assert(sizeof(NetPacketItem) == 12);

// 보낸 패킷 하나의 결말이다.
struct NetPacketFate {
    uint64 number = 0;
    uint64 sentNs = 0;
    uint32 datagramBytes = 0;
    bool delivered = false;
    // ACK를 부르는 패킷이었는지다. 아닌 패킷의 손실은 알 수 없으므로 세지 않는다.
    bool eliciting = false;
    // 재는 구간에 드는지다(StartMeasuring). 아니면 손실률에 넣지 않는다.
    bool isMeasured = true;
    Span<const NetPacketItem> items;
};

// 결말을 받는 쪽이다. 한 ACK가 정한 결말은 번호 오름차순으로 온다. 부르는 동안 장부에 새 패킷을
// 넣지 않는다.
class NetPacketFateSink {
public:
    virtual void OnPacketFate(const NetPacketFate& fate) noexcept = 0;

protected:
    ~NetPacketFateSink() = default;
};

struct NetSendLedgerDesc {
    // 결말이 정해지지 않은 패킷의 상한이다. 2의 거듭제곱이고 32,768 이하다(ACK가 하위 16 bit로
    // 번호를 가리킨다).
    uint32 packetCapacity = 1024;
    uint32 itemCapacity = 8192;
    // 처음에 갖는 항목의 수다. itemCapacity보다 크면 그만큼이다. 나머지는 TryGrowItems가 늘린다.
    uint32 firstItems = 2048;
};

enum class NetAckOutcome : uint8 {
    Accepted,
    // 보내지 않은 번호를 받았다고 한다. 위반이다.
    Invalid,
};

struct NetAckResult {
    NetAckOutcome outcome = NetAckOutcome::Accepted;
    // 이번에 largest가 처음 확인됐고 ACK를 부르는 패킷이었다. 그때만 왕복 시간의 표본이 된다.
    // 손실로 처리한 뒤여도 표본이다. 번호는 다시 쓰지 않으므로 어느 패킷의 ACK인지 분명하고, 이것을
    // 빼면 지연이 손실 시한보다 길어졌을 때 시한이 영영 늘지 않는다.
    bool hasRttSample = false;
    uint64 largestSentNs = 0;
    // 그 표본이 재는 구간에 드는지다(StartMeasuring).
    bool isSampleMeasured = false;
    // 처음 확인된 것이 하나라도 있다. 손실로 처리한 것과 ACK를 부르지 않는 것도 든다.
    bool hasNewlyConfirmed = false;
    // 손실로 세었는데 도착이 확인된 수다. ACK를 부르지 않는 패킷은 손실로 세지 않으므로 빠진다.
    uint32 unknownCount = 0;
    // 그 가운데 재는 구간에 드는 수다(StartMeasuring).
    uint32 lateCount = 0;
    // 이번에 처음 확인된 것(손실로 처리한 것도 든다) 가운데 확인 시간을 재는, ACK를 부르는 패킷을
    // 가장 먼저 보낸 때다.
    bool hasConfirmation = false;
    uint64 earliestSentNs = 0;
    // largest가 처음 확인됐지만 장부의 자리를 뒤의 패킷이 다시 써서 보낸 때를 모른다. 왕복 시간이
    // 장부가 덮는 시간보다 길다.
    bool isForgotten = false;
    // 확인된 패킷에 실렸던 우리 ACK 가운데 가장 큰 largest다(NetReceiveHistory::ConfirmAck).
    bool hasConfirmedAck = false;
    uint64 confirmedAck = 0;
};

// 보낸 패킷의 장부다(Docs/Design/GameNetworking 3.4절). ACK와 시간으로 패킷마다 도착·손실을 한
// 번씩 정한다.
//
// 사용 예:
//   if (!ledger.CanSend(sealer.NextCounter(), itemCount)) { return; }
//   ledger.Record({.number = number, .sentNs = now, ...}, items);
//   ...
//   const NetAckResult result = ledger.ProcessAck(frame, sink);
//   ledger.ExpireBefore(now - rtt.LossDelayNs(ackDelay), sink);
//
// 자리는 TryInitialize에서 한 번 잡는다. 한 스레드가 쓴다.
class ROCKS_NETTRANSPORT_API NetSendLedger {
public:
    struct Packet {
        uint64 number = 0;
        uint64 sentNs = 0;
        uint32 datagramBytes = 0;
        bool eliciting = false;
        // 이 패킷에 Ack frame을 실었으면 그 largest다.
        bool hasAck = false;
        uint64 ackLargest = 0;
    };

    NetSendLedger() noexcept;

    // 오류: InvalidArgument(용량), OutOfMemory.
    Result<void> TryInitialize(const NetSendLedgerDesc& desc) noexcept;

    // 이 번호의 패킷을 항목 itemCount개와 함께 적을 자리가 있는지다. 없으면 기록이 필요한 내용을
    // 싣지 않는다.
    bool CanSend(uint64 number, uint32 itemCount) const noexcept;

    // 패킷 하나에 이어 적을 수 있는 항목 수의 하한이다.
    uint32 FreeItemCount() const noexcept;

    // 적는다. CanSend가 참이고 번호가 이전보다 커야 한다. 번호 사이가 비어도 된다(기록하지 않고
    // 보낸 keep-alive).
    void Record(const Packet& packet, Span<const NetPacketItem> items) noexcept;

    // 적은 패킷이 실제로 소켓에 나간 때다. 봉인한 것을 모아 두었다가 내보내는 쪽이 부른다. 번호가
    // 커지면 때도 같거나 늦어야 한다. 적지 않은 번호면 아무것도 하지 않는다.
    void SetSentTime(uint64 number, uint64 sentNs) noexcept;

    // ACK frame 하나를 처리한다. nextNumber는 다음에 보낼 번호다(기록하지 않은 번호까지 센다).
    NetAckResult ProcessAck(const NetAckFrame& frame, uint64 nextNumber,
                            NetPacketFateSink& sink) noexcept;

    // deadlineNs 이전에 보냈고 결말이 없는 패킷을 손실로 정한다.
    void ExpireBefore(uint64 deadlineNs, NetPacketFateSink& sink) noexcept;

    // 재는 구간을 새로 시작한다. 앞에 보낸 것의 결말은 그대로 오지만 표본, 손실률, lateCount,
    // isForgotten에 들지 않는다. 다른 경로로 옮겼거나 이쪽이 멈췄다 풀렸을 때 부른다(3.10·7.54절).
    //
    // 상대가 멈췄다 풀린 것이면 keepsConfirmations를 참으로 준다. 그 확인에 걸린 시간은 다음부터
    // 그만큼 기다리게 하는 값이다.
    void StartMeasuring(bool keepsConfirmations) noexcept {
        measuredFirst_ = next_;
        confirmedFirst_ = keepsConfirmations ? confirmedFirst_ : next_;
    }

    // 항목의 자리를 4분의 1 넘게 쓰고 있으면 두 배로 늘린다(itemCapacity까지). 줄이지 않는다.
    // ACK를 처리하는 도중에는 부르지 않는다. 오류: OutOfMemory(그대로다. 다음에 다시 부른다).
    Result<void> TryGrowItems() noexcept;

    // 결말이 없는 패킷을 모두 손실로 정한다(연결을 닫을 때).
    void DropAll(NetPacketFateSink& sink) noexcept;

    uint32 InFlightCount() const noexcept {
        return inFlightCount_;
    }

    uint64 InFlightBytes() const noexcept {
        return inFlightBytes_;
    }

private:
    enum class SlotState : uint8 {
        Empty,
        InFlight,
        Delivered,
        Lost,
    };

    struct Slot {
        Packet packet;
        uint64 firstItem = 0; // 항목 ring의 누적 위치
        uint32 itemCount = 0;
        SlotState state = SlotState::Empty;
    };

    Slot* Find(uint64 number) noexcept;
    void Resolve(Slot& slot, bool delivered, NetPacketFateSink& sink) noexcept;
    void AdvanceOldest() noexcept;
    void Confirm(uint64 number, NetAckResult& result, NetPacketFateSink& sink) noexcept;

    Array<Slot> slots_;
    Array<NetPacketItem> items_;
    uint32 itemCapacity_ = 0;
    uint64 oldest_ = 0;    // 결말이 없을 수 있는 가장 작은 번호
    uint64 next_ = 0;      // 마지막에 적은 번호 + 1
    uint64 itemBegin_ = 0; // 항목 ring의 누적 위치
    uint64 itemEnd_ = 0;
    uint64 largestAcked_ = 0;
    uint64 measuredFirst_ = 0;  // 재는 구간의 첫 번호
    uint64 confirmedFirst_ = 0; // 확인 시간을 재는 첫 번호
    uint64 inFlightBytes_ = 0;
    uint32 inFlightCount_ = 0;
    bool hasAcked_ = false;
};

} // namespace rocks::net
