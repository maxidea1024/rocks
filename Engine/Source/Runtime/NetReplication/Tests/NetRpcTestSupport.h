#pragma once

#include "NetReplicationTestSupport.h"

#include <ReflectionTestFixtures/RpcFixture.generated.h>
#include <NetReplication/NetClientRpcs.h>
#include <NetReplication/NetRpcStats.h>
#include <NetReplication/NetServerRpcs.h>
#include <Object/NetRpcSink.h>
#include <Object/RpcSend.h>

// 클라이언트 하나의 RPC를 World와 세션 없이 서버로 잇는 시험 도구다(Docs/Design/GameNetworking
// 8.16절). 패킷이 도착하는지와 그 순서는 시험이 정한다. 구현은 NetRpcTestSupport.cpp에 있다.
namespace rocks::net::test {

struct RpcBedDesc {
    NetRpcSettings settings{};
    NetServerReplicationDesc server{};
    NetPlacedDirectory* serverPlaces = nullptr;
    NetPlacedDirectory* clientPlaces = nullptr;
    // 거짓이면 시험이 Start를 부른다.
    bool started = true;
};

// 서버가 복제하는 객체 하나다.
template <class T>
struct RpcObject {
    RootRef<T> root;
    NetObjectId id{};
};

struct RpcObjectDesc {
    bool owned = true;
    NetObjectFilter filter = NetObjectFilter::Always;
    bool keep = false; // keepWhenOutOfScope
};

struct RpcPacket : TestPacket {
    // 서버가 받지 못해 다시 보내야 한다.
    bool refused = false;
};

class RpcBed final : public NetServerRpcHost {
public:
    static constexpr uint64 MsNs = 1'000'000;

    explicit RpcBed(ReplicationTypes& types, const RpcBedDesc& desc = {}) noexcept;
    // 두 쪽의 등식(NetRpcStats.h)이 맞는지 보고 끝난다.
    ~RpcBed();
    RpcBed(const RpcBed&) = delete;
    RpcBed& operator=(const RpcBed&) = delete;

    void Start() noexcept;

    // 서버에 객체를 만들고 클라이언트가 받게 한다.
    template <class T>
    RpcObject<T> Add(const RpcObjectDesc& desc = {}) noexcept {
        RpcObject<T> made{.root = server.Make<T>()};
        made.id = Register(made.root.Handle(), desc);
        Sync();
        return made;
    }

    NetObjectId Register(ObjectHandle root, const RpcObjectDesc& desc) noexcept;
    void Own(NetObjectId id, bool owned) noexcept;
    // 서버의 상태를 모두 보내고 도착시킨다.
    void Sync() noexcept;

    // 클라이언트의 객체다. 없으면 실패하고 null이다.
    template <class T>
    T* On(NetObjectId id, usize part = 0) noexcept {
        T* object = client.Get<T>(id, part);
        CHECK(object != nullptr);
        return object;
    }

    // 패킷 하나를 만든다. 보낼 것이 없으면 bytes가 0이다.
    void Write(RpcPacket& packet, usize capacity = TestPacketBytes,
               usize ledgerItems = TestLedgerItems) noexcept;
    // 서버가 읽는다. 받지 않으면 refused다.
    NetFrameOutcome Read(RpcPacket& packet) noexcept;
    NetFrameOutcome ReadBytes(Span<const uint8> content) noexcept;
    void Resolve(const RpcPacket& packet, bool delivered) noexcept;

    // 새 송신 단계의 것을 모두 보내고 도착시킨다. 본문은 돌리지 않는다. 패킷의 수를 돌려준다.
    uint32 Carry(usize capacity = TestPacketBytes) noexcept;
    void Run() noexcept;

    // 서버가 멈추지 않고 이만큼 돈다. 걸음마다 Run을 한다. now를 한 번에 옮기면 멈춘 것이다.
    void Elapse(uint64 ns) noexcept {
        for (uint64 step = 0; ns != 0; ns -= step) {
            step = ns < 200 * MsNs ? ns : 200 * MsNs;
            now += step;
            Run();
        }
    }

    // 보내고 돌린다.
    void Exchange(usize capacity = TestPacketBytes) noexcept;

    uint64 Sent(const NetStat& stat) const noexcept {
        return client.stats.Total(stat);
    }

    uint64 Got(const NetStat& stat) const noexcept {
        return server.stats.Total(stat);
    }

    uint64 SendDrops(NetRpcDrop why) const noexcept;
    uint64 ReceiveDrops(NetRpcDrop why) const noexcept;
    // 두 쪽의 등식이 맞는지다.
    bool IsBalanced() const noexcept;

    // NetServerRpcHost
    bool FindSender(uint32 connection_, NetRpcSender& sender) noexcept override;
    bool CanRun(ObjectHandle object) noexcept override;
    void OnViolation(uint32 connection_, StringView rpc, StringView what) noexcept override;
    void OnFlood(uint32 connection_, StringView rpc) noexcept override;
    void OnValidationFailed(uint32 connection_, StringView rpc) noexcept override;

    // 클라이언트의 보내는 함수가 부르는 쪽이다.
    class Sink final : public NetRpcSink {
    public:
        explicit Sink(RpcBed& bed) noexcept : bed_(&bed) {
        }

        RpcRoute Route(ObjectHandle object, uint32 rpc) noexcept override;
        void Submit(ObjectHandle object, uint32 rpc,
                    Span<const void* const> arguments) noexcept override;
        void Fail(ObjectHandle object, uint32 rpc, ErrorCode error) noexcept override;

        uint64 ServerTick() const noexcept override {
            return 0;
        }

    private:
        RpcBed* bed_;
    };

    static constexpr uint32 PublicConnection = 1000;

    ServerSide server;
    ClientSide client;
    uint32 connection = 0;
    NetClientRpcs sender;
    NetServerRpcs receiver;
    Sink sink;
    uint64 now = 1'000 * MsNs;
    uint64 tick = 100;
    // 마지막 호출의 결과다. 보내기로 했으면 drop이 None이다.
    NetRpcSubmit last{};
    uint32 calls = 0;
    // 서버가 들은 것이다.
    uint32 violations = 0;
    uint32 floods = 0;
    uint32 refusals = 0; // OnValidationFailed
    // 위반이 이보다 많으면 접속자를 내보낸다.
    uint32 allowedViolations = 1'000;
    StringView lastRpc{};
    StringView lastWhat{};
    // 참이면 접속자가 떠났다. OnFlood와 OnValidationFailed도 이렇게 만든다.
    bool gone = false;
    // 본문을 돌릴 수 없는 객체다.
    ObjectHandle dying{};
    RootRef<reflection_fixture::ReplicatedModel> player;

private:
    static constexpr uint64 FirstPacket = 100;
    uint64 packets_ = FirstPacket;
};

} // namespace rocks::net::test
