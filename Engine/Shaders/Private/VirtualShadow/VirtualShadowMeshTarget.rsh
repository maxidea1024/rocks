// 메시 pass의 정점 셰이더가 자기 인스턴스를 그릴 창을 읽는다(Docs/Design/VirtualShadows 5.5절). 인스턴스 목록에는 GPU Scene
// 행 뒤에 창이 이어져 있다. GPU_SCENE_DRAWS_VIRTUAL_SHADOW를 정하고 GpuSceneRead.rsh를 먼저 include한다.
#pragma once

#include "/Engine/Private/VirtualShadow/VirtualShadowMeshWindow.rsh"
#include "/Engine/Private/VirtualShadow/VirtualShadowTarget.rsh"

// instanceId는 SV_InstanceID, vertexInstance는 정점 입력에 넘길 인스턴스 번호다. 입자는 항목 하나가 입자 수만큼의
// 인스턴스라, 몫이 항목이고 나머지가 입자다.
VirtualShadowTarget LoadVirtualShadowMeshTarget(uint instanceId, out uint vertexInstance) {
    uint window = instanceId;
    vertexInstance = instanceId;
#if MATERIAL_SUPPLY_PARTICLE
    const uint instances = max(GpuSceneVirtualShadowItemInstances(), 1u);
    window = instanceId / instances;
    vertexInstance = instanceId - window * instances;
#endif
    const uint item = GpuSceneVirtualShadowItem(window);
    return VirtualShadowTargetOf(DecodeVirtualShadowMeshWindow(
        uint2(sceneResources_instanceIndices[item + 1u], sceneResources_instanceIndices[item + 2u])));
}

// 화면의 LOD로 그린 지형은 캐시에 남은 동안 화면의 표면과 어긋난다. 그 어긋남을 감추려고 미는 양이다. 직교 맵은
// 깊이에서 빼는 값(0 이상), 원근 맵은 거리(cm)를 가까운 면으로 나눈 값의 음수다. 지형이 아니면 0이다.
float VirtualShadowMeshPush(VirtualShadowTarget target) {
#if defined(VERTEX_INPUT_TERRAIN)
    const uint row = VirtualShadowMapClipRows;
    if (!target.isOrthographic) {
        // 원근 맵의 clip.z는 늘 가까운 면이고 w는 거리다. 깊이는 near / w다.
        return -float(VirtualShadowTerrainPush) / LoadVirtualShadowMapFloat(target.window.map, row + 14u);
    }

    const float3 depthAxis = float3(LoadVirtualShadowMapFloat(target.window.map, row + 2u),
                                    LoadVirtualShadowMapFloat(target.window.map, row + 6u),
                                    LoadVirtualShadowMapFloat(target.window.map, row + 10u));
    return float(VirtualShadowTerrainPush) * length(depthAxis);
#else
    return 0.0;
#endif
}

// 픽셀 셰이더에 넘기는 word 넷이다: 창, 표의 시작 자리, 맵 번호, 미는 양(float)이다.
uint4 PackVirtualShadowMeshTarget(VirtualShadowTarget target) {
    const uint2 words = EncodeVirtualShadowMeshWindow(target.window);
    return uint4(words.x, target.table, words.y, asuint(VirtualShadowMeshPush(target)));
}

VirtualShadowWindow VirtualShadowMeshTargetWindow(uint4 packed) {
    return DecodeVirtualShadowMeshWindow(packed.xz);
}

// 민 뒤의 깊이다. 원근은 near / (w + 거리)와 같다. 정점에서 밀면 1 / w로 보간되지 않는 값이 된다.
float VirtualShadowPushedDepth(float push, float depth) {
    return push >= 0.0 ? max(depth - push, 0.0) : depth / (1.0 - push * depth);
}

// 화소를 풀에 쓴다. position은 SV_Position이다.
void WriteVirtualShadowMeshDepth(uint4 packed, float2 position, float depth) {
    WriteVirtualShadowDepth(VirtualShadowMeshTargetWindow(packed), packed.y, uint2(position),
                            VirtualShadowPushedDepth(asfloat(packed.w), depth));
}
