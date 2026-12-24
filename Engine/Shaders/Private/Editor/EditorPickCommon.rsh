// 편집 hit proxy·선택 깊이 pass의 출력 값이다(Docs/Design/Renderer 49.4·49.5절 SP-RN2). GpuSceneRead.rsh와 MeshDraw
// 상수 뒤에 include한다(선택 코드가 GPU Scene 표시 비트를, hit proxy가 그리기의 섹션 번호를 읽는다).
#pragma once

#include "/Engine/Shared/EditorPickLayout.h"

// hit proxy 색이다: GPU Scene 행 + 1의 byte 넷(R = 하위 byte — 0은 빈 픽셀)을 RGBA8Unorm으로 쓴다(UE
// FHitProxyId::GetColor처럼 id를 색으로).
float4 EditorHitProxyColor(uint instanceIndex) {
    const uint value = instanceIndex + 1u;
    const uint4 bytes = uint4(value & 0xFFu, (value >> 8) & 0xFFu, (value >> 16) & 0xFFu, value >> 24);
    return float4(bytes) / 255.0;
}

// hit proxy pass의 색 대상 둘이다: 인스턴스 id와 섹션(49.10절 SP-RN2d — UE는 섹션마다 hit proxy를 따로 둔다).
struct EditorHitProxyTargets {
    float4 id : SV_Target0;
    float4 section : SV_Target1;
};

// 섹션 색은 섹션 + 1의 byte 둘(R = 하위, G = 상위 — 0은 섹션 없음)이다. 섹션 + 1은 그리기가 drawFlags 상위 bit에
// 싣는다.
EditorHitProxyTargets EditorHitProxyOutput(uint instanceIndex) {
    const uint section = MeshDraw.drawFlags >> EditorPickDrawSectionShift;
    EditorHitProxyTargets targets;
    targets.id = EditorHitProxyColor(instanceIndex);
    targets.section = float4(float2(uint2(section & 0xFFu, section >> 8)) / 255.0, 0.0, 0.0);
    return targets;
}

// 선택 코드다(UE EditorSelection stencil 식 — SceneHitProxyRendering.cpp:1112–1186): 하위 선택은 색 1·고유 id
// 행 mod 32, 선택은 색 0·고유 id 행 mod (32 − 4) + 4(예약값 위)다. 둘 다면 하위 선택이다. 고유 id는 GPU Scene
// 행이다(인스턴스마다 — 49.7절 2). C++ 짝은 Renderer EditorSelectionCode다.
uint EditorSelectionCode(uint instanceIndex, uint flags) {
    if ((flags & GpuSceneInstanceFlagEditorSubdued) != 0u) {
        return (EditorSelectionColorSubdued << EditorSelectionColorShift) | (instanceIndex % EditorSelectionUniqueIds);
    }

    if ((flags & GpuSceneInstanceFlagEditorSelected) != 0u) {
        return (EditorSelectionColorSelected << EditorSelectionColorShift) |
               (instanceIndex % (EditorSelectionUniqueIds - EditorSelectionReservedIds) + EditorSelectionReservedIds);
    }

    return 0u;
}

// 선택 코드를 R8Unorm 값으로 쓴다(코드 ÷ 255).
float4 EditorSelectionCodeColor(uint instanceIndex) {
    const uint flags =
        (uint)sceneResources_instanceData[instanceIndex * GpuSceneInstanceFloat4Count + GpuSceneCurrentPositionFloat4].w;
    return float4(float(EditorSelectionCode(instanceIndex, flags)) / 255.0, 0.0, 0.0, 0.0);
}
