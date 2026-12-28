#pragma once

#include <Core/Math/Vector3.h>
#include <StaticLighting/Lightmap/LightmapConstants.h>

namespace rocks::ignis {

// 한 방향의 기저 값 Y₀–Y₈이다. 부호와 순서는 UE SHBasisFunction3과 같다.
struct BakeVolumeShBasis {
    float values[VolumeLightmapShCoefficientCount];
};

// direction은 단위 벡터다.
ROCKS_IGNISCORE_API BakeVolumeShBasis BakeVolumeShBasisOf(const Vec3& direction) noexcept;

// 공간의 한 점에 들어오는 휘도의 3 band SH다. 계수마다 (R, G, B)이고 부호와 순서는 UE
// FThreeBandSHVector와 같다(Docs/Design/Ignis 14.18.5절).
struct BakeVolumeSh {
    // 다른 값의 계수를 모두 더한다.
    ROCKS_IGNISCORE_API void Add(const BakeVolumeSh& other) noexcept;

    // direction에서 오는 가중 휘도(휘도 / pdf) 하나를 더한다. direction은 단위 벡터다. cosine을
    // 곱하지 않는다.
    //
    // 예(위에서 휘도 1이 pdf 1 / 2π로 온 표본):
    //   sum.AddRadiance(Vec3(0, 0, 1), Vec3(6.2832f, 6.2832f, 6.2832f));
    ROCKS_IGNISCORE_API void AddRadiance(const Vec3& direction,
                                         const Vec3& weightedRadiance) noexcept;

    ROCKS_IGNISCORE_API bool IsFinite() const noexcept;

    Vec3 coefficients[VolumeLightmapShCoefficientCount];
};

} // namespace rocks::ignis
