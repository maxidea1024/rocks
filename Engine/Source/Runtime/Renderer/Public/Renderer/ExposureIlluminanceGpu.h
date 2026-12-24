#pragma once

#include <Base/Types.h>
#include <Core/Math/IntVector.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Graphics/DeviceTypes.h>
#include <RenderBase/PipelineCache.h>
#include <RenderBase/ShaderResourceMap.h>
#include <RenderBase/ShaderSet.h>
#include <RenderBase/SharedConstantBindings.h>
#include <RenderBase/SharedConstantSlotMap.h>
#include <RenderBase/SharedConstantSlotTable.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/PostExposure.h>
#include <Renderer/TranslucencyLightingVolumeGpu.h>

// illuminance 노출 pass의 그래프 쪽이다(Docs/Design/Renderer 51.4.6절 PP1f4 — UE
// AddSetupExposureIlluminancePass·AddCalculateExposureIlluminancePass). 결과 텍스처를 post 사슬의
// histogram이 장면 색 대신 센다(PostChainInputs::exposureIlluminance).
//
// 사용 예(illuminance 노출을 쓰는 view마다):
//   render::ExposureIlluminanceInputs inputs;  // 장면 색·사각형·노출 파라미터
//   // Deferred: base pass 바로 뒤(장면 색 = emissive)와 불투명 조명 뒤.
//   auto emissive = render::AddExposureIlluminanceEmissivePass(graph, cache, set, opened, inputs);
//   auto lit = render::AddExposureIlluminancePass(graph, cache, set, opened, inputs, surface);
//   // Forward+: 불투명 조명 뒤 한 번.
//   auto luminance = render::AddExposureIlluminanceForwardPass(graph, cache, set, opened, inputs);
namespace rocks::render {

// illuminance 텍스처 형식이다. UE는 R16F지만 GLES 3.1에 r16f 쓰기 image가 없어 R32F다.
inline constexpr graphics::PixelFormat ExposureIlluminanceFormat = graphics::PixelFormat::R32Float;

// 열린 illuminance 노출 셰이더다.
struct ExposureIlluminanceShaders {
    uint32 setupEntry = NoShaderSetEntry;
    UniquePtr<ShaderResourceMap> setupMap;
    // 계산 CS(Deferred를 쿠킹한 집합만 있다)다.
    uint32 calculateEntry = NoShaderSetEntry;
    SharedConstantSlotMap calculateSlotMap;
    UniquePtr<ShaderResourceMap> calculateMap;

    bool IsOpen() const noexcept {
        return setupMap != nullptr;
    }

    bool HasCalculate() const noexcept {
        return calculateMap != nullptr;
    }
};

// 엔진 집합에서 두 CS를 연다(계산 CS의 퍼뮤테이션은 Deferred 조명과 같은 프로젝트 설정). 계산 CS가
// 없는 집합(Deferred를 쿠킹하지 않음)은 성공이고 HasCalculate가 거짓이다. 실패: 축소 휘도 CS가
// 없음(옛 쿠킹) NotFound — 로그 없음, 자원·공유 상수 지도 오류는 Log Error와 그 오류다.
ROCKS_RENDERER_API Result<void> OpenExposureIlluminance(Allocator& allocator, ShaderSet& shaders,
                                                        const SharedConstantSlotTable& slots,
                                                        bool clearCoatBottomNormal, bool irisNormal,
                                                        ExposureIlluminanceShaders& out) noexcept;

// 두 pass가 같이 받는 view 값이다.
struct ExposureIlluminanceInputs {
    // 1표본 장면 색과 그 extent·view 사각형이다.
    GraphTexture sceneColor;
    IntVec2 sceneExtent;
    IntVec2 viewRectMin;
    IntVec2 renderSize;
    float preExposure = 1.0f;
    ExposureIlluminanceOptions options;
    // 휘도 가중·하한을 읽는다(ComputeEyeAdaptationParameters).
    const EyeAdaptationParameters* exposure = nullptr;
};

// 계산 pass의 표면 자원이다(Deferred 조명과 같은 텍스처).
struct ExposureIlluminanceSurface {
    // AddExposureIlluminanceEmissivePass 결과다.
    GraphTexture emissive;
    GraphTexture depth;
    GraphTexture gbufferA;
    GraphTexture gbufferB;
    GraphTexture gbufferC;
    GraphTexture gbufferD;
    GraphTexture preintegratedGf;
    // 볼륨이 없는 view는 CreateTranslucencyLightingVolumeBlack이다.
    TranslucencyLightingVolumeTextures volume;
    // View·TranslucencyLightingVolume 공유 상수다.
    const SharedConstantBindings* bindings = nullptr;
};

// GBuffer base pass 뒤 장면 색(emissive × preExposure)의 축소 휘도를 새 텍스처에 쓴다. 실패: 열지
// 않은 셰이더·빈 입력 InvalidArgument, 그래프·파이프라인 오류.
ROCKS_RENDERER_API Result<GraphTexture>
AddExposureIlluminanceEmissivePass(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                                   const ExposureIlluminanceShaders& opened,
                                   const ExposureIlluminanceInputs& inputs) noexcept;

// Forward+ view의 illuminance 텍스처(하한을 건 장면 색 휘도 × preExposure)를 만든다. 실패는 위와
// 같다.
ROCKS_RENDERER_API Result<GraphTexture>
AddExposureIlluminanceForwardPass(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                                  const ExposureIlluminanceShaders& opened,
                                  const ExposureIlluminanceInputs& inputs) noexcept;

// Deferred view의 illuminance 텍스처를 만든다(불투명 조명·안개 뒤, 반투명 앞). 실패: 계산 CS가
// 없음·빈 자원 InvalidArgument, 그래프·파이프라인 오류.
ROCKS_RENDERER_API Result<GraphTexture>
AddExposureIlluminancePass(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                           const ExposureIlluminanceShaders& opened,
                           const ExposureIlluminanceInputs& inputs,
                           const ExposureIlluminanceSurface& surface) noexcept;

} // namespace rocks::render
