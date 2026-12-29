#pragma once

#include <Base/Types.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/Shapes.h>
#include <Core/Result.h>
#include <RenderData/ViewDesc.h>

// view가 보는 영역이다(Docs/Design/Renderer 22.4절). 렌더러가 물체를 고르는 절두체와, 텍스처
// 스트리밍이 화면에 보이는지를 볼 때 쓰는 절두체가 같도록 여기서 함께 만든다.
namespace rocks::render {

// 원근 frustum 평면 수(옆 넷 — UE 주 view처럼 near 없음, 무한 원평면이라 far 없음)와 직교 view·먼
// 거리를 준 원근 view(ViewDesc::maxViewDistance — 53.9절)의 평면 수(옆 넷 + far)다.
inline constexpr uint32 PerspectiveFrustumPlanes = 4;
inline constexpr uint32 OrthographicFrustumPlanes = 5;

// 투영에 쓰는 값(화각, 직교 폭, 가까운 평면과 먼 평면)의 검사다. 틀리면 영어 이유, 아니면
// nullptr다.
ROCKS_RENDERDATA_API const char* ValidateViewProjection(const ViewDesc& desc) noexcept;

// view 공간에서 clip 공간으로 가는 투영이다. jitter는 넣지 않는다. 오류: 검사를 통과했어도 값이
// 극단이라(아주 작은 화각 등) 투영을 만들 수 없으면 InvalidArgument.
ROCKS_RENDERDATA_API Result<Mat4d> TryMakeViewToClip(const ViewDesc& desc) noexcept;

// view가 보는 영역이다. 평면의 normal은 안쪽을 향하고, 좌표는 카메라 위치에서 본 상대
// 좌표(translated world)다. 가까운 평면은 없다.
//
//   auto frustum = render::TryMakeViewFrustum(view);
//   const Box<double> relative(bounds.min - view.cameraLocation, bounds.max - view.cameraLocation);
//   const bool seen = frustum && Overlap(frustum.Value(), relative) != QueryResult::Miss;
//
// 화면 크기와 카메라, 투영만 본다. 렌더러가 다른 까닭으로 받지 않는 view(ValidateViewDesc)에도
// 답을 준다. 오류: 그 값이 틀리거나 극단이면 InvalidArgument.
ROCKS_RENDERDATA_API Result<ConvexVolume<double>> TryMakeViewFrustum(const ViewDesc& desc) noexcept;

// 회전과 투영을 이미 구한 쪽이 쓴다(cameraRotation 대신 행렬을 쓰는 반사 capture 등).
// translatedWorldToView는 world에서 카메라 위치를 뺀 좌표를 view 공간으로 돌리는 행렬이고,
// translatedWorldToClip은 거기에 TryMakeViewToClip의 투영을 곱한 것이다.
ROCKS_RENDERDATA_API Result<ConvexVolume<double>>
TryMakeViewFrustum(const ViewDesc& desc, const Mat4d& translatedWorldToView,
                   const Mat4d& translatedWorldToClip) noexcept;

} // namespace rocks::render
