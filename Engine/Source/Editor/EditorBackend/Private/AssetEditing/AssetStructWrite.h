#pragma once

#include "AssetStructRow.h"

#include <Object/InstancedStruct.h>

namespace rocks::editor::detail {

// 에셋에 쓸 줄 하나다.
struct AssetStructWrite {
    explicit AssetStructWrite(Allocator& allocator) noexcept : bytes(allocator) {
    }

    // 보이는 줄의 번호다.
    usize entry = 0;
    Array<uint8> bytes;
    AssetStructRow row;
    // bytes를 읽은 값이다. 에셋에 넣으면 옛 값이 들어온다.
    InstancedStruct<> value;
    bool isWritten = false;
};

} // namespace rocks::editor::detail
