#pragma once

#include <Core/Result.h>
#include <NetBase/NetStageClock.h>
#include <NetBase/NetStat.h>

// 게임과 세션을 잇는 곳의 통계다(Docs/Design/GameNetworking 10.3절).
namespace rocks::net {

// 전용 서버 tick이다. NetHost::SetTickStatsSource가 준 값에서 송신마다 채운다.
extern ROCKS_NETGAME_API constinit NetStat StatTickMeasuredHz;
extern ROCKS_NETGAME_API constinit NetStat StatTickDurationMs;
extern ROCKS_NETGAME_API constinit NetStat StatTickDropped;
extern ROCKS_NETGAME_API constinit NetStat StatTickOverrun;

// tick마다 네트워크 일에 쓴 시간이다(7.34절). NetReceive와 NetSend의 합이고, 송신이 끝날 때 한 번
// 적는다. NetHost가 여럿이면 저마다다.
extern ROCKS_NETGAME_API constinit NetStat StatTickNetworkMs;
// 그것을 NetStage마다 나눈 것이다. 첨자가 NetStage다. 합이 위와 같다.
extern ROCKS_NETGAME_API constinit NetStat StatTickStageMs[NetStageCount];
// 나눠 도는 단계에서 스레드마다 일한 시간을 더한 것이다. 그 단계의 길이로 나누면 몇 스레드의 몫을
// 했는지다.
extern ROCKS_NETGAME_API constinit NetStat StatTickCaptureWorkMs;
extern ROCKS_NETGAME_API constinit NetStat StatTickJudgeWorkMs;
extern ROCKS_NETGAME_API constinit NetStat StatTickPrepareWorkMs;
extern ROCKS_NETGAME_API constinit NetStat StatTickApplyWorkMs;
extern ROCKS_NETGAME_API constinit NetStat StatTickWriteWorkMs;
// 그 tick에 가장 많을 때 함께 일한 스레드의 수다. 게임 스레드도 센다.
extern ROCKS_NETGAME_API constinit NetStat StatTickWorkers;
// 스레드의 부동소수점 환경이 달라 고쳐 돈 횟수다. 0이 아니면 드라이버나 미들웨어가 바꿔 놓았다.
extern ROCKS_NETGAME_API constinit NetStat StatTickRepaired;
// 패킷을 만드는 데 가장 오래 걸린 연결 하나다.
extern ROCKS_NETGAME_API constinit NetStat StatTickWriteLongestMs;
// 그 tick에 네트워크 할당기에 청한 수다. 들고 나는 것이 없으면 0이어야 한다. 다른 스레드가 그사이
// 청한 것도 든다.
extern ROCKS_NETGAME_API constinit NetStat StatMemTickAllocs;
// 네트워크 할당기가 내준 모두다. 프로세스에 하나이므로 서버가 여럿이거나 클라이언트가 함께 있으면
// 그것도 든다.
extern ROCKS_NETGAME_API constinit NetStat StatMemTotalBytes;
// 이 서버의 것 가운데 객체의 상태와, 연결마다 객체 수에 비례해 잡는 표다(NetReplicationMemory).
extern ROCKS_NETGAME_API constinit NetStat StatMemStoreBytes;
extern ROCKS_NETGAME_API constinit NetStat StatMemConnectionBytes;

// 접속자가 시작하기까지다(6.68절). 시작할 때 한 번씩 더하고, 시한을 넘긴 것은 Timeouts만 더한다.
// 월드에 들어온 때부터 그가 올린 레벨을 모두 알릴 때까지다.
extern ROCKS_NETGAME_API constinit NetStat StatInitialSyncLevelsMs;
// 그때 갈 것이 모두 도착할 때까지다.
extern ROCKS_NETGAME_API constinit NetStat StatInitialSyncMs;
// 월드에 들어온 때부터 이 연결에 보낸 모든 것이다.
extern ROCKS_NETGAME_API constinit NetStat StatInitialSyncBytes;
extern ROCKS_NETGAME_API constinit NetStat StatInitialSyncObjects;
extern ROCKS_NETGAME_API constinit NetStat StatInitialSyncBlocked;
extern ROCKS_NETGAME_API constinit NetStat StatInitialSyncTimeouts;

// 이 접속자에게 보낼 것 가운데 net.priority.starve_ticks보다 오래 기다린 객체의 수다. 0이 아니면
// 회선이나 net.rate.max가 모자라거나 priority를 잘못 준 것이다.
extern ROCKS_NETGAME_API constinit NetStat StatPriorityStarved;
// 마지막으로 보낼 순서를 정한 뒤의 tick이다. 0이 아니면 회선이 막혀 위와 아래의 둘이 그만큼 묵었다.
extern ROCKS_NETGAME_API constinit NetStat StatPriorityUnsentPasses;
// 그때 차례가 온 것의 수와, 가장 오래 기다린 tick이다. 필수 객체와 파괴는 따로 보내므로 세지
// 않는다.
extern ROCKS_NETGAME_API constinit NetStat StatPriorityPending;
extern ROCKS_NETGAME_API constinit NetStat StatPriorityMaxWait;
// 앞의 패킷에 들어가지 않던 것부터 실은 패킷이다.
extern ROCKS_NETGAME_API constinit NetStat StatPriorityDeferred;
// 간격(net.lod.*와 Actor의 설정) 때문에 그 tick에 넘긴 객체다. 보낼 것이 있는 것만 센다.
extern ROCKS_NETGAME_API constinit NetStat StatLodSkipped;

// 입력이 서버에서 기다리는 tick 수다(9.18절). 서버는 최근에 잰 가장 작은 것이고, 클라이언트는 지금
// 보내는 입력의 어림이다. 음수면 늦게 닿는다.
extern ROCKS_NETGAME_API constinit NetStat StatClockMargin;
// 클라이언트의 것이다: 고정 스텝의 빠르기(1이 그대로), 건너뛴 횟수와 tick, 다시 놓은 횟수,
// 멈춰 기다린 횟수다.
extern ROCKS_NETGAME_API constinit NetStat StatClockScale;
extern ROCKS_NETGAME_API constinit NetStat StatClockJumps;
extern ROCKS_NETGAME_API constinit NetStat StatClockJumpedTicks;
extern ROCKS_NETGAME_API constinit NetStat StatClockRestarts;
extern ROCKS_NETGAME_API constinit NetStat StatClockHolds;
// 서버가 센 것이다(NetServerTickCounts): 입력 없이 돌린 tick, 그 가운데 더 새 입력은 와 있던 것,
// 늦게 온 입력, queue보다 앞선 입력.
extern ROCKS_NETGAME_API constinit NetStat StatInputMissed;
extern ROCKS_NETGAME_API constinit NetStat StatInputGaps;
extern ROCKS_NETGAME_API constinit NetStat StatInputLate;
extern ROCKS_NETGAME_API constinit NetStat StatInputTooEarly;
extern ROCKS_NETGAME_API constinit NetStat StatInputRepeated;
extern ROCKS_NETGAME_API constinit NetStat StatInputNeutral;
extern ROCKS_NETGAME_API constinit NetStat StatInputLateEdges;
extern ROCKS_NETGAME_API constinit NetStat StatInputLostEdges;
// 클라이언트의 예측이 서버와 맞았는지다(NetPredictionCounts).
extern ROCKS_NETGAME_API constinit NetStat StatPredictMatched;
extern ROCKS_NETGAME_API constinit NetStat StatPredictCorrections;
extern ROCKS_NETGAME_API constinit NetStat StatPredictResimTicks;
extern ROCKS_NETGAME_API constinit NetStat StatPredictSnaps;
extern ROCKS_NETGAME_API constinit NetStat StatPredictSkipped;
extern ROCKS_NETGAME_API constinit NetStat StatPredictIncomplete;

// 거리로 거르는 판정이 한 일이다(NetInterestCounts). tick마다 더한다.
extern ROCKS_NETGAME_API constinit NetStat StatInterestCellMoves;
extern ROCKS_NETGAME_API constinit NetStat StatInterestCandidates;
extern ROCKS_NETGAME_API constinit NetStat StatInterestInstant;
extern ROCKS_NETGAME_API constinit NetStat StatInterestInstantDeferred;
extern ROCKS_NETGAME_API constinit NetStat StatInterestFull;
extern ROCKS_NETGAME_API constinit NetStat StatInterestFullForced;
// 자리를 몰라 모두에게 보내는 묶음의 수다. 0이 아니면 루트가 없는 Actor가 거리로 거르고 있다.
extern ROCKS_NETGAME_API constinit NetStat StatInterestEverywhere;
// 이 접속자가 받는 객체와, 그 가운데 떠남 지연을 기다리는 것의 수다. 접속자의 수만큼의 tick마다
// 새로 센다.
extern ROCKS_NETGAME_API constinit NetStat StatInterestScopeSize;
extern ROCKS_NETGAME_API constinit NetStat StatInterestLeavePending;
// 범위에 들고 난 객체다. 접속, 만들기, 없애기, 레벨을 내린 것 때문인 것은 세지 않으므로 둘의 차가
// 받는 수의 변화와 같지는 않다.
extern ROCKS_NETGAME_API constinit NetStat StatInterestEntered;
extern ROCKS_NETGAME_API constinit NetStat StatInterestLeft;

// 끝점을 만들기 전에 부른다. NetHost가 부르고, 다시 불러도 된다. 오류: OutOfMemory.
ROCKS_NETGAME_API Result<void> TryRegisterNetGameStats() noexcept;

} // namespace rocks::net
