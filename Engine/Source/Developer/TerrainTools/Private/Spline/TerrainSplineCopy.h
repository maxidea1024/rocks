#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Result.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class TerrainChangeSink;
class World;

// 지형 주인 from의 spline을 아직 spline이 없는 지형 주인 to에 복사한다(Docs/Design/Terrain 8.12.6절
// Resize). World의 자리와 폭이 같고, 점과 segment는 새 객체다. from은 그대로다. from에 spline이
// 없으면 아무것도 하지 않는다. 범위 밖의 값처럼 손상된 것은 빼고 옮기며 그 수를 Warning으로 남긴다.
//
// 만들기는 sink로 하고, 실패하면 부르는 쪽이 to를 지우거나 Transaction을 취소한다.
//
// 오류(Error 로그): TerrainSplineEdit의 Open, PlaceLike, AddNetwork, Apply의 오류와 할당 실패.
Result<void> CopyTerrainSplines(World& world, ObjectHandle from, ObjectHandle to,
                                TerrainChangeSink& sink) noexcept;

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
