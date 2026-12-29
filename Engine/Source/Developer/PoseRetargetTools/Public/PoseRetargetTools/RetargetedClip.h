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
    // 옮긴 이동이 틀 때 사라지는 첫 본이다. 뼈대에서 이동 방식이 BoneTranslationRetarget::Skeleton
    // 이라 이동 트랙을 쓰지 않는다. 없으면 비어 있다.
    Name lostTranslation;
};

} // namespace rocks
