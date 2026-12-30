#pragma once

#include "NetRpcDropLog.h"

#include <Core/Result.h>
#include <NetBase/NetStatBlock.h>
#include <NetBase/NetTick.h>
#include <NetReplication/NetRpcOutbox.h>
#include <Object/NetRpcSink.h>

namespace rocks {
class World;
} // namespace rocks

namespace rocks::net {

class NetEndpoint;
class NetWorldReplication;

// 서버 World에서 부른 RPC의 갈래를 정한다(Docs/Design/GameNetworking 8.11절). Server RPC는 그
// 자리에서 돌고, 나머지는 복제의 NetRpcOutbox로 보낸다. NetServerHost가 World의 복제를 열 때 만들고
// World가 끝나기 시작할 때 없앤다.
class NetServerCalls final : public NetRpcSink, public NetRpcOutboxHost {
public:
    // 모두 이것보다 오래 산다. tick은 서버의 지금 tick이고, 시각과 통계는 endpoint의 것이다.
    NetServerCalls(World& world, NetWorldReplication& replication, NetEndpoint& endpoint,
                   const NetTick& tick) noexcept;
    ~NetServerCalls();

    // World의 Registry에 건다. 오류: ObjectRegistry::SetNetRpcSink의 것.
    Result<void> TryAttach() noexcept;

    RpcRoute Route(ObjectHandle object, uint32 rpc) noexcept override;
    void Submit(ObjectHandle object, uint32 rpc,
                Span<const void* const> arguments) noexcept override;
    void Fail(ObjectHandle object, uint32 rpc, ErrorCode error) noexcept override;
    uint64 ServerTick() const noexcept override;

    ObjectHandle PendingRootOf(ObjectHandle object) noexcept override;
    bool WillHaveNumber(ObjectHandle object) noexcept override;
    void OnHeldCall(ObjectHandle object, const NetRpcSchema& rpc,
                    const NetRpcSubmit& result) noexcept override;

private:
    NetStatBlock& Stats() noexcept;
    NetRpcMeter& Meter() noexcept;
    // 보내기에 이르지 못한 부름이다. drop이 None이면 이쪽에서 돈다.
    void LogCall(const TypeLease& type, ObjectHandle object, uint32 rpc, NetRpcDrop drop) noexcept;
    void Drop(ObjectHandle object, uint32 rpc, const NetRpcSubmit& drop) noexcept;
    // 레벨을 내리느라 등록을 끝낸 것이면 그 까닭으로 바꾼다.
    NetRpcDrop WithLevelOr(NetRpcDrop drop, ObjectHandle object) const noexcept;
    // 센다. 알릴 까닭이면 참이다.
    bool CountDrop(NetRpcDrop drop) noexcept;

    World& world_;
    NetWorldReplication& replication_;
    NetRpcOutbox& rpcs_;
    NetEndpoint& endpoint_;
    const NetTick& tick_;
    NetRpcDropLog log_;
};

} // namespace rocks::net
