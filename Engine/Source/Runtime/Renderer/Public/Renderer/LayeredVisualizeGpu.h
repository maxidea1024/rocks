#pragma once

#include <Base/Types.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <GraphicsTypes/PixelFormat.h>
#include <RenderBase/ShaderSet.h>
#include <RenderData/ViewDesc.h>
#include <RenderGraph/GraphTypes.h>
#include <Renderer/LayeredVisualizeLabels.h>
#include <Renderer/PostShaderPass.h>

namespace rocks::render {

struct RendererSceneOutput;
struct RenderView;
struct SceneGpuFrame;

// 표면 저장 시각화 한 번의 입력이다. 모두 이 그래프의 것이다.
struct LayeredVisualizeInputs {
    LayeredVisualization mode = LayeredVisualization::None;
    LayeredVisualizeStorage storage;
    // 다층 저장이면 화소 데이터와 최상층 데이터가, GBuffer 저장이면 GBuffer가 있어야 한다. GBuffer
    // D는 없을 수 있다.
    GraphTexture layeredSurface;
    GraphTexture layeredTopLayer;
    GraphTexture gbufferA;
    GraphTexture gbufferB;
    GraphTexture gbufferC;
    GraphTexture gbufferD;
    // 위 텍스처 안의 view 사각형이다.
    IntVec2 viewRectMin;
    IntVec2 viewRectSize;
    // 카메라가 보는 방향(world, 길이 1)이다.
    Vec3d viewForward{1.0, 0.0, 0.0};
    // 속성을 볼 자리다. targetSize 안의 픽셀이고, 밖이면 가운데를 본다.
    IntVec2 probe{-1, -1};
    // 덮기 전의 화면(sRGB 부호 값)과 덮은 결과다. 둘 다 원점에서 시작하는 targetSize 크기다.
    GraphTexture color;
    GraphTexture target;
    IntVec2 targetSize;
    graphics::PixelFormat targetFormat = graphics::PixelFormat::Unknown;
    // 후처리 글자의 글꼴이다(AddMiniFontTexture).
    GraphTexture font;
};

// view와 그 장면 출력의 입력이다. 덮을 화면(color·target·targetSize·targetFormat·font)은 비어 있다.
// 출력 픽셀인 ViewDesc::layeredVisualizationPixel은 render 크기의 픽셀로 바꾼다.
// irradianceExposure는 구운 조명이 있는 view(ViewFlagBakedLighting)의 노출 배율이고, 없으면 0이다.
ROCKS_RENDERER_API LayeredVisualizeInputs MakeLayeredVisualizeInputs(
    const RenderView& view, const RendererSceneOutput& output, float irradianceExposure) noexcept;

// 표면 저장의 상태를 색과 글자로 보인다(Docs/Design/LayeredSurface 13장 — UE
// SubstrateVisualize). 후처리 사슬이 톤 매핑 뒤에 부르고, 이름은 AddLayeredVisualizationLabels가
// 따로 더한다.
//
// 사용 예(렌더 lane):
//   LayeredVisualizeInputs inputs;
//   inputs.mode = view.layeredVisualization;
//   inputs.storage = {true, 40, 4};
//   inputs.layeredSurface = output.layeredSurface;
//   ... 최상층 데이터와 색을 채운다 ...
//   (void)visualizer.AddPass(frame, inputs);
class ROCKS_RENDERER_API LayeredVisualizeGpu {
public:
    explicit LayeredVisualizeGpu(Allocator& allocator) noexcept;
    LayeredVisualizeGpu(const LayeredVisualizeGpu&) = delete;
    LayeredVisualizeGpu& operator=(const LayeredVisualizeGpu&) = delete;

    // 엔진 셰이더에서 연다. 오류: 집합에 없으면 NotFound, 할당 실패.
    Result<void> Open(ShaderSet& shaders) noexcept;

    void Close() noexcept;

    bool IsOpen() const noexcept {
        return shader_.map != nullptr;
    }

    // target을 덮는다. 오류: 입력이 모자라면 InvalidArgument, 할당·그래프·파이프라인 오류.
    Result<void> AddPass(const SceneGpuFrame& frame,
                         const LayeredVisualizeInputs& inputs) const noexcept;

private:
    Allocator* allocator_;
    PostShaderPass shader_;
};

} // namespace rocks::render
