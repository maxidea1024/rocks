#pragma once

#include <Base/Types.h>

namespace rocks::material {

// 입력 수가 변하는 사용자 출력에서 연결이 없는 핀의 처리다(Docs/Design/Terrain 14.6.1절).
enum class MaterialCustomOutputMissing : uint8 {
    // "Input missing" 오류다.
    Error = 0,
    // 0을 내는 함수를 만든다.
    Zero = 1,
    // 함수를 만들지 않는다. 다른 핀의 출력 번호는 그대로다.
    Skip = 2
};

} // namespace rocks::material
