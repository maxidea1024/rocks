#pragma once

#include <Base/NumericLimits.h>
#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Math/IntVector.h>
#include <Core/Result.h>
#include <Graphics/DeviceCaps.h>
#include <MaterialSchema/MaterialShaderTraits.h>
#include <RenderData/RenderIds.h>
#include <RenderGraph/GraphTypes.h>
#include <ShaderCore/ShaderFormatFacts.h>

namespace rocks::render {

class RenderGraph;
class VirtualTextureGpu;
struct SceneGpuFrame;

// 피드백을 적는 그리기 하나가 묶을 것이다. 적을 판이 없어도 자원은 모두 있다.
struct RuntimeVirtualTextureFeedbackTarget {
    GraphTexture texture;
    // 셰이더가 쓰는 view다.
    GraphTextureView board;
    GraphConstantBuffer constants;
    // 거짓이면 셰이더가 아무것도 적지 않는다.
    bool isWritten = false;
};

// 이 장치에서 머티리얼의 픽셀 셰이더 가운데 피드백을 적는 퍼뮤테이션을 쓰는가다
// (Docs/Design/VirtualTexture 4.1절). otherStorageImages는 그 pass가 이미 쓰는 저장 이미지의 수다.
// 장치가 픽셀 단계의 저장 이미지를 지원하지 않거나 자리가 모자라면 거짓이고, 그때는 적지 않는
// 퍼뮤테이션으로 그린다. 색 대상과 저장 이미지가 상한을 나눠 갖는 장치(OpenGL ES, Vulkan)에서는
// 형식이 허락하는 색 대상의 수까지 더해서 본다.
ROCKS_RENDERER_API bool WritesVirtualTextureFeedback(
    const graphics::DeviceCaps& caps, const material::MaterialShaderTraitsFixed& traits,
    const shader::ShaderFormatFacts& format, uint32 otherStorageImages) noexcept;

// 이 머티리얼을 base pass로 그리려면 깊이 pass가 먼저 있어야 하는가다. 피드백을 적는 셰이더는 깊이
// 시험을 앞당긴다. 그래서 자르는 머티리얼이 깊이를 함께 쓰면 버린 픽셀도 깊이를 남긴다.
ROCKS_RENDERER_API bool
VirtualTextureFeedbackNeedsDepthPass(const graphics::DeviceCaps& caps,
                                     const material::MaterialShaderTraitsFixed& traits,
                                     const shader::ShaderFormatFacts& format) noexcept;

// 머티리얼 pass가 피드백을 적을 판을 view마다 준다(Docs/Design/VirtualTexture 7.8절). 판이 없거나
// 고른 view가 없으면 적지 않는 것을 준다. 그래서 피드백을 적는 셰이더는 어느 pass에서나 그릴 수
// 있다.
//
// 사용 예(장면마다):
//   feedback.BeginGraph(frameNumber);
//   ...                                    // 가상 텍스처의 페이지를 그리는 pass
//   feedback.OpenScene(frame, scene, renderSizes, textures);
//   feedback.SelectView(viewIndex);
//   auto target = feedback.Current(graph); // 머티리얼 그리기가 묶는다
//   ...
//   feedback.CloseScene();
//
// 스레드: 렌더 lane 전용이다.
class ROCKS_RENDERER_API RuntimeVirtualTextureFeedback {
public:
    RuntimeVirtualTextureFeedback() noexcept = default;

    RuntimeVirtualTextureFeedback(const RuntimeVirtualTextureFeedback&) = delete;
    RuntimeVirtualTextureFeedback& operator=(const RuntimeVirtualTextureFeedback&) = delete;

    // 그래프의 첫 장면에서 앞 그래프의 자원을 버린다. 같은 프레임의 다음 장면에서는 하는 일이
    // 없다.
    void BeginGraph(uint64 frame) noexcept;

    // 장면의 판을 만든다. renderSizes는 view마다의 렌더 크기이고, 적지 않는 view는 0이다. 이 장면의
    // 페이지를 그리는 pass를 모두 더한 뒤에 부른다. textures는 CloseScene까지 살아 있어야 한다.
    // 만들지 못하면 Error를 남기고 이 장면은 적지 않는다. 모든 장면이 성공한 프레임이 지나기
    // 전에는 다시 남기지 않는다.
    void OpenScene(const SceneGpuFrame& frame, const RenderSceneId& scene,
                   Span<const IntVec2> renderSizes, VirtualTextureGpu& textures) noexcept;

    void CloseScene() noexcept;

    // 이제부터 기록하는 그리기가 적는 view다. OpenScene에 준 순서다.
    void SelectView(usize view) noexcept;

    // 이제부터 기록하는 그리기는 적지 않는다.
    void SelectNone() noexcept;

    // 고른 view의 것이다. 같은 view에서는 같은 것을 준다. 오류: 그래프의 오류.
    Result<RuntimeVirtualTextureFeedbackTarget> Current(RenderGraph& graph) noexcept;

private:
    static constexpr usize NoView = NumericLimits<usize>::Max();

    // 적지 않는 것이다. 처음 쓸 때 만든다.
    Result<RuntimeVirtualTextureFeedbackTarget> Empty(RenderGraph& graph) noexcept;

    RuntimeVirtualTextureFeedbackTarget empty_;
    // 고른 view의 것이다. 아직 만들지 않았으면 board가 null이다.
    RuntimeVirtualTextureFeedbackTarget current_;
    VirtualTextureGpu* textures_ = nullptr;
    RenderSceneId scene_;
    usize view_ = NoView;
    uint64 graphFrame_ = 0;
    bool hasGraph_ = false;
    // 이 그래프에서 실패한 장면이 있는가다.
    bool hasFailed_ = false;
    bool isFailureReported_ = false;
};

} // namespace rocks::render
