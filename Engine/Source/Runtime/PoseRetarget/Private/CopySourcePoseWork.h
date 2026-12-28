#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <PoseRetarget/RetargetStepWork.h>

namespace rocks {

// 원본의 pose를 복사하는 step의 작업 메모리다. 가장 큰 가지에 맞춘 크기다.
class CopySourcePoseWork final : public RetargetStepWork {
public:
    explicit CopySourcePoseWork(Allocator& allocator) noexcept
        : bones(allocator), places(allocator), positions(allocator), rotations(allocator) {
    }

    // 이번 pose에 있는 본만 앞에서부터 담는다. 셋은 같은 차례다.
    Array<uint32> bones;
    // 가지의 본마다, 위의 셋에서의 번호다.
    Array<usize> places;
    Array<Vec3d> positions;
    Array<Quatd> rotations;
};

} // namespace rocks
