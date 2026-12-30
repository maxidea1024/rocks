#pragma once

#include <Core/Math/Vector3.h>

namespace rocks::bake_extract {

// sky light와 어떤 거리 사이의 매질(대기·안개·구름)이다. 뒤의 휘도 b는 luminance + b ×
// transmittance로 보인다.
struct SkyLayer {
    Vec3d luminance;
    double transmittance = 1.0;
};

// front 뒤에 back이 있는 매질이다.
inline SkyLayer CoverSkyLayer(const SkyLayer& front, const SkyLayer& back) noexcept {
    return SkyLayer{.luminance = front.luminance + back.luminance * front.transmittance,
                    .transmittance = front.transmittance * back.transmittance};
}

} // namespace rocks::bake_extract
