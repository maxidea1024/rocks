#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector3.h>
#include <Core/Result.h>
#include <Renderer/PolyteCullView.h>
#include <Renderer/SplineMeshReference.h>
#include <ShaderCore/ShaderParameterTypes.h>
#include <Shared/GpuSceneLayout.h>
#include <Shared/SplineMeshLayout.h>

// Polyte CPU 기준들이 함께 쓰는 배정밀도 변환이다(셰이더는 GpuSceneRead.rsh·PolyteRaster.rsh).
namespace rocks::render::polyte_reference {

inline Vec3d Load(const shader::ShaderFloat3& value) noexcept {
    return Vec3d(value.x, value.y, value.z);
}

inline Vec3d Load(const shader::ShaderFloat4& value) noexcept {
    return Vec3d(value.x, value.y, value.z);
}

// 인스턴스 하나의 local → world다.
struct Transform {
    Vec3d position;
    // local → 상대 world 행렬의 열 셋과, 그 이동의 나머지다.
    Vec3d columns[3];
    Vec3d offset;
};

// entry는 GPU Scene 항목 하나의 첫 float4다.
inline Transform LoadTransform(const shader::ShaderFloat4* entry) noexcept {
    Transform transform;
    transform.position = Load(entry[GpuSceneCurrentPositionFloat4]);
    double* const offsets[] = {&transform.offset.x, &transform.offset.y, &transform.offset.z};
    for (uint32 column = 0; column < 3; ++column) {
        const shader::ShaderFloat4& row = entry[GpuSceneCurrentMatrixFloat4 + column];
        transform.columns[column] = Load(row);
        *offsets[column] = row.w;
    }

    return transform;
}

// 행이 휘는 메시면 그 값이고, 아니면 휘지 않는 값이다(PolyteDeform.rsh LoadPolyteDeform). 값이
// 범위를 벗어나면 CorruptData다.
inline Result<SplineMeshReference>
LoadBend(const shader::ShaderFloat4* entry,
         Span<const shader::ShaderFloat4> instanceCustomData) noexcept {
    using Out = Result<SplineMeshReference>;
    const uint32 link = static_cast<uint32>(math::Max(-entry[GpuSceneBoundsExtentFloat4].w, 0.0f));
    if (link == 0) {
        return Out::Success(SplineMeshReference());
    }

    const usize first = usize{link} - 1;
    if (first + SplineMeshElementCount > instanceCustomData.Size()) {
        return Out::Failure(ErrorCode::CorruptData);
    }

    return Out::Success(SplineMeshReference(instanceCustomData.Data() + first));
}

// 카메라에 상대적인 world 위치다.
inline Vec3d Translate(const Transform& transform, const PolyteCullCamera& camera,
                       const Vec3d& local) noexcept {
    const Vec3d relative(Dot(local, transform.columns[0]) + transform.offset.x,
                         Dot(local, transform.columns[1]) + transform.offset.y,
                         Dot(local, transform.columns[2]) + transform.offset.z);
    return (transform.position - Load(camera.positionHigh)) + (relative - Load(camera.positionLow));
}

struct ClipPosition {
    double x = 0.0;
    double y = 0.0;
    double z = 0.0;
    double w = 0.0;
};

// translated world → clip이다.
inline ClipPosition ToClip(const PolyteCullCamera& camera, const Vec3d& at) noexcept {
    const shader::ShaderFloat4x4& matrix = camera.translatedToClip;
    double clip[4] = {};
    for (uint32 column = 0; column < 4; ++column) {
        clip[column] = at.x * matrix[0][column] + at.y * matrix[1][column] +
                       at.z * matrix[2][column] + matrix[3][column];
    }

    return ClipPosition{clip[0], clip[1], clip[2], clip[3]};
}

} // namespace rocks::render::polyte_reference
