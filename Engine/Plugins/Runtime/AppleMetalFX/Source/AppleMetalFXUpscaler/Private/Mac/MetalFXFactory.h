#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Graphics/Device.h>
#include <Renderer/TemporalUpscalerAdapter.h>

// MetalFX 어댑터 공장이다. 모듈 진입점(.cpp)이 Objective-C 헤더 없이 부른다.
namespace rocks::metalfx {

// 어댑터를 만들고 지원을 판정한다. 장치가 Metal이 아니거나 GPU가 MetalFX temporal scaler를
// 지원하지 않으면 caps supported 거짓인 어댑터다(사유는 Info 로그). 실패는 할당 실패뿐이다.
//   registry.Claim(render::TemporalUpscalerMethod::MetalFx, &CreateMetalFXUpscaler);
Result<UniquePtr<render::TemporalUpscalerAdapter>>
CreateMetalFXUpscaler(Allocator& allocator, graphics::Device& device) noexcept;

} // namespace rocks::metalfx
