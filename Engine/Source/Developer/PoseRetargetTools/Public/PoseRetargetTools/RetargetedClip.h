#pragma once

#include <Animation/ClipSource.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/Name.h>
#include <PoseRetarget/RetargetResult.h>

namespace rocks {

// RetargetClip의 결과다(Docs/Design/PoseRetarget 6.2절).
struct RetargetedClip {
    explicit RetargetedClip(Allocator& allocator) noexcept : source(allocator) {
    }

    // 대상 뼈대의 본 트랙이다. 트랙의 차례는 대상 메시의 본 차례다.
    ClipSource source;
    // 프레임마다의 결과에서 까닭마다 처음 생긴 것이다.
    RetargetResult issues;
};

} // namespace rocks
