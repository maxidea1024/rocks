#pragma once

#include "../IkRigSelection.h"

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>

namespace rocks::editor {

class IkRigSnapshot;

// Hierarchy 탭에서 본이 아닌 행의 번호다(Docs/Design/IkRig 6.10절). 목표와 설정마다 하나씩 나눠
// 준다. 이름이 바뀐 목표는 번호를 그대로 가지므로 고른 것과 펼친 것이 남는다.
//
// 사용 예(에셋을 다시 읽은 뒤):
//   numbers.Follow(snapshot);
//   const auto number = numbers.Take({.kind = IkRigItemKind::Goal, .name = goal});
class IkRigTreeNumbers final {
public:
    explicit IkRigTreeNumbers(Allocator& allocator) noexcept
        : entries_(allocator), goals_(allocator) {
    }

    // 이름이 바뀐 것을 잇고 없어진 것의 번호를 버린다.
    void Follow(const IkRigSnapshot& snapshot) noexcept;
    // item의 번호다. 없으면 새로 준다. 0은 주지 않는다. 오류: 할당 실패.
    Result<uint32> Take(const IkRigItem& item) noexcept;
    // 준 번호가 없으면 0이다.
    uint32 Find(const IkRigItem& item) const noexcept;
    // 번호가 가리키는 것이다. 모르는 번호면 null이다. 다음 Follow나 Take까지 유효하다.
    const IkRigItem* ItemOf(uint32 number) const noexcept;

private:
    struct Entry {
        IkRigItem item;
        uint32 number = 0;
    };

    Array<Entry> entries_;
    // 마지막 Follow 때 에셋에 적힌 이름이다.
    Array<Name> goals_;
    uint32 last_ = 0;
};

} // namespace rocks::editor
