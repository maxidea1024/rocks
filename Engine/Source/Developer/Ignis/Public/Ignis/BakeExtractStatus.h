#pragma once

#include <Base/Types.h>

namespace rocks {

// 굽기 장면 추출의 결과 상태다(Docs/Design/Ignis 14.8.4절).
enum class BakeExtractStatus : uint8 {
    // 장면을 만들었다. 굽기를 시작할 수 있다.
    Ok,
    // WorldSettings의 forceNoPrecomputedLighting이 참이다. 굽지 않는다(Info IGN027).
    Disabled,
    // Error 진단이 하나라도 있다. 굽지 않는다(4.6절). 진단은 모두 모았다.
    Blocked,
};

} // namespace rocks
