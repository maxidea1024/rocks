#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <RenderBase/ShaderSet.h>
#include <Renderer/PostLensGpu.h>

// OpenPostLens가 lens flare 셰이더를 여는 자리다(Docs/Design/Renderer 51.7.4절 PP4b).
namespace rocks::render {

// 셰이더 집합에서 lens flare 타입을 열어 out의 lensFlare 칸을 채운다.
Result<void> OpenLensFlarePasses(Allocator& allocator, ShaderSet& shaders,
                                 PostLensShaders& out) noexcept;

} // namespace rocks::render
