#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <NetBase/NetStageClock.h>

namespace rocks {
class ModuleLoader;
} // namespace rocks

// 부하 장면을 돌리고 서버의 tick마다 잰다(Docs/Design/GameNetworking 7.34절).
namespace rocks::net {

enum class NetLoadScene : uint8 {
    // 맵에 고르게 퍼진 Actor 가운데 일부가 걷고, 접속자도 걷는다.
    Steady,
    // Steady에 더해, 1초에 한 tick에 많이 만들고 5초에 한 tick에 모두 없앤다. 접속자는 절반으로
    // 시작하고 나머지가 2초부터 1초에 걸쳐 들어온다. 모두 들어온 뒤 3.5초에 레벨 하나를 올리고
    // 4.5초에 내린다.
    Burst,
    // Steady에 더해, 접속자마다 초당 RPC 20번(신뢰 절반)과 손실 2%, 왕복 80 ms다.
    Busy,
    // Steady에 더해, 접속자 모두가 매 tick 바뀌는 5,000개 속에 모여 있다.
    Crowd,
    // Steady와 수는 같지만 움직이는 것이 넷에 하나씩 다르다: 포탑이 도는 탈것, 거기 붙어 가만히
    // 있는 것, 거기 붙어 걷는 것, 원을 그리며 도는 것. 모두 속도가 있고, 뒤의 둘은 가는 쪽을 본다.
    Mixed,
    // Steady에 더해, 접속자마다 초당 RPC 20번(신뢰 절반)을 서버로 부른다.
    Upstream,
};

inline constexpr usize NetLoadSceneCount = 6;

// "steady", "burst", "busy", "crowd", "mixed", "upstream"이다.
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
    // 맵의 한 변(cm)이다. 0이면 neighbors로 정한다. 그러면 movers를 바꿀 때 맵이 함께 바뀌므로,
    // 다른 축을 견줄 때는 고정한다.
    double mapSide = 0.0;
    // Burst가 한 tick에 만드는 수와 Crowd가 모으는 수다.
    uint32 burstActors = 2'000;
    // Burst가 올렸다 내리는 레벨에 놓인 수다. 0이면 레벨을 바꾸지 않는다.
    uint32 burstLevelActors = 2'000;
    uint32 crowdActors = 5'000;
    // Crowd에서 걷는 것이다. 나머지는 값만 바뀐다.
    uint32 crowdMovers = 1'000;
    uint32 tickRate = 60;
    // 모두 들어온 뒤 재기 전에 돌리는 tick이다.
    uint32 warmTicks = 300;
    // 재는 tick이다. Burst는 5초보다 길어야 한다.
    uint32 ticks = 600;
    // 연결마다의 송신 상한(byte/s)이다.
    uint32 sendRate = 64'000;
    // 망의 조건이다: 왕복 시간(ms, 2000까지)과 방향마다의 손실(%, 90까지). Busy는 둘 다 0이면
    // 장면의 것을, 하나라도 정하면 정한 둘을 쓴다. OS 소켓을 쓰는 ServeNetLoad는 받지 않는다.
    uint32 roundTripMs = 0;
    uint32 lossPercent = 0;
    uint64 seed = 1;
    // 더 바꿀 설정(CVar)이다. 도는 동안 유효해야 한다.
    Span<const NetLoadSetting> settings{};
};

struct NetLoadTick {
    // 서버의 NetReceive와 NetSend다.
    NetStageTimes network{};
    // 장면이 객체를 옮기는 것부터 엔진의 frame이 끝날 때까지다. 실제 서버의 게임 코드와 tick이
    // 여기에 든다.
    uint64 frameNs = 0;
};

// 장면 하나를 재는 동안의 합과, 끝난 때의 값이다.
struct NetLoadTotals {
    // 봇이 받은 평문의 해시를 봇의 차례로 모은 것이다. 같은 desc면 같아야 한다.
    uint64 plaintextHash = 0;
    // 서버가 소켓에 쓴 것이다.
    uint64 sentBytes = 0;
    uint64 sentDatagrams = 0;
    // tick마다의 연결 수를 더한 것이다. 도중에 들어오는 장면의 평균을 낸다.
    uint64 connectionTicks = 0;
    // 서버가 보낼 것으로 받은 RPC(연결마다), 그 가운데 상대가 받았다고 한 신뢰 RPC, 보낸 비신뢰
    // RPC다. 확인과 송신은 뒤늦게 세어진다.
    uint64 rpcsEnqueued = 0;
    uint64 rpcsConfirmed = 0;
    uint64 rpcsUnreliableSent = 0;
    // 서버가 접속자에게서 받은 RPC와, 그 가운데 본문을 돌린 것이다.
    uint64 rpcsReceived = 0;
    uint64 rpcsExecuted = 0;
    // 서버가 양자화한 필드와, 그 가운데 작업이 담은 것이다.
    uint64 fieldsQuantized = 0;
    uint64 fieldsShared = 0;
    // 보낸 객체 레코드다. 그 갱신에 실은 NetDelta 필드 가운데 상대가 가진 멤버를 뺀 것과 통째로
    // 실은 것, 뺀 단위의 수다(7.70절).
    uint64 recordsSent = 0;
    uint64 deltaPartial = 0;
    uint64 deltaWhole = 0;
    uint64 deltaUnitsSkipped = 0;
    // 부동소수점 환경이 달라 고쳐 돈 횟수다.
    uint64 repairedRuns = 0;
    // 망의 조건이 버린 것이다. 접속할 때부터 센다.
    uint64 droppedDatagrams = 0;
    // 등록된 객체의 수다: 재기 시작할 때, 가장 많았을 때, 끝날 때.
    uint32 objectsAtStart = 0;
    uint32 mostObjects = 0;
    uint32 objectsAtEnd = 0;
    // Burst의 레벨을 내리기 직전에, 그 번호를 모두 받은 연결의 수다. 그 뒤에 내리는 것까지 마친
    // 연결의 수다. 둘 다 connections와 같아야 한다.
    uint32 levelsOpened = 0;
    uint32 levelsClosed = 0;
    // 여기부터 끝난 때의 값이다.
    uint32 connections = 0;
    // 서버 쪽 네트워크 할당기가 내준 모두다. 봇과 가상 망의 것은 들지 않는다. 아래 셋은 그
    // 일부다: 양자화한 상태, 객체마다의 표, 연결마다의 표.
    uint64 totalBytes = 0;
    uint64 storeBytes = 0;
    uint64 objectBytes = 0;
    uint64 connectionBytes = 0;
    // 한 번에 너무 많이 바뀌어 바로 판정하지 못하고 다음 전체 판정에 맡긴 묶음이다.
    // plaintextHash처럼 접속할 때부터 센다. 0이 아니면 보낸 내용이 바뀐 것을 적은 순서에 달려 있어,
    // 그 순서를 바꾼 코드와는 plaintextHash가 다를 수 있다.
    uint64 deferredJudgements = 0;
    // 연결 하나가 받는 객체의 평균이다.
    double meanScope = 0.0;
    // 여기까지다. 아래는 tick마다 본 것 가운데 가장 큰 것이다. 굶은 객체의 수(모든 연결의 합)와,
    // 보낼 차례가 밀린 객체가 가장 많은 연결의 그 수다.
    uint32 mostStarved = 0;
    uint32 mostPending = 0;
    // 한 tick의 일을 함께 한 스레드의 수다.
    uint32 mostWorkers = 0;
    // 맵의 한 변(cm)이다.
    double mapSide = 0.0;
};

struct NetLoadReport {
    explicit NetLoadReport(Allocator& allocator) noexcept : ticks(allocator) {
    }

    Array<NetLoadTick> ticks;
    NetLoadTotals totals;
};

// 서버 엔진과 봇을 한 프로세스에 띄워 장면 하나를 돌린다. 시각은 가상이고, 단계의 길이만 실제
// 시계로 잰다. 한 번에 하나만, 한 스레드에서 부른다. 오류: 값이 틀리면 InvalidArgument, 봇이
// 들어오지 못하거나 도중에 끊기면 DependencyFailed(까닭은 로그), 엔진과 소켓의 것, OutOfMemory.
//
// 사용 예:
//   NetLoadReport report(allocator);
//   auto ran = RunNetLoad(context.Modules(), {.scene = NetLoadScene::Busy}, report);
ROCKS_NETLOAD_API Result<void> RunNetLoad(ModuleLoader& modules, const NetLoadDesc& desc,
                                          NetLoadReport& report) noexcept;

} // namespace rocks::net
