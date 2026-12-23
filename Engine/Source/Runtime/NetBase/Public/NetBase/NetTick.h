#pragma once

#include <Base/NumericLimits.h>
#include <Base/Types.h>

namespace rocks::net {

// 네트워크 번호가 wire에서 갖는 bit 수다(tick과 복제 순번이 같다).
inline constexpr uint32 NetSequenceWireBits = 32;

// 세션을 닫는 시점의 여유다. 번호가 wire 범위의 끝에서 이만큼 앞에 닿으면 서버가 세션을 닫는다.
// 넘침을 처리하는 코드 경로는 두지 않는다(Docs/Design/GameNetworking 2.5절).
inline constexpr uint64 NetSequenceMarginSeconds = 3600;

// 세션이 쓸 수 있는 마지막 번호다. rate는 초당 증가 수(tick rate 또는 송신 패스 수)다. 60 Hz에서는
// 약 2.27년치다.
constexpr uint64 LastUsableNetSequence(uint32 rate) noexcept {
    return uint64{NumericLimits<uint32>::Max()} - NetSequenceMarginSeconds * rate;
}

// 서버가 세션을 연 뒤 실행한 고정 스텝 번호다(Docs/Design/GameNetworking 2.5절). 시뮬레이션의
// 시간축이며 입력·상태·예측·되감기·기록이 이 번호를 쓴다. 1부터 세고 0은 "없음"이다. 안에서는 64
// bit, wire에서는 32 bit다. 세션이 wire 범위를 넘기 전에 닫히므로 좁히기가 값을 바꾸지 않는다.
//
// 복제 순번(NetRevision)과 섞어 쓰지 않도록 다른 형으로 둔다. "무엇을 보냈나"는 순번으로 비교한다.
//
// 사용 예:
//   NetTick tick = clock.CurrentTick();
//   writer.WriteBits(tick.ToWire(), NetSequenceWireBits);
//   if (tick - lastInput > 30) { ... }
struct NetTick {
    uint64 value = 0;

    constexpr NetTick() noexcept = default;

    constexpr explicit NetTick(uint64 number) noexcept : value(number) {
    }

    constexpr bool IsValid() const noexcept {
        return value != 0;
    }

    constexpr uint32 ToWire() const noexcept {
        return static_cast<uint32>(value);
    }

    static constexpr NetTick FromWire(uint32 wire) noexcept {
        return NetTick(wire);
    }

    constexpr NetTick& operator++() noexcept {
        ++value;
        return *this;
    }

    friend constexpr NetTick operator+(NetTick tick, uint64 count) noexcept {
        return NetTick(tick.value + count);
    }

    // 두 tick의 부호 있는 거리다(뒤의 것이 앞서면 음수).
    friend constexpr int64 operator-(NetTick left, NetTick right) noexcept {
        return static_cast<int64>(left.value - right.value);
    }

    friend constexpr bool operator==(NetTick left, NetTick right) noexcept = default;

    friend constexpr bool operator<(NetTick left, NetTick right) noexcept {
        return left.value < right.value;
    }

    friend constexpr bool operator>(NetTick left, NetTick right) noexcept {
        return right < left;
    }

    friend constexpr bool operator<=(NetTick left, NetTick right) noexcept {
        return !(right < left);
    }

    friend constexpr bool operator>=(NetTick left, NetTick right) noexcept {
        return !(left < right);
    }
};

// 복제 순번이다. 서버 송신 패스가 돌 때마다 1씩 오르고 필드의 변경 도장과 연결별 송신·확정 위치가
// 쓴다 (Docs/Design/GameNetworking 2.5·6.5절). 1부터 세고 0은 "없음"이다. 세션이 범위를 넘기 전에
// 닫히므로 크기 비교가 언제나 시간 순서다.
struct NetRevision {
    uint32 value = 0;

    constexpr NetRevision() noexcept = default;

    constexpr explicit NetRevision(uint32 number) noexcept : value(number) {
    }

    constexpr bool IsValid() const noexcept {
        return value != 0;
    }

    constexpr NetRevision& operator++() noexcept {
        ++value;
        return *this;
    }

    friend constexpr bool operator==(NetRevision left, NetRevision right) noexcept = default;

    friend constexpr bool operator<(NetRevision left, NetRevision right) noexcept {
        return left.value < right.value;
    }

    friend constexpr bool operator>(NetRevision left, NetRevision right) noexcept {
        return right < left;
    }

    friend constexpr bool operator<=(NetRevision left, NetRevision right) noexcept {
        return !(right < left);
    }

    friend constexpr bool operator>=(NetRevision left, NetRevision right) noexcept {
        return !(left < right);
    }
};

} // namespace rocks::net
