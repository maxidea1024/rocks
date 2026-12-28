#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Vector3.h>
#include <RenderData/RenderOverlapLight.h>
#include <ShaderCore/ShaderParameterTypes.h>

// 보기 모드 Stationary Light Overlap의 계산이다(Docs/Design/Ignis 14.19.4절, UE
// StationaryLightOverlapShaders.usf). 셰이더 Lighting/StationaryLightOverlap.rsf와 같은 식이다.
//
// 사용 예(장면 시험):
//   const StationaryLightOverlapCount count = CountStationaryLightOverlap(lights, worldPosition);
//   const Vec3 expected = ReferenceStationaryLightOverlapColor(count);  // 저장된 화면 색(0–1)
namespace rocks::render {

// 한 자리에 닿는 광원의 수다.
struct StationaryLightOverlapCount {
    uint32 withChannel = 0;
    uint32 withoutChannel = 0;
};

// worldPosition에 닿는 광원을 센다. point와 rect는 감쇠 반지름 안, spot은 그리고 바깥 원뿔 안,
// directional은 어디나다.
ROCKS_RENDERER_API StationaryLightOverlapCount CountStationaryLightOverlap(
    Span<const RenderOverlapLight> lights, const Vec3d& worldPosition) noexcept;

// 그 수의 화면 색이다(gamma를 입힌 뒤의 값, UE ColorizeComplexity).
ROCKS_RENDERER_API Vec3
ReferenceStationaryLightOverlapColor(const StationaryLightOverlapCount& count) noexcept;

// 광원 하나가 셰이더 버퍼에서 차지하는 float4 수다.
inline constexpr usize StationaryLightOverlapVectorsPerLight = 2;

// 셰이더 버퍼 값을 채우고 채널을 받은 광원의 수를 돌려준다. 채널을 받은 광원이 앞에 온다. out은
// lights.Size() × StationaryLightOverlapVectorsPerLight개다.
ROCKS_RENDERER_API uint32 PackStationaryLightOverlap(Span<const RenderOverlapLight> lights,
                                                     const Vec3d& cameraLocation,
                                                     Span<shader::ShaderFloat4> out) noexcept;

} // namespace rocks::render
