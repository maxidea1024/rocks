#pragma once

#include <Base/Types.h>
#include <Core/Math/IntVector.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <GraphicsTypes/PixelFormat.h>
#include <RenderBase/PipelineCache.h>
#include <RenderBase/ShaderSet.h>
#include <RenderData/PostLensSettings.h>
#include <RenderData/ViewLensSettings.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/PostShaderPass.h>
#include <RendererShaders/LensShaderParameters.h>
#include <RendererShaders/LensShaderTypes.h>

// 렌즈·필름 효과의 그래프 쪽이다(Docs/Design/Renderer 51.7절 PP4). tone map 안에서 하는 효과
// (vignette·tint·색수차·먼지 mask·film grain)는 상수 블록 하나로 사슬의 tone map에 넘기고, film
// grain 텍스처의 평균은 앞에서 CS로 구한다. lens flare pass는 Renderer/PostLensFlareGpu.h다.
//
// 사용 예(렌더러가 view마다):
//   render::PostLensInputs lens;
//   lens.shaders = &opened;            // OpenPostLens
//   lens.shaderSet = &set;
//   lens.settings = view.lensSettings;
//   lens.filmGrain = grainTexture;     // 없으면 내장 grain
//   lens.lensFlareBokeh = bokeh;       // 없으면 내장 보케
//   chainInputs.lens = &lens;
namespace rocks::render {

struct PostSettings;

// film grain 합 텍스처의 형식이다.
inline constexpr graphics::PixelFormat FilmGrainSumFormat = graphics::PixelFormat::RGBA32Float;

// tone map PS가 읽는 렌즈 텍스처(먼지 mask·vignette·grain·grain 합)와 상수 블록의 이름이다.
inline constexpr uint32 PostLensTextureCount = 4;
inline constexpr const char* PostLensTextureNames[PostLensTextureCount] = {
    "DirtMask", "VignetteTexture", "FilmGrain", "FilmGrainSum"};
inline constexpr char PostLensBlockName[] = "PostLens";

// 열린 렌즈 셰이더다.
struct PostLensShaders {
    PostShaderPass filmGrainReduce;
    // lens flare의 보케 그리기(PS와 그 짝인 VS entry)와 합치기다.
    PostShaderPass lensFlareBlur;
    uint32 lensFlareBlurVertexEntry = NoShaderSetEntry;
    PostShaderPass lensFlareComposite;

    bool IsOpen() const noexcept {
        return filmGrainReduce.map != nullptr;
    }
};

// 효과가 읽는 텍스처 하나다(import한 것). texture가 null이면 없다.
struct PostLensTexture {
    GraphTexture texture;
    // 밉 0 크기와 밉 수다.
    IntVec2 size;
    uint32 mips = 1;

    bool Present() const noexcept {
        return !texture.IsNull() && size.x > 0 && size.y > 0 && mips > 0;
    }
};

// 사슬이 받는 렌즈 입력이다. 세기와 색은 PostSettings::lens(ResolveLensSettings를 거친 값)다.
struct PostLensInputs {
    // OpenPostLens가 연 셰이더와 그 셰이더 집합이다.
    const PostLensShaders* shaders = nullptr;
    ShaderSet* shaderSet = nullptr;
    // RenderView::lensSettings다.
    ViewLensSettings settings;
    PostLensTexture bloomDirtMask;
    PostLensTexture vignette;
    PostLensTexture filmGrain;
    PostLensTexture lensFlareBokeh;
};

// 셰이더 집합에서 렌즈 타입을 연다. 하나라도 없으면 그 오류이고 out은 그대로다.
ROCKS_RENDERER_API Result<void> OpenPostLens(Allocator& allocator, ShaderSet& shaders,
                                             PostLensShaders& out) noexcept;

// 내장 grain 텍스처(MakeBuiltinFilmGrain)를 그래프에 올린다.
ROCKS_RENDERER_API Result<PostLensTexture> AddBuiltinFilmGrain(RenderGraph& graph) noexcept;

// grain 텍스처 밉 0의 texel 합(1 × 1 FilmGrainSumFormat)을 만든다. 오류: 열리지 않은 셰이더나 빈
// 텍스처는 InvalidArgument, 그 밖은 그래프·파이프라인 오류다.
ROCKS_RENDERER_API Result<GraphTexture>
AddFilmGrainSumPasses(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                      const PostLensShaders& opened, const PostLensTexture& grain) noexcept;

// 뒤집지 않은 화면 좌표([−1, 1], y는 아래가 +) → vignette 자리(y는 위가 +)의 배율이다. 원·타원은
// 화면 비율과 상관없이 모서리가 같은 원 위에 온다.
struct VignetteSpace {
    float scaleX = 0.0f;
    float scaleY = 0.0f;
};

ROCKS_RENDERER_API VignetteSpace ComputeVignetteSpace(VignetteType type, IntVec2 viewSize) noexcept;

// tone map의 렌즈 상수를 정하는 값이다.
struct PostLensPlan {
    IntVec2 viewSize;
    uint32 frameIndex = 0;
    int32 filmGrainSequenceLength = 1;
    // 읽을 텍스처다(null이면 그 효과가 없다).
    PostLensTexture bloomDirtMask;
    PostLensTexture vignette;
    PostLensTexture filmGrain;
    // bloom이 있는가다. 먼지 mask는 bloom에만 나타난다.
    bool hasBloom = false;
};

// tone map의 렌즈 상수다. 텍스처가 없는 효과와 세기가 0인 효과는 꺼진 값이다.
ROCKS_RENDERER_API PostLensConstants MakePostLensConstants(const PostSettings& settings,
                                                           const PostLensPlan& plan) noexcept;

// tone map이 받는 렌즈 값이다. textures는 PostLensTextureNames 순서이고 쓰지 않는 자리는 빈
// 텍스처다.
struct TonemapLens {
    PostLensConstants constants{};
    GraphTexture textures[PostLensTextureCount];
    // vignette를 그리는가다. Texture인데 텍스처가 없으면 거짓이다.
    bool vignette = true;
};

// tone map이 읽을 텍스처를 준비한다(film grain이 켜졌으면 합 pass를 넣는다). lens가 null이면
// 텍스처나 셰이더가 필요한 효과가 없다. empty는 쓰지 않는 자리에 묶을 텍스처다. plan의 텍스처
// 칸은 이 함수가 채운다.
ROCKS_RENDERER_API Result<TonemapLens>
PrepareTonemapLens(RenderGraph& graph, PipelineCache& cache, const PostSettings& settings,
                   const PostLensInputs* lens, PostLensPlan plan, GraphTexture empty) noexcept;

} // namespace rocks::render
