#pragma once

#include <Base/Types.h>

// GPU kernel 포트 구역의 칸
// 하나다(Docs/Design/Plume/08-Simulation/08.28-Pu9g1PortGpuFunctions.ko.md 8.28.2절 3·6항). GPU
// 함수를 하나라도 부르는 (쪽, 포트 slot)마다 하나이고, 차례는 (쪽, slot) 오름차순, base는 0부터
// 이어진다. PU9c가 그 쪽 입자 스크립트의 포트 근원(ports[slot].source)으로
// 실행 객체를 찾아 WriteGpuWords로 words칸을 채운다.
// - side: 0은 particleSpawn(보간 생성이면 이은 스크립트), 1은 particleUpdate, n ≥ 2는
//   simStageScripts[n - 2](08.32-Pu10aSimulationStages.ko.md 8.32.9절).
// - slot: 그 스크립트의 포트 slot.
// - base: 포트 구역 안 첫 word(PlumePortWord(base + k)).
// - words: 포트 GPU 서술의 word 수(1–PlumePortGpuMaxWords).
//
// 사용 예:
//   for (const PlumeGpuKernelPort& port : kernel.ports) {
//       WriteWords(port.side, port.slot, words.Slice(port.base, port.words));
//   }
namespace rocks {

struct PlumeGpuKernelPort {
    uint8 side = 0;
    uint16 slot = 0;
    uint16 base = 0;
    uint16 words = 0;
};

} // namespace rocks
