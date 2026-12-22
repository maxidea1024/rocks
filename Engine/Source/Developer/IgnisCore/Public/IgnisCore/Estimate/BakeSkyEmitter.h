#pragma once

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Core/Containers/Span.h>
#include <IgnisCore/Estimate/BakeLightHit.h>
#include <IgnisCore/Estimate/BakeLightSample.h>
#include <IgnisCore/Estimate/BakeLightUse.h>
#include <IgnisCore/Scene/BakePortal.h>
#include <IgnisCore/Scene/BakeSceneSettings.h>
#include <IgnisCore/Scene/BakeSky.h>

namespace rocks::ignis {

// 하늘 광원을 표본할 수 있게 준비한 값이다(Docs/Design/Ignis 14.10.7절). cube를 등면적 맵 하나로
// 다시 표본하고 밝은 쪽을 더 자주 고른다. 확률은 평균보다 밝은 만큼에 비례한다(MIS compensation —
// Karlík 2019). 그래서 어두운 쪽은 pdf가 0이고 방향 표본이 맡는다.
//
// portal이 있으면 표본의 절반을 portal 사각형 쪽으로 쏜다. 모든 표본과 평가가 같은 pdf를 쓴다.
//
// 사용 예:
//   auto sky = BakeSkyEmitter::TryMake(*scene.sky, scene.portals.View(), allocator);
//   const BakeLightSample sample = sky.Value().Sample(position, u, v, BakeLightUse::Direct);
//
// 스레드: 만든 뒤에는 바뀌지 않아 여러 스레드가 함께 읽는다.
class BakeSkyEmitter {
public:
    // 실패: OutOfMemory, InvalidArgument(resolution이 0이거나 faces 길이가 다름).
    ROCKS_IGNISCORE_API static Result<BakeSkyEmitter>
    TryMake(const BakeSky& sky, Span<const BakePortal> portals, Allocator& allocator) noexcept;

    // 광원 고르기의 가중이다. 균일한 하늘이고 portal이 없으면 0이다(방향 표본만 쓴다).
    ROCKS_IGNISCORE_API float Estimate(const Vec3& point, BakeLightUse use) const noexcept;

    ROCKS_IGNISCORE_API BakeLightSample Sample(const Vec3& point, float u, float v,
                                               BakeLightUse use) const noexcept;

    // 단위 벡터 direction 쪽 하늘이다. 늘 닿는다.
    ROCKS_IGNISCORE_API BakeLightHit Evaluate(const Vec3& point, const Vec3& direction,
                                              BakeLightUse use) const noexcept;

private:
    // portal 사각형이다(창의 얇은 축은 X — UE 기본 축척 10, 100, 100).
    struct Portal {
        Vec3d center;
        Vec3d axisX;
        Vec3d axisY;
        Vec3d axisZ;
        double extentX = 0.0;
        double extentY = 0.0;
    };

    // 맵에서 고른 자리다.
    struct MapPick {
        Vec3d direction;
        usize texel = 0;
    };

    explicit BakeSkyEmitter(Allocator& allocator) noexcept
        : radiance_(allocator), weights_(allocator), portals_(allocator) {
    }

    Result<void> BuildMap(const BakeSky& sky) noexcept;
    Result<void> BuildWeights() noexcept;
    Result<void> AddPortal(const BakePortal& portal) noexcept;

    usize TexelOf(const Vec3d& direction) const noexcept;
    MapPick PickMap(double u, double v) const noexcept;
    double MapPdf(usize texel) const noexcept;
    static double SinglePortalPdf(const Portal& portal, const Vec3& point,
                                  const Vec3d& direction) noexcept;
    double PortalPdf(const Vec3& point, const Vec3d& direction) const noexcept;
    double PortalSolidAngle(const Vec3& point) const noexcept;
    double CombinedPdf(const Vec3& point, const Vec3d& direction, usize texel) const noexcept;

    uint32 resolution_ = 0;
    // 텍셀마다의 휘도다(색·세기를 곱하기 전, 행 우선).
    Array<Vec3> radiance_;
    // 고르기 가중의 밉 사슬이다(가장 큰 것부터 이어 붙임, 마지막이 1 × 1 평균).
    Array<float> weights_;
    Array<Portal> portals_;
    float averageWeight_ = 0.0f;
    // 가장 큰 색 성분의 전체 평균이다(보정 전).
    float averageRadiance_ = 0.0f;
    // BakeLightUse 순서의 색이다.
    Vec3 colors_[2];
};

// 하늘 광원이 없을 때 밖으로 나간 광선이 받는 휘도다. 위(+Z)로 나간 광선만 받는다(UE
// FinalGather.cpp:223). 환경색은 조도이므로 π로 나눈다.
ROCKS_IGNISCORE_API Vec3 BakeEnvironmentRadiance(const BakeSceneSettings& settings,
                                                 const Vec3& direction) noexcept;

} // namespace rocks::ignis
