#pragma once

#include <Core/Result.h>
#include <NetBase/NetStat.h>

// 게임과 세션을 잇는 곳의 통계다(Docs/Design/GameNetworking 10.3절).
namespace rocks::net {

// 전용 서버 tick이다. NetHost::SetTickStatsSource가 준 값에서 송신마다 채운다.
extern ROCKS_NETGAME_API constinit NetStat StatTickMeasuredHz;
extern ROCKS_NETGAME_API constinit NetStat StatTickDurationMs;
extern ROCKS_NETGAME_API constinit NetStat StatTickDropped;
extern ROCKS_NETGAME_API constinit NetStat StatTickOverrun;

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

// 끝점을 만들기 전에 부른다. NetHost가 부르고, 다시 불러도 된다. 오류: OutOfMemory.
ROCKS_NETGAME_API Result<void> TryRegisterNetGameStats() noexcept;

} // namespace rocks::net
