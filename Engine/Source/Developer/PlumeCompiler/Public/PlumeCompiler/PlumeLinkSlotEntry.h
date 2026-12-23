#pragma once

#include <Base/Types.h>
#include <PlumeCompiler/PlumeLinkSlot.h>

// 컴파일 결과의 link 자리 하나다(Docs/Design/Plume/08-Simulation/08.18-Pu5dSpawnDetails.ko.md
// 8.18.3절). uniform은 PlumeCompiledScript::uniforms 번호다(slot 번호가 아님).
//
// 사용 예:
//   for (const PlumeLinkSlotEntry& entry : compiled.linkSlots) {
//       const PlumeCompiledUniform& uniform = compiled.uniforms[entry.uniform];
//   }
namespace rocks {

struct PlumeLinkSlotEntry {
    uint32 uniform = 0;
    PlumeLinkSlot kind = PlumeLinkSlot::SpawnInterp;
};

} // namespace rocks
