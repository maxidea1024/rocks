#pragma once

#include <Base/Types.h>
#include <Core/Math/Vector3.h>
#include <IgnisCore/Estimate/BakePathSample.h>
#include <IgnisCore/Estimate/BakeVolumeSh.h>

namespace rocks::ignis {

// 공간의 한 점에서 위(+z)나 아래(−z) 반구로 쏜 경로 하나의 결과다(Docs/Design/Ignis 14.18.5절).
struct BakeVolumePathSample {
    // 하늘이 아닌 Static 광원의 직접 항이다.
    BakeVolumeSh direct;
    // Static 하늘·환경색의 직접 항과 모든 간접 항이다.
    BakeVolumeSh gathered;
    // Stationary 하늘이 보이는 방향의 합이다. 위 반구에만 있다.
    Vec3 skyVisibility;
    BakeBackfaceHit backface = BakeBackfaceHit::None;
    // 반투명 층이 넘친 광선 수다(IGN022).
    uint32 overflowRays = 0;
    // 거짓이면 버리는 표본이다(IGN020).
    bool isValid = true;
};

} // namespace rocks::ignis
