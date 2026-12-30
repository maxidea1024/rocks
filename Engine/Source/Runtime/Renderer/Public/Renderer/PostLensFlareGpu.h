#pragma once

#include <Base/Types.h>
#include <Core/Math/IntVector.h>
#include <Core/Result.h>
#include <GraphicsTypes/PixelFormat.h>
#include <RenderBase/PipelineCache.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/PostLensGpu.h>
#include <RendererShaders/LensShaderParameters.h>

// lens flare pass다(Docs/Design/Renderer 51.7.4절 PP4b — UE PostProcessLensFlares.cpp). 축소한 장면
// 색에서 문턱보다 밝은 texel마다 보케 모양을 그리고, 그 그림을 크기와 방향을 바꿔 여덟 번 bloom에
// 더한다.
//
// 사용 예(사슬이 bloom 다음에):
//   if (render::LensFlareEnabled(settings, lens.settings)) {
//       render::LensFlareInputs inputs;
//       inputs.source = chainStage;        // LensFlareSourceStage(품질)번 축소 단
//       inputs.sourceSize = stageSize;
//       inputs.bloom = bloom;              // 없으면 null
//       inputs.outputSize = bloomSize;
//       auto flares = render::AddLensFlarePasses(graph, cache, settings, lens, inputs);
//   }
namespace rocks::render {

// 흐린 그림의 형식이다.
inline constexpr graphics::PixelFormat LensFlareBlurFormat = graphics::PixelFormat::RGBA16Float;

struct LensFlareInputs {
    // 밝은 곳을 찾을 장면 색(노출 전 배율을 곱한 값)과 그 크기다. 텍스처 전체를 쓴다.
    GraphTexture source;
    IntVec2 sourceSize;
    // 상을 더할 bloom(outputSize 크기)이다. null이면 검정에 더한다.
    GraphTexture bloom;
    IntVec2 outputSize;
};

struct LensFlareOutputs {
    // 보케를 그린 그림(sourceSize LensFlareBlurFormat)이다. 화면을 반으로 줄인 것이다.
    GraphTexture blur;
    // bloom + lens flare(outputSize PostBloomFormat)다.
    GraphTexture color;
};

// 내장 보케(MakeBuiltinLensFlareBokeh, 밉 전체)를 그래프에 올린다.
ROCKS_RENDERER_API Result<PostLensTexture> AddBuiltinLensFlareBokeh(RenderGraph& graph) noexcept;

// 사각형 하나로 묶는 칸의 변(texel)이다. bokehWidth는 입력 픽셀 단위의 보케 폭이다. 24 픽셀보다
// 작으면 1(texel마다 하나)이고, 크면 보케 폭의 1/12이다. 그래서 사각형 수 × 넓이가 입력 넓이의
// 정해진 배수를 넘지 않는다. 예: LensFlareCellSize(137.6f)는 11이다.
ROCKS_RENDERER_API int32 LensFlareCellSize(float bokehWidth) noexcept;

// 입력 크기를 cellSize(1 이상) 칸으로 나눈 열·행 수다. 끝에 남는 texel도 한 칸으로 센다.
ROCKS_RENDERER_API IntVec2 LensFlareCellCount(IntVec2 size, int32 cellSize) noexcept;

// 흐리기 상수다. size는 입력 크기, bokeh는 보케 텍스처다.
ROCKS_RENDERER_API LensFlareBlurConstants MakeLensFlareBlurConstants(
    const PostLensSettings& lens, IntVec2 size, const PostLensTexture& bokeh) noexcept;

// 합치기 상수다. bloomIntensity는 PostSettings::bloomIntensity다(상의 밝기에 곱한다 — UE).
ROCKS_RENDERER_API LensFlareCompositeConstants MakeLensFlareCompositeConstants(
    const PostLensSettings& lens, float bloomIntensity, IntVec2 size, bool hasBloom) noexcept;

// 두 pass를 넣는다. LensFlareEnabled일 때만 부른다. 오류: 열리지 않은 셰이더, 빈 입력, 0 이하
// 크기는 InvalidArgument, 그 밖은 그래프·파이프라인 오류다.
ROCKS_RENDERER_API Result<LensFlareOutputs>
AddLensFlarePasses(RenderGraph& graph, PipelineCache& cache, const PostSettings& settings,
                   const PostLensInputs& lens, const LensFlareInputs& inputs) noexcept;

} // namespace rocks::render
