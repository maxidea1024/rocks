#pragma once

#include <Base/Guid.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Meta/FunctionNetMeta.h>
#include <Object/NetRpcSink.h>
#include <Object/Object.h>
#include <Object/RpcTime.h>
#include <Platform/Memory.h>

// 메타 컴파일러가 만드는 보내는 함수(ROCKS_RPC_SENDER)와 받은 RPC를 돌리는 쪽이 쓰는
// 도구다(Docs/Design/GameNetworking 8.10–8.12절). 게임 코드는 직접 쓰지 않는다.
namespace rocks::detail {

// 지금 도는 RPC 하나의 값이다. 게임 코드는 RpcContext(<Gameplay/RpcContext.h>)로 읽는다.
struct RpcCall {
    // 이 호출이 도는 객체와 그 Registry다. 본문이 객체를 없앴을 수 있다.
    ObjectRegistry* registry = nullptr;
    ObjectHandle object;
    RpcTarget target = RpcTarget::Server;
    // 네트워크로 온 호출은 서버가 받은 tick, 이쪽이 부른 호출은 지금 tick이다. 세션이 없으면 0이다.
    uint64 serverTick = 0;
    // 부른 때다.
    RpcTime time{};
    // 아래 셋은 네트워크로 온 호출에만 있다.
    bool fromNetwork = false;
    uint32 connection = 0;
    // 보낸 접속자(엔진 Registry의 Player)다. 클라이언트에서 도는 것이면 null이다.
    ObjectHandle caller;
};

// 살아 있는 동안 이 스레드의 Current()가 call을 돌려준다. 겹치면 안쪽 것이고, 없어지면 바깥 것으로
// 돌아온다. 만든 스레드에서 만든 순서의 반대로 없앤다.
class RpcScope {
public:
    ROCKS_OBJECTRUNTIME_API explicit RpcScope(const RpcCall& call) noexcept;
    ROCKS_OBJECTRUNTIME_API ~RpcScope();
    RpcScope(const RpcScope&) = delete;
    RpcScope& operator=(const RpcScope&) = delete;

    // 도는 RPC가 없으면 null이다.
    ROCKS_OBJECTRUNTIME_API static const RpcCall* Current() noexcept;

private:
    RpcCall call_;
    const RpcCall* outer_;
};

// 보내는 함수 하나의 호출이다. 만들 때 갈래를 정하고, 로컬이면 없어질 때까지 실행 문맥이 된다.
// 로컬 본문이 객체를 없앨 수 있으므로 그 뒤로는 객체를 만지지 않는다.
//
// 소유 스레드 밖에서 부르면 Fatal이다. 생성자 안처럼 아직 Registry에 없는 객체의 호출은 경고하고
// 버린다.
class RpcSend {
public:
    // name은 진단에 쓰는 `클래스::보내는 함수`다.
    ROCKS_OBJECTRUNTIME_API RpcSend(Object& object, Guid function, StringView name) noexcept;
    ROCKS_OBJECTRUNTIME_API ~RpcSend();
    RpcSend(const RpcSend&) = delete;
    RpcSend& operator=(const RpcSend&) = delete;

    RpcRoute Route() const noexcept {
        return route_;
    }

    // Remote일 때 StringView 인자를 옮겨 담을 String의 allocator다.
    ROCKS_OBJECTRUNTIME_API Allocator& TextAllocator() const noexcept;

    // 거짓이면 복사하지 못했다. 받는 쪽에는 이미 알렸으므로(NetRpcSink::Fail) 그대로 돌아간다.
    ROCKS_OBJECTRUNTIME_API bool CopyText(String& to, StringView from) noexcept;

    ROCKS_OBJECTRUNTIME_API void Submit(Span<const void* const> arguments) noexcept;

private:
    ObjectRegistry* registry_;
    ObjectHandle object_;
    uint32 rpc_ = 0;
    RpcRoute route_ = RpcRoute::Dropped;
    // 로컬 호출의 문맥이다(RpcScope와 같은 사슬).
    RpcCall call_;
    const RpcCall* outer_ = nullptr;
};

// 검증 함수(Validate)의 형식이다: RPC와 같은 인자를 받아 bool을 돌려주는 const noexcept 멤버 함수.
template <class Rpc>
struct RpcValidatorOf;

template <class C, class... Args>
struct RpcValidatorOf<void (C::*)(Args...) noexcept> {
    using Type = bool (C::*)(Args...) const noexcept;
};

template <class Rpc>
using RpcValidatorType = typename RpcValidatorOf<Rpc>::Type;

} // namespace rocks::detail
