#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>

namespace rocks {

// SolveLimb이 쓰는 작업 메모리다. 값은 부르는 사이에 이어지지 않는다.
struct LimbIkScratch {
    explicit LimbIkScratch(Allocator& allocator) noexcept
        : lengths(allocator), planes(allocator), forward(allocator), backward(allocator),
          settled(allocator) {
    }

    // 관절 jointCount개까지 할당 없이 풀게 한다. 오류: OutOfMemory.
    ROCKS_IKRIG_API Result<void> Reserve(usize jointCount) noexcept;

    // 앞 관절까지의 길이다(0번은 0).
    Array<double> lengths;
    // 각도 제한에서 관절이 도는 축이다.
    Array<Vec3d> planes;
    // 앞뒤로 당긴 결과다.
    Array<Vec3d> forward;
    Array<Vec3d> backward;
    // 뼈의 길이를 맞춘 사슬이다.
    Array<Vec3d> settled;
};

} // namespace rocks
