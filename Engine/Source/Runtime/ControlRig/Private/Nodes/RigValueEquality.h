#pragma once

#include <ControlRig/RigNodeContext.h>
#include <ControlRig/RigValueType.h>

namespace rocks::rig_nodes {

// type의 두 값이 같은지다(Docs/Design/ControlRig 10.1절). 수는 정확히 견주고 -0과 0은 같다. NaN은
// 무엇과도 같지 않다. 요소는 종류와 이름만 본다. 조립 rig의 모듈에서는
// 짧은 이름과 커넥터를 풀어서 견준다(18.3절). 부호만 다른 사원수는 같은 회전이지만 다르다.
bool AreRigValuesEqual(const RigNodeContext& context, RigValueType type, const void* left,
                       const void* right) noexcept;

} // namespace rocks::rig_nodes
