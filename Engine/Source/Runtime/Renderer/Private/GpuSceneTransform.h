#pragma once

#include <Core/Math/Matrix4.h>
#include <Core/Math/Vector3.h>
#include <ShaderCore/ShaderParameterTypes.h>

namespace rocks::render {

// 행렬 열 셋(local → world 3×4)이다.
inline constexpr int GpuSceneMatrixColumns = 3;

// 위치 상위(double-float high)다: float(원점).
inline Vec3d GpuScenePositionHigh(const Vec3d& origin) noexcept {
    return Vec3d(static_cast<double>(static_cast<float>(origin.x)),
                 static_cast<double>(static_cast<float>(origin.y)),
                 static_cast<double>(static_cast<float>(origin.z)));
}

// 위치 상위 xyz와 w다.
inline shader::ShaderFloat4 GpuScenePositionFloat4(const Vec3d& high, float w) noexcept {
    return {static_cast<float>(high.x), static_cast<float>(high.y), static_cast<float>(high.z), w};
}

// 상위 기준 상대 local → world 행렬의 열 셋이다(dot(float4(p, 1), 열 j) = world j − 상위 j).
inline void WriteGpuSceneMatrixColumns(const Mat4d& localToWorld, const Vec3d& high,
                                       shader::ShaderFloat4* out) noexcept {
    const double highComponent[GpuSceneMatrixColumns] = {high.x, high.y, high.z};
    for (int column = 0; column < GpuSceneMatrixColumns; ++column) {
        out[column] = {static_cast<float>(localToWorld.At(0, column)),
                       static_cast<float>(localToWorld.At(1, column)),
                       static_cast<float>(localToWorld.At(2, column)),
                       static_cast<float>(localToWorld.At(3, column) - highComponent[column])};
    }
}

} // namespace rocks::render
