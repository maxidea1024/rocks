#pragma once

#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <GraphicsTypes/PixelFormat.h>
#include <RenderBase/PipelineCache.h>
#include <RenderBase/ShaderSet.h>
#include <RenderData/ViewColorSettings.h>
#include <RenderData/ViewDisplayOutput.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/AcesTransform.h>
#include <Renderer/DisplayOutput.h>
#include <Renderer/PostColor.h>
#include <Renderer/PostShaderPass.h>

// 톤 매핑 LUT의 그래프 쪽이다(Docs/Design/Renderer 51.8절 PP5a — UE PostProcessCombineLUTs.cpp).
// 흰색 균형·색 보정·톤 매핑·LUT 텍스처·fade를 3D LUT 하나로 만들고 tone map PS는 그것만 읽는다.
// ACES면 출력 변환을 담은 LUT를 앞에서 하나 더 만든다.
//
// 사용 예(사슬의 tone map 앞에서):
//   render::PostColorInputs inputs;
//   inputs.settings = view.colorSettings;
//   inputs.fade = view.fade;
//   inputs.acesTables = &tables;            // 렌더러가 하나를 가진다
//   auto color = render::AddColorLutPasses(graph, cache, opened, view.post, inputs);
//   Sample(color.Value().lut);
namespace rocks::render {

struct PostSettings;

// LUT 형식이다. 값은 SDR 출력이면 선형 표시 색, 다른 출력이면 PQ 신호다(51.8.15절 PP5d1).
inline constexpr graphics::PixelFormat ColorLutFormat = graphics::PixelFormat::RGBA16Float;

// 열린 LUT 셰이더와 그 셰이더 집합이다.
struct PostColorShaders {
    ShaderSet* shaderSet = nullptr;
    PostShaderPass combineLut;
    PostShaderPass acesOutput1;
    PostShaderPass acesOutput2;

    bool IsOpen() const noexcept {
        return shaderSet != nullptr && combineLut.map != nullptr;
    }
};

// 섞을 LUT 텍스처 하나다. 폭이 height²인 2D 텍스처이고 sRGB 형식이 아니다.
struct PostColorLutTexture {
    GraphTexture texture;
    uint32 height = 0;
    float weight = 0.0f;
};

// 색 설정(PostSettings::color와 film*) 말고 LUT가 받는 값이다.
struct PostColorInputs {
    ViewColorSettings settings;
    ViewFade fade;
    ViewDisplayOutput output;
    // 그릴 텍스처와 원래 색의 가중이다(SelectGradingLuts). 합은 1이다.
    PostColorLutTexture luts[GradingLutSelection::MaxLuts];
    uint32 lutCount = 0;
    float neutralWeight = 1.0f;
    // ACES 2.0이 읽는 표다. 화면이 바뀌면 pass를 넣을 때 다시 만든다. ACES 2.0이나
    // HDR 출력이면 있어야 한다.
    AcesTransformTables* acesTables = nullptr;
};

struct PostColorOutputs {
    // 톤 매핑 LUT(한 변 size)와 칸의 간격이다. pqShaper면 PQ, 아니면 로그다.
    GraphTexture lut;
    uint32 size = 0;
    bool pqShaper = false;
    // ACES 출력 변환 LUT다. ACES도 HDR 출력도 아니면 null이다.
    GraphTexture acesLut;
};

// 셰이더 집합에서 LUT 타입을 연다. 하나라도 없으면 그 오류이고 out은 그대로다.
ROCKS_RENDERER_API Result<void> OpenPostColor(Allocator& allocator, ShaderSet& shaders,
                                              PostColorShaders& out) noexcept;

// LUT를 만드는 pass를 넣는다. 오류: 열리지 않은 셰이더, 범위 밖 설정(ValidateColorSettings),
// 텍스처나 높이가 없는 LUT, 표 없는 ACES 2.0은 InvalidArgument, 그 밖은 그래프·파이프라인 오류다.
ROCKS_RENDERER_API Result<PostColorOutputs>
AddColorLutPasses(RenderGraph& graph, PipelineCache& cache, const PostColorShaders& opened,
                  const PostSettings& settings, const PostColorInputs& inputs) noexcept;

} // namespace rocks::render
