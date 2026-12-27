#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 전신 솔버가 맨 위 본을 다루는 방법이다(UE EPBIKRootBehavior).
ROCKS_ENUM()
enum class FullBodyIkRootBehavior : uint8 {
    // 풀기 전에 몸 전체를 목표들이 간 쪽으로 옮긴다. 멀리 뻗을 때 빨리 모인다.
    PrePull,
    // 입력 pose의 자리에 붙들어 둔다. 몸의 일부만 풀 때 쓴다.
    PinToInput,
    // 다른 본과 같이 다룬다.
    Free,
};

} // namespace rocks
