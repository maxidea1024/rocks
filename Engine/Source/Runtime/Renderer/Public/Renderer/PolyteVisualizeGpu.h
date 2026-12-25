#pragma once

#include <Base/Types.h>
#include <Core/Math/IntVector.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <GraphicsTypes/PixelFormat.h>
#include <RenderBase/ShaderSet.h>
#include <RenderData/ViewDesc.h>
#include <RenderGraph/GraphTypes.h>
#include <Renderer/PolyteFallbackGpu.h>
#include <Renderer/PolyteOverdrawGpu.h>
#include <Renderer/PostShaderPass.h>

namespace rocks::render {

struct PolyteFallbackRows;
struct PolyteStatistics;
struct PolyteViewOutput;
struct SceneGpuFrame;
struct ViewConstants;

// 시각화 한 번의 입력이다. 모두 이 그래프의 것이다.
struct PolyteVisualizeInputs {
    PolyteVisualization mode = PolyteVisualization::None;
    // 그린 결과다. 비었으면 화면 전체를 어둡게 한다.
    const PolyteViewOutput* drawn = nullptr;
    const ViewConstants* view = nullptr;
    // PolyteBinding의 page와 섹션 상태 표다. drawn이 비었으면 null이어도 된다.
    GraphBufferView pages;
    GraphBufferView sections;
    // GPU Scene 항목과 보통 메시로 그린 인스턴스다. Fallback만 읽는다. fallbacks가 null이면 이유를
    // 칠하지 않는다.
    GraphBufferView scene;
    const PolyteFallbackRows* fallbacks = nullptr;
    // 화면에 글자로 쓸 통계다(null이면 쓰지 않는다).
    const PolyteStatistics* statistics = nullptr;
    // 장면 깊이와 그 안 view 사각형의 시작, 그 사각형의 크기다.
    GraphTexture sceneDepth;
    IntVec2 depthOrigin;
    IntVec2 renderSize;
    // 덮기 전의 화면(sRGB 부호 값)과 덮은 결과다. 둘 다 원점에서 시작하는 targetSize 크기다.
    GraphTexture color;
    GraphTexture target;
    IntVec2 targetSize;
    graphics::PixelFormat targetFormat = graphics::PixelFormat::Unknown;
};

// Polyte가 그린 것을 색으로 보인다(Docs/Design/Polyte 6.5절, UE NaniteVisualizationData). 후처리
// 사슬이 톤 매핑 뒤에 부르고, 글자는 AddPolyteVisualizationLabels가 따로 더한다.
//
// 사용 예(렌더 lane):
//   PolyteVisualizeInputs inputs;
//   inputs.mode = view.polyteVisualization;
//   inputs.drawn = &drawn;                        // PolyteViewGpu::AddMain의 결과
//   ... 깊이와 색을 채운다 ...
//   (void)visualizer.AddPass(frame, inputs);
class ROCKS_RENDERER_API PolyteVisualizeGpu {
public:
    explicit PolyteVisualizeGpu(Allocator& allocator) noexcept;
    PolyteVisualizeGpu(const PolyteVisualizeGpu&) = delete;
    PolyteVisualizeGpu& operator=(const PolyteVisualizeGpu&) = delete;

    // 엔진 셰이더에서 연다. 오류: 집합에 없으면 NotFound, 할당 실패.
    Result<void> Open(ShaderSet& shaders) noexcept;

    bool IsOpen() const noexcept {
        return shader_.map != nullptr;
    }

    // target을 덮는다. 오류: 입력이 모자라면 InvalidArgument, 할당·그래프·파이프라인 오류.
    Result<void> AddPass(const SceneGpuFrame& frame,
                         const PolyteVisualizeInputs& inputs) const noexcept;

private:
    Allocator* allocator_;
    PostShaderPass shader_;
    PolyteOverdrawGpu overdraw_;
    PolyteFallbackGpu fallback_;
};

} // namespace rocks::render
