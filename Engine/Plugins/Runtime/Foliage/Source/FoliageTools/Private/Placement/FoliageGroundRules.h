#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <Core/Result.h>

namespace rocks {

class FoliagePaintType;
class FoliageTerrainWeights;
class FoliageVertexColors;
class RandomStream;
struct FoliageSurfaceHit;

// 닿은 면의 색과 지형 layer가 식생을 받는지다(Docs/Design/Foliage 9.5절). 칠하기, 다시 적용, 절차
// 배치가 함께 쓴다.

// 정점 색의 규칙이다. 색을 보지 않는 종류나 색이 없는 면이면 참이다. 오류: 메시를 아직 읽는 중
// NotReady, FoliageVertexColors::ColorAt의 오류.
Result<bool> AcceptsFoliageColor(const FoliagePaintType& type, FoliageVertexColors& colors,
                                 const FoliageSurfaceHit& hit) noexcept;

// 지형 가중치의 규칙이다. bucket에 가중치 묶음을 적는다. 놓을 layer를 정한 종류만 난수를 한 번
// 쓴다. 오류: 할당 실패.
Result<bool> AcceptsFoliageLayers(const FoliagePaintType& type, FoliageTerrainWeights& weights,
                                  const FoliageSurfaceHit& hit, RandomStream& random,
                                  usize& bucket) noexcept;

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
