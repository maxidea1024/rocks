#pragma once

#include "FoliageSelectionChange.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Foliage/FoliageAllocator.h>
#include <FoliageTools/Edit/FoliageKeyChange.h>
#include <FoliageTools/Search/FoliageInstanceKey.h>

namespace rocks {

class World;

// 고른 식생의 집합이다(Docs/Design/Foliage 11.4절). 한 번 만들면 바뀌지 않고 복사가 싸다. 되돌리기
// 단계가 앞뒤의 집합을 갖고 있어도 목록은 하나다. 지금 없는 식생의 번호도 갖는다. 지운 것을
// 되돌리면 다시 골라져 있다.
//
// 사용 예:
//   auto picked = selection.Combine(Span<const FoliageInstanceKey>(&key, 1),
//                                   FoliageSelectionChange::Toggle);
//   Array<FoliageInstanceKey> present(FoliageAllocator());
//   auto listed = picked.Value().AppendPresent(world, present); // 실제로 고칠 것
//
// 스레드: 만든 뒤에는 읽기만 하므로 어디서든 읽을 수 있다. AppendPresent와 HasPresent는 게임 스레드
// 전용이다.
class FoliageSelection {
public:
    // 빈 집합이다.
    FoliageSelection() noexcept = default;

    // keys의 집합이다. 겹친 것은 하나로 한다. 오류: 할당 실패.
    static Result<FoliageSelection> Make(Span<const FoliageInstanceKey> keys) noexcept;

    // 칸, 묶음, 식생 번호의 차례다. 이 집합의 복사가 하나라도 남은 동안 유효하다.
    Span<const FoliageInstanceKey> Keys() const noexcept {
        return list_ ? list_->keys.View() : Span<const FoliageInstanceKey>();
    }

    usize Count() const noexcept {
        return Keys().Size();
    }

    bool IsEmpty() const noexcept {
        return Keys().IsEmpty();
    }

    bool Contains(const FoliageInstanceKey& key) const noexcept;

    // keys를 change대로 섞은 집합이다. 오류: 할당 실패.
    Result<FoliageSelection> Combine(Span<const FoliageInstanceKey> keys,
                                     FoliageSelectionChange change) const noexcept;

    // 번호가 바뀐 식생(FoliageInstanceEdit::Finish)을 새 번호로 바꾼 집합이다. 고르지 않은 식생의
    // 변경은 지나간다. 오류: 할당 실패.
    Result<FoliageSelection> Renamed(Span<const FoliageKeyChange> changes) const noexcept;

    // 고른 것 가운데 지금 world에 있는 식생을 out 뒤에 붙인다. 오류: 할당 실패.
    Result<void> AppendPresent(World& world, Array<FoliageInstanceKey>& out) const noexcept;
    // 그런 식생이 하나라도 있는지다. 단추가 프레임마다 묻는다. 첫 것을 찾으면 멈춘다.
    bool HasPresent(World& world) const noexcept;

    bool operator==(const FoliageSelection& other) const noexcept;

private:
    struct List {
        Array<FoliageInstanceKey> keys{FoliageAllocator()};
    };

    // keys는 정렬했고 겹친 것이 없다.
    static Result<FoliageSelection> MakeSorted(Array<FoliageInstanceKey>&& keys) noexcept;

    // 비었으면 null이다.
    SharedPtr<List> list_;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
