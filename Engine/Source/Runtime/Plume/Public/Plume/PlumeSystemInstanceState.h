#pragma once

#include <Base/Types.h>

namespace rocks {

// 시스템 인스턴스가 묶음 안에서 어디 있는가다(UE ENiagaraSystemInstanceState — Spawning 없음,
// PUD137. Docs/Design/Plume/08-Simulation/08.17-Pu5cInstanceStateMachine.ko.md 8.17.2절).
// - None: 묶음 목록 밖(만들기 전·완료·Disabled). 다시 Activate할 수 있다.
// - PendingSpawn: 활성됐고 다음 Tick에 생성된다(데이터셋 행 없음).
// - PendingSpawnPaused: PendingSpawn에서 일시정지했다(PU5c2).
// - Running: 데이터셋 행이 있다(행 = 인스턴스 목록 차례).
// - Paused: Running에서 일시정지했다(행은 일시정지 셋에 있다 — PU5c2).
enum class PlumeSystemInstanceState : uint8 {
    None,
    PendingSpawn,
    PendingSpawnPaused,
    Running,
    Paused,
};

} // namespace rocks
