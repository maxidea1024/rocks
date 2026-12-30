#pragma once

#include <Base/Types.h>
#include <Core/Math/Transform.h>
#include <Core/Math/Vector3.h>
#include <Core/Result.h>
#include <Gameplay/Camera/CameraDirector.h>

namespace sandbox {

// 화면 픽셀에서 평평한 지형(지형 공간 z = 0)의 정점 좌표를 구한다. 지형 공간의 길이 단위는 quad다.
//
// 사용 예:
//   auto map = TerrainDisplayScreenMap::Make(camera, terrainToWorld, width, height);
//   if (map && map.Value().VertexAt(x, y, vertexX, vertexY)) { ... }
class TerrainDisplayScreenMap final {
public:
    TerrainDisplayScreenMap() noexcept = default;

    // 오류: 뒤집을 수 없는 terrainToWorld InvalidArgument.
    static rocks::Result<TerrainDisplayScreenMap> Make(const rocks::CameraView& camera,
                                                       const rocks::Transform& terrainToWorld,
                                                       rocks::int32 width,
                                                       rocks::int32 height) noexcept;

    // 픽셀 가운데의 광선이 지형 평면과 만나는 자리다. 만나지 않으면 거짓이다.
    bool VertexAt(rocks::int32 x, rocks::int32 y, double& vertexX, double& vertexY) const noexcept;

    rocks::int32 Width() const noexcept {
        return width_;
    }
    rocks::int32 Height() const noexcept {
        return height_;
    }

private:
    // 지형 공간의 카메라 자리와, 화면 가운데의 광선, 화면 가로 절반만큼의 오른쪽과 위쪽이다.
    rocks::Vec3d eye_;
    rocks::Vec3d forward_;
    rocks::Vec3d right_;
    rocks::Vec3d up_;
    rocks::int32 width_ = 0;
    rocks::int32 height_ = 0;
};

} // namespace sandbox
