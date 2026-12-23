#pragma once

#include "StreamingDebugDraw.h"

#include <Base/Types.h>
#include <Core/Result.h>
#include <WorldStreaming/StreamingPerformance.h>

namespace rocks {

class World;

namespace config {
class ConfigContext;
} // namespace config

// 콘솔 영역 world_streaming과 이 모듈의 CVar를 등록한다(Docs/Design/WorldStreaming 4.5·4.6절). 같은
// 문맥에 두 번 불러도 된다.
Result<void> RegisterWorldStreamingConfig(config::ConfigContext& context) noexcept;

// world에서 지금 쓰는 한도다. 설정 문맥이 없는 World는 CVar의 기본값이다.
struct WorldStreamingLimits {
    // 동시에 준비하는 셀 수다. 0이면 한도가 없다.
    uint32 maxLoadingCells = 0;
    // 프레임마다 준비와 편입에 쓰는 시간이다. 0이면 한도가 없다.
    uint64 frameNanoseconds = 0;
    StreamingPerformanceLimits performance;
    // 참이면 늦은 셀 때문에 기다릴 수 있다.
    bool blockOnSlow = true;
};

WorldStreamingLimits ReadWorldStreamingLimits(World& world) noexcept;

// CVar world_streaming.draw의 값이다. 설정 문맥이 없는 World는 Off다.
detail::StreamingDebugDrawMode ReadStreamingDebugDrawMode(World& world) noexcept;

} // namespace rocks
