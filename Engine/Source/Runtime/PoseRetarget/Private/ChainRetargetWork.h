#pragma once

#include <Core/Containers/Array.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Transform.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <PoseRetarget/RetargetStepWork.h>

namespace rocks {

// 사슬 step의 작업 메모리다. 가장 긴 사슬에 맞춘 크기다.
class ChainRetargetWork final : public RetargetStepWork {
public:
    explicit ChainRetargetWork(Allocator& allocator) noexcept
        : moved(allocator), line(allocator), made(allocator), positions(allocator),
          rotations(allocator) {
    }

    // 대상의 부모에 옮겨 붙인 원본 사슬과, 그 자리들이다.
    Array<Transform3d> moved;
    Array<Vec3d> line;
    // 새로 만든 대상 사슬의 component 변환이다.
    Array<Transform3d> made;
    // IkPose에 넘길 made의 자리와 회전이다.
    Array<Vec3d> positions;
    Array<Quatd> rotations;
};

} // namespace rocks
