// render target 전체를 덮는 사각형의 물체 행과 정점이다(Docs/Design/RenderTargetTexture 7.2절, UE
// FCanvasTileRendererItem의 타일 메시). 로컬 위치는 대상의 픽셀 좌표 (px, py, 0)이고 월드도 같다. 대상의 크기는 View의
// renderSize다.
#pragma once

#include "/Engine/Private/Scene/GpuSceneRead.rsh"

// 단위 변환이고 경계가 대상과 같은 행이다. 묶음, 스플라인 메시, 거리 한계, WPO 한계는 모두 없다(0).
GpuSceneInstance RenderTargetQuadInstance() {
    GpuSceneInstance instance = (GpuSceneInstance)0;
    instance.localToRelative0 = float4(1.0, 0.0, 0.0, 0.0);
    instance.localToRelative1 = float4(0.0, 1.0, 0.0, 0.0);
    instance.localToRelative2 = float4(0.0, 0.0, 1.0, 0.0);
    instance.previousLocalToRelative0 = instance.localToRelative0;
    instance.previousLocalToRelative1 = instance.localToRelative1;
    instance.previousLocalToRelative2 = instance.localToRelative2;
    const float3 halfSize = float3(renderSize * 0.5, 0.0);
    instance.localBoundsCenter = halfSize;
    instance.localBoundsExtent = halfSize;
    instance.localSphereRadius = length(halfSize);
    return instance;
}

// 삼각형 둘(정점 여섯)의 모서리다. (0, 0)이 왼쪽 위다.
float2 RenderTargetQuadCorner(uint vertexId) {
    // 두 삼각형을 도는 방향이 같다.
    static const uint Corners[6] = {0u, 1u, 2u, 2u, 1u, 3u};
    const uint corner = Corners[vertexId];
    return float2((corner & 1u) != 0u ? 1.0 : 0.0, corner >= 2u ? 1.0 : 0.0);
}
