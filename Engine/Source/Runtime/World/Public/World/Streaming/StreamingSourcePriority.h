#pragma once

#include <Base/Types.h>

namespace rocks {

// 스트리밍 소스 우선순위의 기준 값이다(UE EStreamingSourcePriority — Docs/Design/WorldStreaming
// 2.6.1절). 작을수록 먼저다. StreamingSource::priority에는 사이 값도 쓸 수 있다.
//
// 사용 예:
//   source.priority = StreamingSourcePriority::High;
struct StreamingSourcePriority {
    static constexpr uint8 Highest = 0;
    static constexpr uint8 High = 64;
    static constexpr uint8 Normal = 128;
    static constexpr uint8 Low = 192;
    static constexpr uint8 Lowest = 255;
};

} // namespace rocks
