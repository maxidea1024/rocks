#pragma once

#include <Core/Result.h>
#include <NetBase/NetStat.h>
#include <NetTransport/NetProtocol.h>

// 전송 계층의 통계다(Docs/Design/GameNetworking 10.3절).
namespace rocks::net {

// handshake(host 범위)다.
extern ROCKS_NETTRANSPORT_API constinit NetStat StatHandshakeHello;
extern ROCKS_NETTRANSPORT_API constinit NetStat StatHandshakeCookieSent;
// 부하가 아닌데 한 prefix의 Hello가 많아 쿠키를 요구한 수다.
extern ROCKS_NETTRANSPORT_API constinit NetStat StatHandshakeCookieForced;
extern ROCKS_NETTRANSPORT_API constinit NetStat StatHandshakeWelcome;
extern ROCKS_NETTRANSPORT_API constinit NetStat StatHandshakeCompleted;
extern ROCKS_NETTRANSPORT_API constinit NetStat StatHandshakeDroppedRate;
extern ROCKS_NETTRANSPORT_API constinit NetStat StatHandshakeDroppedFormat;
extern ROCKS_NETTRANSPORT_API constinit NetStat StatHandshakeDroppedHalfOpenFull;
extern ROCKS_NETTRANSPORT_API constinit NetStat StatHandshakeDroppedBadKey;
extern ROCKS_NETTRANSPORT_API constinit NetStat StatHandshakeDroppedAddress;
// 연결 수가 상한이라 ServerFull로 답한 수다.
extern ROCKS_NETTRANSPORT_API constinit NetStat StatHandshakeDroppedFull;
extern ROCKS_NETTRANSPORT_API constinit NetStat StatHandshakeTimeMs;

// lane 범위다.
extern ROCKS_NETTRANSPORT_API constinit NetStat StatSocketUnknownType;
extern ROCKS_NETTRANSPORT_API constinit NetStat StatSocketUnknownIndex;
// 줄에 빈 자리가 없어 수신 lane이 읽기를 멈춘 횟수다. 나머지는 OS 버퍼가 붙잡는다.
extern ROCKS_NETTRANSPORT_API constinit NetStat StatSocketRecvQueueFull;
// 게임 스레드가 멈춘 동안 수신 lane이 보낸 keep-alive의 수다.
extern ROCKS_NETTRANSPORT_API constinit NetStat StatSocketLanePings;
// 받는 스레드가 소켓을 읽어 줄에 넣고 멈춤 동안의 Ping을 보낸 시간이다(실제 시계). 기다린 시간은
// 빠진다. 게임 스레드가 읽는 방식에서는 0이다. 그 시간은 단계 receive.socket에 있다.
extern ROCKS_NETTRANSPORT_API constinit NetStat StatSocketLaneBusy;
// 송신 버퍼가 차서 기다리던 datagram이 대기열에도 들어가지 못해 버린 수다.
extern ROCKS_NETTRANSPORT_API constinit NetStat StatSocketSendDropped;
extern ROCKS_NETTRANSPORT_API constinit NetStat StatCryptoSealNs;
extern ROCKS_NETTRANSPORT_API constinit NetStat StatCryptoOpenNs;
extern ROCKS_NETTRANSPORT_API constinit NetStat StatCryptoOpenFailed;
extern ROCKS_NETTRANSPORT_API constinit NetStat StatCryptoReplayRejected;

// 연결 범위다.
extern ROCKS_NETTRANSPORT_API constinit NetStat StatPacketSent;
extern ROCKS_NETTRANSPORT_API constinit NetStat StatPacketRecv;
extern ROCKS_NETTRANSPORT_API constinit NetStat StatPacketSentBytes;
extern ROCKS_NETTRANSPORT_API constinit NetStat StatPacketRecvBytes;
extern ROCKS_NETTRANSPORT_API constinit NetStat StatPacketLost;
extern ROCKS_NETTRANSPORT_API constinit NetStat StatPacketLate;
extern ROCKS_NETTRANSPORT_API constinit NetStat StatPacketDuplicate;
extern ROCKS_NETTRANSPORT_API constinit NetStat StatPacketAckUnknown;
extern ROCKS_NETTRANSPORT_API constinit NetStat StatPacketRecordPoolFull;
extern ROCKS_NETTRANSPORT_API constinit NetStat StatPacketSize;
extern ROCKS_NETTRANSPORT_API constinit NetStat StatPacketPerTick;
extern ROCKS_NETTRANSPORT_API constinit NetStat StatConnRttMs;
extern ROCKS_NETTRANSPORT_API constinit NetStat StatConnRttVarMs;
extern ROCKS_NETTRANSPORT_API constinit NetStat StatConnRttMinMs;
extern ROCKS_NETTRANSPORT_API constinit NetStat StatConnLossPct;
extern ROCKS_NETTRANSPORT_API constinit NetStat StatConnLossLongPct;
extern ROCKS_NETTRANSPORT_API constinit NetStat StatConnAckDelayMs;
extern ROCKS_NETTRANSPORT_API constinit NetStat StatConnViolations;
extern ROCKS_NETTRANSPORT_API constinit NetStat StatConnOpenFailed;
extern ROCKS_NETTRANSPORT_API constinit NetStat StatConnRecvLimitDropped;
extern ROCKS_NETTRANSPORT_API constinit NetStat StatConnRecvQueueFull;
// 메모리가 없는 등으로 지금 받을 수 없어 ACK하지 않은 패킷의 수다. 상대는 손실로 본다.
extern ROCKS_NETTRANSPORT_API constinit NetStat StatConnRecvRetried;
extern ROCKS_NETTRANSPORT_API constinit NetStat StatConnUnstableSeconds;

// 신뢰 메시지, 송신 속도와 예산, 주소 이동이다. 연결 범위다.
extern ROCKS_NETTRANSPORT_API constinit NetStat StatReliableSent;
extern ROCKS_NETTRANSPORT_API constinit NetStat StatReliableResent;
extern ROCKS_NETTRANSPORT_API constinit NetStat StatReliableDelivered;
extern ROCKS_NETTRANSPORT_API constinit NetStat StatReliableQueuedBytes;
extern ROCKS_NETTRANSPORT_API constinit NetStat StatReliableWindowFull;
extern ROCKS_NETTRANSPORT_API constinit NetStat StatReliableReorderDepth;
extern ROCKS_NETTRANSPORT_API constinit NetStat StatRateCurrent;
extern ROCKS_NETTRANSPORT_API constinit NetStat StatRateAdjustDown;
extern ROCKS_NETTRANSPORT_API constinit NetStat StatRateAdjustUp;
extern ROCKS_NETTRANSPORT_API constinit NetStat StatBudgetUsedBytes;
extern ROCKS_NETTRANSPORT_API constinit NetStat StatBudgetDeferredBytes;
extern ROCKS_NETTRANSPORT_API constinit NetStat StatBudgetExhaustedTicks;
extern ROCKS_NETTRANSPORT_API constinit NetStat StatPathMigrated;
extern ROCKS_NETTRANSPORT_API constinit NetStat StatPathProbeFailed;

// 보낸 frame의 종류별 byte와 수다. Padding은 없다(넘기면 Fatal).
ROCKS_NETTRANSPORT_API const NetStat& NetFrameBytesStat(NetFrameKind kind) noexcept;
ROCKS_NETTRANSPORT_API const NetStat& NetFrameCountStat(NetFrameKind kind) noexcept;

// 소켓 통계와 위 통계를 모두 등록한다. 모듈이 시작할 때 부르며 여러 번 불러도 된다. 오류는
// NetStatRegistry::TryRegister와 같다.
ROCKS_NETTRANSPORT_API Result<void> TryRegisterNetTransportStats() noexcept;

} // namespace rocks::net
