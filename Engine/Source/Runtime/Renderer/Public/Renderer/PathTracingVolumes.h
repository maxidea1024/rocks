#pragma once

#include <Base/Types.h>
#include <Core/Math/Vector3.h>
#include <ShaderCore/ShaderParameterTypes.h>

// 경로 추적이 경로 안에서 적분하는 안개와 대기의 자료다(Docs/Design/RayScene 13장). 여기에 든 것은
// 그 view의 Raster pass가 그리지 않는다.
//
// 사용 예(view마다 한 번):
//   const PathTracingVolumes volumes = render::MakePathTracingVolumes(
//       scene.Lights(), view.cameraLocation, render::PathTracingSettingsOf(view.post, system));
//   const bool rasterFog = fog.present && !volumes.fog;
namespace rocks::render {

class RenderLightTable;
struct PathTracingSettings;

// 자료의 줄 수다(Shared/RaySceneLayout.h PathVolumeRows).
inline constexpr uint32 PathTracingVolumeRowCount = 16;
// 이것(1/cm)보다 옅은 안개는 없는 것으로 보고, 안개 상자의 위쪽 끝을 그 높이로 정한다(UE
// PrepareFogParameters).
inline constexpr double PathTracingFogDensityFloor = 1.0e-6;
// 안개가 옅어지는 정도(1/cm)의 하한이다. 0으로 나누지 않게 한다.
inline constexpr double PathTracingFogMinFalloff = 1.0e-6;

struct PathTracingVolumes {
    bool fog = false;
    bool atmosphere = false;
    // 셰이더가 읽는 자료다. 배치는 Shared/RaySceneLayout.h의 PathVolume*Row다. 없는 것의 줄은
    // 0이다.
    shader::ShaderFloat4 rows[PathTracingVolumeRowCount] = {};
};

// 카메라가 cameraLocation(world cm)인 view가 적분하는 것을 고르고 자료를 채운다(13.1절). 안개는 주
// pass에 보이고 볼륨 안개를 켰고 거리와 밀도가 0보다 클 때, 대기는 settings.referenceAtmosphere가
// 참일 때다. 경로 추적하지 않는 view에는 부르지 않는다.
ROCKS_RENDERER_API PathTracingVolumes
MakePathTracingVolumes(const RenderLightTable& lights, const Vec3d& cameraLocation,
                       const PathTracingSettings& settings) noexcept;

} // namespace rocks::render
