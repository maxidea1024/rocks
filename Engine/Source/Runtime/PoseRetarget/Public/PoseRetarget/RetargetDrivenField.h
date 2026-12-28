#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Text/Name.h>
#include <Core/Text/String.h>
#include <PoseRetarget/RetargetDrivenSource.h>

namespace rocks {

// 매 프레임 값을 받는 숫자나 참·거짓 하나다. 벡터와 회전은 성분마다 하나씩이다.
struct RetargetDrivenField {
    explicit RetargetDrivenField(Allocator& allocator) noexcept : field(allocator) {
    }

    // 비어 있지 않으면 settings.chains에서 이 사슬의 줄에 있는 칸이다.
    Name chain;
    // 칸의 경로다. chain이 있으면 줄에서, 없으면 step의 정의에서 시작한다. 예: alpha,
    // settings.alpha, settings.localOffset.z.
    String field;
    RetargetDrivenSource source;
};

} // namespace rocks
