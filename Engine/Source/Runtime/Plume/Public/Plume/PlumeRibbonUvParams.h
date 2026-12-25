#pragma once

namespace rocks {

// 리본 하나의 UV 채널 하나의 U 값이다(UE FRibbonMultiRibbonInfoBufferEntry의 한 채널 —
// Docs/Design/Plume/10-Renderers/10.15-Pu7bRibbonVertexData.ko.md 10.15.6절). 셰이더는
// U = 분포 값 × distributionScaler × scale + offset으로 쓴다.
//
// 사용 예:
//   const float u = distance * ribbon.uv0.distributionScaler * ribbon.uv0.scale +
//   ribbon.uv0.offset;
//
// 수명: 값 타입이다.
struct PlumeRibbonUvParams {
    float scale = 0.0f;
    float offset = 0.0f;
    float distributionScaler = 0.0f;
};

} // namespace rocks
