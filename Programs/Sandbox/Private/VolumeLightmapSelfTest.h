#pragma once

#include <Core/Memory/Allocator.h>
#include <Graphics/Device.h>

namespace sandbox {

// 볼륨 라이트맵 GPU self-test(Docs/Design/Renderer 30.6.10절 RS7e4, Sandbox
// --renderer-self-test)다. 무늬 볼륨을 올리고 두 텍스처를 읽어 CPU 값과 대조한다.
// - 칸마다 GPU 색인이 가리키는 벽돌의 모든 층이 그 칸을 덮는 볼륨의 값과 같다(BGRA8·RGBA8, 없는 층
//   포함). ambient 형식 둘(RG11B10Ufloat, RGBA16Float)을 모두 본다.
// - 프레임 한도 안에서 나누어 올리고, 다 올린 프레임에만 Ready가 된다.
// - 텍스처를 늘려도 올린 벽돌이 남고, 실패한 그래프의 일은 다음 프레임에 다시 한다.
// - RendererGpu로도 올라가고, 렌더러를 닫았다 열면 볼륨을 DependencyFailed로 거부한다.
// 활성 엔진 셰이더 집합(shaders::ActiveSet)을 쓴다. 실패 수를 돌려준다.
rocks::uint32 RunVolumeLightmapChecks(const char* name, rocks::graphics::Device& device,
                                      rocks::Allocator& allocator) noexcept;

} // namespace sandbox
