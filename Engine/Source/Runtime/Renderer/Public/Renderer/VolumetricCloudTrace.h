#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Vector3.h>
#include <Core/Math/Vector4.h>
#include <Core/Result.h>
#include <Renderer/VolumetricCloud.h>
#include <Renderer/VolumetricCloudColumn.h>
#include <Renderer/VolumetricCloudColumnCut.h>
#include <Renderer/VolumetricCloudColumnSegment.h>
#include <Renderer/VolumetricCloudMedium.h>

// 매질을 점마다 읽는 구름 추적이다(Docs/Design/Ignis 14.13.2절). 추적 셰이더
// (VolumetricCloudTrace.rsf)와 같은 식이고, 상수 매질만 받는
// EvaluateVolumetricCloudLayerReference도 이 행진을 쓴다.
//
// 사용 예(하늘 굽기 — 광선마다):
//   Array<VolumetricCloudColumnSegment> segments(allocator);
//   auto column = TraceVolumetricCloudColumn(input, medium, segments);
//   const VolumetricCloudColumnCut front =
//       CutVolumetricCloudColumn(column.Value(), segments.View(), surfaceDistanceCm);
namespace rocks::render {

// 광선 하나를 추적한다. 구간을 segments 뒤에 덧붙이고 기둥을 돌려준다. 매질을 읽는 순서는 광선마다
// 늘 같다. 매질이 실패하면 그 오류, 덧붙이지 못하면 OutOfMemory다. ShadowMap 방식인데
// shadowOpticalDepth가 없으면 InvalidArgument다. 실패하면 덧붙이던 구간을 되돌린다. 공중 원근
// 콜백은 읽지 않는다(자른 뒤에 부르는 쪽이 덮는다).
ROCKS_RENDERER_API Result<VolumetricCloudColumn>
TraceVolumetricCloudColumn(const VolumetricCloudTraceInput& input, VolumetricCloudMedium& medium,
                           Array<VolumetricCloudColumnSegment>& segments) noexcept;

// distanceCm 앞의 구름이다. segments는 추적할 때 준 배열 전체다. 거리가 걸친 구간은 소멸이 고르다고
// 보고 나눈다. 거리가 마지막 구간보다 멀면(무한 포함) 기둥의 끝 값 그대로다.
ROCKS_RENDERER_API VolumetricCloudColumnCut CutVolumetricCloudColumn(
    const VolumetricCloudColumn& column, Span<const VolumetricCloudColumnSegment> segments,
    double distanceCm) noexcept;

// 구름 휘도 위에 공중 원근이나 안개(rgb 휘도, w 투과율)를 덮는다(추적 셰이더
// VolumetricCloudTraceAerialAndFog): over.rgb × (1 − 평균 투과율) + 휘도 × over.w다.
ROCKS_RENDERER_API Vec3d CoverVolumetricCloud(const Vec3d& luminance, const Vec3d& transmittance,
                                              const Vec4d& over) noexcept;

// 구름의 회색 투과율이다: 평균이고, 멈춤 문턱보다 작으면 0이다.
ROCKS_RENDERER_API double VolumetricCloudGrayTransmittance(const Vec3d& transmittance,
                                                           double stopThreshold) noexcept;

} // namespace rocks::render
