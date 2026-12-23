#pragma once

#include <Base/Types.h>
#include <RenderGraph/Parameters/GraphBufferSrvParameter.h>
#include <RenderGraph/Parameters/GraphBufferUavParameter.h>
#include <RenderGraph/Parameters/GraphTextureSrvParameter.h>
#include <ShaderCore/ShaderParameterTypes.h>
#include <ShaderCore/ShaderResourceTypes.h>

// Radia pass의 상수와 자원이다(Docs/Design/Renderer 37장). 빌드가
// RadiaShaderParameters.shaderparams.h(생성 표)와 /Engine/Generated/RendererShaders/<구조체
// 이름>.rsh(생성 HLSL)를 만든다.
namespace rocks::render {

// 장면 표 대조 CS의 자원이다(엔진 타입 RadiaSceneSampleCompute — 37.5f절 4.2). 앞의 다섯은
// Radia/RadiaSceneCommon.rsh가 읽는 이름이고, 뒤의 둘은 표본 입력(32 byte)과 결과(80 byte)인 raw
// 버퍼다. 채우는 쪽은 Renderer/RadiaSceneGpu다.
ROCKS_SHADER_PARAMETERS(Name = "RadiaSceneSample")
struct alignas(16) RadiaSceneSampleParameters {
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderUint4>> radiaCards;
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderUint4>> radiaMeshCards;
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderUint2>> radiaPages;
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderUint4>> radiaCardPages;
    GraphBufferSrvParameter<shader::ShaderBuffer<uint32>> radiaInstances;
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> radiaSampleInputs;
    GraphBufferUavParameter<shader::ShaderRWByteAddressBuffer> radiaSampleResults;
};

// 그 CS의 상수다(32 byte): sampleControl = (표본 수, 0, 0, 0), sampleAtlas = (1 ÷ atlas의 폭·높이,
// 0, 0)이다.
ROCKS_SHADER_PARAMETERS(Name = "RadiaSceneSampleRoot", RootConstants)
struct alignas(16) RadiaSceneSampleConstants {
    shader::ShaderUint4 sampleControl;
    shader::ShaderFloat4 sampleAtlas;
};

// 카드 배치 시각화 VS의 자원이다(엔진 타입 RadiaCardPlacementVertex — 37.5f절 4.3): 카드 표와 그릴
// 카드 번호다. 채우는 쪽은 Renderer/RadiaCardPlacementGpu다.
ROCKS_SHADER_PARAMETERS(Name = "RadiaCardPlacement")
struct alignas(16) RadiaCardPlacementParameters {
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderUint4>> radiaCards;
    GraphBufferSrvParameter<shader::ShaderBuffer<uint32>> radiaPlacementCards;
};

// 그 그리기 상수다(96 byte): translated world → clip, (translated world 원점의 상위 xyz, 1이면
// 앞면·0이면 모서리), (하위 xyz, 불투명도).
ROCKS_SHADER_PARAMETERS(Name = "RadiaCardPlacementRoot", RootConstants)
struct alignas(16) RadiaCardPlacementConstants {
    shader::ShaderFloat4x4 placementToClip;
    shader::ShaderFloat4 placementCameraHigh;
    shader::ShaderFloat4 placementCameraLow;
};

// 캡처한 페이지를 surface cache atlas로 옮기는 VS·PS의 자원이다(엔진 타입
// RadiaSurfaceUpdateVertex·Pixel — 37.5g절 3.2): 페이지마다 uint4 하나와 캡처 atlas 넷이다. 채우는
// 쪽은 Renderer/RadiaSurfaceGpu다.
ROCKS_SHADER_PARAMETERS(Name = "RadiaSurfaceUpdate")
struct alignas(16) RadiaSurfaceUpdateParameters {
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderUint4>> radiaSurfacePages;
    GraphTextureSrvParameter<shader::ShaderTexture2D<shader::ShaderFloat4>> radiaCapturedAlbedo;
    GraphTextureSrvParameter<shader::ShaderTexture2D<shader::ShaderFloat4>> radiaCapturedNormal;
    GraphTextureSrvParameter<shader::ShaderTexture2D<shader::ShaderFloat4>> radiaCapturedEmissive;
    GraphTextureSrvParameter<shader::ShaderTexture2D<float>> radiaCapturedDepth;
};

// 그 그리기 상수다(16 byte): (1 ÷ atlas의 폭·높이, 0, 0)이다.
ROCKS_SHADER_PARAMETERS(Name = "RadiaSurfaceUpdateRoot", RootConstants)
struct alignas(16) RadiaSurfaceUpdateConstants {
    shader::ShaderFloat4 surfaceUpdateAtlas;
};

} // namespace rocks::render
