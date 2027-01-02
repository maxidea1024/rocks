#pragma once

#include <Core/Optional.h>
#include <Object/ObjectHandle.h>
#include <Object/RpcTime.h>

// 지금 도는 RPC의 문맥이다(Docs/Design/GameNetworking 8.12절). RPC의 본문과 검증 함수가 누가 부른
// 것인지 볼 때 쓴다.
namespace rocks {

namespace detail {
struct RpcCall;
} // namespace detail

// 본문이 도는 동안만 유효하다. 담아 두지 않는다. World의 소유 스레드에서만 쓴다.
//
// 사용 예:
//   void Door::RequestOpen() noexcept {
//       const Optional<RpcContext> context = RpcContext::Current();
//       if (context && context->IsFromNetwork()) {
//           LogRequest(context->Caller(), context->ConnectionId());
//       }
//
//       Open();
//   }
class RpcContext {
public:
    // 도는 RPC가 없으면 비어 있다. 겹쳐 부르면 가장 안쪽의 것이다. RPC 함수를 Send 함수를 거치지
    // 않고 직접 부르면 보통의 함수 호출이라 문맥이 바뀌지 않는다.
    ROCKS_GAMEPLAY_API static Optional<RpcContext> Current() noexcept;

    // 네트워크로 온 Server RPC면 보낸 접속자의 Player(엔진 Registry)다. 이쪽이 부른 Server RPC면
    // 그 객체를 소유한 PlayerController의 Player다. 소유한 플레이어가 없거나 클라이언트로 가는
    // RPC면 null이다. 이쪽이 부른 것이면 물을 때마다 소유 사슬을 따라간다.
    ROCKS_GAMEPLAY_API ObjectHandle Caller() const noexcept;

    // 보낸 접속의 번호(NetPlayer::ConnectionId, net.conn에 보인다)다. 네트워크로 온 Server RPC가
    // 아니면 0이다.
    ROCKS_GAMEPLAY_API uint32 ConnectionId() const noexcept;

    // 상대가 보낸 호출이면 참이고, 이쪽 코드가 부른 것이면 거짓이다.
    ROCKS_GAMEPLAY_API bool IsFromNetwork() const noexcept;

    // 네트워크로 온 호출은 서버가 받은 tick, 이쪽이 부른 호출은 지금 tick이다(NetTick의 값).
    // 네트워크가 열려 있지 않으면 0이다.
    ROCKS_GAMEPLAY_API uint64 ServerTick() const noexcept;

    // 부른 때다. 네트워크로 온 Server RPC면 보낸 쪽이 말한 값이고, 이쪽이 부른 호출과 서버가 보낸
    // RPC면 ServerTick과 같다. 모르면 tick이 0이다.
    //
    // 사용 예:
    //   const RpcTime time = RpcContext::Current()->Time();
    //   // 쏜 사람이 그때 보던 상대의 자리로 판정한다
    //   const uint64 seen = time.viewTick;
    ROCKS_GAMEPLAY_API RpcTime Time() const noexcept;

private:
    explicit RpcContext(const detail::RpcCall& call) noexcept : call_(&call) {
    }

    const detail::RpcCall* call_;
};

} // namespace rocks
