#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <Core/Containers/HashMap.h>
#include <Core/Hash/TypeHash.h>
#include <Core/Math/Transform.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Foliage/FoliageAllocator.h>
#include <Object/ObjectHandle.h>

namespace rocks {

struct FoliageSurfaceBase;
class World;

// 칸의 바닥 표에서 바닥의 번호를 찾고 기억한다. 식생을 많이 놓는 명령이 쓴다. 칸과 바닥마다 마지막
// 답 하나를 기억하므로, 그사이 칸의 바닥 표를 정리하면(FoliageCleanup) 새로 만든다.
//
// 수명: world를 빌린다. 스레드: World의 게임 스레드 전용이다.
class FoliageBaseNumbers {
public:
    explicit FoliageBaseNumbers(World& world) noexcept : world_(&world) {
    }

    // base의 번호다. 표에 없으면 비움이고, base가 비었으면 FoliageInstance::NoBase다. level은 칸의
    // Level이다. 오류: 칸이 없음, MakeFoliageBaseRef의 오류, 할당 실패.
    Result<Optional<uint32>> Find(ObjectHandle cell, ObjectHandle level,
                                  const FoliageSurfaceBase& base) noexcept;

    // 같지만 없으면 표에 더한다.
    Result<uint32> FindOrAdd(ObjectHandle cell, ObjectHandle level,
                             const FoliageSurfaceBase& base) noexcept;

private:
    struct Key {
        ObjectHandle cell;
        ObjectHandle component;

        bool operator==(const Key&) const noexcept = default;
    };

    struct KeyHash {
        uint64 operator()(const Key& key) const noexcept {
            return HashCombine(Hash<ObjectHandle>{}(key.cell), Hash<ObjectHandle>{}(key.component));
        }
    };

    struct Known {
        Transform worldTransform;
        uint32 number = 0;
    };

    const Known* FindKnown(ObjectHandle cell, const FoliageSurfaceBase& base) const noexcept;
    Result<void> Remember(ObjectHandle cell, const FoliageSurfaceBase& base,
                          uint32 number) noexcept;

    World* world_;
    HashMap<Key, Known, KeyHash> known_{FoliageAllocator()};
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
