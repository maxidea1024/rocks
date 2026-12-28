#pragma once

#include <ControlRig/RigValueType.h>

namespace rocks::rig_nodes {

// type의 두 값이 같은지다(Docs/Design/ControlRig 10.1절). 수는 정확히 견주고 -0과 0은 같다. NaN은
// 무엇과도 같지 않다. 요소는 종류와 이름만 본다. 부호만 다른 사원수는 같은 회전이지만 다르다.
bool AreRigValuesEqual(RigValueType type, const void* left, const void* right) noexcept;

} // namespace rocks::rig_nodes
