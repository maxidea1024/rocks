// 렌더러 정보 포트 둘(SpriteRendererInfoPort·MeshRendererInfoPort)의 GPU 함수다
// (Docs/Design/Plume/08-Simulation/08.29-Pu9g2InfoPortsGpu.ko.md 8.29.2절 — UE
// NiagaraDataInterfaceSpriteRendererInfoTemplate.ush·NiagaraDataInterfaceMeshRendererInfoTemplate.ush).
// 값은 CPU 실행 객체(PlumeSpriteRendererInfoRuntime·PlumeMeshRendererInfoRuntime)가 VM에 내는 bit
// 그대로다 — bool은 참 = 모든 bit, int는 2의 보수, float은 bit.
//
// 포트 word(두 class 공통 0–2): 0 subImageBlend, 1·2 SubImageSize x·y.
// sprite: 3 IsValid, 4 SourceMode, 5 Alignment, 6 FacingMode.
// mesh: 3 메시 수 N, 4 경계 첫 값의 포트 데이터 번호(메시마다 min xyz·max xyz float bit).
// PlumeVmOps.rsh·PlumeSimulation.rsh 뒤에 include한다.
#pragma once

// GetSubUVDetails(두 class).
void PlumeRendererInfoPort_GetSubUVDetails(uint base, out uint blendEnabled, out uint sizeX,
                                           out uint sizeY) {
    blendEnabled = PlumePortWord(base + 0u);
    sizeX = PlumePortWord(base + 1u);
    sizeY = PlumePortWord(base + 2u);
}

// IsValid(sprite).
void PlumeRendererInfoPort_IsValid(uint base, out uint valid) {
    valid = PlumePortWord(base + 3u);
}

// GetSourceMode(sprite).
void PlumeRendererInfoPort_GetSourceMode(uint base, out uint sourceMode) {
    sourceMode = PlumePortWord(base + 4u);
}

// GetAlignment(sprite).
void PlumeRendererInfoPort_GetAlignment(uint base, out uint alignment) {
    alignment = PlumePortWord(base + 5u);
}

// GetFacingMode(sprite).
void PlumeRendererInfoPort_GetFacingMode(uint base, out uint facingMode) {
    facingMode = PlumePortWord(base + 6u);
}

// GetNumMeshes(mesh).
void PlumeRendererInfoPort_GetNumMeshes(uint base, out uint count) {
    count = PlumePortWord(base + 3u);
}

// 경계 값 하나와 크기 한 성분이다(precise 뺄셈 — CPU float 뺄셈과 같다).
uint PlumeRendererInfoPortSize(uint low, uint high) {
    precise const float size = asfloat(high) - asfloat(low);
    return asuint(size);
}

// GetMeshLocalBounds(mesh): MeshIndex를 [0, N − 1]로 clamp한 원소의 최소·최대·크기다. 메시가
// 없으면 모두 0이다(CPU MeshInfoLocalBoundsRows·UE 템플릿과 같다).
void PlumeRendererInfoPort_GetMeshLocalBounds(uint base, uint meshIndex, out uint min0,
                                              out uint min1, out uint min2, out uint max0,
                                              out uint max1, out uint max2, out uint size0,
                                              out uint size1, out uint size2) {
    min0 = 0u;
    min1 = 0u;
    min2 = 0u;
    max0 = 0u;
    max1 = 0u;
    max2 = 0u;
    size0 = 0u;
    size1 = 0u;
    size2 = 0u;
    const uint count = PlumePortWord(base + 3u);
    if (count != 0u) {
        const int last = asint(count) - 1;
        const int index = PlumeMaxI(PlumeMinI(asint(meshIndex), last), 0);
        const uint start = PlumePortWord(base + 4u) + asuint(index) * 6u;
        min0 = PlumePortDatum(start + 0u);
        min1 = PlumePortDatum(start + 1u);
        min2 = PlumePortDatum(start + 2u);
        max0 = PlumePortDatum(start + 3u);
        max1 = PlumePortDatum(start + 4u);
        max2 = PlumePortDatum(start + 5u);
        size0 = PlumeRendererInfoPortSize(min0, max0);
        size1 = PlumeRendererInfoPortSize(min1, max1);
        size2 = PlumeRendererInfoPortSize(min2, max2);
    }
}
