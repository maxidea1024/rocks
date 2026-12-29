#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>

namespace rocks {

// 조립 rig의 모듈이 도는 차례를 order에 담는다(Docs/Design/ControlRig 18.5절): 부모가 앞이고,
// 부모가 같으면 목록의 차례다. 한 모듈의 자손은 그 바로 뒤에 이어진다. order의 앞 내용은 지운다.
//
// parents는 목록의 모듈마다 부모의 번호이고 뿌리면 RigHierarchy::NoModule이다. 서로를 부모로 삼는
// 것들은 그중 목록에서 앞선 것 하나를 뿌리로 바꾸고 cycles에 더한다. 오류: OutOfMemory.
ROCKS_CONTROLRIG_API Result<void> OrderControlRigModules(Span<uint32> parents, Array<uint32>& order,
                                                         Array<uint32>& cycles) noexcept;

// 전체 이름의 앞에 붙은 모듈의 이름이다. 붙은 것이 없으면 비어 있다. 예: arm_l/hand면 arm_l이다.
// 메시의 본에는 '/'가 든 이름이 있을 수 있으므로, 조립 rig의 요소가 아닌 것에만 쓴다.
ROCKS_CONTROLRIG_API StringView RigModuleNameOf(StringView fullName) noexcept;

} // namespace rocks
