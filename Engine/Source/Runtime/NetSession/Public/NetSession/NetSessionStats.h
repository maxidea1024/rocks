#pragma once

#include <Core/Result.h>
#include <NetBase/NetStat.h>
#include <NetTransport/NetProtocol.h>

// 세션의 통계다(Docs/Design/GameNetworking 10.3절). 모두 host 범위다.
namespace rocks::net {

extern ROCKS_NETSESSION_API constinit NetStat StatSessionJoinAccepted;
// 접속 요청을 기다리는 연결 수다.
extern ROCKS_NETSESSION_API constinit NetStat StatSessionJoinPending;
// 접속 요청이 오지 않았거나 기다리는 연결이 많아 닫은 수다.
extern ROCKS_NETSESSION_API constinit NetStat StatSessionJoinPendingTimeout;
extern ROCKS_NETSESSION_API constinit NetStat StatSessionJoinAuthMs;
// 연결이 열린 때부터 받아들일 때까지다.
extern ROCKS_NETSESSION_API constinit NetStat StatSessionJoinTimeMs;
// 참가했거나 승인을 기다리는 수다. 정원과 비교하는 값이다.
extern ROCKS_NETSESSION_API constinit NetStat StatSessionPlayers;

// 서버 상태 질의를 받은 수, 답한 수, 한도를 넘어 버린 수다(5.9절).
extern ROCKS_NETSESSION_API constinit NetStat StatQueryRecv;
extern ROCKS_NETSESSION_API constinit NetStat StatQueryAnswered;
extern ROCKS_NETSESSION_API constinit NetStat StatQueryLimited;

// 서버에서 상대가 닫은 연결 수다. 상대가 고른 사유는 믿지 않는다.
extern ROCKS_NETSESSION_API constinit NetStat StatSessionClosedByPeer;

// 사유별로 거절한 수와 닫힌 연결 수다. None이나 모르는 값은 Fatal이다.
ROCKS_NETSESSION_API const NetStat& NetSessionRejectedStat(NetCloseReason reason) noexcept;
ROCKS_NETSESSION_API const NetStat& NetSessionClosedStat(NetCloseReason reason) noexcept;

// 위 통계를 등록한다. 모듈이 시작할 때 부르며 여러 번 불러도 된다. 끝점의 통계 블록을 만들기 전에
// 부른다. 오류는 NetStatRegistry::TryRegister와 같다.
ROCKS_NETSESSION_API Result<void> TryRegisterNetSessionStats() noexcept;

} // namespace rocks::net
