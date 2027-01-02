#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/UniqueName.h>

// name 칸이 있는 줄의 목록을 이름으로 다루는 도우미다.
namespace rocks::retarget_edit_detail {

// name인 첫 줄의 번호다. 이름이 비었거나 없으면 IndexNone이다.
template <class Item>
usize FindNamed(const Array<Item>& items, Name name) noexcept {
    for (usize index = 0; !name.IsNone() && index < items.Size(); ++index) {
        if (items[index].name == name) {
            return index;
        }
    }

    return IndexNone;
}

// items에서 쓰지 않는 이름이다. 오류: ChooseUniqueName과 같다.
template <class Item>
Result<Name> ChooseItemName(const Array<Item>& items, StringView text, NamePool& names) noexcept {
    return ChooseUniqueName(text, names, items.GetAllocator(), [&](Name name) noexcept {
        return FindNamed(items, name) != IndexNone;
    });
}

// index번째 줄에 to라는 이름을 줄 수 있는지다. 오류: NotFound(없는 줄), InvalidArgument(빈 이름),
// AlreadyExists(다른 줄이 쓰는 이름).
template <class Item>
Result<void> CheckNewName(const Array<Item>& items, usize index, Name to) noexcept {
    if (index >= items.Size()) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (to.IsNone()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (usize other = 0; other < items.Size(); ++other) {
        if (other != index && items[other].name == to) {
            return Result<void>::Failure(ErrorCode::AlreadyExists);
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::retarget_edit_detail
