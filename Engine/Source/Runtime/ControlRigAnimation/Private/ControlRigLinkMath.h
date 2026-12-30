#pragma once

#include <ControlRigAnimation/ControlRigLinkSpace.h>
#include <Core/Math/Transform.h>

// ControlRigLink의 두 쪽 자리를 바꾸는 계산이다(Docs/Design/ControlRig 12.2절). 축마다 크기가
// 다르거나 거울인 자리에서는 찌그러짐(shear)을 버린다.
namespace rocks::detail {

// 입력: 요소가 놓일 rig 기준의 자리다. place는 space가 World면 컴포넌트의 World 자리이고,
// Component면 붙은 곳(인스턴스면 메시) 기준의 자리다. rigToWorld의 크기는 0이 아니어야 한다.
ROCKS_CONTROLRIGANIMATION_API Transform3d ElementPlaceFrom(const Transform3d& place,
                                                           const Transform3d& offset,
                                                           const Transform3d& rigToWorld,
                                                           ControlRigLinkSpace space) noexcept;

// 출력: 컴포넌트가 놓일 자리다. element는 요소의 rig 기준 자리이고, 결과의 기준은 위의 place와
// 같다.
ROCKS_CONTROLRIGANIMATION_API Transform3d ComponentPlaceFrom(const Transform3d& element,
                                                             const Transform3d& offset,
                                                             const Transform3d& rigToWorld,
                                                             ControlRigLinkSpace space) noexcept;

} // namespace rocks::detail
