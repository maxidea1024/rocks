#pragma once

#include <Core/Containers/Span.h>
#include <Core/Error.h>
#include <Object/ObjectHandle.h>

// 보내는 함수(ROCKS_RPC_SENDER)의 호출이 어디로 갈지 정하고, 상대에게 보낼 것을 받는
// 쪽이다(Docs/Design/GameNetworking 8.11절). Registry는 네트워크 모듈을 모르고, 복제 등록부가
// 이것을 구현해 건다.
namespace rocks {

class ObjectRegistry;

// 호출 하나가 가는 곳이다.
enum class RpcRoute : uint8 {
    Local,  // 본문을 지금 여기서 돌린다
    Remote, // 인자를 Submit으로 받아 상대에게 보낸다
    Dropped // 보낼 수 없다
};

// Registry를 가진 World의 역할이다. 받는 쪽이 없을 때의 갈래를 정한다.
enum class RpcWorldKind : uint8 {
    Standalone, // 네트워크가 없는 World. 모두 로컬이다
    Server,     // Server RPC만 로컬이고 나머지는 버린다
    Client      // 모두 버린다
};

// 모든 함수는 Registry의 소유 스레드에서, 잠금 밖에서 불린다. rpc는 RPC
// 번호(TypeLease::NetRpcAt)다.
//
// 사용 예:
//   class Sender final : public NetRpcSink {
//       RpcRoute Route(ObjectHandle object, uint32 rpc) noexcept override { ... }
//       void Submit(ObjectHandle object, uint32 rpc,
//                   Span<const void* const> arguments) noexcept override { ... }
//       void Fail(ObjectHandle object, uint32 rpc, ErrorCode error) noexcept override { ... }
//       uint64 ServerTick() const noexcept override { return tick_.Value(); }
//   };
//
//   registry.SetNetRpcSink(access, &sender);
//   ...
//   registry.SetNetRpcSink(access, nullptr); // sink를 없애기 전에
class ROCKS_OBJECTRUNTIME_API NetRpcSink {
public:
    NetRpcSink(const NetRpcSink&) = delete;
    NetRpcSink& operator=(const NetRpcSink&) = delete;

    // 버리면 까닭을 세고 알리는 것도 여기서 한다. Remote를 돌려주면 Submit이나 Fail 가운데 하나가
    // 꼭 뒤따른다. 이 안에서 Registry에서 떨어지면 뒤따르지 않고, 호출은 Registry가 버린다.
    virtual RpcRoute Route(ObjectHandle object, uint32 rpc) noexcept = 0;

    // arguments는 매개변수마다 값의 주소다. 형식은 호출 frame의 칸과 같고(StringView 매개변수는
    // String) 이 호출 동안만 유효하다.
    virtual void Submit(ObjectHandle object, uint32 rpc,
                        Span<const void* const> arguments) noexcept = 0;

    // 보낼 인자를 만들지 못했다(OutOfMemory).
    virtual void Fail(ObjectHandle object, uint32 rpc, ErrorCode error) noexcept = 0;

    // 이 끝의 지금 tick이다(NetTick의 값, 0이면 없음). 로컬로 도는 호출의 문맥에 적는다.
    virtual uint64 ServerTick() const noexcept = 0;

protected:
    NetRpcSink() noexcept = default;
    // Registry에 건 채 소멸하면 Fatal이다.
    ~NetRpcSink();

    bool IsAttached() const noexcept {
        return registry_ != nullptr;
    }

private:
    friend class ObjectRegistry;

    ObjectRegistry* registry_ = nullptr;
};

} // namespace rocks
