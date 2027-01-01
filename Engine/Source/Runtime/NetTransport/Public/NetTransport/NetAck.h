#pragma once

#include <Base/Types.h>
#include <NetBase/NetBitReader.h>
#include <NetBase/NetBitWriter.h>

namespace rocks::net {

inline constexpr uint32 NetAckMaskWordBits = 64;
inline constexpr uint32 NetAckMaxMaskWords = 4;
inline constexpr uint32 NetAckMaxLate = 15;
inline constexpr uint32 NetAckStallCounts = 4;
// 표본 없이 재는 구간을 이만큼 이어서 시작했으면 표본을 얻을 때까지 시작하지 않는다. 왕복 시간보다
// 자주 멈추는 상대와도 언젠가 재야 한다.
inline constexpr uint32 NetAckMaxStartsWithoutSample = 8;

// Ack frame의 내용이다(Docs/Design/GameNetworking 3.4절).
//
// 배치(종류 byte 뒤): largest 16, late 4, mask 묶음 수 − 1 2, delayUs 가변 길이, mask 64 × 묶음 수,
// stallCount 2. byte의 경계에서 끝난다. 앞서 보낸 ACK의 도착에 기대는 부호화를 쓰지 않는다. 하나가
// 빠져도 다음 것만으로 뜻이 통한다.
struct ROCKS_NETTRANSPORT_API NetAckFrame {
    // 받은 가장 큰 번호의 하위 16 bit다.
    uint16 largest = 0;
    // 지난 ACK 뒤에 늦게 와서 버린, ACK를 부르는 패킷의 수다(NetAckMaxLate에서 멈춘다).
    uint8 late = 0;
    uint8 maskWords = 1;
    // 보낸 쪽이 멈췄다 풀린 횟수를 NetAckStallCounts로 나눈 나머지다. 앞의 ACK와 다르면 이 ACK가
    // 확인하는 것은 상대의 소켓에서 기다렸을 수 있으므로 재는 데 쓰지 않는다(7.54절).
    uint8 stallCount = 0;
    // largest를 받고 이 ACK를 쓰기까지의 시간이다.
    uint32 delayUs = 0;
    // i번 bit는 largest − 1 − i를 받았는지다. 낮은 번호의 단어가 앞이다.
    uint64 mask[NetAckMaxMaskWords] = {};

    void Write(NetBitWriter& writer) const noexcept;
    // 잘못된 내용이면 reader가 실패 상태가 된다.
    static NetAckFrame Read(NetBitReader& reader) noexcept;
};

// 받은 패킷 번호를 기억하고 ACK를 만든다. 번호가 늘어나는 순서로만 처리하게 하는 규칙도 여기
// 있다.
//
// 사용 예:
//   if (!history.TryBegin(number)) {                 // 늦은 패킷
//       if (eliciting) { history.CountLate(); }
//       continue;
//   }
//   if (ReadFrames(...)) { history.Confirm(number, receiveTimeNs, eliciting); }
//   ...
//   if (history.IsAckDue(nowNs, delayNs)) {
//       history.MakeAck(nowNs).Write(writer);
//       history.MarkAcked();                        // 실제로 보낼 때만
//   }
//
// 읽다 실패한 패킷은 Confirm하지 않는다(상대가 손실로 안다).
class ROCKS_NETTRANSPORT_API NetReceiveHistory {
public:
    // 이 번호를 처리해도 되는지다. 이미 처리한 가장 큰 번호 이하면 거짓이다.
    bool TryBegin(uint64 number) noexcept;

    // TryBegin이 거절한 패킷이 ACK를 부르는 것이었다. 다음 ACK가 상대에게 알린다.
    void CountLate() noexcept;

    // TryBegin이 받은 번호의 처리가 끝났다.
    void Confirm(uint64 number, uint64 receiveTimeNs, bool eliciting) noexcept;

    bool HasReceived() const noexcept {
        return received_;
    }

    uint64 Largest() const noexcept {
        return largest_;
    }

    // 보낼 것이 없어도 ACK만 든 패킷을 보낼 때인지다: ACK를 부르는 패킷이 둘 쌓였거나 하나가 온 지
    // delayNs가 지났다.
    bool IsAckDue(uint64 nowNs, uint64 delayNs) const noexcept;

    // 지금 상태의 ACK다. HasReceived일 때만 부른다.
    NetAckFrame MakeAck(uint64 nowNs) const noexcept;

    // 만든 ACK를 보냈다. 밀린 표시와 늦은 수를 지운다.
    void MarkAcked() noexcept;

    // 이쪽이 멈췄다 풀렸다. 다음 ACK부터 횟수를 하나 올려 상대에게 알린다. 앞의 횟수를 실은 ACK를
    // 낸 적이 없으면 그대로다: 보내지 않는 사이에 네 번 멈춰 제자리로 돌아오지 않게 한다.
    void NoteStall() noexcept;

    // 상대가 largest까지 실은 우리 ACK를 받았다. 이보다 앞의 번호는 다시 알리지 않아도 된다.
    void ConfirmAck(uint64 largest) noexcept;

private:
    uint64 largest_ = 0;
    uint64 largestTimeNs_ = 0;
    uint64 nextToProcess_ = 0;  // 이보다 작은 번호는 늦은 것이다
    uint64 confirmedAck_ = 0;   // 상대가 받은 ACK의 largest
    uint64 firstPendingNs_ = 0; // ACK하지 않은 첫 패킷의 시각
    uint64 mask_[NetAckMaxMaskWords] = {};
    uint32 pendingCount_ = 0; // ACK하지 않은, ACK를 부르는 패킷 수
    uint32 late_ = 0;
    uint8 stallCount_ = 0;
    bool isStallTold_ = true; // 지금 횟수를 상대에게 보냈다. 0은 처음부터 안다
    bool received_ = false;
};

} // namespace rocks::net
