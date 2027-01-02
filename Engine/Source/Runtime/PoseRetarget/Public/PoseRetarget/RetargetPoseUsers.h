#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/Name.h>

namespace rocks {

// 리타깃 pose 하나를 쓰는 곳이다(FindRetargetPoseUsers).
struct RetargetPoseUsers {
    explicit RetargetPoseUsers(Allocator& allocator) noexcept
        : steps(allocator), profiles(allocator) {
    }

    // 에셋이 고른 pose다.
    bool isSelected = false;
    // 이 pose를 적은 step의 이름이다.
    Array<Name> steps;
    // 이 pose를 고르거나, step의 값으로 적은 프로필의 이름이다. 켜지 않은 것도 든다.
    Array<Name> profiles;
};

} // namespace rocks
