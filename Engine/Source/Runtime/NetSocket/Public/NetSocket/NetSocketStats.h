#pragma once

#include <Core/Result.h>
#include <NetBase/NetStat.h>

namespace rocks::net {

// 소켓 통계다(Docs/Design/GameNetworking 10.3절). 범위는 lane이다 — 수신 lane과 송신 lane이 각자의
// 블록을 소켓 호출에 넘긴다.
extern ROCKS_NETSOCKET_API constinit NetStat StatSocketRecvDatagrams;
extern ROCKS_NETSOCKET_API constinit NetStat StatSocketRecvBytes;
extern ROCKS_NETSOCKET_API constinit NetStat StatSocketSentDatagrams;
extern ROCKS_NETSOCKET_API constinit NetStat StatSocketSentBytes;
// 위의 byte에 datagram마다의 IP·UDP 머리(NetWireHeaderBytes)를 더한 것이다. 회선의 양을 이것으로
// 어림한다.
extern ROCKS_NETSOCKET_API constinit NetStat StatSocketRecvWireBytes;
extern ROCKS_NETSOCKET_API constinit NetStat StatSocketSentWireBytes;
// 송신 버퍼가 차서 멈춘 횟수다.
extern ROCKS_NETSOCKET_API constinit NetStat StatSocketSendBlocked;
// 그 datagram만 보내지 못한 수다(닿을 수 없는 주소, 너무 긴 datagram).
extern ROCKS_NETSOCKET_API constinit NetStat StatSocketSendFailed;
// 수신 버퍼가 차서 버린 수다. Linux·Android와 메모리 소켓에서만 센다.
extern ROCKS_NETSOCKET_API constinit NetStat StatSocketRecvOverflow;
// 받는 buffer보다 길어 버린 수다.
extern ROCKS_NETSOCKET_API constinit NetStat StatSocketRecvTruncated;
// 시스템 호출 한 묶음에서 받거나 보낸 수의 분포다.
extern ROCKS_NETSOCKET_API constinit NetStat StatSocketBatchSize;
// 조건 시뮬레이터가 버린 수다.
extern ROCKS_NETSOCKET_API constinit NetStat StatSocketSimDropped;

// 위 통계를 등록한다. 모듈이 시작할 때 부르며, 모듈 없이 쓰는 시험은 통계 블록을 만들기 전에 직접
// 부른다. 여러 번 불러도 된다. 오류는 NetStatRegistry::TryRegister와 같다.
ROCKS_NETSOCKET_API Result<void> TryRegisterNetSocketStats() noexcept;

} // namespace rocks::net
