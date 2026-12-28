#pragma once

#include "RigElementWriter.h"

#include <Base/Types.h>
#include <ControlRig/RigHierarchy.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Rotator.h>
#include <Core/Math/Transform.h>

namespace rocks::rig_nodes {

// 여러 요소를 쓰는 노드가 정한 쓰기 하나다(Docs/Design/ControlRig 9.3절). 쓰기 전에 목표를 모두
// 정한다. 하나씩 읽고 쓰면 부모를 따라 이미 움직인 자식을 다시 섞는다.
struct RigTransformWrite {
    Transform3d target;
    // 자세를 되돌리는 노드만 쓴다.
    Rotator<double> angles;
    uint32 element = 0;
    // 목록에서의 번호다.
    uint32 item = 0;
    uint32 rank = 0;
};

// 같은 요소가 여럿이면 목록의 뒤의 것만 앞으로 모은다. 남은 수를 돌려준다.
uint32 KeepLastWrites(Span<RigTransformWrite> writes) noexcept;

// 따르는 모든 부모가 자식보다 앞서게 한다. 같은 요소는 하나뿐이어야 한다.
void SortWrites(const RigHierarchy& hierarchy, RigPoseKind pose,
                Span<RigTransformWrite> writes) noexcept;

// 정한 것을 writer의 자세마다 부모부터 쓴다. 같은 요소가 여럿이면 목록의 뒤의 것만 쓴다. writes의
// 차례는 바뀐다.
void WriteAll(const RigHierarchy& hierarchy, const RigElementWriter& writer,
              Span<RigTransformWrite> writes) noexcept;

} // namespace rocks::rig_nodes
