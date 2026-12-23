#pragma once

#include <Base/Types.h>
#include <Core/Math/IntVector.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <GraphicsTypes/PixelFormat.h>
#include <RenderBase/PipelineCache.h>
#include <RenderBase/ShaderResourceMap.h>
#include <RenderBase/ShaderSet.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/TranslucencyLightingVolumeGpu.h>
#include <ShaderCore/ShaderParameterTypes.h>

// 반투명 조명 볼륨 voxel 구 시각화 pass(Docs/Design/Renderer 52.12절 TLV7a — UE
// RenderTranslucencyVolumeVisualization)다. cascade마다 voxel 가운데에 볼륨 조명으로 칠한 구를 장면
// 색과 깊이에 그린다. 렌더 lane에서만 부른다.
//
// 사용 예(반투명을 다 합성한 뒤, 후처리 앞):
//   TranslucencyLightingVolumeVisualizeInputs inputs;
//   inputs.volume = output.translucencyLightingVolume;
//   inputs.space = output.translucencyLightingVolumeConstants;
//   ... // 설정·행렬·장면 색·깊이
//   AddTranslucencyLightingVolumeVisualizePasses(graph, cache, shaders, opened, inputs);
namespace rocks::render {

// 열린 VS·PS다. 엔진 집합에 없으면(Deferred를 쿠킹하지 않았거나 옛 쿠킹) IsOpen이 거짓이다.
struct TranslucencyLightingVolumeVisualizeShaders {
    uint32 vertexEntry = NoShaderSetEntry;
    uint32 pixelEntry = NoShaderSetEntry;
    UniquePtr<ShaderResourceMap> resourceMap;

    bool IsOpen() const noexcept {
        return resourceMap != nullptr;
    }
};

struct TranslucencyLightingVolumeVisualizeInputs {
    // 주입·필터가 끝난 볼륨과 그 공간 상수다.
    TranslucencyLightingVolumeTextures volume;
    TranslucencyLightingVolumeConstants space{};
    // visualizeRadiusScale·visualizeCascadeIndex·dim을 읽는다.
    TranslucencyLightingVolumeSettings settings;
    // 장면을 그린 행렬(translated world → clip, jitter 포함)이다.
    shader::ShaderFloat4x4 translatedWorldToClip{};
    float preExposure = 1.0f;
    // RGB만 덮어쓰는 장면 색(1표본)과 시험하고 쓰는 장면 깊이다.
    GraphTexture sceneColor;
    GraphTexture sceneDepth;
    graphics::PixelFormat depthFormat = graphics::PixelFormat::Unknown;
    IntVec2 viewRectMin;
    IntVec2 renderSize;
};

// 엔진 집합에서 VS·PS를 연다. 실패: 셰이더 없음 NotFound(호출자가 알린다), 자원 지도를 만들 수
// 없음은 Log Error와 그 오류다.
ROCKS_RENDERER_API Result<void>
OpenTranslucencyLightingVolumeVisualize(Allocator& allocator, ShaderSet& shaders,
                                        TranslucencyLightingVolumeVisualizeShaders& out) noexcept;

// 고른 cascade마다 pass 하나를 넣는다. 오류: 열리지 않음·null 텍스처·Dim 범위 밖 InvalidArgument,
// 그래프·파이프라인 오류.
ROCKS_RENDERER_API Result<void> AddTranslucencyLightingVolumeVisualizePasses(
    RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
    const TranslucencyLightingVolumeVisualizeShaders& opened,
    const TranslucencyLightingVolumeVisualizeInputs& inputs) noexcept;

} // namespace rocks::render
