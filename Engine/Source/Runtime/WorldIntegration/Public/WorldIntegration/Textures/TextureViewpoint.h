#pragma once

#include <Core/Optional.h>
#include <RenderData/ViewDesc.h>
#include <TextureStreaming/ResidencyTypes.h>

namespace rocks {

// view 하나를 텍스처 스트리밍의 관찰 지점으로 바꾼다(Docs/Design/TextureStreaming 5.7.4절).
//
// - 표본 폭은 렌더 폭이다. 출력 해상도로 쌓는 anti-aliasing(temporal upsampling)은 mip을 출력
//   해상도에 맞춰 고르므로 출력 폭이다(렌더 폭이 더 크면 렌더 폭).
// - 수평 화각이 90도보다 좁은 view는 1 ÷ tan(화각 ÷ 2)배로 크게 본다. 카메라의 기본 화각이
//   얼마인지는 상관없다.
// - 직교 view는 거리와 상관없이 크기가 같으므로 fixedDistance를 채운다.
//
// - 보이는 영역은 렌더러가 물체를 고르는 것과 같은 절두체다(RenderData/ViewFrustum.h). 카메라
//   위치에서 본 상대 좌표다.
//
// 그릴 것이 없거나(렌더 크기 0) 값이 틀린 view에는 관찰 지점이 없다. 하나라도 틀리면 상주 계획이
// 입력 전체를 거부하기 때문이다. World의 번호(StreamingViewpoint::world)는 view에 없으므로 부른
// 쪽이 넣는다.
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
