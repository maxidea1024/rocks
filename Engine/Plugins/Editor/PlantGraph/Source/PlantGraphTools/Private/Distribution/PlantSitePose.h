#pragma once

#include "../Growth/PlantRandom.h"
#include "PlantBranchReader.h"

#include <Core/Math/Quaternion.h>
#include <PlantGraph/Distribution/PlantOrientationSettings.h>

// 놓은 것이 향할 쪽이다(Docs/Design/Foliage 17.14절 — UE ApplyVectorSettings).
namespace rocks::plant {

struct PlantSitePose {
    Vec3 aim;
    Vec3 face;
};

// 섞는 곡선의 가로에 쓰는 값이다.
struct PlantSiteGradients {
    float plant = 0.0f;
    float plantNormalized = 0.0f;
    float branch = 0.0f;
    float branchNormalized = 0.0f;
};

// 난수를 뽑는 자리다.
struct PlantSiteDraw {
    uint64 key = 0;
    uint32 index = 0;
};

// 설정을 차례로 걸어 pose를 고친다.
void OrientPlantSite(const PlantOrientationSettings& settings, const PlantBranchSpot& spot,
                     const PlantSiteGradients& gradients, bool isTip, const PlantSiteDraw& draw,
                     PlantSitePose& pose) noexcept;

// 뻗는 쪽이 놓는 것의 +Z, 정면이 +Y인 회전이다.
Quat RotationOfPlantSite(const PlantSite& site) noexcept;

// 빛의 방향을 읽는 설정인지다.
bool UsesPlantLight(const PlantOrientationSettings& settings) noexcept;

// 늘인 비율을 읽는 설정인지다.
bool UsesNormalizedGradients(const PlantOrientationSettings& settings) noexcept;

} // namespace rocks::plant
