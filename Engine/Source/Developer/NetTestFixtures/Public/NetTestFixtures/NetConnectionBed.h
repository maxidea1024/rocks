#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <NetSocket/NetMemoryNetwork.h>
#include <NetSocket/NetSimulation.h>
#include <NetTransport/NetEndpoint.h>

namespace rocks::net {

struct NetConnectionBedDesc {
    uint32 clientCount = 1;
    uint32 tickRate = 60;
    // 클라이언트 소켓마다 이 조건을 건다(NetTestBedDesc와 같다).
    uint64 seed = 1;
    NetSimulationConditions conditions = {};
    NetConnectionSettings connection = {};
    NetHandshakeLimits handshake = {};
    uint32 maxConnections = 128;
    // 서버는 이만큼의 tick마다 한 번만 돈다(tick rate가 다른 상대).
    uint32 serverInterval = 1;
    // 모든 끝점이 소켓을 읽는 길이다. Lane의 스레드는 늘 멈춰 있고 끝점의 Receive 바로 앞에서만
    // 읽으므로 결과가 스레드의 때에 달리지 않는다.
    NetReceiveMode receiveMode = NetReceiveMode::Inline;
    uint32 receiveQueueCapacity = 4096;
    // NetEndpointDesc의 것과 같다.
    uint32 stallPingMs = 250;
    uint32 stallLimitMs = 60'000;
    // 클라이언트는 서버가 말이 없어도 닫지 않는다(서버가 오래 멈추는 시험).
    bool areClientsPatient = false;
};

// 서버 끝점 하나와 클라이언트 끝점 여럿을 프로세스 안의 망에 올린
// 시험대다(Docs/Design/GameNetworking 11.4절). 암호화와 handshake까지 실제와 같은 길을 지나고
// 시각은 Step으로만 흐른다.
//
// 사용 예:
//   NetConnectionBed bed;
//   REQUIRE(bed.TryInitialize({.clientCount = 2}, serverSession, clientSession));
//   REQUIRE(bed.TryConnectAll());
//   REQUIRE(bed.RunUntil([&]() noexcept { return bed.Server().ConnectionCount() == 2; }, 120));
//
// 한 스레드에서 쓴다. 연결의 난수(키, 번호)는 OS 것이라 datagram의 byte는 실행마다 다르다. 어느
// 패킷이 사라지는지는 seed로 정해진다.
class ROCKS_NETTESTFIXTURES_API NetConnectionBed {
public:
    NetConnectionBed() noexcept;
    ~NetConnectionBed() noexcept;

    NetConnectionBed(const NetConnectionBed&) = delete;
    NetConnectionBed& operator=(const NetConnectionBed&) = delete;

    // 통계를 등록하고 망과 끝점을 만든다. 한 번만 부른다. 오류: NetEndpoint::TryInitialize의 것,
    // tickRate나 serverInterval이 0이면 InvalidArgument.
    Result<void> TryInitialize(const NetConnectionBedDesc& desc, NetConnectionClient& server,
                               NetConnectionClient& client) noexcept;

    // 클라이언트마다 서버로 연결을 시작한다. 실패는 NetEndpoint::TryConnect와 같다.
    Result<void> TryConnectAll() noexcept;

    NetMemoryNetwork& Network() noexcept {
        return network_;
    }

    NetEndpoint& Server() noexcept {
        return *endpoints_[0];
    }

    NetEndpoint& Client(uint32 index) noexcept {
        return *endpoints_[usize{index} + 1];
    }

    // 클라이언트의 첫 연결이다. 없으면 null이다.
    NetConnection* ClientConnection(uint32 index) noexcept;

    uint32 ClientCount() const noexcept {
        return static_cast<uint32>(endpoints_.Size() - 1);
    }

    NetTick Tick() const noexcept {
        return tick_;
    }

    uint64 NowNs() const noexcept {
        return network_.NowNs();
    }

    // tick 하나를 돈다: 모든 끝점(차례가 된 서버 포함)이 받고, 보내고, 시각이 한 tick 나아간다.
    void Step() noexcept;

    // 서버의 게임 스레드가 멈춘 동안의 tick이다. 클라이언트만 돌고, 서버에 온 것은 수신 lane이
    // tick마다 읽는다(없으면 소켓에 쌓인다). isLaneAlive가 거짓이면 lane도 함께 멈춘 것이다.
    void StallServer(uint32 ticks, bool isLaneAlive = true) noexcept;

    // 클라이언트들이 멈춘 동안의 tick이다. 서버만 돈다.
    void StallClients(uint32 ticks) noexcept;

    void Run(uint32 ticks) noexcept {
        for (uint32 index = 0; index < ticks; ++index) {
            Step();
        }
    }

    // done이 참이 될 때까지 돈다. maxTicks 안에 되지 않으면 거짓이다.
    template <class Done>
    bool RunUntil(Done&& done, uint32 maxTicks) noexcept {
        for (uint32 index = 0; index < maxTicks; ++index) {
            if (done()) {
                return true;
            }

            Step();
        }

        return done();
    }

private:
    // lane에게 지금 와 있는 것을 읽힌다.
    void ReadSocket(NetEndpoint& endpoint) noexcept;
    void EndTick() noexcept;

    NetMemoryNetwork network_; // 끝점보다 오래 산다
    Array<UniquePtr<NetEndpoint>> endpoints_;
    uint64 startNs_ = 0;
    uint32 tickRate_ = 0;
    uint32 serverInterval_ = 1;
    bool hasLanes_ = false;
    NetTick tick_{1};
};

} // namespace rocks::net
