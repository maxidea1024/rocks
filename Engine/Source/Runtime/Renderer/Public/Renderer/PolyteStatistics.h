#pragma once

#include <Base/Types.h>
#include <Renderer/PolyteCullCounters.h>
#include <Renderer/PolytePageStreaming.h>

namespace rocks::render {

// Polyte의 지금 상태를 한데 모은 값이다(Docs/Design/Polyte 6.5.3절, UE NaniteStats). 화면의 글자와
// 에디터가 쓴다.
//
// 사용 예:
//   const PolyteStatistics statistics = rendererGpu.PolyteStatisticsNow();
//   ... statistics.culling.visible, statistics.streaming.requestedPages ...
struct PolyteStatistics {
    // 장면을 보는 화면 하나의 값이다. 화면이 여럿이면 프레임마다 하나씩 돌아가며 읽고, 몇 프레임
    // 늦다.
    PolyteCullCounters culling;
    // 그림자 atlas의 목록 하나의 값이다. 목록이 여럿이면 프레임마다 하나씩 돌아가며 읽는다.
    PolyteCullCounters shadows;
    // 목록이 용량을 넘은 횟수다(지금까지).
    uint64 overflows = 0;
    PolyteStreamingStats streaming;
    // 1.0이 제 화질이다(PolytePageStreaming::Quality).
    float quality = 1.0f;
};

} // namespace rocks::render
