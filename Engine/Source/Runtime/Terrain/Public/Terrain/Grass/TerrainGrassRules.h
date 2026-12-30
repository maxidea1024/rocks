#pragma once

#include <Core/Math/Interval.h>
#include <Terrain/Grass/TerrainGrassScaling.h>

namespace rocks {

struct TerrainGrassVariety;

// 배치에 쓰는 variety의 값이다. 에셋을 만지지 않는 작업 스레드에 넘기려고 값만 옮겨 담는다.
struct ROCKS_TERRAIN_API TerrainGrassRules {
    bool useGrid = true;
    float placementJitter = 1.0f;
    Interval<float> allowedDensityRange{0.0f, 1.0f};
    TerrainGrassScaling scaling = TerrainGrassScaling::Uniform;
    Interval<float> scaleX{1.0f, 1.0f};
    Interval<float> scaleY{1.0f, 1.0f};
    Interval<float> scaleZ{1.0f, 1.0f};
    bool weightAttenuatesMaxScale = false;
    float maxScaleWeightAttenuation = 0.5f;
    bool randomRotation = true;
    bool alignToSurface = true;
    bool alignToTriangleNormals = true;

    static TerrainGrassRules From(const TerrainGrassVariety& variety) noexcept;
};

} // namespace rocks
