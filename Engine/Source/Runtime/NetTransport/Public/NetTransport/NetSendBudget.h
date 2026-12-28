#pragma once

#include <Base/Types.h>

namespace rocks::net {

// 한 연결이 지금 얼마나 보내도 되는지다(Docs/Design/GameNetworking 3.8절). 송신마다 `속도 × 지난
// 시간`을 채우고, 패킷을 보낼 때마다 크기를 뺀다.
//
// 빚을 허용한다: 남은 것이 0보다 크면 패킷 하나를 통째로 보낸다. 느린 연결은 tick 하나의 몫이
// 패킷보다 작기 때문이다. 평균은 속도를 넘지 않는다.
class ROCKS_NETTRANSPORT_API NetSendBudget {
public:
    // 송신을 시작할 때 부른다. messagePercent는 신뢰 메시지의 몫이다(0–100).
    void Refill(uint64 nowNs, uint32 bytesPerSecond, uint32 messagePercent) noexcept;

    bool CanSend() const noexcept {
        return total_ > 0.0;
    }

    // 신뢰 메시지가 몫을 넘지 않았는지다.
    bool CanSendMessages() const noexcept {
        return messages_ > 0.0;
    }

    // 빚은 정해진 만큼까지만 쌓인다. 예산과 무관하게 나가는 ACK가 많아도 곧 회복한다.
    void Spend(usize byteCount) noexcept {
        total_ -= static_cast<double>(byteCount);
        total_ = total_ > maximumDebt_ ? total_ : maximumDebt_;
    }

    void SpendMessages(usize byteCount) noexcept {
        messages_ -= static_cast<double>(byteCount);
    }

    void Reset() noexcept {
        *this = NetSendBudget();
    }

    // 송신 간격의 평활값이다(100 ms까지).
    uint64 IntervalNs() const noexcept {
        return static_cast<uint64>(intervalNs_);
    }

private:
    double total_ = 0.0;
    double messages_ = 0.0;
    double maximumDebt_ = 0.0; // 0 이하
    double intervalNs_ = 0.0;  // 송신 간격의 평활값
    uint64 lastNs_ = 0;
};

} // namespace rocks::net
