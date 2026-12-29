#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <NetBase/NetMemory.h>
#include <NetBase/NetStageClock.h>

namespace rocks {
class ModuleLoader;
} // namespace rocks

// 부하 장면을 돌리고 서버의 tick마다 잰다(Docs/Design/GameNetworking 7.34절).
namespace rocks::net {

enum class NetLoadScene : uint8 {
    // 맵에 고르게 퍼진 Actor 가운데 일부가 걷고, 접속자도 걷는다.
    Steady,
    // Steady에 더해, 한 tick에 많이 만들고 뒤에 한 tick에 모두 없앤다. 그사이 접속자의 절반이 1초에
    // 걸쳐 들어온다.
    Burst,
    // Steady에 더해, 접속자마다 초당 RPC 20번(신뢰 절반)과 손실 2%, 왕복 80 ms다.
    Busy,
    // Steady에 더해, 접속자 모두가 매 tick 바뀌는 5,000개 속에 모여 있다.
    Crowd,
};

inline constexpr usize NetLoadSceneCount = 4;

// "steady", "burst", "busy", "crowd"다.
ROCKS_NETLOAD_API StringView NetLoadSceneName(NetLoadScene scene) noexcept;

struct NetLoadSetting {
    StringView name;
    StringView value;
};

struct NetLoadDesc {
    NetLoadScene scene = NetLoadScene::Steady;
    uint32 connections = 100;
    // 장면이 더하는 것은 세지 않는다.
    uint32 actors = 100'000;
    // actors 가운데 매 tick 움직이는 것이다. 그 16분의 1은 값도 하나 바뀐다.
    uint32 movers = 10'000;
    // 접속자 하나의 둘레에 드는 움직이는 것의 수다. 맵의 크기를 정한다.
    uint32 neighbors = 150;
    // Burst가 한 tick에 만드는 수와 Crowd가 모으는 수다.
    uint32 burstActors = 2'000;
    uint32 crowdActors = 5'000;
    // Crowd에서 걷는 것이다. 나머지는 값만 바뀐다.
    uint32 crowdMovers = 1'000;
    uint32 tickRate = 60;
    // 모두 들어온 뒤 재기 전에 돌리는 tick이다.
    uint32 warmTicks = 300;
    // 재는 tick이다. Burst는 300보다 커야 한다.
    uint32 ticks = 600;
    // 연결마다의 송신 상한(byte/s)이다.
    uint32 sendRate = 64'000;
    uint64 seed = 1;
    // 더 바꿀 설정(CVar)이다. 도는 동안 유효해야 한다.
    Span<const NetLoadSetting> settings{};
};

struct NetLoadTick {
    // 서버의 NetReceive와 NetSend다.
    NetStageTimes network{};
    // 엔진의 frame 전체다.
    uint64 frameNs = 0;
};

struct NetLoadReport {
    Array<NetLoadTick> ticks{NetAllocator()};
    // 봇이 받은 평문의 해시를 봇의 차례로 모은 것이다. 같은 desc면 같아야 한다.
    uint64 plaintextHash = 0;
    // 재는 동안 서버가 소켓에 쓴 것이다.
    uint64 sentBytes = 0;
    uint64 sentDatagrams = 0;
    // 마지막 tick의 것이다.
    uint32 connections = 0;
    // 서버 쪽 네트워크 할당기가 내준 모두다. 봇의 것은 들지 않는다. 아래 둘은 그 가운데 일부다.
    uint64 totalBytes = 0;
    uint64 storeBytes = 0;
    uint64 connectionBytes = 0;
    double meanScope = 0.0;
    // 재는 동안 가장 컸던, 굶은 객체의 수(모든 연결의 합)다.
    uint32 mostStarved = 0;
    // 재는 동안 보낼 차례가 가장 많이 밀린 연결의 객체 수다.
    uint32 mostPending = 0;
};

// 서버 엔진과 봇을 한 프로세스에 띄워 장면 하나를 돌린다. 시각은 가상이고, 단계의 길이만 실제
// 시계로 잰다. 한 번에 하나만, 한 스레드에서 부른다. 오류: 값이 틀리면 InvalidArgument, 봇이
// 들어오지 못하거나 도중에 끊기면 DependencyFailed(까닭은 로그), 엔진과 소켓의 것, OutOfMemory.
//
// 사용 예:
//   NetLoadReport report;
//   auto ran = RunNetLoad(context.Modules(), {.scene = NetLoadScene::Busy}, report);
ROCKS_NETLOAD_API Result<void> RunNetLoad(ModuleLoader& modules, const NetLoadDesc& desc,
                                          NetLoadReport& report) noexcept;

// 여러 tick에서 잰 값의 분포다. 단위는 넣은 값의 것이다.
struct NetLoadSpread {
    double mean = 0.0;
    double median = 0.0;
    double p99 = 0.0;
    double most = 0.0;
};

// values를 정렬한다. 비었으면 모두 0이다. p99는 값의 99%가 그 이하인 가장 작은 값이다.
ROCKS_NETLOAD_API NetLoadSpread SpreadOf(Span<double> values) noexcept;

} // namespace rocks::net
