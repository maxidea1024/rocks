// 머티리얼 메시 pass의 그리기 묶기 도구다(Renderer 내부 — RendererGpu.cpp에서 옮겼다: 메시 pass와
// decal pass가 같이 쓴다, Docs/Design/Renderer 23.5절·30.5절). 머티리얼 상수·텍스처·공유 샘플러
// 자리와 그래프 텍스처 import, 장면 자원 버퍼 view 이름이다.
#pragma once

#include "DeclaredTextures.h"
#include "ImportedTextures.h"

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Math/IntVector.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Graphics/DeviceTypes.h>
#include <Graphics/PipelineState.h>
#include <Graphics/ShaderBindings.h>
#include <MaterialSchema/MaterialCollectionSignature.h>
#include <MaterialSchema/MaterialTextureKind.h>
#include <RenderBase/RenderHandle.h>
#include <RenderBase/ShaderResourceMap.h>
#include <RenderBase/SharedConstantSlotMap.h>
#include <RenderData/RenderIds.h>
#include <RenderData/RenderStaticLightingDesc.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/StaticLightingBindingSlots.h>
#include <Renderer/TerrainBindingSlots.h>
#include <Renderer/VirtualTextureProducer.h>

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
// 지형 자료(SceneResources::terrainData — LOD 블록 + 레코드, 45.2.9·45.2.10절 TNR1b3b1)다. slot 7은
// 이질 볼륨 그림자 몫이다(렌더 HV6b).
inline constexpr uint32 TerrainDataSlot = 8;
// 입자 자료(SceneResources::particleData — 레코드 + 값 + 색인, 53.13절 FU13)다.
inline constexpr uint32 ParticleDataSlot = 9;
// 간접광 볼륨의 배치와 그 world probe의 표, 칸(ForwardLightResources — 37.5p절)이다. 투명 pass만
// 읽는다.
inline constexpr uint32 RadiaTranslucencySlot = 10;
inline constexpr uint32 RadiaTranslucencyProbeTableSlot = 11;
inline constexpr uint32 RadiaTranslucencyProbeCellsSlot = 12;
// 인스턴스 묶음 값과 custom data(SceneResources::instanceGroups·instanceCustomData — 55.4절)다.
inline constexpr uint32 InstanceGroupsSlot = 13;
inline constexpr uint32 InstanceCustomDataSlot = 14;
// 구운 라이트맵의 texel 상태(MeshPassParameters::lightmapTexelMarks —
// Docs/Design/Ignis 14.19.6절)다.
inline constexpr uint32 LightmapTexelMarksSlot = 15;
// Polyte 정점 입력의 버퍼(PolyteSurfaceParameters와 PolyteMaterialRasterParameters —
// Docs/Design/Polyte 6.2.3절과 5.7절)다. 그 정점 입력이 쓰지 않는 메시 자료의 slot을 다시 쓰고,
// 모자란 것은 뒤에 잇는다(PolyteMeshPassBindingNames의 표에서만). 13–15는 보통 메시 자료의 몫으로
// 비워 둔다. skin 자료는 Polyte도 읽는다.
inline constexpr uint32 PolytePagesSlot = 16;
inline constexpr uint32 PolyteVisibleSlot = MorphDeltasSlot;
inline constexpr uint32 PolyteBinStateSlot = ClothVerticesSlot;
inline constexpr uint32 PolyteTileListSlot = TerrainDataSlot;
inline constexpr uint32 PolyteSectionsSlot = ParticleDataSlot;
inline constexpr uint32 PolyteTessellationReadSlot = 17;
inline constexpr uint32 PolyteDisplacementSlot = 18;
inline constexpr uint32 PolyteAttachmentsSlot = 19;
// 가상 그림자의 풀에도 그리는 그림자 셰이더만 읽는다(Docs/Design/VirtualShadows 5.6절).
inline constexpr uint32 VirtualShadowMapsSlot = 20;
inline constexpr uint32 VirtualShadowTableSlot = 21;
// 가상 그림자의 페이지 표다(ForwardLightResources::virtualShadowPages — 같은 문서 8.3절). 반투명,
// 물, 구름, 이종 볼륨이 읽는다.
inline constexpr uint32 VirtualShadowPagesSlot = 22;
// 변위 patch의 나누기 표다(PolyteMaterialRasterParameters::polytePatchTable — Docs/Design/Polyte
// 13.5절).
inline constexpr uint32 PolytePatchTableSlot = 23;
// 지형 정점 입력의 heightmap 텍스처·샘플러 이름이다(TerrainVertexFetch.rsh — 그리기마다 묶는다).
inline constexpr StringView TerrainHeightmapName("TerrainHeightmap");
inline constexpr StringView TerrainHeightmapSamplerName("TerrainHeightmapSampler");
// 라이트맵 atlas와 볼륨 라이트맵의 텍스처·샘플러 이름이다(StaticLightingBindingSlots 순서,
// StaticLighting/LightmapSample.rsh·VolumeLightmapSample.rsh — 그리기마다 묶는다, 30.6.4절 RS7e1·
// 30.6.10절 RS7e4c).
inline constexpr StringView StaticLightingTextureNames[StaticLightingTextureCount] = {
    StringView("StaticLightingCoefficients"), StringView("StaticLightingShadow"),
    StringView("StaticLightingSkyOcclusion"), StringView("VolumeLightmapStack"),
    StringView("VolumeLightmapAmbient")};
inline constexpr StringView StaticLightingSamplerNames[StaticLightingTextureCount] = {
    StringView("StaticLightingCoefficientsSampler"), StringView("StaticLightingShadowSampler"),
    StringView("StaticLightingSkyOcclusionSampler"), StringView("VolumeLightmapStackSampler"),
    StringView("VolumeLightmapAmbientSampler")};

// 라이트맵 정책 그리기가 묶는 atlas 텍스처다(StaticLightingBindingSlots 순서). 정적 그림자나 하늘
// 가림이 없는 atlas는 계수를 대신 묶는다. 라이트맵 행의 bit가 0이라 셰이더가 읽은 값을 버린다.
inline void LightmapAtlasHandles(const RenderLightmapAtlasDesc& atlas,
                                 RenderHandle (&out)[LightmapTextureCount]) noexcept {
    const RenderHandle coefficients{atlas.coefficients.slot};
    out[LightmapCoefficientsTexture] = coefficients;
    out[LightmapStaticShadowTexture] =
        atlas.staticShadow.IsNull() ? coefficients : RenderHandle{atlas.staticShadow.slot};
    out[LightmapSkyOcclusionTexture] =
        atlas.skyOcclusion.IsNull() ? coefficients : RenderHandle{atlas.skyOcclusion.slot};
}

// 머티리얼 생성 원문의 자원 이름은 MaterialSchema MaterialBindingNames.h다(원문 작성기·UI 렌더러와
// 공유 — MaterialSystem 7.4절 9항).
// 머티리얼 자원 자리의 "없음" 마커다.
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

// 텍스처 slot 하나가 단계마다 내는 텍스처 묶기 최대 수다. 가상 텍스처의 페이지 테이블과 layer
// 셋이 가장 많다(VirtualTexture 7.8절).
inline constexpr uint32 MaterialTextureBindingsPerSlot = 4;

// slot이 slotCount개인 머티리얼의 MaterialTextureBinding 배열의 크기다.
constexpr usize MaterialTextureBindingCapacity(usize slotCount) noexcept {
    return slotCount * MaterialStageCount * MaterialTextureBindingsPerSlot + 1;
}

// 같은 머티리얼의 MaterialPagedTextureBinding 배열의 크기다.
constexpr usize MaterialPagedTextureBindingCapacity(usize slotCount) noexcept {
    return slotCount * MaterialStageCount + 1;
}

// SVT slot 하나가 단계마다 쓰는 MaterialPassShaders::sparseVolumeSlots 자리 수다(tile A·tile B·tile
// A 샘플러·tile B 샘플러·packed 상수 블록 — page table은 textureSlots의 MaterialTexture<k> 자리).
inline constexpr uint32 MaterialSparseVolumeSlotsPerStage = 5;
inline constexpr uint32 MaterialSparseVolumeTileASlot = 0;
inline constexpr uint32 MaterialSparseVolumeTileBSlot = 1;
inline constexpr uint32 MaterialSparseVolumeTileASamplerSlot = 2;
inline constexpr uint32 MaterialSparseVolumeTileBSamplerSlot = 3;
inline constexpr uint32 MaterialSparseVolumeUniformsSlot = 4;
// SVT slot 하나가 단계마다 묶는 텍스처 수다(page table, tile A, tile B).
inline constexpr uint32 MaterialSparseVolumeTextures = 3;
// 런타임 가상 텍스처 slot 하나가 단계마다 쓰는 MaterialPassShaders::virtualTextureSlots 자리 수다.
// 앞의 VirtualTextureMaxLayers개가 layer이고 끝이 상수 블록이다. 페이지 테이블은 textureSlots의
// 자리다.
inline constexpr uint32 MaterialVirtualTextureSlotsPerStage = VirtualTextureMaxLayers + 1;
inline constexpr uint32 MaterialVirtualTextureConstantsSlot = VirtualTextureMaxLayers;

// 페이지로 나뉜 텍스처(SVT와 런타임 가상 텍스처) slot의 샘플러·상수 블록 묶기 하나다(48.10절 4 —
// 텍스처는 MaterialTextureBinding). 샘플러는 SVT에만 있고 늘 bilinear·clamp다(UE
// SF_Bilinear·AM_Clamp). 가상 텍스처의 layer는 공유 샘플러로 읽는다.
struct MaterialPagedTextureBinding {
    graphics::ShaderStage stage = graphics::ShaderStage::Pixel;
    uint32 tileASamplerSlot = NoMaterialBindingSlot;
    uint32 tileBSamplerSlot = NoMaterialBindingSlot;
    uint32 uniformsSlot = NoMaterialBindingSlot;
    GraphConstantBuffer uniforms;
};

// SVT tile 샘플러다(bilinear·clamp — UE TStaticSamplerState<SF_Bilinear, AM_Clamp×3>).
graphics::SamplerDesc SparseVolumeTileSamplerDesc() noexcept;

// 텍스처 slot의 SVT 자리 다섯(MaterialTexture<slot>TileA·TileB·TileASampler·TileBSampler·Uniforms —
// 48.10절 2)을 layout에서 찾아 out[MaterialSparseVolumeSlotsPerStage]에 쓴다(없으면
// NoMaterialBindingSlot).
void FindMaterialSparseVolumeSlots(const shader::ShaderBindingLayout& layout, uint32 slot,
                                   uint32* out) noexcept;

// 텍스처 slot의 가상 텍스처 자리(MaterialTexture<slot>Layer0–2, Uniforms — VirtualTexture 7.2절)를
// layout에서 찾아 out[MaterialVirtualTextureSlotsPerStage]에 쓴다. 없으면
// NoMaterialBindingSlot이다.
void FindMaterialVirtualTextureSlots(const shader::ShaderBindingLayout& layout, uint32 slot,
                                     uint32* out) noexcept;

// 피드백 판의 쓰기 텍스처 자리다(VirtualTexture 7.8절). 자리 0은 다층 저장과 Polyte의 것이고,
// 반투명 조명 볼륨의 표지 pass는 이 자리도 자기 이미지로 바꾼다.
inline constexpr uint32 VirtualTextureFeedbackSlot = 1;
// 가상 그림자의 깊이 풀의 쓰기 텍스처 자리다.
inline constexpr uint32 VirtualShadowDepthsSlot = 2;

// 머티리얼 그리기의 묶기 값이다(그래프 arena — 23.5절). 지도는 머티리얼 GPU 자원의 것이다(그래프
// 실행까지 그대로다: 머티리얼 자원은 다음 AddScenePasses에서만 바뀐다).
struct MaterialDraw {
    // compute pass면 참이다(묶기 단계는 MaterialBindStage).
    bool compute = false;
    // compute pass가 쓰는 자원의 slot(MaterialPassShaders::outputSlots)이다.
    const uint32* outputSlots = nullptr;
    SharedConstantSlotMap slotMap;
    const ShaderResourceMap* resourceMap = nullptr;
    // pass만의 자원(MaterialPassShaders::passMap)의 지도다. null이면 없다.
    const ShaderResourceMap* passMap = nullptr;
    graphics::ConstantBufferHandle constants;
    uint32 constantSlots[MaterialStageCount] = {};
    // 파라미터 컬렉션의 상수 블록과 단계 자리다(MaterialSystem 9.9절).
    graphics::ConstantBufferHandle collections[material::MaxMaterialCollections];
    uint32 collectionSlots[material::MaxMaterialCollections][MaterialStageCount] = {
        {NoMaterialBindingSlot, NoMaterialBindingSlot},
        {NoMaterialBindingSlot, NoMaterialBindingSlot}};
    static_assert(material::MaxMaterialCollections == 2 && MaterialStageCount == 2,
                  "every collection slot starts as the none marker");
    uint32 sharedWrapSlots[MaterialStageCount] = {};
    uint32 sharedClampSlots[MaterialStageCount] = {};
    const MaterialTextureBinding* textures = nullptr;
    uint32 textureCount = 0;
    // 텍스처 slot k의 자기 샘플러의 단계 s 자리다([k × MaterialStageCount + s]). 묶을 때 비워서 앞
    // 그리기가 같은 자리에 준 샘플러 대신 텍스처 에셋의 샘플러를 쓰게 한다. 지도와 수명이 같다.
    Span<const uint32> textureSamplerSlots;
    // 페이지로 나뉜 텍스처 slot의 샘플러·상수 블록 묶기다(48.10절 4 — 없으면 0개).
    const MaterialPagedTextureBinding* pagedTextures = nullptr;
    uint32 pagedTextureCount = 0;
    // 라이트맵 atlas의 자리다(30.6.4절 RS7e1 — 라이트맵 정책 그리기만, 텍스처는 textures에 있다).
    // 샘플러는 모두 trilinear·clamp다.
    StaticLightingBindingSlots staticLightingSlots;
    // 피드백을 적는 셰이더의 상수 자리다(VirtualTexture 7.8절). 없으면 아래 둘을 묶지 않는다.
    uint32 feedbackConstantsSlot = NoMaterialBindingSlot;
    GraphTextureView feedbackBoard;
    GraphConstantBuffer feedbackConstants;
};

// compute 머티리얼 셰이더가 쓰는 자원의 slot을 outputs의 차례로 slots에 적는다. 셰이더가 쓰지 않는
// 이름은 NoMaterialBindingSlot이다. 셰이더가 쓰는 자원이 outputs에 없으면 묶을 길이 없으므로 로그를
// 남기고 NotFound다.
Result<void> FindMaterialOutputSlots(const shader::ShaderBindingLayout& layout,
                                     Span<const char* const> outputs, Span<uint32> slots) noexcept;

// compute 머티리얼 pass가 쓰는 자원 하나를 묶는다. output은 여는 쪽이 준 이름의 차례다. view가
// null이거나 셰이더가 그 자원을 쓰지 않으면 아무것도 하지 않는다.
void BindMaterialOutput(GraphPassContext& pass, const MaterialDraw& material, uint32 output,
                        GraphBufferView view) noexcept;
void BindMaterialOutput(GraphPassContext& pass, const MaterialDraw& material, uint32 output,
                        GraphTextureView view) noexcept;

ROCKS_RENDERER_API graphics::PipelineBindingNames MeshPassBindingNames() noexcept;

// 가상 그림자의 풀에도 그리는 그림자 머티리얼 pass의 이름 표다.
ROCKS_RENDERER_API graphics::PipelineBindingNames ShadowMaterialBindingNames() noexcept;

// Polyte 정점 입력으로 그리는 메시 pass의 이름 표다.
ROCKS_RENDERER_API graphics::PipelineBindingNames PolyteMeshPassBindingNames() noexcept;

// 머티리얼 pass에서 따로 묶는 자원인가(ShaderResourceMap 밖 — 23.5절 개정 33).
bool IsMaterialResource(const shader::ShaderBindingResource& resource) noexcept;

// 지형 heightmap 텍스처·샘플러(TerrainHeightmap·TerrainHeightmapSampler — 그리기마다 다르다)인가다
// (45.2.10절 TNR1b3b1). 엔진 메시 pass(OpenPass)의 바깥 자원 판정이다.
ROCKS_RENDERER_API bool
IsTerrainHeightmapResource(const shader::ShaderBindingResource& resource) noexcept;

// 라이트맵의 계수·정적 그림자 atlas와 샘플러(StaticLighting*)인가다(30.6.4·30.6.7절).
bool IsStaticLightingResource(const shader::ShaderBindingResource& resource) noexcept;

// 머티리얼 메시 pass에서 장면 자원 지도 밖으로 따로 묶는 자원인가다(45.2.10절 TNR1b3b1):
// 머티리얼 자원, 지형 heightmap, 라이트맵 atlas.
ROCKS_RENDERER_API bool
IsMeshPassExternalResource(const shader::ShaderBindingResource& resource) noexcept;

// 같은 판정에 가상 그림자의 풀(VirtualShadowDrawParameters)을 더한 것이다.
bool IsShadowMaterialExternalResource(const shader::ShaderBindingResource& resource) noexcept;

// IsMeshPassExternalResource에 Polyte 자원(표면, 머티리얼 래스터, cluster 목록)을 더한 것이다(자기
// 지도로 따로 묶는다).
bool IsPolyteMeshPassExternalResource(const shader::ShaderBindingResource& resource) noexcept;

// 단계들(stages, 이름은 names)이 읽는 자원 가운데 layout의 것만 묶는 지도를 만든다. 나머지는 부른
// 쪽이 다른 지도로 묶는다. 셰이더가 layout의 자원을 하나도 쓰지 않으면 null이다. 실패하면 reason에
// 까닭(영어)을 쓴다.
Result<UniquePtr<ShaderResourceMap>>
BuildPassResourceMap(Allocator& allocator, const shader::ShaderParameterLayout& layout,
                     Span<const shader::ShaderBindingLayout* const> stages,
                     const graphics::PipelineBindingNames& names, const char** reason) noexcept;
// 위와 같고 compute 단계 하나의 것이다.
Result<UniquePtr<ShaderResourceMap>>
BuildComputePassResourceMap(Allocator& allocator, const shader::ShaderParameterLayout& layout,
                            const shader::ShaderBindingLayout& stage, const char** reason) noexcept;

uint32 SlotOrNone(Result<uint32> slot) noexcept;

// pass 셰이더(단계 0 정점, 1 픽셀)의 지형 heightmap 텍스처·샘플러 자리다(45.2.10절 TNR1b3b1).
// 셰이더가 그 이름을 선언하지 않은 단계는 NoTerrainBindingSlot이다.
ROCKS_RENDERER_API TerrainBindingSlots FindTerrainBindingSlots(
    const shader::ShaderBindingLayout& vertex, const shader::ShaderBindingLayout& pixel) noexcept;

// 라이트맵 atlas와 볼륨 라이트맵의 샘플러다(trilinear·clamp — UE LightMapSampler).
graphics::SamplerDesc StaticLightingSamplerDesc() noexcept;

// 머티리얼 상수·텍스처·공유 샘플러·SVT 샘플러와 상수 블록을 묶는다. 샘플러 값 묶기가 실패하면
// 거짓이다(그 그리기는 건너뛴다).
ROCKS_RENDERER_API bool BindMaterial(GraphPassContext& pass, const MaterialDraw& material) noexcept;

// view 설정이 가리키는 2D 텍스처를 import한 결과다. reason이 null이 아니면 쓸 수 없는 이유(영어,
// "The … {reason}" 꼴)이고 texture는 null이다.
struct SettingTexture {
    GraphTexture texture;
    IntVec2 size;
    uint32 mips = 1;
    const char* reason = nullptr;
};

// Ready인 slice 1짜리 텍스처면 한 번만 import한다(ImportTextureOnce와 같은 표). 오류는 import
// 오류만이다.
Result<SettingTexture> ImportSettingTexture(graphics::Device& device,
                                            const RenderHandleTable& handles, RenderGraph& graph,
                                            ImportedTextures& imported,
                                            RenderTextureRef texture) noexcept;

Result<GraphTexture> ImportTextureOnce(graphics::Device& device, const RenderHandleTable& handles,
                                       RenderGraph& graph, ImportedTextures& imported,
                                       RenderHandle handle) noexcept;

// 머티리얼 텍스처 자리에 묶으려고 들인 텍스처다. rejected가 null이 아니면 그 자리에 묶을 수 없는
// 텍스처이고(까닭의 영어 문구) texture는 null이다.
struct MaterialTextureImport {
    GraphTexture texture;
    const char* rejected = nullptr;
};

// handle의 텍스처를 한 번만 import하고 셰이더가 읽는 종류 kind에 맞는지 본다(21.13.1절): 차원이
// 같고, 표본이 하나이고, SRV가 있고, float 값으로 읽히고, 기본 샘플러가 비교 샘플러가 아니어야
// 한다. 오류는 import·조회 오류만이다(준비되지 않은 handle 등).
ROCKS_RENDERER_API Result<MaterialTextureImport>
ImportTextureForMaterial(graphics::Device& device, const RenderHandleTable& handles,
                         RenderGraph& graph, ImportedTextures& imported, RenderHandle handle,
                         material::MaterialTextureKind kind) noexcept;

Result<GraphBuffer> ImportBufferOnce(RenderGraph& graph, Array<ImportedBuffer>& imported,
                                     RenderHandle handle, const char* name) noexcept;

} // namespace rocks::render
