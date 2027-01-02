#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Hash/TypeHash.h>
#include <Core/Math/IntVector.h>
#include <Core/Result.h>
#include <Foliage/FoliageAllocator.h>
#include <Object/ObjectHandle.h>

namespace rocks {

struct FoliageCellKey;
class World;

// 명령 하나가 도는 동안 칸 Actor를 번호로 찾는 표다. FindFoliageCell은 부를 때마다 Level의 Actor를
// 모두 보므로, 칸을 많이 찾는 명령은 이것을 쓴다. Level은 처음 찾을 때 한 번 읽는다. 그 뒤에 만든
// 칸은 부르는 쪽이 Add로 알린다. 그사이 지워진 칸은 나오지 않는다.
//
// 수명: 명령 안에서만 산다. 스레드: World의 게임 스레드 전용이다.
class FoliageCellTable {
public:
    ROCKS_FOLIAGETOOLS_API explicit FoliageCellTable(World& world) noexcept;

    // FindFoliageCell과 같은 답이다. 오류: Level이 없음, 할당 실패.
    ROCKS_FOLIAGETOOLS_API Result<ObjectHandle> Find(const FoliageCellKey& key) noexcept;

    // key로 새로 만든 칸 Actor를 더한다. 오류: 할당 실패.
    ROCKS_FOLIAGETOOLS_API Result<void> Add(const FoliageCellKey& key, ObjectHandle actor) noexcept;

private:
    struct Place {
        ObjectHandle level;
        IntVec2 number{};

        bool operator==(const Place&) const noexcept = default;
    };

    struct PlaceHash {
        uint64 operator()(const Place& place) const noexcept {
            return HashCombine(Hash<ObjectHandle>{}(place.level),
                               (static_cast<uint64>(static_cast<uint32>(place.number.x)) << 32) |
                                   static_cast<uint32>(place.number.y));
        }
    };

    Result<void> ReadLevel(ObjectHandle level) noexcept;
    Result<void> Put(const Place& place, ObjectHandle actor) noexcept;

    World* world_;
    // 읽은 Level이다.
    Array<ObjectHandle> levels_{FoliageAllocator()};
    // 격자의 크기와 스트리밍 값이 다른 칸이 한 번호에 여럿일 수 있다.
    HashMap<Place, Array<ObjectHandle>, PlaceHash> cells_{FoliageAllocator()};
};

} // namespace rocks
