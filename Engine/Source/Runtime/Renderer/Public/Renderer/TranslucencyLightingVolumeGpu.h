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
#include <RenderGraph/RenderGraph.h>
#include <Renderer/TranslucencyLightingVolume.h>
#include <RendererShaders/RendererShaderParameters.h>

// 반투명 조명 볼륨 GPU 자원·pass다(Docs/Design/Renderer 52.5절 TLV1 — UE TranslucentLighting.cpp
// FTranslucencyLightingVolumeTextures::Init·GetTranslucencyLightingVolumeParameters). Deferred
// view마다 cascade 둘 × (ambient, directional) Dim³ RGBA16Float 3D를 만들어 clear CS로 0을 쓴다.
// 볼륨이 없는 view의 파라미터는 검정 1³(UE VolumetricBlack)이다. 표본 대조 CS는 시험·진단용이다.
//
// 사용 예(렌더 lane — 불투명 조명 앞):
//   auto volume = AddTranslucencyLightingVolumeClearPass(graph, cache, shaders, opened, dim);
//   TranslucencyLightingVolumeResources resources;
//   FillTranslucencyLightingVolumeResources(volume.Value(), resources);
namespace rocks::render {

// 볼륨 형식(UE PF_FloatRGBA), clear group 한 변(UE CLEAR_BLOCK_SIZE), 표본 대조 group 크기와 표본
// 하나의 입력·결과 byte 수다(TranslucencyLightingVolumeProbe.rsf와 같다).
inline constexpr graphics::PixelFormat TranslucencyLightingVolumeFormat =
    graphics::PixelFormat::RGBA16Float;
inline constexpr uint32 TranslucencyLightingVolumeClearGroupSize = 4;
inline constexpr uint32 TranslucencyVolumeProbeGroupSize = 64;
inline constexpr uint32 TranslucencyVolumeProbeInputBytes = 48;
inline constexpr uint32 TranslucencyVolumeProbeResultBytes = 96;

// 열린 CS 둘이다. Deferred를 쿠킹하지 않은 엔진 집합이면 열리지 않는다(IsOpen 거짓 — 볼륨을 쓰려는
// view에서 Error 한 번).
struct TranslucencyLightingVolumeShaders {
    uint32 clearEntry = NoShaderSetEntry;
    UniquePtr<ShaderResourceMap> clearMap;
    uint32 probeEntry = NoShaderSetEntry;
    UniquePtr<ShaderResourceMap> probeMap;

    bool IsOpen() const noexcept {
        return clearMap != nullptr && probeMap != nullptr;
    }
};

// cascade마다 ambient·directional 그래프 텍스처다(inner 0·outer 1).
struct TranslucencyLightingVolumeTextures {
    GraphTexture ambient[TranslucencyLightingVolumeCascadeCount];
    GraphTexture directional[TranslucencyLightingVolumeCascadeCount];
};

// 볼륨을 읽는 샘플러다(bilinear, clamp — UE SharedBilinearClampedSampler).
ROCKS_RENDERER_API graphics::SamplerDesc TranslucencyLightingVolumeSampler() noexcept;

// 엔진 집합에서 CS 둘을 연다. 실패: 둘 중 하나가 없음 NotFound(호출자가 알린다), 자원 지도를 만들
// 수 없음은 Log Error와 그 오류다.
ROCKS_RENDERER_API Result<void>
OpenTranslucencyLightingVolume(Allocator& allocator, ShaderSet& shaders,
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

} // namespace rocks::render
