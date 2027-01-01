// MousePositionPort의 GPU 함수다(Docs/Design/Plume/08-Simulation/08.29-Pu9g2InfoPortsGpu.ko.md
// 8.29.3절 — UE ExampleCustomDataInterface NiagaraDataInterfaceMousePosition.ush). 정규화 값은 CPU가
// 계산해 넘긴다(화면 크기가 0 이하면 0 — PUD415·PUD490, UE는 셰이더에서 나눈다).
//
// 포트 word: 0·1 커서 x·y 픽셀, 2·3 정규화 x·y(모두 float bit).
// PlumeVmOps.rsh·PlumeSimulation.rsh 뒤에 include한다.
#pragma once

// GetMousePosition: Normalized(VM bool — 0이 아니면 참)면 정규화 값, 아니면 픽셀이다.
void PlumeMousePositionPort_GetMousePosition(uint base, uint normalized, out uint posX,
                                             out uint posY) {
    const uint mask = PlumeMask(normalized != 0u);
    posX = PlumeSelectBits(mask, PlumePortWord(base + 2u), PlumePortWord(base + 0u));
    posY = PlumeSelectBits(mask, PlumePortWord(base + 3u), PlumePortWord(base + 1u));
}
