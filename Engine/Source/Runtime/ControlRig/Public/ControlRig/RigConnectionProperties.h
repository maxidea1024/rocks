#pragma once

#include <Meta/Annotations.h>

namespace rocks {

// 커넥터가 이은 것을 읽는 노드의 속성이다(Docs/Design/ControlRig 18.9절).
ROCKS_STRUCT()
struct RigConnectionProperties {
    ROCKS_GENERATED_BODY()

    // 켜면 소켓 대신 소켓의 부모를 준다. 부모가 없는 소켓은 그대로다.
    ROCKS_PROPERTY(Edit, Category = "Connection", DisplayName = "Skip Socket")
    bool skipsSocket = false;
};

} // namespace rocks
