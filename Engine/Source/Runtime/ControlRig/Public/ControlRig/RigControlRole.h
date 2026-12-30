#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 컨트롤의 쓰임이다(UE ERigControlAnimationType).
ROCKS_ENUM()
enum class RigControlRole : uint8 {
    // 움직이고 키를 넣는 컨트롤이다.
    Animated,
    // 값만 있고 자리가 없는 채널이다. 부모 컨트롤 아래에 보이고 부모를 바꿀 수 없다.
    Channel,
    // 다른 컨트롤을 대신 움직인다. 키를 넣지 않는다.
    Proxy,
    // 보기만 한다. 고를 수 없다.
    Display
};

} // namespace rocks
