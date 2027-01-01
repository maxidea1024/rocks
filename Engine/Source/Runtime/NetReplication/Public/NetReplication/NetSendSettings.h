#pragma once

#include <Base/Types.h>

namespace rocks::net {

// 객체를 보내는 간격과 순서의 설정이다(NetServerReplication::SetSendSettings).
struct NetSendSettings {
    // 거리 ÷ 반경이 near보다 작으면 첫째, mid보다 작으면 둘째, 아니면 셋째 간격이다(패스 수).
    // 1이면 그 단계가 끝까지다. 거리로 가리지 않는 객체는 거리가 0이다.
    double nearShare = 0.4;
    double midShare = 0.7;
    uint8 intervals[3] = {1, 2, 4};
    // 아직 만들지 않은 객체와 신뢰 RPC가 걸린 객체의 점수에 곱한다.
    double createBoost = 2.0;
    double rpcBoost = 2.0;
    // 이보다 오래 기다린 객체의 점수는 제곱으로 오른다. 1 이상이다.
    uint32 starvePasses = 30;

    friend constexpr bool operator==(const NetSendSettings&,
                                     const NetSendSettings&) noexcept = default;
};

} // namespace rocks::net
