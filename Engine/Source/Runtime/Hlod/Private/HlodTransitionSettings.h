#pragma once

#include <Base/Types.h>

namespace rocks::detail {

// 전환 판정의 설정이다(CVar hlod.* — Docs/Design/Hlod 6.7절).
struct HlodTransitionSettings {
    // 거짓이면 모든 대신을 숨긴다.
    bool enabled = true;
    // 참이면 보통 셀이 올라와 있어도 덮인 것으로 보지 않는다. 대신만 보는 디버그용이다.
    bool ignoresSources = false;
    // 거짓이면 준비를 기다리지 않고 바로 바꾼다.
    bool waits = true;
    // 준비를 기다리는 상한이다.
    uint64 maxWaitNanoseconds = 2'000'000'000;
    // 올라온 셀의 준비를 한 프레임에 묻는 수의 상한이다.
    uint32 maxQueries = 256;
};

} // namespace rocks::detail
