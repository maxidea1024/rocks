#pragma once

#include <Base/Types.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Matrix4.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Graphics/Device.h>
#include <GraphicsTypes/PixelFormat.h>
#include <RenderBase/PipelineCache.h>
#include <RenderBase/ShaderSet.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/PostShaderPass.h>

// 거친 굴절의 그래프 쪽이다(Docs/Design/Renderer 53.10절 FU10). 굴절 누적이 더 쓰는 대상의 형식과
// 배경 밉을 만드는 pass가 있다. 배경으로 장면 색을 다시 쓰는 pass는 Renderer/DistortionGpu.h다.
//
// 사용 예(굴절이 보이고 흐림을 켠 view마다 한 번):
//   render::RoughRefractionBackgroundInputs inputs;
//   inputs.color = color;  inputs.depth = depth;  inputs.renderSize = renderSize;  ...
//   auto background = render::AddRoughRefractionBackgroundPasses(graph, device, cache, engineSet,
//                                                                shaders, inputs);
namespace rocks::render {

// 누적 대상 1(더하기 — r 분산, g coverage)과 대상 2(최솟값 — 가장 가까운 굴절 표면까지의 거리,
// m)의 형식과, 대상 2를 지우는 값(R16Float 상한)이다.
inline constexpr graphics::PixelFormat RoughRefractionVarianceFormat =
    graphics::PixelFormat::RG16Float;
inline constexpr graphics::PixelFormat RoughRefractionDistanceFormat =
    graphics::PixelFormat::R16Float;
inline constexpr float RoughRefractionMaximumDistance = 65504.0f;

struct RoughRefractionShaders {
    PostShaderPass copy;
    PostShaderPass filter;

    bool IsOpen() const noexcept {
        return copy.map != nullptr && filter.map != nullptr;
    }
};

struct RoughRefractionBackgroundInputs {
    // 1표본 장면 색과 그 안 view 사각형의 왼쪽 위다.
    GraphTexture color;
    IntVec2 colorRectMin;
    // 1표본 장면 깊이와 그 안 view 사각형의 왼쪽 위다.
    GraphTexture depth;
    IntVec2 depthRectMin;
    IntVec2 renderSize;
    Mat4d clipToView = Mat4d::Identity();
    // 색의 상한(0보다 크다)과 밉 수(RoughRefractionMipCount)다.
    float maxLuminance = 0.0f;
    uint32 mipCount = 0;
};

// 장치가 누적 대상 셋을 서로 다른 블렌드로 그릴 수 있는가다. 아니면 렌더러는 흐림 없는 굴절을
// 그린다.
ROCKS_RENDERER_API bool SupportsRoughRefraction(const graphics::Device& device) noexcept;

// 엔진 집합에서 배경 CS 둘을 연다. 실패: 셰이더가 없음(엔진 셰이더 쿠킹이 오래됨) NotFound, 자원
// map 오류 — Log Error.
ROCKS_RENDERER_API Result<void> OpenRoughRefraction(Allocator& allocator, ShaderSet& shaders,
                                                    RoughRefractionShaders& out) noexcept;

// 배경 텍스처(rgb 색, a 카메라 거리 m — renderSize 크기, 원점 사각형, 밉마다 흐림)를 만든다. 실패:
// 색·깊이가 null, 크기·밉 수·색 상한이 0 이하 InvalidArgument(Log Error), 그래프·파이프라인 오류.
ROCKS_RENDERER_API Result<GraphTexture> AddRoughRefractionBackgroundPasses(
    RenderGraph& graph, const graphics::Device& device, PipelineCache& cache, ShaderSet& shaders,
    const RoughRefractionShaders& opened, const RoughRefractionBackgroundInputs& inputs) noexcept;

} // namespace rocks::render
