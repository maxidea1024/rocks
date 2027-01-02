#pragma once

#include "NetRpcDropLog.h"

#include <Core/Result.h>
#include <NetBase/NetTick.h>
#include <NetGame/NetHostTypes.h>
#include <NetReplication/NetClientRpcs.h>
#include <NetTransport/NetProtocol.h>
#include <Object/NetRpcSink.h>

namespace rocks {
class World;
} // namespace rocks

namespace rocks::net {

class NetSessionClient;
class NetWorldReceiver;

// 클라이언트 World에서 부른 RPC를 받아 서버로 보낸다(Docs/Design/GameNetworking 8.11·8.16절).
// NetClientHost가 World를 붙일 때 만들고, 세션이나 World가 없어지기 전에 없앤다.
//
// 사용 예:
//   auto calls = UniquePtr<NetClientCalls>::TryMake(NetAllocator(), world, receiver, session, tick,
//   desc); if (auto attached = calls.Value()->TryAttach(); !attached) { return attached; }
//   ...
//   calls->SetStarted();            // PlayerStart를 받으면
//   calls->BeginPass(settings, false); // 송신 단계마다, 세션의 송신 앞에
//   if (calls->Failure() != NetCloseReason::None) { /* 그 까닭으로 닫는다 */ }
class NetClientCalls final : public NetRpcSink {
public:
    // 모두 이것보다 오래 산다. tick은 이쪽의 지금 tick이다.
    NetClientCalls(World& world, NetWorldReceiver& receiver, NetSessionClient& session,
                   const NetTick& tick, const NetClientRpcsDesc& desc) noexcept;
    ~NetClientCalls();

    // World의 Registry에 건다. 오류: ObjectRegistry::SetNetRpcSink의 것.
    Result<void> TryAttach() noexcept;

    void SetStarted() noexcept {
        rpcs_.SetStarted();
    }

    // silent면 서버에서 한동안 아무것도 오지 않는다(NetClientRpcs::SetSilent).
    void BeginPass(const NetReplicationSettings& settings, bool silent) noexcept;
    // BeginPass 뒤에 한 번이다.
    void SendMessages(NetMessageSender& sender) noexcept;
    bool WriteFrames(NetPacketWriter& packet) noexcept;
    void OnPacketFate(const NetPacketFate& fate) noexcept;
    void OnMessageDelivered(uint32 sequence) noexcept;

    // 접속이 닫히기 시작했다. 쌓인 것을 버리고 더 받지 않는다.
    void Close() noexcept;

    // 신뢰 RPC를 지킬 수 없게 됐으면 접속을 닫을 까닭이다. 아니면 None이다.
    NetCloseReason Failure() const noexcept;

    // 이 프레임에 부르는 것의 시각이다(NetClientRpcs::SetTime).
    void SetTime(const RpcTime& time) noexcept {
        rpcs_.SetTime(time);
    }

    const NetClientRpcs& Rpcs() const noexcept {
        return rpcs_;
    }

    // 마지막으로 부른 RPC를 보내지 않은 까닭이다. 보냈거나 이쪽에서 돌았으면 None이다.
    NetRpcDrop LastDrop() const noexcept {
        return lastDrop_;
    }

    RpcRoute Route(ObjectHandle object, uint32 rpc) noexcept override;
    void Submit(ObjectHandle object, uint32 rpc,
                Span<const void* const> arguments) noexcept override;
    void Fail(ObjectHandle object, uint32 rpc, ErrorCode error) noexcept override;
    uint64 ServerTick() const noexcept override;

private:
    NetStatBlock& Stats() noexcept;
    NetRpcMeter& Meter() noexcept;
    // 보내기에 이르지 못한 부름이다. drop이 None이면 이쪽에서 돈다.
    void LogCall(const TypeLease& type, ObjectHandle object, uint32 rpc, NetRpcDrop drop) noexcept;
    void Drop(ObjectHandle object, uint32 rpc, const NetRpcSubmit& drop) noexcept;
    // 소유한 객체의 OwnerClient RPC는 이쪽에서 바로 돈다.
    NetRpcDrop CheckLocal(ObjectHandle object) const noexcept;

    World& world_;
    NetWorldReceiver& receiver_;
    NetSessionClient& session_;
    const NetTick& tick_;
    NetClientRpcs rpcs_;
    NetRpcDropLog log_;
    NetRpcDrop lastDrop_ = NetRpcDrop::None;
    // 메모리가 없어 신뢰 RPC를 넣지 못했다.
    bool lostReliable_ = false;
};

} // namespace rocks::net
