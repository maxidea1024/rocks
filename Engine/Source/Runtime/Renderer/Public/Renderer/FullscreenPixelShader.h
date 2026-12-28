#pragma once

#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Graphics/ShaderCode.h>
#include <RenderBase/ShaderResourceMap.h>
#include <RenderBase/ShaderSet.h>
#include <RenderBase/SharedConstantSlotMap.h>
#include <RenderBase/SharedConstantSlotTable.h>
#include <RenderBase/UtilityShaderTypes.h>
#include <ShaderCore/ShaderParameterLayout.h>
#include <ShaderCore/ShaderType.h>

// 전체 화면 pass PS(엔진 FullscreenTriangleVertex와 짝)를 여는 공용 도우미다(Docs/Design/Renderer
// 31.9절 RS8b1). 하늘·안개·굴절 적용 pass가 1표본 PS와 그 표본별 판(퍼뮤테이션 MSAA_SAMPLE_COUNT
// 2·4, 요구 기능 sampleRateShading)을 함께 연다.
//
// 사용 예(엔진 집합을 열 때 한 번, view 표본 수마다 고른다):
//   render::SampledFullscreenPixelShaders fog;
//   render::OpenSampledFullscreenPixelShaders(allocator, engineSet, slots, vertexEntry,
//       {HeightFogPixelType, LayoutOf<HeightFogParameters>()},
//       {HeightFogMsaaPixelType, LayoutOf<HeightFogMsaaParameters>()}, "height fog", fog);
//   const render::FullscreenPixelShader* pixel = fog.For(viewSampleCount);   // 없으면 nullptr
namespace rocks::render {

// 열린 전체 화면 PS 하나다: 집합 항목, 공유 상수 지도(VS·PS), 파라미터 구조체 자원 지도.
struct FullscreenPixelShader {
    uint32 entry = NoShaderSetEntry;
    SharedConstantSlotMap slotMap;
    UniquePtr<ShaderResourceMap> resourceMap;

    bool IsOpen() const noexcept {
        return resourceMap != nullptr;
    }
};

// 1표본 PS와 그 표본별 판 둘(번호는 MsaaSampleCountPermutation)이다.
struct ROCKS_RENDERER_API SampledFullscreenPixelShaders {
    FullscreenPixelShader single;
    FullscreenPixelShader msaa[MsaaShaderSampleCountCount];

    // 표본 수(1·2·4)의 열린 PS다. 열리지 않았거나(장치에 표본 빈도 shading이 없음) 그 밖의 수면
    // nullptr이다 — 호출자가 원인을 로그하고 그리지 않는다.
    const FullscreenPixelShader* For(uint32 sampleCount) const noexcept;
};

// 여는 PS 타입 하나와 그 파라미터 구조체 레이아웃이다. bindings는 PS가 읽는 buffer view의 HLSL
// 이름(파이프라인 state.bindings와 같은 표 — buffer가 없으면 빈 표)이다.
struct FullscreenPixelType {
    shader::ShaderTypeName type;
    shader::ShaderParameterLayout layout;
    graphics::PipelineBindingNames bindings = {};
};

// 항목 하나의 공유 상수 지도와 자원 지도를 만든다. bindings는 buffer view 이름 표(파이프라인
// state.bindings와 같아야 한다 — buffer가 없으면 빈 표)이고 what은 로그 이름(예: "height fog")이다.
// 실패: 지도를 만들 수 없음(이름 표에 없는 buffer view 포함) — Log Error와 그 오류.
ROCKS_RENDERER_API Result<void>
OpenFullscreenPixelShader(Allocator& allocator, ShaderSet& shaders,
                          const SharedConstantSlotTable& slots, uint32 vertexEntry,
                          uint32 pixelEntry, const shader::ShaderParameterLayout& layout,
                          const graphics::PipelineBindingNames& bindings, const char* what,
                          FullscreenPixelShader& out) noexcept;

// 1표본 PS와 표본별 판 퍼뮤테이션 둘을 연다. 표본별 판은 둘 중 하나면 비워 두고 성공이다(For가
// nullptr — 렌더러 표본 수 판정이 1로 낮춘다, 31.2절): 집합 형식이 그 타입을 쓰지 않음(Deferred만
// 쿠킹했거나 형식에 sampleRateShading이 없음 — ShaderTypeAvailableInFormat), 장치에 요구 기능이
// 없음(ShaderSet::EntryFeaturesSupported). 실패: msaa.type이 렌더러 셰이더 타입이 아님
// (InvalidArgument), 형식이 쓰는 항목이 집합에 없음(엔진 셰이더 쿠킹이 오래됨 — FindEntry 오류),
// 지도 실패 — 모두 Log Error와 그 오류.
ROCKS_RENDERER_API Result<void> OpenSampledFullscreenPixelShaders(
    Allocator& allocator, ShaderSet& shaders, const SharedConstantSlotTable& slots,
    uint32 vertexEntry, const FullscreenPixelType& single, const FullscreenPixelType& msaa,
    const char* what, SampledFullscreenPixelShaders& out) noexcept;

} // namespace rocks::render
