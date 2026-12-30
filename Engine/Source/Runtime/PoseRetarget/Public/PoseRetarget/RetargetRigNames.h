#pragma once

#include <Core/Containers/Span.h>
#include <Core/Text/Name.h>

namespace rocks {

// step의 칸과 견줄 rig 하나의 이름이다(RetargetValidateContext).
struct RetargetRigNames {
    Span<const Name> chains;
    Name pelvisBone;
    Name rootBone;
    // 거짓이면 rig를 고르지 않았거나 읽지 못한다. 위의 이름과 견주지 않는다.
    bool isRead = false;
};

} // namespace rocks
