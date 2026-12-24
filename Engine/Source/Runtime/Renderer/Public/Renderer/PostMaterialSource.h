#pragma once

#include <Core/Result.h>
#include <GraphicsTypes/PixelFormat.h>
#include <MaterialSchema/MaterialTraitEnums.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/PostMaterials.h>

// 후처리 사슬이 후처리 머티리얼을 부르는 길이다(Docs/Design/Renderer 51.9.6절 PP6c). 사슬은 자리와
// 입력만 알고, 머티리얼을 준비하고 그리는 일은 구현이 한다. 렌더러의 구현은
// RendererPostMaterials.cpp이고 시험은 가짜를 줄 수 있다.
//
// 사용 예(사슬 쪽):
//   if (inputs.materials != nullptr &&
//       inputs.materials->Has(material::BlendableLocation::SceneColorBeforeBloom)) {
//       render::PostMaterialStage stage;
//       stage.location = material::BlendableLocation::SceneColorBeforeBloom;
//       stage.inputs[0] = {sceneColor, {min, size, extent}};
//       stage.format = render::RendererSceneColorFormat;
//       auto drawn = inputs.materials->AddPasses(stage);   // 새 장면 색
//   }
namespace rocks::render {

// 텍스처와 그 안의 사각형이다. texture가 null이면 없는 입력(검정)이다.
struct PostMaterialImage {
    GraphTexture texture{};
    PostMaterialRect rect;
};

// 한 자리의 머티리얼 사슬 입력이다.
struct PostMaterialStage {
    material::BlendableLocation location = material::BlendableLocation::SceneColorAfterTonemapping;
    // PostProcessInput0–4다. 1(분리 반투명)과 4(velocity)는 구현이 채우므로 비워 둔다.
    PostMaterialImage inputs[PostMaterialInputCount];
    // 노출 텍스처(1×1, x가 배율)다. null이면 preExposure를 쓴다.
    GraphTexture exposure{};
    // 결과 형식이다.
    graphics::PixelFormat format = graphics::PixelFormat::RGBA16Float;
    // 결과 텍스처의 크기와 사각형이다. 크기가 0이면 이어 받는 입력과 같다.
    PostMaterialRect output;
};

struct PostMaterialResult {
    // 마지막 머티리얼의 결과다. drawn이 거짓이면 이어 받는 입력 그대로다.
    PostMaterialImage image;
    // 사슬 출력을 쓴 머티리얼이 하나라도 있는가다(사용자 장면 텍스처만 쓴 것은 세지 않는다).
    bool drawn = false;
};

class PostMaterialSource {
public:
    virtual ~PostMaterialSource() noexcept = default;

    // 그 자리에 그릴 머티리얼이 있는가다.
    virtual bool Has(material::BlendableLocation location) const noexcept = 0;
    // 그 자리의 머티리얼을 순서대로 그린다. 오류: 그래프 자원 만들기 실패. 한 머티리얼을 그리지
    // 못한 것은 오류가 아니다(알리고 건너뛴다).
    virtual Result<PostMaterialResult> AddPasses(const PostMaterialStage& stage) noexcept = 0;
};

} // namespace rocks::render
