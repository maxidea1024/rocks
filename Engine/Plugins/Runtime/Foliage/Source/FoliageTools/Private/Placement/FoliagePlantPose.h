#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Containers/HashSet.h>
#include <Core/Math/Vector3.h>
#include <Core/Result.h>
#include <FoliageTools/Search/FoliageRowKey.h>

namespace rocks {

class FoliagePaintType;
class FoliagePlacementRules;
class FoliageSurfaceTracer;
struct FoliageInstance;
struct FoliageSurfaceHit;

// 새 식생의 자세를 정하는 마지막 걸음이다(Docs/Design/Foliage 9.7.1절). 칠하기와 절차 배치가 함께
// 쓴다. 회전과 크기는 월드의 것이다. 새 식생을 받는 칸은 회전도 크기도 없다.

// plant의 preAlignRotation에서 rotation과 깃발을 정한다. normal은 단위 벡터다.
void OrientFoliagePlant(const FoliagePlacementRules& rules, const Vec3d& normal,
                        FoliageInstance& plant) noexcept;

// hit에 세운 plant가 다른 것과 겹치거나 허공에 걸치지 않는지다. 그것을 보지 않는 종류면 참이다.
// ignoredVolumes의 식생은 없는 셈 친다. 오류: 할당 실패.
Result<bool> DoesFoliagePlantFit(FoliageSurfaceTracer& tracer, const FoliagePaintType& type,
                                 const FoliageSurfaceHit& hit, const FoliageInstance& plant,
                                 const HashSet<FoliageRowKey>* ignoredVolumes = nullptr) noexcept;

// ground에 세운 plant의 월드 자리다. zOffset만큼 제 위쪽으로 띄운 것이다.
Vec3d RaisedFoliagePosition(const Vec3d& ground, const FoliageInstance& plant) noexcept;

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
