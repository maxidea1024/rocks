#pragma once

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Core/Text/StringBuilder.h>

namespace rocks::net {

// 연결에 일어난 일의 종류다. 괄호는 값 둘의 뜻이다. 캡처 파일에 적는 값이므로 바꾸지 않고 끝에
// 덧붙인다.
enum class NetConnectionEventKind : uint8 {
    StateChanged = 0,   // (NetConnectionState, NetCloseReason)
    HelloSent = 1,      // (보낸 횟수)
    CookieReceived = 2, //
    Rejected = 3,       // (NetRejectReason, 서버 version)
    RttSpike = 4,       // (표본 ms, 평활값 ms)
    LossBurst = 5,      // (이어진 손실 수)
    Violation = 6,      // (NetViolation, 관련 값)
    Unstable = 7,       // (수신 없는 ms)
    Stable = 8,         // (끊겼던 ms)
    ReceiveLimited = 9, // (그 초에 받은 수)
    RecordsFull = 10,   // (결말이 없는 패킷 수)
    RateChanged = 11,   // (전 byte/s, 후 byte/s)
    PathProbe = 12,     // 다른 주소에서 패킷이 와 확인을 시작했다
    PathChanged = 13,   // 확인한 주소로 옮겼다
    PathProbeFailed = 14,
    ScopeChanged = 15, // (1초쯤 동안 범위에 든 객체, 난 객체)
    KeptAlive = 16,    // 송신이 멈춘 동안 수신 lane이 살렸다 (멈춘 ms, 보낸 Ping 수)
    // 상대가 멈췄다 풀렸다고 알려, 소식이 없던 동안의 손실을 손실률에서 뺐다 (뺀 패킷 수, 그 뒤의
    // 속도)
    LossForgiven = 17,
};

inline constexpr uint8 NetConnectionEventKindCount = 18;

ROCKS_NETTRANSPORT_API const char* NetConnectionEventName(NetConnectionEventKind kind) noexcept;

struct NetConnectionEvent {
    uint64 timeNs = 0;
    uint32 tick = 0;
    uint32 first = 0;
    uint32 second = 0;
    NetConnectionEventKind kind = NetConnectionEventKind::StateChanged;
};

static_assert(sizeof(NetConnectionEvent) == 24);

// "+1.250s tick 75 loss_burst 3 0" 꼴의 한 줄을 덧붙인다(줄바꿈 없음). originNs는 0초로 볼
// 시각이다.
ROCKS_NETTRANSPORT_API Result<void> AppendNetConnectionEvent(StringBuilderBase& out,
                                                             const NetConnectionEvent& event,
                                                             uint64 originNs) noexcept;

// 연결마다 두는 최근 사건의 ring이다(Docs/Design/GameNetworking 10.13절). 배포 빌드에서도 켜져 있고
// 연결이 닫힐 때 로그와 캡처에 들어간다. 자리는 한 번만 잡는다.
class ROCKS_NETTRANSPORT_API NetConnectionEventLog {
public:
    NetConnectionEventLog() noexcept;

    // 오류: OutOfMemory. capacity 0이면 아무것도 남기지 않는다.
    Result<void> TryInitialize(uint32 capacity) noexcept;

    void Add(const NetConnectionEvent& event) noexcept;

    uint32 Count() const noexcept {
        return count_;
    }

    // index 0이 가장 오래된 것이다.
    const NetConnectionEvent& At(uint32 index) const noexcept;

    // 넘쳐서 지운 수다.
    uint64 DroppedCount() const noexcept {
        return total_ - count_;
    }

private:
    Array<NetConnectionEvent> events_;
    uint64 total_ = 0;
    uint32 count_ = 0;
};

} // namespace rocks::net
