#pragma once

#include <Base/Types.h>

namespace rocks {

// 시스템 인스턴스 활성 때의 재설정 방식이다(UE FNiagaraSystemInstance::EResetMode —
// Docs/Design/Plume/08-Simulation/08.17-Pu5cInstanceStateMachine.ko.md 8.17.4절).
// - ResetAll: 인스턴스·이미터 나이와 tick 수를 0으로, 이미터 입자를 비우고 생성 누계를 0으로 둔다
//   (Disabled 이미터는 나이·tick·시드만).
// - ResetSystem: 나이와 tick 수만 0으로 둔다(이미터 입자·생성 누계는 그대로).
// - ReInit: 이미터를 컴파일 결과로 새로 만든다(Disabled 인스턴스·이미터도 푼다).
// - None: 아무것도 하지 않는다.
//
// 사용 예:
//   instance->Activate(PlumeResetMode::ResetAll);
enum class PlumeResetMode : uint8 {
    ResetAll,
    ResetSystem,
    ReInit,
    None,
};

} // namespace rocks
