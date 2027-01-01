#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 인스턴스 층이 작은 인스턴스를 뺄 때 재는 값이다(UE EHLODInstanceFilteringType — Docs/Design/Hlod
// 4.2절). 모두 인스턴스의 world 상자로 잰다.
ROCKS_ENUM()
enum class HlodInstanceFilter : uint8 {
    // 빼지 않는다.
    None = 0,
    // 상자의 반 대각선(cm)이 기준보다 작으면 뺀다.
    MinExtent = 1,
    // 상자의 겉넓이(cm²)가 기준보다 작으면 뺀다.
    MinArea = 2,
    // 상자의 부피(cm³)가 기준보다 작으면 뺀다.
    MinVolume = 3
};

} // namespace rocks
