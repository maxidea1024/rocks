#pragma once

#include <Core/Result.h>
#include <Core/Text/StringBuilder.h>
#include <NetTransport/NetPath.h>

namespace rocks::net {

// 화면에 띄우는 "네트워크 상태" 한 줄의 값이다(Docs/Design/GameNetworking 10.7절 단계 1).
// NetDiagnostics::TryMakeOverlay가 만들고 그리는 것은 UI의 몫이다. 배포 빌드에도 있다.
struct NetOverlay {
    double rttMs = 0.0;
    double lossPercent = 0.0; // 보낸 패킷의 손실
    double sentKilobitsPerSecond = 0.0;
    double receivedKilobitsPerSecond = 0.0;
    double sendLimitKilobitsPerSecond = 0.0;
    NetPathKind path = NetPathKind::Direct;
    bool isUnstable = false;    // 수신이 끊겼다
    bool isSendLimited = false; // 대역이 모자라 보낼 것이 밀렸다
};

// "ping 45 ms loss 0.0% in 210 kbps out 32 kbps direct" 꼴로 덧붙인다(줄바꿈 없음). 경고는 끝에
// 대문자로 붙는다.
ROCKS_NETDIAGNOSTICS_API Result<void> AppendNetOverlay(StringBuilderBase& out,
                                                       const NetOverlay& overlay) noexcept;

} // namespace rocks::net
