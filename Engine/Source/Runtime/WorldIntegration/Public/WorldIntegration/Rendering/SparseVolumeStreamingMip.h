#pragma once

#include <Core/Containers/Span.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Vector3.h>
#include <RenderData/ViewDesc.h>

// sparse volume texture 스트리밍이 요청할 mip을 정하는 식이다(Docs/Design/Renderer 47.5g절 6 — UE
// USparseVolumeTexture::GetOptimalStreamingMipLevel). 이종 볼륨과 SVT 보기 컴포넌트가 같이 쓴다.
//
// 사용 예:
//   const SparseVolumeStreamingView view = SparseVolumeStreamingViewOf(viewDesc);
//   const float mip = OptimalSparseVolumeStreamingMip(
//       Span<const SparseVolumeStreamingView>(&view, 1), bounds.origin, bounds.boxExtent,
//       IntVec3(256, 256, 128), 5, component.StreamingMipBias());
namespace rocks {

// view 하나의 위치와 화면 크기다(UE FStreamingViewInfo의 ViewOrigin·FOVScreenSize).
struct SparseVolumeStreamingView {
    Vec3d origin;
    // 화면 폭(픽셀) × 투영 행렬 M[0][0]이다. 원근이면 폭 ÷ tan(수평 화각 ÷ 2)이다.
    double fovScreenSize = 1.0;
};

// ViewDesc의 값이다. 화면 폭은 출력 사각형(없으면 render 사각형)의 폭이다.
ROCKS_WORLDINTEGRATION_API SparseVolumeStreamingView
SparseVolumeStreamingViewOf(const render::ViewDesc& view) noexcept;

// 화면에서 voxel 하나가 픽셀 하나쯤 되는 mip이다. view마다 구해 가장 작은(가장 자세한) 것을
// 고르고 [0, mipCount − 1]로 자른다. view가 없으면 mipCount − 1이다(볼 사람이 없으니 가장 거친
// mip). boundsCenter·boundsExtent는 볼륨의 world 상자(중심·반 크기), resolution은 SVT 전체 해상도,
// mipBias는 컴포넌트와 CVar의 bias 합이다. mipCount는 1 이상이어야 한다.
ROCKS_WORLDINTEGRATION_API float
OptimalSparseVolumeStreamingMip(Span<const SparseVolumeStreamingView> views,
                                const Vec3d& boundsCenter, const Vec3d& boundsExtent,
                                const IntVec3& resolution, int32 mipCount, float mipBias) noexcept;

} // namespace rocks
