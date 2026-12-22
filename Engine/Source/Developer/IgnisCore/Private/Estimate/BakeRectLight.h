#pragma once

#include "BakeLightShape.h"

#include <IgnisCore/Estimate/BakeLightEmitter.h>

namespace rocks::ignis {

// 사각형 광원이다(UE PathTracingRectLight.ush·RectLight.ush GetRect). 보는 점에서 barn door에
// 가리지 않는 부분만 고른다. 앞면만 빛을 낸다.
struct BakeRectShape {
    BakeLightShape shape;
    // 사각형 위 자리다([0, 1], barn door로 자르기 전 사각형 기준 — source texture 좌표).
    double u = 0.0;
    double v = 0.0;
};

// toLight는 보는 점에서 광원 중심까지의 벡터다.
BakeRectShape SampleBakeRect(const BakeLightEmitter& emitter, const Vec3d& toLight, double u,
                             double v) noexcept;

BakeRectShape EvaluateBakeRect(const BakeLightEmitter& emitter, const Vec3d& toLight,
                               const Vec3d& direction) noexcept;

// source texture를 (u, v)에서 읽는다. 없으면 1이다.
Vec3 SampleBakeLightImage(const BakeLight& light, double u, double v) noexcept;

} // namespace rocks::ignis
