// 비출 페이지를 고르는 CS들이 함께 쓰는 자원과 함수다(Docs/Design/Renderer 37.5h절 4.2). 파라미터 묶음은
// RadiaLightingSelect다.
#pragma once

#include "/Engine/Private/Common/ShaderPrelude.rsh"
#include "/Engine/Private/Common/ComputeDispatch.rsh"
#include "/Engine/Generated/RendererShaders/RadiaLightingSelectParameters.rsh"
#include "/Engine/Generated/RendererShaders/RadiaLightingSelectConstants.rsh"
#include "/Engine/Private/Radia/RadiaLightingCommon.rsh"
#include "/Engine/Private/Radia/RadiaLightingPriority.rsh"

uint2 RadiaPageTiles(RadiaCardPageData page) {
    return page.size / RadiaLightingTileSize;
}

// 갱신 표에서 고르는 조명(직접광이나 간접광)의 두 칸이 있는 자리(byte)다.
uint RadiaPageUpdateAddress(uint index) {
    return (index * RadiaPageUpdateUints + RadiaLightingSelectRoot.selectOptions.x) * 4u;
}

uint RadiaPageBucket(RadiaCardPageData page, uint lastFrame) {
    const uint4 control = RadiaLightingSelectRoot.selectControl;
    const RadiaCardData card = LoadRadiaCard(page.card);
    const uint frames = lastFrame == 0u ? RadiaLightingNeverLitFrames : control.z - lastFrame;
    return RadiaUpdateBucket(frames, RadiaUpdateSpeed(card, page, control.w, RadiaLightingSelectRoot.selectSpeed.x));
}
