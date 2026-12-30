#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks::pose_retarget_fixture {

// 시험용 정의의 CreateStep이 하는 일이다.
ROCKS_ENUM()
enum class TestStepCreation : uint8 {
    Works,
    // Unsupported 오류를 준다.
    Fails,
    // 빈 포인터를 준다.
    GivesNothing,
};

} // namespace rocks::pose_retarget_fixture
