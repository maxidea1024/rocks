#pragma once

#include "FullBodyIkBody.h"
#include "FullBodyIkPin.h"

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <IkRig/IkSolverWork.h>

namespace rocks {

// 전신 솔버의 작업 메모리다. 프레임 사이에 기억하는 것은 없다.
class FullBodyIkWork final : public IkSolverWork {
public:
    explicit FullBodyIkWork(Allocator& allocator) noexcept
        : bodies(allocator), pins(allocator), points(allocator), movedPoints(allocator),
          positions(allocator), rotations(allocator), isMoved(allocator), bones(allocator) {
    }

    Result<void> Reserve(usize bodyCount, usize targetCount, usize nodeCount) noexcept;

    Array<FullBodyIkBody> bodies;
    Array<FullBodyIkPin> pins;
    // 목표들이 있던 자리와 갈 자리다.
    Array<Vec3d> points;
    Array<Vec3d> movedPoints;
    // 노드마다의 자세다. 풀고 나면 pose에 한꺼번에 놓을 것을 앞으로 모은다.
    Array<Vec3d> positions;
    Array<Quatd> rotations;
    Array<bool> isMoved;
    // pose에 놓을 본이다.
    Array<uint32> bones;
};

} // namespace rocks
