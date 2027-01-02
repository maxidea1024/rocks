#pragma once

#include <Base/Types.h>
#include <Core/Error.h>
#include <Core/Text/StringView.h>

// RPC를 주고받는 두 쪽이 함께 쓰는 값이다(Docs/Design/GameNetworking 8.5·8.16·8.19절).
namespace rocks::net {

// 호출 하나가 본문까지 가지 못한 까닭이다.
enum class NetRpcDrop : uint8 {
    None,
    NotOwner,          // 부른 쪽이나 보낸 쪽이 객체를 소유하지 않는다
    NoObject,          // 상대나 이쪽에 그 객체가 없다
    NotStarted,        // 플레이어가 아직 시작하지 않았다
    Rate,              // 빈도 한도를 넘었다
    BadArgument,       // 보낼 수 없는 인자다
    TooLarge,          // 인자가 너무 크다
    NoMemory,          // 메모리가 없다
    Disconnected,      // 연결이 닫혔거나 닫는 중이다
    WrongSide,         // 이쪽에서 부를 수 없는 방향이다
    UnreliableExpired, // 비신뢰 RPC가 보내기 전에 낡았다
    PartGone,          // 부른 component가 보내기 전에 없어졌다
    ObjectGone,        // 부른 객체가 보내기 전에 없어졌다
    StaleEpoch,        // 앞 객체의 것이다
    ArgUnresolved,     // 가리킨 객체·이름·클래스가 받는 쪽에 없다
    CallerGone,        // 보낸 접속자가 떠났다
    ValidationFailed,  // 검증 함수가 거절했다
    Violation,         // 틀린 내용이다
    NoOwner,           // 소유한 연결이 없는 객체의 OwnerClient다
    NoRecipient,       // 받을 연결이 하나도 없다
    NotRegistered,     // 복제하지 않는 객체다
    WithLevel,         // 레벨을 내리는 동안이다. 클라이언트도 그 레벨을 내린다
    TooEarly,          // 등록되기 전에 너무 많이 불렀거나 너무 오래 기다렸다
    OutOfScope,        // 보내기 전에 객체가 그 연결의 범위에서 나갔다
    WithObject,        // 보내기 전에 객체가 없어졌다
    ObjectTooLarge,    // 객체가 너무 커서 그 연결에 보내지 못하고 있다
    WorldEnded,
    InNetStep, // 클라이언트가 NetStep 안에서 불렀다. 예측을 다시 돌 때마다 나가게 된다
};

// 통계 이름의 마지막 마디다("not_owner"). None이면 "none"이다.
ROCKS_NETREPLICATION_API StringView NetRpcDropName(NetRpcDrop reason) noexcept;

// 호출 하나를 보내기로 한 결과다.
struct NetRpcSubmit {
    // None이면 보낸다.
    NetRpcDrop drop = NetRpcDrop::None;
    // 서버: 아직 보내지 않고 쥐었다. 결과는 NetRpcOutboxHost::OnHeldCall로 온다.
    bool held = false;
    // BadArgument면 담지 못한 매개변수의 이름과 까닭이다. 등록한 타입이 있는 동안 유효하다.
    StringView parameter{};
    ErrorCode error = ErrorCode::None;
};

// 신뢰 RPC 하나의 인자가 아무리 커도 넘지 못하는 byte 수다. 받는 쪽은 자기 설정과 무관하게 여기까지
// 받는다(Docs/Design/GameNetworking 8.17절).
inline constexpr uint32 NetRpcMaxLargeBytes = 64 * 1024;

// 연결 하나의 한도다(CVar net.rpc.*). 두 쪽이 같은 값을 쓰면 정상 클라이언트가 보낸 것은 서버의
// 한도를 넘지 않는다. 마지막 판정은 서버가 한다.
struct NetRpcSettings {
    // NetRateLimit을 적지 않은 Server RPC가 초당 불리는 수와 한꺼번에 불리는 수다.
    double defaultRate = 60.0;
    uint32 defaultBurst = 120;
    // 연결 전체의 초당 수와 초당 인자 byte다. 한꺼번에는 2배까지다.
    double maxPerSecond = 240.0;
    double maxBytesPerSecond = 8192.0;
    // 한도의 이 배수를 두 구간(1 s) 이어서 넘으면 RpcFlood다.
    double floodFactor = 4.0;
    // 확정되지 않은 신뢰 RPC의 합이다. 넘으면 ReliableOverflow다.
    uint32 maxPendingBytes = 256 * 1024;
    // 패킷에 들어가지 않는 신뢰 RPC의 인자의 상한이다. maxPendingBytes의 절반과
    // NetRpcMaxLargeBytes도 넘지 못한다. 0이면 패킷에 들어가는 것만 보낸다.
    uint32 maxLargeBytes = 16 * 1024;
    // 비신뢰 RPC가 이만큼 기다려도 실리지 못하면 버린다. 부른 뒤의 첫 송신 단계는 언제나 해 본다.
    uint32 unreliableLifeMs = 100;

    // 실제로 보낼 수 있는 큰 인자의 byte 수다.
    constexpr uint32 LargeLimit() const noexcept {
        const uint32 half = maxPendingBytes / 2;
        const uint32 limit = maxLargeBytes < half ? maxLargeBytes : half;
        return limit < NetRpcMaxLargeBytes ? limit : NetRpcMaxLargeBytes;
    }
};

} // namespace rocks::net
