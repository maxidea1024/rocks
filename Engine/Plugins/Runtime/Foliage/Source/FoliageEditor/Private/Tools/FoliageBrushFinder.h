#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Math/Shapes.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <FoliageTools/Surface/FoliageSurfaceHit.h>

namespace rocks {

class FoliageStroke;
struct FoliageSurfaceFilter;
class World;

// 화면의 광선이 처음 닿은, filter가 받는 면이다. 붓의 자리다(Docs/Design/Foliage 11.7절). 없으면
// 비움이다. stroke가 있으면 그 획이 놓은 식생은 지나간다. 오류: 할당 실패.
//
// 사용 예:
//   auto place = FindFoliageBrush(world, projection->PixelToRay(pointer.pixel), values.filter);
Result<Optional<FoliageSurfaceHit>>
FindFoliageBrush(World& world, const Ray<double>& ray, const FoliageSurfaceFilter& filter,
                 const FoliageStroke* stroke = nullptr) noexcept;

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
