#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <NetSession/NetSessionClient.h>
#include <NetSession/NetSessionServer.h>
#include <NetSocket/NetMemoryNetwork.h>
#include <NetSocket/NetSimulation.h>

namespace rocks::net {

struct NetSessionBedDesc {
    // 서버 키와 소켓은 시험대가 채운다. auth는 있어야 한다.
    NetSessionServerDesc server;
    // TryJoin으로 들어오는 클라이언트의 소켓마다 거는 조건이다.
    uint64 seed = 1;
    NetSimulationConditions conditions = {};
};

// 서버 세션 하나와 클라이언트 세션 여럿을 프로세스 안의 망에 올린
// 시험대다(Docs/Design/GameNetworking 11.4절). 시각은 Step으로만 흐른다.
//
// 사용 예:
//   NetAuthNone auth;
//   NetSessionBedDesc desc;
//   desc.server.auth = &auth;
//   NetSessionBed bed;
//   REQUIRE(bed.TryInitialize(Move(desc), serverHandler));
//   auto client = bed.TryJoin({}, clientHandler);
//   REQUIRE(client);
//   REQUIRE(bed.RunUntil([&]() noexcept {
//       return client.Value()->State() == NetSessionClientState::Loading; }, 120));
//
// 한 스레드에서 쓴다. handler와 auth는 시험대보다 오래 산다.
class ROCKS_NETTESTFIXTURES_API NetSessionBed {
public:
    NetSessionBed() noexcept;
    ~NetSessionBed() noexcept;

    NetSessionBed(const NetSessionBed&) = delete;
    NetSessionBed& operator=(const NetSessionBed&) = delete;

    // 망과 서버를 만든다. 한 번만 부른다. 오류는 NetSessionServer::TryInitialize와 같다.
    Result<void> TryInitialize(NetSessionBedDesc desc, NetSessionServerHandler& handler) noexcept;

    // 클라이언트를 더해 서버에 접속을 시작한다. desc의 주소, 공개키, 소켓은 시험대가 채운다. 반환
    // 포인터는 시험대와 수명이 같다. 오류는 NetSessionClient::TryConnect와 같다.
    Result<NetSessionClient*> TryJoin(NetSessionClientDesc desc,
                                      NetSessionClientHandler& handler) noexcept;

    // 멈춘 클라이언트는 받지도 보내지도 않는다. 로드로 막혔거나 사라진 상대를 만든다.
    void SetStalled(const NetSessionClient& client, bool stalled) noexcept;

    NetSessionServer& Server() noexcept {
        return server_;
    }

    NetMemoryNetwork& Network() noexcept {
        return network_;
    }

    NetTick Tick() const noexcept {
        return tick_;
    }

    // tick 하나를 돈다: 모두 받고, 모두 보내고, 시각이 한 tick(서버의 tick rate) 나아간다.
    void Step() noexcept;

    // 서버가 멈춘 동안의 tick이다. 클라이언트만 돈다. 서버에 온 것은 소켓에 쌓인다.
    void StallServer(uint32 ticks) noexcept;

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
    void EndTick() noexcept;

    struct Client {
        NetSessionClient session;
        bool stalled = false;
    };

    NetMemoryNetwork network_; // 끝점보다 오래 산다
    NetSessionServer server_;
    Array<UniquePtr<Client>> clients_;
    NetSimulationConditions conditions_;
    uint64 seed_ = 1;
    uint64 startNs_ = 0;
    uint32 tickRate_ = 0;
    NetTick tick_{1};
};

} // namespace rocks::net
