#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Guid.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Foliage/FoliageAllocator.h>
#include <Object/ObjectHandle.h>

#include "FoliageDisplayCell.h"

namespace rocks {

class World;

// 식생으로 놓은 Actor(FoliageCellComponent::Actors)를 편집 World에서 찾아 Outliner에서 빼고,
// Actor에서 그 식생을 찾게 한다(Docs/Design/Foliage 9.9절). 표에서 빠진 Actor는 보통 Actor로
// 돌아간다.
//
// 스레드: World의 게임 스레드 전용이다.
class FoliageActorLinks {
public:
    // 식생 하나의 자리다.
    struct Place {
        // FoliageCellComponent다.
        ObjectHandle cell;
        uint32 block = 0;
        uint32 id = 0;
    };

    // 칸이 등록되거나 등록을 풀었다. 다음 Sync가 다시 만든다.
    void Invalidate() noexcept {
        isStale_ = true;
    }

    // 칸의 표나 World의 Actor가 바뀌었으면 다시 만든다. 할당에 실패하면 앞의 것을 두고 다음에
    // 다시 한다.
    void Sync(World& world, Span<const UniquePtr<FoliageDisplayCell>> cells) noexcept;

    // 표에서 빠져도 Release까지 Outliner에 나오지 않게 한다. 오류: 할당 실패.
    Result<void> Hold(ObjectHandle actor) noexcept;
    void Release(ObjectHandle actor) noexcept;

    // actor로 놓은 식생이다. 아니면 null이다.
    const Place* Find(ObjectHandle actor) const noexcept {
        return places_.Find(actor);
    }

private:
    // 표의 줄 하나다. 칸을 빌린 동안에는 Actor를 찾지 않는다.
    struct Row {
        Place place;
        Guid actor{};
    };

    Result<void> ReadRows(World& world, const FoliageDisplayCell& cell) noexcept;

    HashMap<ObjectHandle, Place> places_{FoliageAllocator()};
    // 잡고 있는 Actor와, 놓아서 다음 Sync가 뺄 것인지다.
    HashMap<ObjectHandle, bool> held_{FoliageAllocator()};
    Array<Row> rows_{FoliageAllocator()};
    uint64 seenActors_ = 0;
    uint64 seenRevision_ = 0;
    bool isStale_ = false;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
