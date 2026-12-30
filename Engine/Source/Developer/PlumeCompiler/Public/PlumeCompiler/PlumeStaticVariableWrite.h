#pragma once

#include <Base/Types.h>
#include <Core/Text/Name.h>
#include <Plume/PlumeTypeId.h>

// 단계 스크립트가 주 데이터셋 이름에 쓴 static 변수 값 하나다(Docs/Design/Plume/10-Renderers/
// 10.17-Pu7dMeshPrep.ko.md 10.17.2절 — UE StaticVariablesWritten). 주 데이터셋 이름은 시스템·이미터
// 단계가 System.·풀린 이미터 이름, 입자 단계가 Particles.다.
// - name: 별칭을 푼 이름(요청 등록표 pool의 이름).
// - type: static 변수의 값 타입(int·bool·enum).
// - value: 6.12.5절 static 값(bool은 0·1, enum은 값).
//
// 사용 예:
//   for (const PlumeStaticVariableWrite& write : compiled.systemSpawn.staticVariablesWritten) {
//       if (write.type == PlumeTypes::Int) { /* write.value */ }
//   }
namespace rocks {

struct PlumeStaticVariableWrite {
    Name name;
    PlumeTypeId type;
    int32 value = 0;
};

} // namespace rocks
