#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <PoseRetarget/RetargetStepWork.h>

namespace rocks {

// 본 여럿을 IkPose::MoveBones로 옮기는 step의 작업 메모리다.
class ChainMoveWork final : public RetargetStepWork {
public:
    explicit ChainMoveWork(Allocator& allocator) noexcept
        : positions(allocator), rotations(allocator) {
    }

    // count는 한 번에 옮기는 본의 가장 큰 수다. 오류: OutOfMemory.
    static Result<UniquePtr<RetargetStepWork>> Make(usize count, Allocator& allocator) noexcept;

    Array<Vec3d> positions;
    Array<Quatd> rotations;
};

} // namespace rocks
