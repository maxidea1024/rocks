#pragma once

#include <Core/Optional.h>
#include <RenderData/ViewDesc.h>
#include <TextureStreaming/ResidencyTypes.h>

namespace rocks {

// view 하나를 텍스처 스트리밍의 관찰 지점으로 바꾼다(Docs/Design/TextureStreaming 5.7.4절).
//
// - 표본 폭은 렌더 폭이다. 출력 해상도로 쌓는 anti-aliasing(temporal upsampling)은 mip을 출력
//   해상도에 맞춰 고르므로 출력 폭이다.
// - 화각을 좁혀 확대한 view(ViewDesc::lodDistanceFactor가 1보다 작다)는 그만큼 크게 본다(5배까지).
// - 직교 view는 거리와 상관없이 크기가 같으므로 fixedDistance를 채운다.
//
// 그릴 것이 없거나(render 폭 0) 값이 틀린 view는 관찰 지점이 없다.
//
// 사용 예:
//   if (auto viewpoint = TextureViewpointOf(view); viewpoint.HasValue()) {
//       (void)viewpoints.TryPushBack(viewpoint.Value());
//   }
//
// 스레드: 순수 함수다.
ROCKS_WORLDINTEGRATION_API Optional<streaming::StreamingViewpoint>
TextureViewpointOf(const render::ViewDesc& view) noexcept;

} // namespace rocks
