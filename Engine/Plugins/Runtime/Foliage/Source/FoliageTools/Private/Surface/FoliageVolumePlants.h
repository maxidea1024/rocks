#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Containers/HashSet.h>
#include <FoliageTools/Search/FoliageRowKey.h>
#include <FoliageTools/Surface/FoliageSurfaceItem.h>

namespace rocks {

class FoliageWorldSubsystem;
class World;

// item을 보이는 식생을 volumes 가운데 하나가 심었는지다. 식생이 아니면 거짓이다. foliage와
// volumes는 null이어도 되고 그때도 거짓이다.
bool IsPlantOfFoliageVolumes(World& world, const FoliageWorldSubsystem* foliage,
                             const FoliageSurfaceItem& item,
                             const HashSet<FoliageRowKey>* volumes) noexcept;

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
