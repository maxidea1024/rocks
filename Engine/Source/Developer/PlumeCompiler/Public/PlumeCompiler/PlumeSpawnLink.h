#pragma once

#include <Base/Types.h>

// 단계 컴파일의 보간 생성 link 문맥이다(Docs/Design/Plume/08-Simulation/
// 08.18-Pu5dSpawnDetails.ko.md 8.18.3절). 시스템 합성이 보간 생성 이미터의 link 입력 컴파일에만
// Spawn·Update를 주고, 그 밖은 None이다.
// - None: 지금 동작(보간 값 Util::SpawnInterpolation은 상수 1).
// - Spawn: 입자 생성 쪽. Util::SpawnInterpolation과 맵 읽기 Interpolation.* 아홉 이름이 link 자리
//   uniform이다.
// - Update: 입자 갱신 쪽. Util::SpawnInterpolation과 DataInstance.Alive 처음 값이 link 자리
//   uniform이고, clearEachFrame 속성도 데이터셋 0 입력으로 읽는다.
//
// 사용 예:
//   request.spawnLink = PlumeSpawnLink::Spawn;
namespace rocks {

enum class PlumeSpawnLink : uint8 {
    None = 0,
    Spawn = 1,
    Update = 2
};

} // namespace rocks
