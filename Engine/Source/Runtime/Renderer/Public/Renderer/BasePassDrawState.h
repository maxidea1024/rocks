#pragma once

#include <Base/Types.h>

namespace rocks::render {

// base pass의 픽셀 셰이더와 스텐실이 그리기마다 받는 인스턴스 상태다. 보통 메시의 묶음
// (AppendInstanceBatches)과 Polyte의 셰이딩 bin(PolyteShadingBinTable)이 같은 판정으로 나뉜다.
struct BasePassDrawState {
    bool receivesDecals = true;
    // 드리우는 물체만이다(34.2절 RS10e1).
    bool castContactShadow = false;
    bool alphaHoldout = false;
    // 자기 전용 물체별 그림자를 받는다(53.3절).
    bool selfShadowOnly = false;

    bool operator==(const BasePassDrawState&) const noexcept = default;
};

// RenderInstanceFlagBits에서 얻는다.
ROCKS_RENDERER_API BasePassDrawState BasePassDrawStateOf(uint32 instanceFlags) noexcept;

} // namespace rocks::render
