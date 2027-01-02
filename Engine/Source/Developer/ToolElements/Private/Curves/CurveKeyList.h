#pragma once

#include <Core/Containers/Array.h>
#include <Core/Text/String.h>
#include <ToolElements/Curves/CurveKeyView.h>

namespace rocks::ui {

// 곡선 하나에서 떼어 낸 키와 그 곡선의 이름이다. 키는 시간 순서이고 핸들은 쓰지 않는다.
struct CurveKeyList {
    explicit CurveKeyList(Allocator& allocator) noexcept : name(allocator), keys(allocator) {
    }

    String name;
    Array<CurveKeyView> keys;
};

} // namespace rocks::ui
