// 편집 hit proxy·선택 깊이 pass의 출력 값이다(Docs/Design/Renderer 49.4·49.5절 SP-RN2). GpuSceneRead.rsh 뒤에
// include한다(선택 코드가 GPU Scene 표시 비트를 읽는다).
#pragma once

#include "/Engine/Shared/EditorPickLayout.h"

// hit proxy 색이다: GPU Scene 행 + 1의 byte 넷(R = 하위 byte — 0은 빈 픽셀)을 RGBA8Unorm으로 쓴다(UE
// FHitProxyId::GetColor처럼 id를 색으로).
float4 EditorHitProxyColor(uint instanceIndex) {
    const uint value = instanceIndex + 1u;
    const uint4 bytes = uint4(value & 0xFFu, (value >> 8) & 0xFFu, (value >> 16) & 0xFFu, value >> 24);
    return float4(bytes) / 255.0;
}

// 선택 코드다(UE EditorSelection stencil 식 — SceneHitProxyRendering.cpp:1112–1186): 하위 선택은 색 1·고유 id
// 번호 mod 32, 선택은 색 0·고유 id 번호 mod (32 − 4) + 4(예약값 위)다. 둘 다면 하위 선택이다. 번호는 표시
// 비트에 실린 외곽선 묶음 번호다(45.2.13절). C++ 짝은 Renderer EditorSelectionCode다.
uint EditorSelectionCode(uint flags) {
    const uint outline = (flags >> GpuSceneInstanceEditorOutlineShift) & GpuSceneInstanceEditorOutlineMask;
    if ((flags & GpuSceneInstanceFlagEditorSubdued) != 0u) {
        return (EditorSelectionColorSubdued << EditorSelectionColorShift) | (outline % EditorSelectionUniqueIds);
    }

    if ((flags & GpuSceneInstanceFlagEditorSelected) != 0u) {
        return (EditorSelectionColorSelected << EditorSelectionColorShift) |
               (outline % (EditorSelectionUniqueIds - EditorSelectionReservedIds) + EditorSelectionReservedIds);
    }

    return 0u;
}

// 선택 코드를 R8Unorm 값으로 쓴다(코드 ÷ 255).
float4 EditorSelectionCodeColor(uint instanceIndex) {
    const uint flags =
        (uint)sceneResources_instanceData[instanceIndex * GpuSceneInstanceFloat4Count + GpuSceneCurrentPositionFloat4].w;
    return float4(float(EditorSelectionCode(flags)) / 255.0, 0.0, 0.0, 0.0);
}
