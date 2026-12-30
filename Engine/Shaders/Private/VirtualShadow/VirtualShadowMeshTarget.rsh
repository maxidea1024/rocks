// 메시 pass의 정점 셰이더가 자기 인스턴스를 그릴 창을 읽는다(Docs/Design/VirtualShadows 5.5절). 인스턴스 목록에는 GPU Scene
// 행 뒤에 창이 이어져 있다. GPU_SCENE_DRAWS_VIRTUAL_SHADOW를 정하고 GpuSceneRead.rsh를 먼저 include한다.
#pragma once

#include "/Engine/Private/VirtualShadow/VirtualShadowMeshWindow.rsh"
#include "/Engine/Private/VirtualShadow/VirtualShadowTarget.rsh"

VirtualShadowTarget LoadVirtualShadowMeshTarget(uint instanceId) {
    const uint item = GpuSceneVirtualShadowItem(instanceId);
    return VirtualShadowTargetOf(DecodeVirtualShadowMeshWindow(
        uint2(sceneResources_instanceIndices[item + 1u], sceneResources_instanceIndices[item + 2u])));
}

// 픽셀 셰이더에 넘기는 word 셋이다: 창, 표의 시작 자리, 맵 번호.
uint3 PackVirtualShadowMeshTarget(VirtualShadowTarget target) {
    const uint2 words = EncodeVirtualShadowMeshWindow(target.window);
    return uint3(words.x, target.table, words.y);
}

VirtualShadowWindow VirtualShadowMeshTargetWindow(uint3 packed) {
    return DecodeVirtualShadowMeshWindow(packed.xz);
}

// 화소를 풀에 쓴다. position은 SV_Position이다.
void WriteVirtualShadowMeshDepth(uint3 packed, float2 position, float depth) {
    WriteVirtualShadowDepth(VirtualShadowMeshTargetWindow(packed), packed.y, uint2(position), depth);
}
