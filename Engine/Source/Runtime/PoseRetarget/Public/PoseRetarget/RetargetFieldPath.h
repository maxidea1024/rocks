#pragma once

#include <Base/NumericLimits.h>
#include <Base/Types.h>
#include <Core/Text/StringView.h>

namespace rocks {

// 검사하는 칸의 자리다(RetargetValidateContext). {"settings.startBone"}이나, 목록의 항목이면
// {"settings.pins", index, "to"}로 적는다. 글자는 부르는 동안만 있으면 된다.
struct RetargetFieldPath {
    static constexpr usize NoItem = NumericLimits<usize>::Max();

    RetargetFieldPath(StringView fieldName) noexcept : field(fieldName) {
    }

    RetargetFieldPath(const char* fieldName) noexcept : field(fieldName) {
    }

    RetargetFieldPath(StringView listName, usize index, StringView itemFieldName = {}) noexcept
        : field(listName), item(index), itemField(itemFieldName) {
    }

    StringView field;
    usize item = NoItem;
    StringView itemField;
};

} // namespace rocks
