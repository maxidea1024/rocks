#pragma once

#include <Core/Math/Vector3.h>
#include <RenderData/RenderLightDesc.h>

// 장면 PA의 안개(Docs/Design/RayScene 13.3절)를 CPU가 따로 구한 것이다. 높이는 world다.
namespace sandbox {

inline constexpr float PathFogDensityClamp = 2.0f;
inline constexpr double PathFogRadius = 1500.0;

// cosine은 빛이 가던 방향과 눈으로 가는 방향 사이의 각이다.
double PathGreensteinPhase(double g, double cosine) noexcept;

// 안개의 상자와 밀도다.
//
// 사용 예:
//   const PathFogReference fog(PathSceneFog(content), camera);
//   const double passed = PlatformMath::Exp(-fog.DepthTo(start, direction, reach));
class PathFogReference {
public:
    PathFogReference(const rocks::render::RenderHeightFogDesc& fog,
                     const rocks::Vec3d& camera) noexcept;

    double ExtinctionAt(double height) const noexcept;
    // 안개 안에서 떠난 광선이 안개를 나가는 거리다.
    double ExitOf(const rocks::Vec3d& start, const rocks::Vec3d& direction) const noexcept;
    // reach까지의 광학적 두께다. steps로 나누어 더한다.
    double DepthTo(const rocks::Vec3d& start, const rocks::Vec3d& direction, double reach,
                   rocks::uint32 steps) const noexcept;

private:
    rocks::render::RenderHeightFogDesc fog_;
    rocks::Vec3d camera_;
    double bottom_ = 1.0e9;
    double top_ = -1.0e9;
};

} // namespace sandbox
