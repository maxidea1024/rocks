// 이미터 속성 포트의 GPU 읽기 함수다(Docs/Design/Plume/08-Simulation/
// 08.31-Pu9g4EmitterPropertiesGpu.ko.md 8.31.4절 — UE NiagaraDataInterfaceEmitterPropertiesTemplate.ush).
// 값은 CPU 실행 객체(PlumeEmitterPropertiesPortRuntime)가 VM에 내는 bit 그대로다.
//
// 포트 word: 0 IsLocalSpace(VM bool), 1–7 경계(Valid, Min xyz, Max xyz), 8–14 고정 경계(같은 차례).
// PlumeVmOps.rsh·PlumeSimulation.rsh 뒤에 include한다.
#pragma once

// 상자 일곱 word(first부터 Valid, Min xyz, Max xyz)다.
void PlumeEmitterPropertiesPortBox(uint base, uint first, out uint valid, out uint minX,
                                   out uint minY, out uint minZ, out uint maxX, out uint maxY,
                                   out uint maxZ) {
    valid = PlumePortWord(base + first + 0u);
    minX = PlumePortWord(base + first + 1u);
    minY = PlumePortWord(base + first + 2u);
    minZ = PlumePortWord(base + first + 3u);
    maxX = PlumePortWord(base + first + 4u);
    maxY = PlumePortWord(base + first + 5u);
    maxZ = PlumePortWord(base + first + 6u);
}

// GetLocalSpace.
void PlumeEmitterPropertiesPort_GetLocalSpace(uint base, out uint isLocalSpace) {
    isLocalSpace = PlumePortWord(base + 0u);
}

// GetBounds: 지난 계산 경계(GPU는 PU9c 호출 때 값 — 8.31.3절).
void PlumeEmitterPropertiesPort_GetBounds(uint base, out uint valid, out uint minX, out uint minY,
                                          out uint minZ, out uint maxX, out uint maxY,
                                          out uint maxZ) {
    PlumeEmitterPropertiesPortBox(base, 1u, valid, minX, minY, minZ, maxX, maxY, maxZ);
}

// GetFixedBounds: 실행 고정 경계 칸.
void PlumeEmitterPropertiesPort_GetFixedBounds(uint base, out uint valid, out uint minX,
                                               out uint minY, out uint minZ, out uint maxX,
                                               out uint maxY, out uint maxZ) {
    PlumeEmitterPropertiesPortBox(base, 8u, valid, minX, minY, minZ, maxX, maxY, maxZ);
}
