#pragma once

#include <Base/Types.h>
#include <Core/Math/Vector3.h>

#include "MaterialScenePathTracing.h"

// 장면 PA의 유리와 물(Docs/Design/RayScene 10.14.8절)이다. 상자 하나를 고른 하늘 안에 두면 흡수가
// 없는 채널은 하늘과 똑같이 보이고, 흡수하는 채널은 상자 안의 길이가 정한다.
namespace sandbox {

// M_PathGlass와 M_PathWater가 갖는 값이다(소멸 계수는 1/cm).
struct PathMediumLook {
    double f0 = 0.0;
    double ior = 1.0;
    double roughness = 0.0;
    rocks::Vec3d absorption;
};

PathMediumLook PathGlassLook() noexcept;
PathMediumLook PathWaterLook() noexcept;
// 유전체의 면이 되비추는 비율이다(F0에서 50 × F0으로 가는 Schlick). cosine은 공기 쪽의 각이다.
double PathMediumFresnel(const PathMediumLook& look, double cosine) noexcept;

// 하늘 안의 유리 상자(Glass)와 물 상자(Water)다.
void CheckPathMediumBox(PathTracingSceneContent content, const PathTracingSceneReadback& run,
                        PathTracingSceneCheckFn check) noexcept;
// 유리 안의 카메라가 바닥을 본다(InsideGlass). 첫 표본도 잡음이 없다.
void CheckPathInsideGlass(const PathTracingSceneReadback& run,
                          PathTracingSceneCheckFn check) noexcept;

} // namespace sandbox
