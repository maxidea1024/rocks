#pragma once

#include <Base/Types.h>
#include <RenderGraph/Parameters/GraphBufferSrvParameter.h>
#include <RenderGraph/Parameters/GraphBufferUavParameter.h>
#include <RenderGraph/Parameters/GraphTextureParameter.h>
#include <RenderGraph/Parameters/GraphTextureUavParameter.h>
#include <ShaderCore/ShaderParameterTypes.h>
#include <ShaderCore/ShaderResourceTypes.h>

// 가상 그림자 엔진 셰이더의 상수와 자원이다(Docs/Design/VirtualShadows). 빌드가
// VirtualShadowShaderParameters.shaderparams.h(생성 표)와 /Engine/Generated/RendererShaders/<구조체
// 이름>.rsh(생성 HLSL)를 만든다. 버퍼의 배치는 Shared/VirtualShadowPageLayout.h다.
namespace rocks::render {

// 페이지 관리 CS들의 자원이다(3장). CS마다 저마다 일부만 쓴다.
ROCKS_SHADER_PARAMETERS(Name = "VirtualShadowPageResources")
struct alignas(16) VirtualShadowPageParameters {
    // 맵 자료, 표의 묶음마다의 맵 번호, 지난 맵 번호를 옮기는 표, CPU가 정한 요청이다.
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> virtualShadowMaps;
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> virtualShadowBlocks;
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> virtualShadowRemaps;
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> virtualShadowMarks;
    // 지난 실행이 남긴 페이지의 차례다.
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> virtualShadowPreviousOrder;
    // 세어 둔 수의 앞쪽 합이다.
    GraphBufferSrvParameter<shader::ShaderBuffer<uint32>> virtualShadowOffsets;
    // 페이지 기록, 이번의 차례, 페이지 표, 요청, 플래그와 mask의 피라미드, 상태, 초기화할
    // 페이지의 목록이다.
    GraphBufferUavParameter<shader::ShaderRWByteAddressBuffer> virtualShadowRecords;
    GraphBufferUavParameter<shader::ShaderRWByteAddressBuffer> virtualShadowOrder;
    GraphBufferUavParameter<shader::ShaderRWByteAddressBuffer> virtualShadowTable;
    GraphBufferUavParameter<shader::ShaderRWByteAddressBuffer> virtualShadowRequests;
    GraphBufferUavParameter<shader::ShaderRWByteAddressBuffer> virtualShadowFlags;
    GraphBufferUavParameter<shader::ShaderRWByteAddressBuffer> virtualShadowState;
    GraphBufferUavParameter<shader::ShaderRWByteAddressBuffer> virtualShadowInitPages;
    // 세는 버퍼다.
    GraphBufferUavParameter<shader::ShaderRWBuffer<uint32, shader::ShaderImageR32ui>>
        virtualShadowCounts;
    // 깊이의 풀(두 층)과, 수를 CPU로 보내는 판이다.
    GraphTextureUavParameter<shader::ShaderRWTexture2DArray<uint32, shader::ShaderImageR32ui>>
        virtualShadowDepths;
    GraphTextureUavParameter<shader::ShaderRWTexture2D<uint32, shader::ShaderImageR32ui>>
        virtualShadowStats;
};

// 그 상수다(48 byte — 뜻은 VirtualShadow/VirtualShadowPages.rsh).
ROCKS_SHADER_PARAMETERS(Name = "VirtualShadowPages", RootConstants)
struct alignas(16) VirtualShadowPageConstants {
    shader::ShaderUint4 virtualShadowPool;
    shader::ShaderUint4 virtualShadowRun;
    shader::ShaderUint4 virtualShadowFrame;
};

// 화면의 화소가 읽을 페이지를 요청하는 CS의 자원이다(3.4절 — 엔진 타입
// VirtualShadowRequestCompute).
ROCKS_SHADER_PARAMETERS(Name = "VirtualShadowRequestResources")
struct alignas(16) VirtualShadowRequestParameters {
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> virtualShadowMaps;
    // 이 화면의 광원 데이터와 light grid다.
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderFloat4>> virtualShadowLightData;
    GraphBufferSrvParameter<shader::ShaderBuffer<uint32>> virtualShadowLightGrid;
    GraphTextureParameter<shader::ShaderTexture2D<float>> sceneDepth;
    GraphTextureParameter<shader::ShaderTexture2D<>> gbufferA;
    GraphTextureParameter<shader::ShaderTexture2D<>> gbufferB;
    GraphBufferUavParameter<shader::ShaderRWByteAddressBuffer> virtualShadowRequests;
    GraphBufferUavParameter<shader::ShaderRWByteAddressBuffer> virtualShadowFlags;
};

} // namespace rocks::render
