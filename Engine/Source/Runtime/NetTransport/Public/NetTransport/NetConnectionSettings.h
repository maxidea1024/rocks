#pragma once

#include <Base/Types.h>
#include <NetTransport/NetRateController.h>
#include <NetTransport/NetReliableChannel.h>
#include <NetTransport/NetSendLedger.h>

namespace rocks::net {

// 연결의 시간·크기 한도다(Docs/Design/GameNetworking 3.4·3.9·3.12절). 끝점을 만들 때 한 번 준다.
// 기본값은 게임 연결의 것이고, 주고받는 양이 적은 끝점은 작은 값을 쓴다(13.4절).
struct NetConnectionSettings {
    // 이 시간 동안 보낸 것이 없으면 Ping을 보낸다(net.conn.keep_alive).
    uint32 keepAliveMs = 250;
    // 이 시간 동안 받은 것이 없으면 닫는다. 0이면 닫지 않는다(net.conn.timeout). 이쪽이 지켜본
    // 시간으로 잰다(NetConnection::SilenceNs). 갱신이 1초보다 드물면 한 번을 1초로 세어 그만큼
    // 늦다.
    uint32 timeoutMs = 10'000;
    // 클라이언트가 응답을 기다리는 시간이다(net.conn.handshake_timeout).
    uint32 handshakeTimeoutMs = 5'000;
    // 이 시간 동안 받은 것이 없으면 불안정하다고 알린다(net.conn.unstable_after). timeoutMs처럼
    // 잰다.
    uint32 unstableAfterMs = 1'000;
    // 보낼 것이 없을 때 ACK를 미루는 시간이다. 양쪽이 같다고 보고 손실을 판정한다.
    uint32 ackDelayMs = 25;
    // 서버가 연결 하나에서 초당 받아들이는 패킷과 byte다. 넘치면 버리고 floodSeconds 동안 이어지면
    // 닫는다. 클라이언트가 연 연결에는 적용하지 않는다.
    uint32 maxReceivePackets = 240;
    uint32 maxReceiveBytes = 64'000;
    uint32 floodSeconds = 3;
    // 처리하기 전에 쌓아 둘 수 있는 패킷 수다(net.conn.recv_queue).
    uint32 receiveQueueCapacity = 256;
    // violationWindowMs 안에 이 수를 넘는 위반이 있으면 닫는다(net.conn.max_violations).
    uint32 maxViolations = 8;
    uint32 violationWindowMs = 10'000;
    // 송신 한 번에 만드는 패킷 수의 상한이다(net.send.max_packets).
    uint32 maxPacketsPerSend = 4;
    // 연결 이벤트 이력의 칸 수와 캡처 ring의 byte다(본문, 주석, 항목 표의 합). 0이면 끈다.
    uint32 eventCapacity = 256;
    usize captureBytes = 0;
    // 보낸 패킷의 캡처에 주석을 붙인다(net.capture.notes). ring이 꺼져 있으면 아무것도 적지 않는다.
    // NetEndpoint::SetCaptureNotes로 바꾼다.
    bool captureNotes = false;
    NetSendLedgerDesc ledger;
    NetReliableDesc reliable;
    // 서버가 받은 연결의 송신 속도 한도다. 클라이언트가 연 연결은 상한만 다르다.
    NetRateLimits rate;
    uint32 clientMaximumRate = 16'000; // net.rate.client_max
    // 송신 예산에서 신뢰 메시지가 쓰는 몫의 상한이다(net.reliable.tick_share). 다른 보낼 것이
    // 없으면 넘어도 된다.
    uint32 messageSharePercent = 50;
};

} // namespace rocks::net
