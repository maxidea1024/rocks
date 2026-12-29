#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/Name.h>
#include <IkRig/IkRigChain.h>
#include <PoseRetarget/RetargetPose.h>

namespace rocks {

// 한쪽 뼈대에 적은 것이다. 본은 이름으로만 적어 본 이름이 같은 여러 메시에 연결한다.
struct RetargetRig {
    explicit RetargetRig(Allocator& allocator) noexcept : chains(allocator), pose(allocator) {
    }

    Array<IkRigChain> chains;
    Name pelvisBone;
    Name rootBone;
    // 쓸 리타깃 pose다. 비어 있으면 메시의 기준 pose다.
    RetargetPose pose;
};

} // namespace rocks
