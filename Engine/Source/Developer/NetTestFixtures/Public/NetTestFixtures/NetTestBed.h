#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <NetBase/NetStatBlock.h>
#include <NetBase/NetTick.h>
#include <NetSocket/NetMemoryNetwork.h>
#include <NetSocket/NetSimulation.h>
#include <NetSocket/NetSocket.h>

namespace rocks::net {

struct NetTestBedDesc {
    uint32 clientCount = 1;
    uint32 tickRate = 60;
    // 클라이언트 소켓마다 이 조건을 건다(시뮬레이터가 빠진 빌드에서는 걸지 않는다). 난수는 seed로
    // 정해지고 클라이언트마다 다르다.
    uint64 seed = 1;
    NetSimulationConditions conditions = {};
};

// 망의 한 끝이다: 소켓과 그 통계.
struct NetTestEndpoint {
    explicit NetTestEndpoint(NetSocket opened) noexcept : socket(Move(opened)) {
    }

    NetSocket socket;
    NetStatBlock stats;
};

// 서버 하나와 클라이언트 여럿을 프로세스 안의 망에 올린
// 시험대다(Docs/Design/GameNetworking 11.4절). 시각은 Step으로만 흐른다. 그래서 실제로 기다리지
// 않고, 같은 desc면 언제나 같은 결과다.
//
// 사용 예:
//   NetTestBed bed;
//   REQUIRE(bed.TryInitialize({.clientCount = 2,
//                              .conditions =
//                              NetSimulationPresetConditions(NetSimulationPreset::Poor)}));
//   for (uint32 tick = 0; tick < 600; ++tick) {
//       SendInputs(bed.Client(0));
//       ServeTick(bed.Server());
//       bed.Step();
//   }
//
// 한 스레드에서 쓴다.
class ROCKS_NETTESTFIXTURES_API NetTestBed {
public:
    NetTestBed() noexcept;
    ~NetTestBed() noexcept;

    NetTestBed(const NetTestBed&) = delete;
    NetTestBed& operator=(const NetTestBed&) = delete;

    // 소켓 통계를 등록하고 망과 소켓을 연다. 한 번만 부른다. 오류: OutOfMemory, tickRate가 0이면
    // InvalidArgument.
    Result<void> TryInitialize(const NetTestBedDesc& desc) noexcept;

    NetMemoryNetwork& Network() noexcept {
        return network_;
    }

    NetTestEndpoint& Server() noexcept {
        return *endpoints_[0];
    }

    uint32 ClientCount() const noexcept {
        return static_cast<uint32>(endpoints_.Size() - 1);
    }

    NetTestEndpoint& Client(uint32 index) noexcept {
        return *endpoints_[usize{index} + 1];
    }

    // 지금 tick이다. 1에서 시작한다.
    NetTick Tick() const noexcept {
        return tick_;
    }

    // tick 하나를 넘긴다. tick 길이를 더해 가지 않고 시작 시각에서 다시 계산하므로 나머지가 쌓이지
    // 않는다.
    void Step() noexcept;

private:
    Result<void> TryAddEndpoint(NetTestEndpoint*& added) noexcept;

    NetMemoryNetwork network_;                    // 소켓보다 오래 산다
    Array<UniquePtr<NetTestEndpoint>> endpoints_; // 0번이 서버
    uint64 startNs_ = 0;
    uint32 tickRate_ = 0;
    NetTick tick_{1};
};

} // namespace rocks::net
