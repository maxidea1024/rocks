// 머티리얼 메시 pass의 그리기 묶기 도구다(Renderer 내부 — RendererGpu.cpp에서 옮겼다: 메시 pass와
// decal pass가 같이 쓴다, Docs/Design/Renderer 23.5절·30.5절). 머티리얼 상수·텍스처·공유 샘플러
// 자리와 그래프 텍스처 import, 장면 자원 버퍼 view 이름이다.
#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Graphics/PipelineState.h>
#include <Graphics/ShaderBindings.h>
#include <RenderBase/RenderHandle.h>
#include <RenderBase/ShaderResourceMap.h>
#include <RenderBase/SharedConstantSlotMap.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/TerrainBindingSlots.h>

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
// 지형 자료(SceneResources::terrainData — LOD 블록 + 레코드, 45.2.9·45.2.10절 TNR1b3b1)다. slot 7은
// 이질 볼륨 그림자 몫이다(렌더 HV6b).
inline constexpr uint32 TerrainDataSlot = 8;
// 지형 정점 입력의 heightmap 텍스처·샘플러 이름이다(TerrainVertexFetch.rsh — 그리기마다 묶는다).
inline constexpr StringView TerrainHeightmapName("TerrainHeightmap");
inline constexpr StringView TerrainHeightmapSamplerName("TerrainHeightmapSampler");

// 머티리얼 생성 원문의 자원 이름은 MaterialSchema MaterialBindingNames.h다(원문 작성기·UI 렌더러와
// 공유 — MaterialSystem 7.4절 9항).
// 머티리얼 자원 자리의 "없음" 마커다.
inline constexpr uint32 NoMaterialBindingSlot = 0xFFFF'FFFFu;
// 머티리얼 자원을 묶는 단계 수(정점·픽셀)다.
inline constexpr uint32 MaterialStageCount = 2;
inline constexpr graphics::ShaderStage MaterialStages[MaterialStageCount] = {
    graphics::ShaderStage::Vertex, graphics::ShaderStage::Pixel};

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

// 지형 heightmap 텍스처·샘플러(TerrainHeightmap·TerrainHeightmapSampler — 그리기마다 다르다)인가다
// (45.2.10절 TNR1b3b1). 엔진 메시 pass(OpenPass)의 바깥 자원 판정이다.
bool IsTerrainHeightmapResource(const shader::ShaderBindingResource& resource) noexcept;

// 머티리얼 메시 pass에서 장면 자원 지도 밖으로 따로 묶는 자원인가다(45.2.10절 TNR1b3b1):
// 머티리얼 자원과 지형 heightmap.
bool IsMeshPassExternalResource(const shader::ShaderBindingResource& resource) noexcept;

uint32 SlotOrNone(Result<uint32> slot) noexcept;

// pass 셰이더(단계 0 정점, 1 픽셀)의 지형 heightmap 텍스처·샘플러 자리다(45.2.10절 TNR1b3b1).
// 셰이더가 그 이름을 선언하지 않은 단계는 NoTerrainBindingSlot이다.
TerrainBindingSlots FindTerrainBindingSlots(const shader::ShaderBindingLayout& vertex,
                                            const shader::ShaderBindingLayout& pixel) noexcept;

// 머티리얼 상수·텍스처·공유 샘플러를 묶는다. 공유 샘플러 값 묶기가 실패하면 거짓이다(그 그리기는
// 건너뛴다).
bool BindMaterial(GraphPassContext& pass, const MaterialDraw& material) noexcept;

Result<GraphTexture> ImportTextureOnce(graphics::Device& device, const RenderHandleTable& handles,
                                       RenderGraph& graph, Array<ImportedTexture>& imported,
                                       RenderHandle handle) noexcept;

Result<GraphBuffer> ImportBufferOnce(RenderGraph& graph, Array<ImportedBuffer>& imported,
                                     RenderHandle handle, const char* name) noexcept;

} // namespace rocks::render
