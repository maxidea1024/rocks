#pragma once

#include <Core/Containers/Span.h>
#include <ShaderCore/ShaderType.h>

// 텍스처 그래프의 셰이더 타입이다(Docs/Design/TextureGraph.ko.md 6.4절). 원문은
// Engine/Shaders/Private/TextureGraph에 있다. 모듈 수명 객체가 호스트 등록부에 넣는다.
namespace rocks::texturegraph {

// 퍼뮤테이션은 TextureShaderFamily의 값이다.
ROCKS_SHADER_TYPE_NAME(TextureGraphNodeComputeType, "TextureGraphNodeCompute");

ROCKS_TEXTUREGRAPHGPU_API Span<const shader::ShaderTypeDesc* const>
TextureGraphShaderTypes() noexcept;

} // namespace rocks::texturegraph
