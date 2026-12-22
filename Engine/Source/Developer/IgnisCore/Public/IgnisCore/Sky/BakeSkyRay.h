#pragma once

#include <Base/Types.h>
#include <IgnisCore/Estimate/BakeRay.h>

namespace rocks::ignis {

// 하늘 cube의 표본 하나다(Docs/Design/Ignis 14.12.5절).
struct BakeSkyRay {
    // 시작점은 sky light이고 minDistance가 근평면까지의 거리다.
    BakeRay ray;
    // 닿은 표면의 반사광을 뽑는 표본열이다(BakeSequence).
    uint32 seed = 0;
    uint32 sampleIndex = 0;
    // 표면의 발광만 본다(sky light의 captureEmissiveOnly).
    bool isEmissiveOnly = false;
};

} // namespace rocks::ignis
