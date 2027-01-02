#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Text/StringView.h>

namespace rocks::ik_rig_edit_detail {

// 지은 이름이 넉넉히 들어가는 크기다.
inline constexpr usize ItemNameBytes = 128;

// 목록의 다른 항목이 name을 쓰는지다. ignored번째는 세지 않는다.
template <class Item>
bool IsNameTaken(Span<const Item> items, Name name, usize ignored) noexcept {
    for (usize index = 0; index < items.Size(); ++index) {
        if (index != ignored && items[index].name == name) {
            return true;
        }
    }

    return false;
}

// items에서 쓰지 않는 이름이다. text를 쓰고 있으면 `text_1`부터 번호를 센다. 이미 번호가 있으면 그
// 다음부터다. 오류: InvalidArgument(빈 글), pool의 오류, OutOfMemory.
template <class Item>
Result<Name> ChooseUniqueName(Span<const Item> items, StringView text, usize ignored,
                              NamePool& names, Allocator& allocator) noexcept {
    auto name = names.TryIntern(text);
    if (!name) {
        return name;
    }

    if (name.Value().IsNone()) {
        return Result<Name>::Failure(ErrorCode::InvalidArgument);
    }

    const NameTextParts parts = SplitNameText(text);
    int64 number = parts.HasNumber() ? parts.GetNumber() : 0;
    while (IsNameTaken(items, name.Value(), ignored)) {
        ++number;
        StringBuilder<ItemNameBytes> numbered(allocator);
        if (auto written = numbered.TryAppendFormat("{}_{}", parts.base, number); !written) {
            return Result<Name>::Failure(written.Error());
        }

        name = names.TryIntern(numbered.View());
        if (!name) {
            return name;
        }
    }

    return name;
}

// 대소문자만 다른 이름은 다른 글이다. Name의 비교는 대소문자를 가리지 않는다.
inline bool IsSameText(Name left, Name right) noexcept {
    return left == right && left.displayId == right.displayId;
}

} // namespace rocks::ik_rig_edit_detail
