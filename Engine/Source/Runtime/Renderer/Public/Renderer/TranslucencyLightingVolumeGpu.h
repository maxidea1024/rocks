#pragma once

#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Graphics/Device.h>
#include <GraphicsTypes/PixelFormat.h>
#include <GraphicsTypes/Sampler.h>
#include <RenderBase/PipelineCache.h>
#include <RenderBase/ShaderResourceMap.h>
#include <RenderBase/ShaderSet.h>
#include <RenderBase/SharedConstantBindings.h>
#include <RenderBase/SharedConstantSlotMap.h>
#include <RenderBase/SharedConstantSlotTable.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/AmbientCubemapGpu.h>
#include <Renderer/TranslucencyLightingVolume.h>
#include <Renderer/VirtualShadowReads.h>
#include <RendererShaders/RendererShaderParameters.h>

// 반투명 조명 볼륨 GPU 자원·pass다(Docs/Design/Renderer 52.5절 TLV1 — UE TranslucentLighting.cpp
// FTranslucencyLightingVolumeTextures::Init·GetTranslucencyLightingVolumeParameters). Deferred
// view마다 cascade 둘 × (ambient, directional) Dim³ RGBA16Float 3D를 만들어 clear CS로 0을 쓴다.
// 볼륨이 없는 view의 파라미터는 검정 1³(UE VolumetricBlack)이다. 표본 대조 CS는 시험·진단용이다.
// 광원 주입(52.6절 TLV2 — UE InjectTranslucencyLightingVolume)은 cascade마다 앞 볼륨을 읽어 새
// 볼륨에 쓴다(UE !USE_UAV_TYPED_LOAD 갈래).
//
// 사용 예(렌더 lane — 불투명 조명 앞에 clear, 직접 조명 뒤에 주입):
//   auto volume = AddTranslucencyLightingVolumeClearPass(graph, cache, shaders, opened, dim);
//   TranslucencyLightingVolumeInjectInputs inject;
//   inject.lightData = lighting.lightData;   // 광원 데이터 view(Deferred 조명과 같다)
//   inject.bindings = &bindings;             // View·TranslucencyLightingVolume 상수
//   inject.injection = &injection;           // BuildTranslucencyLightingVolumeInjection
//   auto lit = AddTranslucencyLightingVolumeInjectPasses(graph, cache, shaders, opened,
//                                                         volume.Value(), dim, inject);
//   TranslucencyLightingVolumeResources resources;
//   FillTranslucencyLightingVolumeResources(lit.Value(), resources);
namespace rocks::render {

// 볼륨 형식(UE PF_FloatRGBA), clear group 한 변(UE CLEAR_BLOCK_SIZE), 표본 대조 group 크기와 표본
// 하나의 입력·결과 byte 수다(TranslucencyLightingVolumeProbe.rsf와 같다).
inline constexpr graphics::PixelFormat TranslucencyLightingVolumeFormat =
    graphics::PixelFormat::RGBA16Float;
inline constexpr uint32 TranslucencyLightingVolumeClearGroupSize = 4;
// 주입 CS group 한 변(UE TranslucentLightInjectionShaders.usf THREADGROUP_SIZE)이다.
inline constexpr uint32 TranslucencyLightingVolumeInjectGroupSize = 4;
// 공간 필터 CS group 한 변(UE FFilterTranslucentVolumeCS GetGroupSize 4)이다.
inline constexpr uint32 TranslucencyLightingVolumeFilterGroupSize = 4;
// temporal CS group 한 변(52.10절 TLV5a — 같은 UE FFilterTranslucentVolumeCS)이다.
inline constexpr uint32 TranslucencyLightingVolumeTemporalGroupSize = 4;
inline constexpr uint32 TranslucencyVolumeProbeGroupSize = 64;
inline constexpr uint32 TranslucencyVolumeProbeInputBytes = 48;
inline constexpr uint32 TranslucencyVolumeProbeResultBytes = 96;

// 열린 CS 셋(clear·표본 대조·주입)이다. Deferred를 쿠킹하지 않은 엔진 집합이면 열리지 않는다
// (IsOpen 거짓 — 볼륨을 쓰려는 view에서 Error 한 번).
struct TranslucencyLightingVolumeShaders {
    uint32 clearEntry = NoShaderSetEntry;
    UniquePtr<ShaderResourceMap> clearMap;
    uint32 probeEntry = NoShaderSetEntry;
    UniquePtr<ShaderResourceMap> probeMap;
    uint32 injectEntry = NoShaderSetEntry;
    SharedConstantSlotMap injectSlotMap;
    UniquePtr<ShaderResourceMap> injectMap;
    uint32 filterEntry = NoShaderSetEntry;
    UniquePtr<ShaderResourceMap> filterMap;
    uint32 ambientCubemapEntry = NoShaderSetEntry;
    UniquePtr<ShaderResourceMap> ambientCubemapMap;
    uint32 temporalEntry = NoShaderSetEntry;
    UniquePtr<ShaderResourceMap> temporalMap;
    // 표지 소비(52.11절 TLV5b3): 주입 indirect 갈래·temporal·필터 표지 갈래(퍼뮤테이션 1)와 표지 CS
    // 넷(dilate·gather·간접 인자·표지 밖 복사)이다.
    uint32 injectIndirectEntry = NoShaderSetEntry;
    SharedConstantSlotMap injectIndirectSlotMap;
    UniquePtr<ShaderResourceMap> injectIndirectMap;
    uint32 filterMarkEntry = NoShaderSetEntry;
    UniquePtr<ShaderResourceMap> filterMarkMap;
    uint32 temporalMarkEntry = NoShaderSetEntry;
    UniquePtr<ShaderResourceMap> temporalMarkMap;
    uint32 markDilateEntry = NoShaderSetEntry;
    UniquePtr<ShaderResourceMap> markDilateMap;
    uint32 markGatherEntry = NoShaderSetEntry;
    UniquePtr<ShaderResourceMap> markGatherMap;
    uint32 markArgsEntry = NoShaderSetEntry;
    UniquePtr<ShaderResourceMap> markArgsMap;
    uint32 markCopyEntry = NoShaderSetEntry;
    UniquePtr<ShaderResourceMap> markCopyMap;

    bool IsOpen() const noexcept {
        return clearMap != nullptr && probeMap != nullptr && injectMap != nullptr &&
               filterMap != nullptr && ambientCubemapMap != nullptr && temporalMap != nullptr &&
               injectIndirectMap != nullptr && filterMarkMap != nullptr &&
               temporalMarkMap != nullptr && markDilateMap != nullptr && markGatherMap != nullptr &&
               markArgsMap != nullptr && markCopyMap != nullptr;
    }
};

// 표지 소비 입력이다(52.11절 TLV5b3 — AddTranslucencyVolumeMarkGatherPasses가 만든다): cascade마다
// 소비 표지(blur 켬이면 dilate 결과 — UE MarkTexture 교체), 표지된 voxel 목록(raw 읽기 view — uint
// 원소 0 개수, 1부터 묶은 좌표 — 그 버퍼는 voxelBuffers, 시험 readback용)과 주입 indirect 갈래의
// 간접 인자 버퍼(uint 셋)다.
struct TranslucencyVolumeMarkVoxelLists {
    GraphTexture marks[TranslucencyLightingVolumeCascadeCount];
    GraphBufferView voxels[TranslucencyLightingVolumeCascadeCount];
    GraphBuffer voxelBuffers[TranslucencyLightingVolumeCascadeCount];
    GraphBuffer arguments[TranslucencyLightingVolumeCascadeCount];
};

// temporal·필터 표지 갈래 입력이다(52.11절 TLV5b3): cascade마다 이번 소비 표지와 직전 프레임 소비
// 표지(null이면 표지 history 없음 — UE HasMarkHistory 0)다.
struct TranslucencyLightingVolumeMarkInputs {
    GraphTexture marks[TranslucencyLightingVolumeCascadeCount];
    GraphTexture historyMarks[TranslucencyLightingVolumeCascadeCount];
};

// cascade마다 ambient·directional 그래프 텍스처다(inner 0·outer 1).
struct TranslucencyLightingVolumeTextures {
    GraphTexture ambient[TranslucencyLightingVolumeCascadeCount];
    GraphTexture directional[TranslucencyLightingVolumeCascadeCount];
};

// 볼륨을 읽는 샘플러다(bilinear, clamp — UE SharedBilinearClampedSampler).
ROCKS_RENDERER_API graphics::SamplerDesc TranslucencyLightingVolumeSampler() noexcept;

// 엔진 집합에서 CS 셋을 연다(slots는 주입 CS의 공유 상수 slot 표). 실패: 하나라도 없음
// NotFound(호출자가 알린다), 자원·상수 지도를 만들 수 없음은 Log Error와 그 오류다.
ROCKS_RENDERER_API Result<void>
OpenTranslucencyLightingVolume(Allocator& allocator, ShaderSet& shaders,
                               const SharedConstantSlotTable& slots,
                               TranslucencyLightingVolumeShaders& out) noexcept;

// 장치가 볼륨 형식을 storage로 쓸 수 있는가다(clear·TLV2 주입 — 아니면 볼륨을 만들지 않는다).
ROCKS_RENDERER_API bool TranslucencyLightingVolumeSupported(graphics::Device& device) noexcept;

// 볼륨 넷(Dim³, Storage)을 만들고 clear CS를 넣는다. 오류: 열리지 않음·Dim 범위 밖
// InvalidArgument, 그래프·파이프라인 오류.
ROCKS_RENDERER_API Result<TranslucencyLightingVolumeTextures>
AddTranslucencyLightingVolumeClearPass(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                                       const TranslucencyLightingVolumeShaders& opened,
                                       int32 dim) noexcept;

// 검정 1³ 볼륨(RGBA16Float, 0 — UE VolumetricBlack)을 만들어 넷 자리에 둔다.
ROCKS_RENDERER_API Result<TranslucencyLightingVolumeTextures>
CreateTranslucencyLightingVolumeBlack(RenderGraph& graph) noexcept;

// 파라미터 블록 칸을 채운다(텍스처 넷 + 샘플러).
ROCKS_RENDERER_API void
FillTranslucencyLightingVolumeResources(const TranslucencyLightingVolumeTextures& textures,
                                        TranslucencyLightingVolumeResources& out) noexcept;

// 표본 대조 CS를 넣는다: inputs(표본마다 48 byte raw 읽기 view)의 count 표본을 space(상수 slot과
// 같은 값)로 볼륨에서 읽어 results(96 byte raw 쓰기 view)에 쓴다. 오류: 열리지 않음·count 0
// InvalidArgument, 그래프·파이프라인 오류.
ROCKS_RENDERER_API Result<void>
AddTranslucencyLightingVolumeProbePass(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                                       const TranslucencyLightingVolumeShaders& opened,
                                       const TranslucencyLightingVolumeTextures& textures,
                                       const TranslucencyLightingVolumeConstants& space,
                                       GraphBufferView inputs, uint32 count,
                                       GraphBufferView results) noexcept;

// 광원 주입 입력(52.6절 TLV2)이다.
struct TranslucencyLightingVolumeInjectInputs {
    // 광원 데이터(RGBA32Float typed view — LightGrid.h 배치)다. 주입은 항목이 광원을 고르므로 light
    // grid를 읽지 않는다.
    GraphBufferView lightData;
    // 그림자 atlas(광원 데이터의 그림자 view가 가리킨다 — 52.7절 TLV3a, Load만)다. 그림자가 없으면
    // 1×1 clear-1 atlas다(Deferred 조명과 같은 텍스처).
    GraphTexture shadowAtlas;
    // 가상 그림자의 표와 풀이다(Docs/Design/VirtualShadows 8.8절). 없는 화면도 빈 것을 준다.
    VirtualShadowReads virtualShadows;
    // 광원 함수·구름·HV 그림자 자원이다(52.8절 TLV3b — 모두 필수, Deferred 조명 입력과 같은 값):
    // 광원 profile atlas(광원 함수 slice), 대기 광원 0·1 구름 그림자 맵(없으면 1×1 검정),
    // HV Beer 맵 배열(없으면 CreateHeterogeneousVolumeShadowMapEmpty), AVSM 버퍼(없으면
    // CreateHeterogeneousVolumeShadowAvsmEmpty)다.
    GraphTexture lightProfileAtlas;
    GraphTexture cloudShadowMaps[VolumetricCloudShadowMaxLights];
    GraphTexture heterogeneousVolumeShadowMaps;
    GraphBufferView heterogeneousVolumeShadowAvsm;
    // 볼륨 라이트맵(30.7.4절 RS7e5b — PackGpuSceneVolumeLightmapRow를 올린 RGBA32Float view와 층
    // 텍스처)이다. 채널 0 directional의 정적 그림자를 읽는다. 필수다(볼륨이 없으면 0인 행과 빈
    // 볼륨).
    GraphBufferView volumeLightmapConstants;
    GraphTexture volumeLightmapStack;
    // View·TranslucencyLightingVolume·CloudShadowSampling 상수가 묶인 공유 상수 묶음이다(값으로
    // 잡는다).
    const SharedConstantBindings* bindings = nullptr;
    // 항목·dispatch(BuildTranslucencyLightingVolumeInjection)다.
    const TranslucencyLightingVolumeInjection* injection = nullptr;
    // rect를 정확히 적분하는가(UE r.TranslucencyLightingVolume.AccurateRectLights)다.
    bool accurateRectLights = true;
    // directional 단 항목이 CSM을 표본하는가(UE
    // r.TranslucencyLightingVolume.InjectDirectionalLightCSM)다.
    bool injectDirectionalLightCsm = true;
    // 표지된 voxel 목록이다(52.11절 TLV5b3 — null이면 표지 없음). 있으면 batch 묶음은 표지 밖 복사
    // CS + 목록 간접 dispatch이고 따로 광원은 Dim³ dispatch다.
    const TranslucencyVolumeMarkVoxelLists* markedVoxels = nullptr;
};

// 주입 CS를 넣는다(같은 cascade의 이어진 dispatch는 pass 하나로 합치고 — 표지가 있으면 batch
// 여부도 같아야 한다, pass마다 그 cascade의 새 ambient·directional Dim³을 만들어 앞 값 + 기여를
// 쓴다 — 52.6절 개정 562·52.11절 TLV5b3). 반환은 마지막 볼륨 넷(dispatch가 없으면 volume
// 그대로)이다. 오류: 열리지 않음·입력 없음·Dim 범위 밖·항목 범위 밖
// InvalidArgument, 그래프·파이프라인 오류.
ROCKS_RENDERER_API Result<TranslucencyLightingVolumeTextures>
AddTranslucencyLightingVolumeInjectPasses(
    RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
    const TranslucencyLightingVolumeShaders& opened,
    const TranslucencyLightingVolumeTextures& volume, int32 dim,
    const TranslucencyLightingVolumeInjectInputs& inputs) noexcept;

// ambient cubemap 주입 CS를 넣는다(52.9절 TLV4b — UE InjectAmbientCubemapMainPS):
// 항목마다·cascade마다 새 ambient Dim³ = 앞 ambient + (cube 마지막 mip 여섯 face 평균 ×
// tintMulScale, 0)이다. directional은 그대로 넘긴다. 항목이 없으면 volume 그대로다. 오류: 열리지
// 않음·Dim 범위 밖·빈 cube InvalidArgument, 그래프·파이프라인 오류.
ROCKS_RENDERER_API Result<TranslucencyLightingVolumeTextures>
AddTranslucencyLightingVolumeAmbientCubemapPasses(RenderGraph& graph, PipelineCache& cache,
                                                  ShaderSet& shaders,
                                                  const TranslucencyLightingVolumeShaders& opened,
                                                  const TranslucencyLightingVolumeTextures& volume,
                                                  int32 dim,
                                                  Span<const AmbientCubemapDraw> draws) noexcept;

// temporal CS를 넣는다(52.10절 TLV5a — UE FilterTranslucencyLightingVolume temporal pass):
// cascade마다 새 ambient·directional Dim³ = lerp(이번, 재투영한 history, 가중 × alpha)다(식은
// TranslucencyVolumeTemporalReproject). history는 같은 Dim의 직전 프레임 볼륨이다. marks가 있으면
// 표지 갈래다(52.11절 TLV5b3 — 표지 0 voxel은 0, 직전 표지 0 voxel의 history는 alpha 0). 반환은
// 새 볼륨 넷이다. 오류: 열리지 않음·Dim 범위 밖·history 없음·표지 없음 InvalidArgument, 그래프·
// 파이프라인 오류.
ROCKS_RENDERER_API Result<TranslucencyLightingVolumeTextures>
AddTranslucencyLightingVolumeTemporalPasses(
    RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
    const TranslucencyLightingVolumeShaders& opened,
    const TranslucencyLightingVolumeTextures& volume,
    const TranslucencyLightingVolumeTextures& history,
    const TranslucencyLightingVolumeTemporalSpace& space, int32 dim,
    const TranslucencyLightingVolumeMarkInputs* marks = nullptr) noexcept;

// 공간 필터 CS를 넣는다(52.9절 TLV4a — UE FilterTranslucencyLightingVolume 공간 pass): cascade마다
// 새 ambient·directional Dim³에 앞 볼륨의 여덟 trilinear 표본 평균을 쓴다. marks가 있으면 표지
// 0 voxel은 0이다(52.11절 TLV5b3 — historyMarks는 보지 않는다). 반환은 새 볼륨 넷이다. 오류:
// 열리지 않음·Dim 범위 밖·표지 없음 InvalidArgument, 그래프·파이프라인 오류.
ROCKS_RENDERER_API Result<TranslucencyLightingVolumeTextures>
AddTranslucencyLightingVolumeFilterPasses(
    RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
    const TranslucencyLightingVolumeShaders& opened,
    const TranslucencyLightingVolumeTextures& volume, int32 dim,
    const TranslucencyLightingVolumeMarkInputs* marks = nullptr) noexcept;

// --- voxel 표지(52.11절 TLV5b2 — UE LumenTranslucencyReflectionsMarkUsedProbes의 볼륨 갈래) ---

// 표지 텍스처 형식(UE PF_R8_UINT — PS storage image 형식 r32ui가 모든 형식의 core라 R32Uint, 이름
// 있는 차이)과 표지 pass 색 대상 형식(쓰기 마스크 0 — UE는 대상 없는 pass, Rocks raster pass는 대상
// 하나를 요구한다)이다.
inline constexpr graphics::PixelFormat TranslucencyVolumeMarkFormat =
    graphics::PixelFormat::R32Uint;
inline constexpr graphics::PixelFormat TranslucencyVolumeMarkTargetFormat =
    graphics::PixelFormat::R8Unorm;

// cascade마다 표지 텍스처(Dim³ — inner 0·outer 1)와 그 쓰기 view다.
struct TranslucencyVolumeMarkTextures {
    GraphTexture marks[TranslucencyLightingVolumeCascadeCount];
    GraphTextureView writes[TranslucencyLightingVolumeCascadeCount];
};

// 장치가 표지를 그릴 수 있는가다(PS storage 쓰기 — DeviceCaps pixelStores, PS storage image 한도 ≥
// cascade 수(표지 둘), 표지 형식 storage 쓰기).
ROCKS_RENDERER_API bool TranslucencyVolumeMarkSupported(graphics::Device& device) noexcept;

// 표지 텍스처 둘(Dim³, Storage)을 만들고 0으로 지우는 compute pass를 넣는다(UE AddClearUAVPass 0 —
// engineShaders의 ClearWritableCompute). 오류: Dim 범위 밖 InvalidArgument, 그래프 오류(clear
// 실패는 pass 안에서 Log Error 한 번).
ROCKS_RENDERER_API Result<TranslucencyVolumeMarkTextures>
AddTranslucencyVolumeMarkClearPass(RenderGraph& graph, PipelineCache& cache,
                                   ShaderSet& engineShaders, int32 dim) noexcept;

// 표지 소비 준비 pass를 넣는다(52.11절 TLV5b3 — UE GatherMarkedVoxels·DilateMarkedVoxelsCS):
// cascade 마다 dilate면 새 표지(clear 0 → dilate CS)를 소비 표지로 삼고, voxel 목록(uint 1 + Dim³,
// raw — 개수 칸 clear 0 → gather CS)과 간접 인자(간접 인자 CS)를 만든다. 오류: 열리지 않음·Dim 범위
// 밖· 표지 없음 InvalidArgument, 그래프·파이프라인 오류.
ROCKS_RENDERER_API Result<TranslucencyVolumeMarkVoxelLists> AddTranslucencyVolumeMarkGatherPasses(
    RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders, ShaderSet& engineShaders,
    const TranslucencyLightingVolumeShaders& opened, const TranslucencyVolumeMarkTextures& marks,
    int32 dim, bool dilate) noexcept;

} // namespace rocks::render
