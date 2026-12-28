#pragma once

#include <Core/Containers/Array.h>
#include <Core/Math/Transform.h>
#include <Core/Memory/Allocator.h>
#include <PoseRetarget/RetargetStepWork.h>

namespace rocks {

// 루트 모션 step의 작업 메모리다.
class RootMotionWork final : public RetargetStepWork {
public:
    explicit RootMotionWork(Allocator& allocator) noexcept : held(allocator) {
    }

    // 제자리에 둘 본의, 루트를 옮기기 앞의 변환이다.
    Array<Transform3d> held;
};

} // namespace rocks
