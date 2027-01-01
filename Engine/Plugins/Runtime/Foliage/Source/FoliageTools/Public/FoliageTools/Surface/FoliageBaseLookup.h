#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <Core/Containers/HashMap.h>
#include <Core/Hash/TypeHash.h>
#include <Core/Result.h>
#include <FoliageTools/Search/FoliageInstanceKey.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class World;

// 놓인 식생의 바닥을 찾는다(Docs/Design/Foliage 9.5절). 바닥마다 한 번만 찾고 기억하므로 획 하나나
// 명령 하나마다 새로 만든다. 오래 쥐면 그사이 지운 바닥을 모른다.
//
// 사용 예:
//   FoliageBaseLookup bases(world);
//   auto base = bases.Find(key);
//   if (base && !base.Value().IsNull()) { ... } // base.Value()는 컴포넌트다
//
// 수명: world를 빌린다. 스레드: World의 게임 스레드 전용이다.
class ROCKS_FOLIAGETOOLS_API FoliageBaseLookup {
public:
    explicit FoliageBaseLookup(World& world) noexcept;

    FoliageBaseLookup(const FoliageBaseLookup&) = delete;
    FoliageBaseLookup& operator=(const FoliageBaseLookup&) = delete;

    // key의 식생이 놓인 바닥의 컴포넌트다. 식생이나 바닥이 없거나 바닥을 찾지 못하면 null이다.
    // 오류: 칸이 없음(World::With의 오류), 할당 실패.
    Result<ObjectHandle> Find(const FoliageInstanceKey& key) noexcept;

private:
    struct BaseKey {
        ObjectHandle cell;
        uint32 base = 0;

        bool operator==(const BaseKey&) const noexcept = default;
    };

    struct BaseKeyHash {
        uint64 operator()(const BaseKey& key) const noexcept {
            return HashCombine(Hash<ObjectHandle>{}(key.cell), key.base);
        }
    };

    World* world_;
    HashMap<BaseKey, ObjectHandle, BaseKeyHash> known_;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
