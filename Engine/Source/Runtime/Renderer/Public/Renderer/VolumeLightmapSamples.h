#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Shapes.h>
#include <Core/Math/Vector3.h>
#include <Renderer/VolumeLightmapLayout.h>

// 볼륨 라이트맵 표본 구(표시 설정 ViewDesc::showVolumeLightmapSamples)의 계산이다(Docs/Design/Ignis
// 14.19.5절, UE VisualizeVolumetricLightmap.usf). 셰이더 StaticLighting/VolumeLightmapSamples.rsf와
// 같은 식이다.
//
// 사용 예(장면 시험):
//   for (const VolumeLightmapSampleBrick& brick : table.SampleBricks().Value()) {
//       if (ShowsVolumeLightmapSample(table.Indirection(), table.Grid(), table.Layout(),
//                                     brick, sample)) {
//           const VolumeLightmapSampleSphere sphere = ReferenceVolumeLightmapSampleSphere(...);
//       }
//   }
namespace rocks::render {

// render.volume_lightmap.sample_*다.
struct VolumeLightmapSampleSettings {
    // 구의 반지름 ÷ 벽돌의 월드 크기다(UE r.VolumetricLightmap.VisualizationRadiusScale).
    float radiusScale = 0.01f;
    // 화면에서의 최소 크기다(UE r.VolumetricLightmap.VisualizationMinScreenFraction). 벽돌이 덮는
    // 한 변의 칸 수의 제곱근을 곱해 쓴다.
    float minScreenFraction = 0.001f;
};

// 표본을 보일 벽돌 하나다. 셰이더 버퍼의 낱말 둘과 같다.
struct VolumeLightmapSampleBrick {
    // 벽돌이 덮는 첫 칸(합친 색인의 번호)이다.
    uint32 cell = 0;
    // 합친 색인의 낱말과 같은 꼴이다: 아래 byte부터 atlas 벽돌 x, y, z, 한 변의 칸 수.
    uint32 entry = 0;

    bool operator==(const VolumeLightmapSampleBrick&) const noexcept = default;

    uint32 Cells() const noexcept {
        return entry >> 24;
    }
};

// 표본 하나의 구다.
struct VolumeLightmapSampleSphere {
    Vec3d center;
    double radius = 0.0;
    // 법선마다 다른 조도의 비율이다(0–1). 화면에서 작은 구는 방향 없는 값으로 옮긴다.
    double directional = 0.0;
};

// 구의 크기를 정하는 view의 값이다.
struct VolumeLightmapSampleView {
    Vec3d cameraLocation;
    // 투영 행렬의 첫 원소(viewToClip[0][0])다.
    double clipScale = 1.0;
    bool isOrthographic = false;
};

// 이 표본을 화면이 쓰는가다. 표본이 놓인 칸의 합친 색인이 이 벽돌을 가리켜야 한다. 다른 Level의
// 조각이 그 칸을 덮으면 거짓이다. sample은 축마다 0 이상 layout.brickSize 미만이다.
ROCKS_RENDERER_API bool ShowsVolumeLightmapSample(Span<const uint32> indirection,
                                                  const VolumeLightmapGrid& grid,
                                                  const VolumeLightmapLayout& layout,
                                                  const VolumeLightmapSampleBrick& brick,
                                                  const IntVec3& sample) noexcept;

// 표본의 구다.
ROCKS_RENDERER_API VolumeLightmapSampleSphere ReferenceVolumeLightmapSampleSphere(
    const VolumeLightmapGrid& grid, const VolumeLightmapLayout& layout,
    const VolumeLightmapSampleBrick& brick, const IntVec3& sample,
    const VolumeLightmapSampleView& view, const VolumeLightmapSampleSettings& settings) noexcept;

} // namespace rocks::render
