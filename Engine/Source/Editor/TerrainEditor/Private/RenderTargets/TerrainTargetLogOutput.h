#pragma once

#include <Core/Commandlet/Commandlet.h>

namespace rocks {

// 주고받기의 줄을 로그에 남기는 출력이다(Docs/Design/Terrain 17.6절). 결과는 Info, 까닭과 주의는
// Warning이다. Strata에서는 명령을 적은 Output Log에 바로 보인다.
//
// 사용 예:
//   TerrainTargetTransfer transfer(service, store, TerrainTargetLogOutput());
CommandletOutput TerrainTargetLogOutput() noexcept;

} // namespace rocks
