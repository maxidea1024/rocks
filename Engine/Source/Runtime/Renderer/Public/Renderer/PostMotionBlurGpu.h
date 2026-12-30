#pragma once

#include <Base/Types.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/Vector4.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Graphics/DeviceTypes.h>
#include <RenderBase/PipelineCache.h>
#include <RenderBase/ShaderSet.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/PostMotionBlur.h>
#include <Renderer/PostShaderPass.h>
#include <RendererShaders/MotionBlurShaderTypes.h>

// motion blur pass의 그래프 쪽이다(Docs/Design/Renderer 51.6.5·51.6.6절 PP3b — UE
// PostProcessMotionBlur.cpp AddMotionBlurPass). 켜는 조건과 크기는 Renderer/PostMotionBlur.h의
// 계획이 정하고, 여기서는 계획대로 pass를 넣는다: 깊이·velocity 펴기 → 16 × 16 픽셀 타일의 움직임
// 범위 → 움직임이 닿는 타일까지 넓히기 → 장면 색 흐리기.
//
// 사용 예(motion blur를 그리는 view마다):
//   render::MotionBlurInputs inputs;  // TAA 뒤 장면 색, 깊이·velocity, 계획
//   auto blurred = render::AddMotionBlurPasses(graph, cache, set, opened, inputs);
//   sceneColor = blurred.Value();
namespace rocks::render {

// 결과 색과 중간 텍스처의 형식이다. UE는 펴진 velocity에 R11G11B10F도 쓰지만 GLES 3.1에 그 쓰기
// image 형식이 없어 하나로 둔다.
inline constexpr graphics::PixelFormat MotionBlurFormat = graphics::PixelFormat::RGBA16Float;
// 타일을 그리기로 넓힐 때의 깊이 형식이다.
inline constexpr graphics::PixelFormat MotionBlurScatterDepthFormat =
    graphics::PixelFormat::D32Float;

// 열린 motion blur 셰이더다. 배열 번호는 MotionBlurDirectionsPermutation이다.
struct MotionBlurShaders {
    PostShaderPass flatten;
    PostShaderPass tileReduce[MotionBlurDirectionsCount];
    PostShaderPass tileGather[MotionBlurDirectionsCount];
    // 타일 그리기 PS(map은 VS와 PS의 자원이다)와 그 VS다.
    PostShaderPass tileScatter;
    uint32 tileScatterVertexEntry = NoShaderSetEntry;
    PostShaderPass filter[MotionBlurDirectionsCount];

    bool IsOpen() const noexcept {
        return filter[MotionBlurDirectionsCount - 1].map != nullptr;
    }
};

// 타일마다의 움직임 범위다(계획의 tileCount 크기, 색 픽셀 단위 직교 좌표).
struct MotionBlurTiles {
    // 가장 짧은 움직임 xy와 가장 긴 움직임 zw다.
    GraphTexture range0;
    // 방향이 다른 것 가운데 가장 긴 움직임 xy다. 계획의 directions가 1이면 null이다.
    GraphTexture range1;
};

// motion blur 입력이다. 빌려 쓰며 pass를 넣는 동안만 유효하면 된다.
struct MotionBlurInputs {
    // 흐릴 색(TAA 뒤)과 그 텍스처 크기, 그 안의 view 사각형 최솟점이다. 사각형 크기는 계획의
    // colorSize다.
    GraphTexture sceneColor;
    IntVec2 colorExtent;
    IntVec2 colorRectMin;
    // 1표본 깊이(device Z)·velocity와 그 안의 view 사각형 최솟점이다. 사각형 크기는 계획의
    // velocitySize다.
    GraphTexture sceneDepth;
    GraphTexture velocity;
    IntVec2 viewRectMin;
    // ComputeInvDeviceZToWorldZTransform(viewToClipNoJitter)다(원근·직교).
    Vec4 depthTransform;
    // 현재 → 이전 clip 행렬(RenderViewResult::clipToPrevClip)이다.
    Mat4d clipToPrevClip = Mat4d::Identity();
    // 색이 렌즈 왜곡한 화면이면(54.8절 TS5c) 그 LUT와 크기다. 깊이·velocity는 곧은 화면이다.
    // null이면 색도 곧은 화면이다.
    GraphTexture lensDistortionLut{};
    IntVec2 lensDistortionLutSize;
    // 결과의 알파를 화면 밖으로 보내는가다. 참이면 0·1에 아주 가까운 알파를 맞춘다.
    bool propagateAlpha = false;
    const MotionBlurPlan* plan = nullptr;
};

// 셰이더 집합에서 motion blur 타입을 연다. 하나라도 없으면 그 오류이고 out은 그대로다.
ROCKS_RENDERER_API Result<void> OpenMotionBlur(Allocator& allocator, ShaderSet& shaders,
                                               MotionBlurShaders& out) noexcept;

// 깊이·velocity를 텍스처 하나(계획의 velocitySize 크기, 원점부터 — 길이, 각, view 깊이, 0)로 편다.
// 이 함수들의 오류: 열리지 않은 셰이더·null 입력·맞지 않는 사각형은 InvalidArgument, 그 밖은
// 그래프·파이프라인 오류다.
ROCKS_RENDERER_API Result<GraphTexture>
AddMotionBlurFlattenPass(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                         const MotionBlurShaders& opened, const MotionBlurInputs& inputs) noexcept;

// 펴진 velocity에서 타일의 움직임 범위를 구한다.
ROCKS_RENDERER_API Result<MotionBlurTiles>
AddMotionBlurTileReducePass(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                            const MotionBlurShaders& opened, const MotionBlurPlan& plan,
                            GraphTexture flat) noexcept;

// 타일 범위를 그 움직임이 닿는 타일까지 넓힌다. 계획의 scatter면 그리기로, 아니면 이웃 3 타일을
// 읽어 넓힌다.
ROCKS_RENDERER_API Result<MotionBlurTiles>
AddMotionBlurTileSpreadPasses(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                              const MotionBlurShaders& opened, const MotionBlurPlan& plan,
                              const MotionBlurTiles& tiles) noexcept;

// 색을 흐린 새 텍스처(계획의 colorSize 크기, 원점부터)를 만든다. 계획의 separable이면 결과를 한 번
// 더 흐린다. tiles는 넓힌 범위다.
ROCKS_RENDERER_API Result<GraphTexture>
AddMotionBlurFilterPasses(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                          const MotionBlurShaders& opened, const MotionBlurInputs& inputs,
                          GraphTexture flat, const MotionBlurTiles& tiles) noexcept;

// 위 pass를 차례로 넣고 흐린 색을 준다.
ROCKS_RENDERER_API Result<GraphTexture>
AddMotionBlurPasses(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                    const MotionBlurShaders& opened, const MotionBlurInputs& inputs) noexcept;

} // namespace rocks::render
