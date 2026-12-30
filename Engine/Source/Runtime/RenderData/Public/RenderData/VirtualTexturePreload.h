#pragma once

#include <RenderData/RenderRequest.h>

namespace rocks::render {

// 런타임 가상 텍스처의 한 범위를 미리 만드는 요청의 상태다(Docs/Design/VirtualTexture 8.4절).
// VirtualTextureVolumeComponent::RequestPreload가 만들어 돌려준다. 게임이 놓아도 요청은 이어진다.
// 원한 페이지를 모두 한 번씩 만들면 Done이다. 장면을 그리는 동안에만 나아간다. 풀이 화면에 보이는
// 페이지로 가득하거나 그릴 머티리얼이 준비되지 않으면 기한 없이 기다리므로, 오래 기다릴 수 없는
// 게임은 스스로 시간을 재고 Cancel을 부른다. 그러면 아직 만들지 않은 페이지는 만들지 않는다. 끝난
// 페이지도 오래 보지 않으면 다른 페이지에 밀려 빠진다.
//
// 사용 예(컷신 앞):
//   auto preload = volume.RequestPreload(Box<double>(low, high), 0);
//   ...
//   if (preload.Value()->State() != render::VirtualTexturePreloadState::Waiting) { StartScene(); }
//
// Error의 뜻은 다음과 같다.
// - NotFound: 볼륨이나 장면이 사라졌거나, 이 볼륨의 가상 텍스처를 만들 볼륨이 없다.
// - Unsupported: 가상 텍스처가 꺼졌거나 장치가 그리지 못한다.
// - InvalidArgument: 가상 텍스처에 없는 level이다.
// - CapacityExceeded: 범위가 풀보다 크거나, 가상 텍스처를 만들 자리가 없거나, 기다리는 요청이 너무
//   많다.
// - OutOfMemory 등: 만드는 동안의 오류다.
//
// 스레드: 모든 함수를 아무 스레드에서나 부를 수 있다.
using VirtualTexturePreload = RenderRequest;
using VirtualTexturePreloadState = RenderRequestState;

} // namespace rocks::render
