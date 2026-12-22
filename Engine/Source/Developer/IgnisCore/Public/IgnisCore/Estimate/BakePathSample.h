#pragma once

#include <Base/Types.h>
#include <Core/Math/Vector3.h>
#include <IgnisCore/Lightmap/GatheredLightmapSample.h>

namespace rocks::ignis {

// 경로가 무효한 뒷면(한면 표면의 뒷면)에 닿았는지다(결정 IGD74).
enum class BakeBackfaceHit : uint8 {
    None = 0,
    // 첫 광선이 닿았다. 모음 항의 나눌 수에서 뺀다.
    First = 1,
    // 둘째 광선부터 닿았다. 경로만 끝났다.
    Later = 2,
};

// 표본 하나(경로 하나)의 결과다(Docs/Design/Ignis 14.10.9·14.10.10절).
struct BakePathSample {
    // 하늘이 아닌 Static 광원의 직접 항이다.
    GatheredLightmapSample direct;
    // Static 하늘·환경색의 직접 항과 간접 항이다.
    GatheredLightmapSample gathered;
    // Stationary 하늘의 직접 항이다(LQ에만 더한다).
    GatheredLightmapSample stationarySky;
    // Stationary 하늘이 보이는 방향의 합이다(길이가 하늘 가림, 방향이 bent normal).
    Vec3 skyVisibility;
    BakeBackfaceHit backface = BakeBackfaceHit::None;
    // 반투명 층이 넘친 광선 수다(IGN022).
    uint32 overflowRays = 0;
    // 거짓이면 음수·무한·NaN이 나와 버리는 표본이다(IGN020).
    bool isValid = true;
};

} // namespace rocks::ignis
