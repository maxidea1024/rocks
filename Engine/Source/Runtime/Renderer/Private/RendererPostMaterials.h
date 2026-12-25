// 후처리 머티리얼을 그리는 구현이다(Renderer 내부 — Docs/Design/Renderer 51.9.6절 PP6c). view
// 하나를 그리는 동안만 산다: Prepare가 그릴 수 있는 머티리얼을 고르고, 장면 pass가 끝나면 SetScene·
// SetVelocity·SetTranslucency로 입력을 준 뒤, RendererGpu와 후처리 사슬이 자리마다 AddPasses를
// 부른다.
#pragma once

#include <Renderer/PostMaterialSource.h>
#include <Renderer/PostMaterials.h>
#include <Renderer/RendererGpu.h>

namespace rocks::render {

struct RendererGpu::PostMaterialContext {
    RendererGpu* renderer = nullptr;
    graphics::Device* device = nullptr;
    const RenderHandleTable* handles = nullptr;
    RenderGraph* graph = nullptr;
    PipelineCache* cache = nullptr;
    Array<ImportedTexture>* importedTextures = nullptr;
    SceneBuffers* buffers = nullptr;
    // View·Scene·SkyLight를 묶은 것이다(PostMaterial은 pass마다 여기에 더한다).
    const SharedConstantBindings* bindings = nullptr;
    const RenderViewResult* view = nullptr;
    // 이 장면에서 지금까지 쓴 PostMaterial 상수 블록 수다(view 사이에 이어진다).
    usize* blockIndex = nullptr;
};

class RendererGpu::PostMaterialPasses final : public PostMaterialSource {
public:
    PostMaterialPasses(Allocator& allocator, const PostMaterialContext& context) noexcept;

    // view의 목록에서 GPU 자원이 준비된 것만 남긴다. 오류: 할당 실패.
    Result<void> Prepare() noexcept;

    bool IsEmpty() const noexcept {
        return items_.IsEmpty();
    }

    // 머티리얼들이 읽는 scene texture id의 합집합이다(스텐실 시험을 하면 CustomStencil을 넣는다).
    uint32 UsedSceneTextures() const noexcept {
        return usedSceneTextures_;
    }

    // 시간 업스케일 뒤 자리의 머티리얼이 그 화면과 자리가 같아야 하는 앞 텍스처(장면 텍스처, 별도
    // 반투명, velocity, 스텐실, 앞 자리가 쓴 사용자 텍스처)를 읽는가다(54.8절 TS5c).
    bool ReadsSceneAfterUpscale() const noexcept {
        return readsSceneAfterUpscale_;
    }

    // 장면 텍스처를 모두 묶은 pass 파라미터와 1×1 검정 텍스처다.
    void SetScene(const MeshPassParameters* parameters, GraphTexture black) noexcept {
        parameters_ = parameters;
        black_ = black;
    }

    // PostProcessInput4다(null이면 검정).
    void SetVelocity(const PostMaterialImage& velocity) noexcept {
        velocity_ = velocity;
    }

    // PostProcessInput1이다(null이면 검정).
    void SetTranslucency(const PostMaterialImage& translucency) noexcept {
        translucency_ = translucency;
    }

    const PostMaterialImage& Translucency() const noexcept {
        return translucency_;
    }

    bool Has(material::BlendableLocation location) const noexcept override;
    Result<PostMaterialResult> AddPasses(const PostMaterialStage& stage) noexcept override;

private:
    struct Target;

    // 머티리얼이 쓸 곳을 정한다: 사슬의 새 텍스처 또는 사용자 장면 텍스처다.
    Result<Target> MakeTarget(const RenderMaterial& material, const PostMaterialStage& stage,
                              const PostMaterialImage& carried, bool keepsPixels) noexcept;
    // 입력을 출력에 옮긴다. 엔진 셰이더가 없으면 거짓이다(한 번 알린다).
    Result<bool> AddCopyPass(const PostMaterialImage& source, const Target& target) noexcept;
    // 머티리얼 하나를 target에 그린다. 그리지 못했으면 거짓이다(revision마다 한 번 알린다).
    Result<bool> AddMaterialPass(const PostMaterialItem& item, const PostMaterialStage& stage,
                                 const PostMaterialImage (&inputs)[PostMaterialInputCount],
                                 uint32 carriedInput, const Target& target) noexcept;

    PostMaterialContext context_;
    Array<PostMaterialItem> items_;
    UserSceneTextureStore<GraphTexture> userTextures_;
    const MeshPassParameters* parameters_ = nullptr;
    GraphTexture black_{};
    PostMaterialImage velocity_;
    PostMaterialImage translucency_;
    uint32 usedSceneTextures_ = 0;
    bool readsSceneAfterUpscale_ = false;
};

} // namespace rocks::render
