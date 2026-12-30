#pragma once

#include <Base/Types.h>

// link 자리 uniform의
// 종류다(Docs/Design/Plume/08-Simulation/08.18-Pu5dSpawnDetails.ko.md 8.18.3절). 번역기가 link
// 문맥(PlumeSpawnLink Spawn·Update)에서 내고, 보간 생성 link가 행 값으로 바꾼다. 결과 형식에는 남지
// 않는다. 이름은 UE 생성 맵 Interpolation.* 변수 이름과 같다.
// - SpawnInterp: 보간 계수(생성 시각 ÷ dt — UE HackSpawnInterp, Util::SpawnInterpolation).
// - InterpSpawnIndex(int)·SpawnTime·UpdateTime·InvSpawnTime·InvUpdateTime: UE InterpSpawn_* 값.
// - SpawnInterval·InterpSpawnStartDt(float)·SpawnGroup(int): 그 생성 실행의 생성 정보 값.
// - SpawnAlive: 갱신 쪽 DataInstance.Alive 처음 값(= 생성 쪽 압축 마스크, bool).
//
// 사용 예:
//   if (entry.kind == PlumeLinkSlot::SpawnInterp) { value = spawnInterp; }
namespace rocks {

enum class PlumeLinkSlot : uint8 {
    SpawnInterp = 0,
    InterpSpawnIndex = 1,
    SpawnTime = 2,
    UpdateTime = 3,
    InvSpawnTime = 4,
    InvUpdateTime = 5,
    SpawnInterval = 6,
    InterpSpawnStartDt = 7,
    SpawnGroup = 8,
    SpawnAlive = 9
};

} // namespace rocks
