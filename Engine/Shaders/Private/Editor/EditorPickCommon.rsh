// 편집 hit proxy·선택 깊이 pass의 출력 값이다(Docs/Design/Renderer 49.4·49.5절 SP-RN2). instanceIndex는 GPU Scene
// 행이고 flags는 그 행의 표시 비트(GpuSceneInstanceFlags)다.
#pragma once

#include "/Engine/Shared/EditorPickLayout.h"
#include "/Engine/Shared/GpuSceneLayout.h"

// hit proxy 색이다: GPU Scene 행 + 1의 byte 넷(R = 하위 byte — 0은 빈 픽셀)을 RGBA8Unorm으로 쓴다(UE
// FHitProxyId::GetColor처럼 id를 색으로).
float4 EditorHitProxyColor(uint instanceIndex) {
    const uint value = instanceIndex + 1u;
    const uint4 bytes = uint4(value & 0xFFu, (value >> 8) & 0xFFu, (value >> 16) & 0xFFu, value >> 24);
    return float4(bytes) / 255.0;
}

// hit proxy pass의 색 대상 둘이다: 인스턴스 id와 섹션·LOD(49.10절 SP-RN2d — UE는 섹션마다 hit proxy를 따로 둔다).
struct EditorHitProxyTargets {
    float4 id : SV_Target0;
    float4 section : SV_Target1;
};

// 섹션 색은 sectionValue(섹션 + 1, 0은 섹션 없음)의 byte 둘(R = 하위, G = 상위)이다. 보통 메시는 그리기가 drawFlags
// 상위 bit(EditorPickDrawSectionShift)에 싣고, Polyte는 삼각형의 섹션에서 얻는다. B는 lodValue(LOD + 1, 0은 LOD
// 없음)다.
EditorHitProxyTargets EditorHitProxyOutput(uint instanceIndex, uint sectionValue, uint lodValue) {
    EditorHitProxyTargets targets;
    targets.id = EditorHitProxyColor(instanceIndex);
    targets.section = float4(float3(uint3(sectionValue & 0xFFu, sectionValue >> 8, lodValue)) / 255.0, 0.0);
    return targets;
}

// 보통 메시의 출력이다. drawFlags는 그리기 상수의 것이다.
EditorHitProxyTargets EditorHitProxyDrawOutput(uint instanceIndex, uint drawFlags) {
    return EditorHitProxyOutput(instanceIndex, drawFlags >> EditorPickDrawSectionShift,
                                (drawFlags >> EditorPickDrawLodShift) & EditorPickDrawLodMask);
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
float4 EditorSelectionCodeColor(uint flags) {
    return float4(float(EditorSelectionCode(flags)) / 255.0, 0.0, 0.0, 0.0);
}
