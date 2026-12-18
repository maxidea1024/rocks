// 머티리얼 메시 pass의 그리기 묶기 도구다(Renderer 내부 — RendererGpu.cpp에서 옮겼다: 메시 pass와
// decal pass가 같이 쓴다, Docs/Design/Renderer 23.5절·30.5절). 머티리얼 상수·텍스처·공유 샘플러
// 자리와 그래프 텍스처 import, 장면 자원 버퍼 view 이름이다.
#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Graphics/PipelineState.h>
#include <Graphics/ShaderBindings.h>
#include <RenderBase/RenderHandle.h>
#include <RenderBase/ShaderResourceMap.h>
#include <RenderBase/SharedConstantSlotMap.h>
#include <RenderGraph/RenderGraph.h>

namespace rocks::render {

// 장면 자원의 버퍼 view 이름(생성 HLSL — 포함 멤버 sceneResources)과 그 자리다.
inline constexpr uint32 InstanceDataSlot = 0;
inline constexpr uint32 InstanceIndicesSlot = 1;
// Forward+ 광원 자원 slot이다(24.5절 RS1d — base pass만 읽는다).
inline constexpr uint32 ForwardLightDataSlot = 2;
inline constexpr uint32 ForwardLightGridSlot = 3;
// skin 레코드(SceneResources::skinData — 38.5a절 RS12a)다.
inline constexpr uint32 SkinDataSlot = 4;
// morph 변화량(SceneResources::morphDeltas — 38.5c절 RS12c)이다.
inline constexpr uint32 MorphDeltasSlot = 5;
// 천 결과(SceneResources::clothVertices — 38.5e절 RS12e)다.
inline constexpr uint32 ClothVerticesSlot = 6;
// 이종 볼륨 AVSM 버퍼(MeshPassParameters::heterogeneousVolumeShadowAvsm — 47.5e절 HV6b)다.
inline constexpr uint32 HeterogeneousVolumeShadowAvsmSlot = 7;

// 머티리얼 생성 원문의 자원 이름은 MaterialSchema MaterialBindingNames.h다(원문 작성기·UI 렌더러와
// 공유 — MaterialSystem 7.4절 9항).
// 머티리얼 자원 자리의 "없음" 표지다.
inline constexpr uint32 NoMaterialBindingSlot = 0xFFFF'FFFFu;
// 머티리얼 자원을 묶는 단계 수(정점·픽셀)다.
inline constexpr uint32 MaterialStageCount = 2;
inline constexpr graphics::ShaderStage MaterialStages[MaterialStageCount] = {
    graphics::ShaderStage::Vertex, graphics::ShaderStage::Pixel};

// 머티리얼 자원 자리 stage의 묶기 단계다. 그래픽스 pass는 (정점, 픽셀)이고 compute pass는 자리 0이
// compute다(자리 1은 늘 없음 — Docs/Design/Renderer 44.5g절 VC8a).
constexpr graphics::ShaderStage MaterialBindStage(bool compute, uint32 stage) noexcept {
    return compute ? graphics::ShaderStage::Compute : MaterialStages[stage];
}

// 한 그래프 안 머티리얼 텍스처 import도 handle마다 한 번이다.
struct ImportedTexture {
    RenderHandle handle;
    GraphTexture texture;
};

// 한 그래프 안 메시 버퍼 import는 handle마다 한 번이다(view·묶음·pass·voxel화가 같은 메시를 다시
// 쓴다).
struct ImportedBuffer {
    RenderHandle handle;
    GraphBuffer buffer;
};

// 머티리얼 텍스처 묶기 하나다(단계·자리·그래프 텍스처).
struct MaterialTextureBinding {
    graphics::ShaderStage stage = graphics::ShaderStage::Pixel;
    uint32 slot = 0;
    GraphTexture texture;
};

// 머티리얼 그리기의 묶기 값이다(그래프 arena — 23.5절). 지도는 머티리얼 GPU 자원의 것이다(그래프
// 실행까지 그대로다: 머티리얼 자원은 다음 AddScenePasses에서만 바뀐다).
struct MaterialDraw {
    // compute pass면 참이다(묶기 단계는 MaterialBindStage).
    bool compute = false;
    SharedConstantSlotMap slotMap;
    const ShaderResourceMap* resourceMap = nullptr;
    graphics::ConstantBufferHandle constants;
    uint32 constantSlots[MaterialStageCount] = {};
    uint32 sharedWrapSlots[MaterialStageCount] = {};
    uint32 sharedClampSlots[MaterialStageCount] = {};
    const MaterialTextureBinding* textures = nullptr;
    uint32 textureCount = 0;
};

graphics::PipelineBindingNames MeshPassBindingNames() noexcept;

// 머티리얼 pass에서 따로 묶는 자원인가(ShaderResourceMap 밖 — 23.5절 개정 33).
bool IsMaterialResource(const shader::ShaderBindingResource& resource) noexcept;

uint32 SlotOrNone(Result<uint32> slot) noexcept;

// 머티리얼 상수·텍스처·공유 샘플러를 묶는다. 공유 샘플러 값 묶기가 실패하면 거짓이다(그 그리기는
// 건너뛴다).
bool BindMaterial(GraphPassContext& pass, const MaterialDraw& material) noexcept;

Result<GraphTexture> ImportTextureOnce(graphics::Device& device, const RenderHandleTable& handles,
                                       RenderGraph& graph, Array<ImportedTexture>& imported,
                                       RenderHandle handle) noexcept;

Result<GraphBuffer> ImportBufferOnce(RenderGraph& graph, Array<ImportedBuffer>& imported,
                                     RenderHandle handle, const char* name) noexcept;

} // namespace rocks::render
