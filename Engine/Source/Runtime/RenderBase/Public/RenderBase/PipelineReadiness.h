#pragma once

#include <Base/Types.h>

namespace rocks::render {

// 미리 만들어 달라고 한 파이프라인의 상태다(PipelineCache::Readiness).
enum class PipelineReadiness : uint8 {
    // 캐시에 없다. 셰이더 집합이 바뀌었거나 메모리가 모자라 지워졌다. 필요하면 다시 요청한다.
    Missing,
    // 차례를 기다리거나 만드는 중이다.
    Pending,
    // FindOrCreate가 기다리지 않고 돌려준다.
    Ready,
    // 장치가 거절했다. 셰이더 코드가 바뀌거나 실패를 지울 때까지 다시 만들지 않는다.
    Failed
};

} // namespace rocks::render
