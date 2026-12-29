#pragma once

#include "ControlRigBlendBase.h"
#include "ControlRigElementValue.h"
#include "ControlRigSolvedInput.h"

#include <Base/NumericLimits.h>
#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Transform.h>

namespace rocks {

class RigHierarchy;

namespace detail {

// 요소 하나에 넣을 자리다.
struct ControlRigElementInput {
    static constexpr uint32 NoLink = NumericLimits<uint32>::Max();

    uint32 element = 0;
    // rig 기준이다.
    Transform3d target;
    // 0과 1 사이다. 0이면 바탕으로 되돌리기만 한다.
    float weight = 1.0f;
    // null이면 바탕을 기억하지 않는다. weight가 1이어야 한다.
    ControlRigBlendBase<ControlRigElementValue>* base = nullptr;
    // 부르는 쪽이 쓴다: 마지막 풀이의 기억이다.
    ControlRigSolvedInput* solved = nullptr;
    // 아래는 WriteRigInputs가 쓴다.
    uint32 rank = 0;
    // 쓸 수 없는 자리다: 유한하지 않거나 회전의 길이가 0이다.
    bool isRefused = false;
    // 부르는 쪽이 쓰는 번호다. 어느 잇기에서 왔는지다.
    uint32 link = NoLink;
    uint32 meshLink = NoLink;
};

// 모든 요소를 바탕으로 되돌린 뒤 부모부터 놓는다(Docs/Design/ControlRig 12.3절의 5). 놓지 않은
// 자식은 따라간다. 같은 요소가 둘 있으면 안 된다. inputs의 차례를 바꾼다. 할당하지 않는다.
ROCKS_CONTROLRIGANIMATION_API void WriteRigInputs(RigHierarchy& rig,
                                                  Span<ControlRigElementInput> inputs) noexcept;

} // namespace detail
} // namespace rocks
