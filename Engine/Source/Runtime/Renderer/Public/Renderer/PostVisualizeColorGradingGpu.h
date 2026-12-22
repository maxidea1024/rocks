#pragma once

#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <RenderBase/PipelineCache.h>
#include <RenderBase/ShaderSet.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/PostShaderPass.h>
#include <Renderer/PostVisualizeColorGrading.h>

// 색 보정 가시화(Docs/Design/Renderer 51.8.7절 PP5b)의 pass다: 버퍼를 0으로 지우고, 픽셀마다 칸을
// 세고, 장면 색 위에 그림 셋을 그린다. 사슬이 DOF 가시화 뒤에 넣는다.
//
// 사용 예:
//   render::ColorScopeInputs inputs;
//   inputs.layout = render::MakeColorScopeLayout(size);
//   inputs.color = ldr;
//   auto scopes = render::AddColorScopePasses(graph, cache, opened, inputs);
//   Draw(scopes.Value().color);
namespace rocks::render {

struct ColorScopeShaders {
    ShaderSet* shaderSet = nullptr;
    PostShaderPass bin;
    PostShaderPass draw;

    bool IsOpen() const noexcept {
        return shaderSet != nullptr && bin.map != nullptr && draw.map != nullptr;
    }
};

// 엔진 집합에서 CS 둘을 연다. 셰이더가 없으면(옛 쿠킹) 그 오류를 준다.
Result<void> OpenColorScopes(Allocator& allocator, ShaderSet& shaders,
                             ColorScopeShaders& out) noexcept;

struct ColorScopeInputs {
    ColorScopeLayout layout;
    // tone map 뒤 LDR(PostLdrFormat, 부호화 값, 원점 사각형 layout.viewSize)이다.
    GraphTexture color;
};

struct ColorScopeOutputs {
    // 그림을 겹친 색이다(PostLdrFormat, layout.viewSize). 글자는 없다.
    GraphTexture color;
    // 센 칸이다(uint, 배치는 셰이더 ColorScopes.rsh). 시험이 읽는다.
    GraphBuffer counts;
};

Result<ColorScopeOutputs> AddColorScopePasses(RenderGraph& graph, PipelineCache& cache,
                                              const ColorScopeShaders& opened,
                                              const ColorScopeInputs& inputs) noexcept;

} // namespace rocks::render
