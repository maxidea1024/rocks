#pragma once

#include <Base/Types.h>
#include <Core/Math/Vector3.h>
#include <Core/Math/Vector4.h>
#include <Renderer/SubsurfaceTiles.h>

// 화소별 산란의 CPU 기준이다(Docs/Design/LayeredSurface 11.1절 LS4a). 머티리얼이 준 평균 자유
// 경로(MFP)와 확산색에서 산란 거리와 커널을 구한다. 식은 셰이더 Shading/SubsurfacePerPixel.rsh와
// 같다. 시험이 GPU 결과의 기준으로 쓴다.
//
// 사용 예:
//   const Vec3d distance = render::SubsurfaceScatterDistance(Vec3d(1.0, 0.5, 0.2), albedo);
//   const Vec3d code = render::EncodeSubsurfaceScatterDistance(distance);
//   const render::SubsurfaceBurleyParameters burley =
//       render::PerPixelSubsurfaceBurleyParameters(render::DecodeSubsurfaceScatterDistance(code));
namespace rocks::render {

// GBuffer D r의 번호가 화소별 산란인가다. 이 화소는 profile 표 대신 GBuffer D의 g·b·a를 읽는다.
ROCKS_RENDERER_API bool SubsurfaceIsPerPixel(uint32 profileNumber) noexcept;

// MFP(cm)와 확산색이 정하는 Burley 산란 거리(mm)다.
ROCKS_RENDERER_API Vec3d SubsurfaceScatterDistance(const Vec3d& meanFreePathCm,
                                                   const Vec3d& albedo) noexcept;

// 산란 거리(mm)를 [0, 1]로 옮기고 되돌린다. 2^-6 mm보다 작거나 2^10 mm보다 큰 거리는 자른다.
ROCKS_RENDERER_API Vec3d EncodeSubsurfaceScatterDistance(const Vec3d& distanceMm) noexcept;
ROCKS_RENDERER_API Vec3d DecodeSubsurfaceScatterDistance(const Vec3d& code) noexcept;

// 산란 거리의 Burley 입력이다. opacity와 world 단위 배율은 1이다.
ROCKS_RENDERER_API SubsurfaceBurleyParameters
PerPixelSubsurfaceBurleyParameters(const Vec3d& distanceMm) noexcept;

// 분리형 커널의 표본 하나다(xyz = 가중, w = profile 표와 같은 단위의 위치). index는 count보다
// 작고 count는 2 이상이어야 한다.
ROCKS_RENDERER_API Vec4d SubsurfacePerPixelKernel(const Vec3d& distanceMm, uint32 index,
                                                  uint32 count) noexcept;

// 반해상도 재합성이 섞기 비율을 정할 때 쓰는 반지름이다.
ROCKS_RENDERER_API double SubsurfacePerPixelRadiusScale(const Vec3d& distanceMm) noexcept;

// 광학 깊이 opticalDepth를 지난 빛의 비율이다. 깊이 0이면 1이다.
ROCKS_RENDERER_API Vec3d SubsurfacePerPixelTransmittance(const Vec3d& meanFreePathCm,
                                                         const Vec3d& albedo,
                                                         double opticalDepth) noexcept;

} // namespace rocks::render
