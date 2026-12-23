#pragma once

#include <Core/Result.h>
#include <NetBase/NetStat.h>

// 전용 서버 tick의 통계다(Docs/Design/GameNetworking 10.3절). NetHost::SetTickStatsSource가 준
// 값에서 송신마다 채운다.
namespace rocks::net {

extern ROCKS_NETGAME_API constinit NetStat StatTickMeasuredHz;
extern ROCKS_NETGAME_API constinit NetStat StatTickDurationMs;
extern ROCKS_NETGAME_API constinit NetStat StatTickDropped;
extern ROCKS_NETGAME_API constinit NetStat StatTickOverrun;

// 끝점을 만들기 전에 부른다. NetHost가 부르고, 다시 불러도 된다. 오류: OutOfMemory.
ROCKS_NETGAME_API Result<void> TryRegisterNetGameStats() noexcept;

} // namespace rocks::net
