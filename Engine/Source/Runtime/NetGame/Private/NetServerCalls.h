#pragma once

#include "NetRpcDropLog.h"

#include <Core/Result.h>
#include <NetBase/NetStatBlock.h>
#include <NetBase/NetTick.h>
#include <Object/NetRpcSink.h>

namespace rocks {
class World;
} // namespace rocks

namespace rocks::net {

// 서버 World에서 부른 RPC의 갈래를 정한다(Docs/Design/GameNetworking 8.11절). Server RPC는 그
// 자리에서 돈다. NetServerHost가 World의 복제를 열 때 만들고 World가 끝나기 시작할 때 없앤다.
class NetServerCalls final : public NetRpcSink {
public:
    // 모두 이것보다 오래 산다. tick은 서버의 지금 tick이다.
    NetServerCalls(World& world, const NetTick& tick, NetStatBlock& stats) noexcept;
    ~NetServerCalls();

    // World의 Registry에 건다. 오류: ObjectRegistry::SetNetRpcSink의 것.
    Result<void> TryAttach() noexcept;

    RpcRoute Route(ObjectHandle object, uint32 rpc) noexcept override;
    void Submit(ObjectHandle object, uint32 rpc,
                Span<const void* const> arguments) noexcept override;
    void Fail(ObjectHandle object, uint32 rpc, ErrorCode error) noexcept override;
    uint64 ServerTick() const noexcept override;

private:
    World& world_;
    const NetTick& tick_;
    NetStatBlock& stats_;
    NetRpcDropLog log_;
};

} // namespace rocks::net
