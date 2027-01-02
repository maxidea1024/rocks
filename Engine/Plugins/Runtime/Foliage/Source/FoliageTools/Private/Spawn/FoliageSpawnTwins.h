#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Guid.h>
#include <Base/NumericLimits.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Containers/HashSet.h>
#include <Core/Math/Vector3.h>
#include <Core/Result.h>
#include <Foliage/FoliageAllocator.h>
#include <FoliageTools/Search/FoliageRowKey.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class World;

// 포갠 볼륨이 같은 나무를 두 번 심지 않게 한다(Docs/Design/Foliage 13.7절). 숲의 격자는 World에
// 고정되어 있어, 같은 숲의 두 볼륨이 겹친 곳에서는 같은 나무가 정확히 같은 자리에 온다.
//
// 사용 예:
//   FoliageSpawnTwins twins;
//   for (const ObjectHandle cell : cells) { (void)twins.AddStanding(world, cell, ownRows); }
//   auto claimed = twins.Claim(volumeIndex, type, position);
//   if (claimed && !claimed.Value()) { ++skipped; } // 다른 볼륨이 이미 심었다
class FoliageSpawnTwins {
public:
    // 이보다(cm) 가까우면 같은 나무다.
    static constexpr double Distance = 1.0;

    // 칸(FoliageCellComponent)에 볼륨이 심은 식생 가운데 ownRows에 없는 것을 더한다. 손으로 놓은
    // 것은 세지 않는다. 오류: 없는 칸, 할당 실패.
    Result<void> AddStanding(World& world, ObjectHandle cell,
                             const HashSet<FoliageRowKey>& ownRows) noexcept;

    // volume이 position에 type을 심어도 되는지다. 되면 자리를 차지한다. 같은 volume의 것끼리는 보지
    // 않는다. 오류: 할당 실패.
    Result<bool> Claim(uint32 volume, const AssetId& type, const Vec3d& position) noexcept;

private:
    static constexpr uint32 NoEntry = NumericLimits<uint32>::Max();
    // 이번에 뿌리지 않는 볼륨의 것이다.
    static constexpr uint32 OtherVolume = NumericLimits<uint32>::Max();

    struct Entry {
        Vec3d position{};
        AssetId type;
        uint32 volume = 0;
        uint32 next = NoEntry;
    };

    Result<void> Add(uint32 volume, const AssetId& type, const Vec3d& position) noexcept;

    Array<Entry> entries_{FoliageAllocator()};
    // 작은 정육면체마다의 첫 entries_ 번호다.
    HashMap<uint64, uint32> heads_{FoliageAllocator()};
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
