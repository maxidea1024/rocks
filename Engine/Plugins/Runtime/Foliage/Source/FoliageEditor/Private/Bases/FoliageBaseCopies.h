#pragma once

#include "FoliageBaseCell.h"
#include "FoliageBaseStart.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Result.h>
#include <EditorBackend/Transactions/CopiedObject.h>
#include <Foliage/FoliageAllocator.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class World;

namespace editor {

class TransactionHistory;

} // namespace editor

// 열린 Transaction에서 바닥을 복제한 컴포넌트를 찾는다(Docs/Design/Foliage 12.7절).
//
// 사용 예:
//   FoliageBaseCopies copies(world);
//   if (auto read = copies.Read(history); !read) { return read; }
//   Array<ObjectHandle> found(FoliageAllocator());
//   auto searched = copies.Find(cell, base, found);
//
// 스레드: World의 게임 스레드 전용이다.
class FoliageBaseCopies {
public:
    // world는 이것보다 오래 산다.
    explicit FoliageBaseCopies(World& world) noexcept : world_(world) {
    }

    // 짝을 읽는다. 한 번만 부른다. 오류: 할당 실패.
    Result<void> Read(const editor::TransactionHistory& history) noexcept;

    bool IsEmpty() const noexcept {
        return pairs_.IsEmpty();
    }

    // base의 살아 있는 사본을 모두 out에 담는다. 사본의 사본도 든다. 스크립트의 생성 함수가 만든
    // 바닥은 복제되지 않으므로, 복제한 액터에서 이름이 같은 것을 찾는다. cell은 base의 칸이다.
    // 오류: 할당 실패.
    Result<void> Find(const FoliageBaseCell& cell, const FoliageBaseStart& base,
                      Array<ObjectHandle>& out) const noexcept;

private:
    // 바닥이거나 그 사본인 컴포넌트와 소유 액터다. 지워졌으면 액터는 알 때만 있다.
    struct Place {
        ObjectHandle component;
        ObjectHandle owner;
    };

    struct Pair {
        ObjectHandle copy;
        // 원본이 같은 다음 짝이다. 없으면 pairs_의 수다.
        usize next = 0;
    };

    // 원본이 source인 첫 짝이다. 없으면 pairs_의 수다.
    usize FirstOf(ObjectHandle source) const noexcept;

    World& world_;
    Array<Pair> pairs_{FoliageAllocator()};
    HashMap<ObjectHandle, usize> firsts_{FoliageAllocator()};
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
