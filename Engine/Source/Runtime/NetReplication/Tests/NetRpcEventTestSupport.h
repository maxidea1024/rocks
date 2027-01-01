#pragma once

#include "NetReplicationTestSupport.h"

#include <ReflectionTestFixtures/RpcFixture.generated.h>
#include <Core/Containers/HashMap.h>
#include <Core/Memory/UniquePtr.h>
#include <NetReplication/NetRpcOutbox.h>
#include <NetReplication/NetRpcStats.h>
#include <Object/NetRpcSink.h>
#include <Object/RpcSend.h>

// 서버의 RPC를 World와 세션 없이 클라이언트 여럿으로 잇는 시험 도구다(Docs/Design/GameNetworking
// 8.15절). 패킷이 도착하는지와 그 순서는 시험이 정한다. 구현은 NetRpcEventTestSupport.cpp에 있다.
namespace rocks::net::test {

struct RpcEventBedDesc {
    uint32 clients = 1;
    NetRpcSettings settings{};
    NetServerReplicationDesc server{};
    NetClientReplicationDesc client{};
};

struct RpcEventObjectDesc {
    // 소유하는 클라이언트의 차례다. -1이면 없다.
    int32 owner = -1;
    NetObjectFilter filter = NetObjectFilter::Always;
    bool keep = false; // keepWhenOutOfScope
    bool sync = true;  // 모든 클라이언트가 받게 한다
    NetCustomFilter custom{};
};

class RpcEventBed {
public:
    static constexpr uint64 MsNs = 1'000'000;
    static constexpr uint32 MaxClients = 3;

    explicit RpcEventBed(ReplicationTypes& types, const RpcEventBedDesc& desc = {}) noexcept;
    // 모든 쪽의 등식(NetRpcStats.h)이 맞는지 보고 끝난다.
    ~RpcEventBed();
    RpcEventBed(const RpcEventBed&) = delete;
    RpcEventBed& operator=(const RpcEventBed&) = delete;

    struct Object {
        RootRef<reflection_fixture::RpcEvents> root;
        NetObjectId id{};
    };

    Object Add(const RpcEventObjectDesc& desc = {}) noexcept;
    NetObjectId Register(ObjectHandle root, const RpcEventObjectDesc& desc) noexcept;

    reflection_fixture::RpcEvents& Server(const Object& object) noexcept {
        return server.Get(object.root);
    }

    ClientSide& Client(uint32 at = 0) noexcept {
        return *clients_[at];
    }

    uint32 Connection(uint32 at = 0) const noexcept {
        return connections_[at];
    }

    // 클라이언트의 객체다. 없으면 null이다.
    reflection_fixture::RpcEvents* On(const Object& object, uint32 at = 0) noexcept {
        return Client(at).Get<reflection_fixture::RpcEvents>(object.id);
    }

    // 이 클라이언트에서 돈 것이 first부터 차례로 count개인지다.
    bool Heard(const Object& object, int32 first, int32 count, uint32 at = 0) noexcept;
    // 이 클라이언트에서 돈 수다. 객체가 없으면 0이다.
    usize HeardCount(const Object& object, uint32 at = 0) noexcept;

    // 새 송신 단계다.
    void Pass() noexcept;

    // 멈추지 않고 이만큼 돈다. 걸음마다 Pass를 한다. now를 한 번에 옮기면 멈춘 것이다.
    void Elapse(uint64 ns) noexcept {
        for (uint64 step = 0; ns != 0; ns -= step) {
            step = ns < 200 * MsNs ? ns : 200 * MsNs;
            now += step;
            Pass();
        }
    }
    void Write(TestPacket& packet, uint32 at = 0, usize capacity = TestPacketBytes) noexcept;
    ErrorCode Read(const TestPacket& packet, uint32 at = 0) noexcept;
    void Resolve(const TestPacket& packet, bool delivered, uint32 at = 0) noexcept;
    // 새 단계의 것을 모두에게 보내고 도착시킨다. 패킷의 수를 돌려준다.
    uint32 Sync(usize capacity = TestPacketBytes) noexcept;
    // 그 클라이언트로 갈 것이 남지 않을 때까지 새 단계를 이어 보낸다.
    void Drain(uint32 at = 0, usize capacity = TestPacketBytes) noexcept;
    // 시작 처리 뒤의 자리다(NetStarted).
    void Started(uint32 at = 0) noexcept;

    uint64 Sent(const NetStat& stat) const noexcept {
        return server.stats.Total(stat);
    }

    uint64 Got(const NetStat& stat, uint32 at = 0) const noexcept {
        return clients_[at]->stats.Total(stat);
    }

    // 등록하지 않은 object가 root의 것으로 곧 등록될 것이다. 정하지 않은 객체는 등록되지 않는다.
    void Expect(ObjectHandle object, ObjectHandle root) noexcept;
    void Forget(ObjectHandle object) noexcept;

    uint64 SendDrops(NetRpcDrop why) const noexcept;
    // 부른 쪽에서 이 까닭으로 버린 수다.
    uint64 CallDrops(NetRpcDrop why) const noexcept;
    uint64 ReceiveDrops(NetRpcDrop why, uint32 at = 0) const noexcept;
    bool IsBalanced() const noexcept;

    NetRpcOutbox& Rpcs() noexcept {
        return server.replication.Rpcs();
    }

    ServerSide server;
    uint64 now = 1'000 * MsNs;
    // 마지막 호출의 결과다. 보내기로 했으면 drop이 None이다.
    NetRpcSubmit last{};
    // 쥔 것 가운데 마지막으로 끝난 것의 결과다.
    NetRpcSubmit lastHeld{};

private:
    // 서버의 보내는 함수가 부르는 쪽이다.
    class Sink final : public NetRpcSink, public NetRpcOutboxHost {
    public:
        explicit Sink(RpcEventBed& bed) noexcept : bed_(&bed) {
        }

        RpcRoute Route(ObjectHandle object, uint32 rpc) noexcept override;
        void Submit(ObjectHandle object, uint32 rpc,
                    Span<const void* const> arguments) noexcept override;
        void Fail(ObjectHandle object, uint32 rpc, ErrorCode error) noexcept override;

        ObjectHandle PendingRootOf(ObjectHandle object) noexcept override;
        void OnHeldCall(ObjectHandle object, const NetRpcSchema& rpc,
                        const NetRpcSubmit& result) noexcept override;

        uint64 ServerTick() const noexcept override {
            return bed_->server.tick;
        }

    private:
        RpcEventBed* bed_;
    };

    UniquePtr<ClientSide> clients_[MaxClients];
    uint32 connections_[MaxClients]{};
    uint32 count_;
    Sink sink_;
    HashMap<ObjectHandle, ObjectHandle> expected_;
};

} // namespace rocks::net::test
