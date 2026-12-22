#pragma once

#include <Base/Types.h>

namespace rocks {

// 시스템 인스턴스가 묶음 안에서 어디 있는가다(UE SystemInstanceIndex·PendingSpawn 목록 —
// Docs/Design/Plume/08-Simulation/08.16-Pu5bSimulationCore.ko.md 8.16.6절).
// - None: 묶음 데이터셋 밖(완료됐거나 곧바로 Complete). RemoveInstance로 지운다.
// - PendingSpawn: 더해졌고 다음 Tick에 생성된다(데이터셋 행 없음).
// - Running: 데이터셋 행이 있다(행 = 인스턴스 목록 차례).
// 일시정지·Spawning 상태는 PU5c가 더한다.
enum class PlumeSystemInstanceState : uint8 {
    None,
    PendingSpawn,
    Running,
};

} // namespace rocks
