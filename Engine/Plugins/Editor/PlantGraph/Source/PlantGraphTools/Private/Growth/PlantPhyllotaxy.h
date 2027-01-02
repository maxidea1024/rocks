#pragma once

#include "PlantGrowthState.h"

#include <PlantGraph/Growth/PlantPhyllotaxySettings.h>

// 눈과 잎이 줄기를 돌며 놓이는 계산이다(Docs/Design/Foliage 16.5절). 가지와 잎이 함께 쓴다.
namespace rocks::plant {

// 한 마디에서 다음 마디로 도는 각(라디안)이다.
float PhyllotaxyTurn(const PlantPhyllotaxySettings& settings) noexcept;

// 한 마디에 나는 눈이나 잎의 수다.
int32 PhyllotaxyCount(const PlantPhyllotaxySettings& settings, const PlantRandom& random,
                      uint64 key, PlantRandomUse use, uint32 index = 0) noexcept;

// side 쪽으로 난 것을 apical과 up이 만드는 면에 눕히는 회전이다. flatten이 0이면 돌지 않는다.
Quat FlattenTurn(const PlantPhyllotaxySettings& settings, const Vec3& apical, const Vec3& up,
                 const Vec3& side) noexcept;

} // namespace rocks::plant
