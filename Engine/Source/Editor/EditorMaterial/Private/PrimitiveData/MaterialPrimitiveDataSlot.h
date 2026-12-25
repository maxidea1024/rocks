#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Text/String.h>

namespace rocks::editor {

// 머티리얼의 파라미터 하나가 읽는 custom primitive data의 칸이다(Docs/Design/MaterialEditor 13.6절
// MED83). Vector Parameter는 칸이 넷이다.
struct MaterialPrimitiveDataSlot {
    explicit MaterialPrimitiveDataSlot(Allocator& allocator) noexcept : name(allocator) {
    }

    int32 index = 0;
    // 파라미터의 이름이다. Vector의 칸은 뒤에 ".r"·".g"·".b"·".a"가 붙는다.
    String name;
    // 이 번호의 기본값이다(같은 번호를 읽는 줄은 모두 같다).
    float defaultValue = 0.0f;
    // 이름이 다른 줄이 같은 번호를 읽는다.
    bool isOverlapping = false;
    // 컴포넌트가 가질 수 있는 번호(0–35) 밖이라 값을 줄 수 없다.
    bool isOutOfRange = false;
};

} // namespace rocks::editor
