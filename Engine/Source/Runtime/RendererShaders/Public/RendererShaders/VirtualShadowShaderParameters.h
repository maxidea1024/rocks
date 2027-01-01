#pragma once

#include <Base/Types.h>
#include <RenderGraph/Parameters/GraphBufferSrvParameter.h>
#include <RenderGraph/Parameters/GraphBufferUavParameter.h>
#include <RenderGraph/Parameters/GraphTextureParameter.h>
#include <RenderGraph/Parameters/GraphTextureSrvParameter.h>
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
    // CPU가 정한 무효화다(9.3절).
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> virtualShadowInvalidations;
    // 지난 실행이 남긴 페이지의 차례다.
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> virtualShadowPreviousOrder;
    // 넘친 목록 때문에 다시 그릴 범위다(9.6절).
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> virtualShadowRedraw;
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

// 그 상수다(64 byte — 뜻은 VirtualShadow/VirtualShadowPages.rsh).
ROCKS_SHADER_PARAMETERS(Name = "VirtualShadowPages", RootConstants)
struct alignas(16) VirtualShadowPageConstants {
    shader::ShaderUint4 virtualShadowPool;
    shader::ShaderUint4 virtualShadowRun;
    shader::ShaderUint4 virtualShadowFrame;
    shader::ShaderUint4 virtualShadowCache;
};

// 넘친 목록을 적고 다시 그릴 범위를 정하는 CS들의 자원이다(9.6절).
ROCKS_SHADER_PARAMETERS(Name = "VirtualShadowRedrawResources")
struct alignas(16) VirtualShadowRedrawParameters {
    // 목록을 만든 CS가 센 수다. 범위를 정하는 CS는 읽지 않는다.
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> virtualShadowOverflowCounters;
    GraphBufferUavParameter<shader::ShaderRWByteAddressBuffer> virtualShadowRedraw;
};

// 그 상수다(80 byte — 뜻은 VirtualShadow/VirtualShadowRedraw.rsf).
ROCKS_SHADER_PARAMETERS(Name = "VirtualShadowRedraw", RootConstants)
struct alignas(16) VirtualShadowRedrawConstants {
    shader::ShaderUint4 virtualShadowRedrawRun;
    shader::ShaderUint4 virtualShadowOverflowWords0;
    shader::ShaderUint4 virtualShadowOverflowWords1;
    shader::ShaderUint4 virtualShadowOverflowLimits0;
    shader::ShaderUint4 virtualShadowOverflowLimits1;
};

// 막는 물체의 HZB를 만들 페이지를 고르고 만드는 CS들의 자원이다(11.4절). CS마다 저마다 일부만 쓴다.
ROCKS_SHADER_PARAMETERS(Name = "VirtualShadowHzbResources")
struct alignas(16) VirtualShadowHzbParameters {
    // 맵 자료와 깊이의 풀이다.
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> virtualShadowMaps;
    GraphTextureParameter<shader::ShaderTexture2DArray<uint32>> virtualShadowPool;
    // 페이지 기록, 고른 페이지, 간접 dispatch 인자다.
    GraphBufferUavParameter<shader::ShaderRWByteAddressBuffer> virtualShadowRecords;
    GraphBufferUavParameter<shader::ShaderRWByteAddressBuffer> virtualShadowHzbPages;
    GraphBufferUavParameter<shader::ShaderRWByteAddressBuffer> virtualShadowHzbState;
    // HZB의 mip마다 하나다.
    GraphTextureUavParameter<shader::ShaderRWTexture2D<float, shader::ShaderImageR32f>>
        virtualShadowHzbMip0;
    GraphTextureUavParameter<shader::ShaderRWTexture2D<float, shader::ShaderImageR32f>>
        virtualShadowHzbMip1;
    GraphTextureUavParameter<shader::ShaderRWTexture2D<float, shader::ShaderImageR32f>>
        virtualShadowHzbMip2;
    GraphTextureUavParameter<shader::ShaderRWTexture2D<float, shader::ShaderImageR32f>>
        virtualShadowHzbMip3;
    GraphTextureUavParameter<shader::ShaderRWTexture2D<float, shader::ShaderImageR32f>>
        virtualShadowHzbMip4;
};

// 그 상수다(16 byte — 뜻은 VirtualShadow/VirtualShadowSelectHzb.rsf).
ROCKS_SHADER_PARAMETERS(Name = "VirtualShadowHzb", RootConstants)
struct alignas(16) VirtualShadowHzbConstants {
    shader::ShaderUint4 virtualShadowHzbRun;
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
    // 물만 그린 깊이다. 물을 보지 않는 실행은 읽지 않는다(sceneDepth를 묶는다).
    GraphTextureParameter<shader::ShaderTexture2D<float>> waterDepth;
    GraphBufferUavParameter<shader::ShaderRWByteAddressBuffer> virtualShadowRequests;
    GraphBufferUavParameter<shader::ShaderRWByteAddressBuffer> virtualShadowFlags;
};

// 그 상수다(16 byte). x가 0이 아니면 거친 페이지만 두는 맵의 페이지도 요청한다.
// y가 0이 아니면 장면의 화소 대신 물의 화소로 요청한다.
ROCKS_SHADER_PARAMETERS(Name = "VirtualShadowRequestRoot", RootConstants)
struct alignas(16) VirtualShadowRequestConstants {
    shader::ShaderUint4 virtualShadowRequest;
};

// 방향광 하나의 화면 마스크를 만드는 CS의 자원이다(10.5절 — 엔진 타입
// VirtualShadowDirectionalMaskCompute).
ROCKS_SHADER_PARAMETERS(Name = "VirtualShadowDirectionalMaskResources")
struct alignas(16) VirtualShadowDirectionalMaskParameters {
    // 페이지 표와 맵 자료, 깊이 풀이다.
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> virtualShadowMaps;
    GraphTextureParameter<shader::ShaderTexture2DArray<uint32>> virtualShadowPool;
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderFloat4>> virtualShadowLightData;
    GraphTextureParameter<shader::ShaderTexture2D<float>> sceneDepth;
    GraphTextureParameter<shader::ShaderTexture2D<>> gbufferA;
    GraphTextureParameter<shader::ShaderTexture2D<>> gbufferB;
    // 투과하는 표면의 불투명도가 있다. 없는 화면은 아무 배열 텍스처나 묶는다.
    GraphTextureParameter<shader::ShaderTexture2DArray<>> gbufferD;
    GraphTextureParameter<shader::ShaderTexture2D<float>> virtualShadowBlueNoise;
    // 광원마다 층 하나다.
    GraphTextureUavParameter<shader::ShaderRWTexture2DArray<float, shader::ShaderImageR16f>>
        virtualShadowDirectionalMask;
};

// 지역 광원들의 화면 마스크를 만드는 CS의 자원이다(10.5절 — 엔진 타입
// VirtualShadowLocalMaskCompute). light grid를 더 읽고 마스크 하나에 쓴다. 나머지는 위와 같다.
ROCKS_SHADER_PARAMETERS(Name = "VirtualShadowLocalMaskResources")
struct alignas(16) VirtualShadowLocalMaskParameters {
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> virtualShadowMaps;
    GraphTextureParameter<shader::ShaderTexture2DArray<uint32>> virtualShadowPool;
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderFloat4>> virtualShadowLightData;
    GraphBufferSrvParameter<shader::ShaderBuffer<uint32>> virtualShadowLightGrid;
    GraphTextureParameter<shader::ShaderTexture2D<float>> sceneDepth;
    GraphTextureParameter<shader::ShaderTexture2D<>> gbufferA;
    GraphTextureParameter<shader::ShaderTexture2D<>> gbufferB;
    GraphTextureParameter<shader::ShaderTexture2DArray<>> gbufferD;
    GraphTextureParameter<shader::ShaderTexture2D<float>> virtualShadowBlueNoise;
    // 채널마다 광원 넷의 4 bit다(VirtualShadowMask.rsh).
    GraphTextureUavParameter<
        shader::ShaderRWTexture2D<shader::ShaderUint4, shader::ShaderImageRgba16ui>>
        virtualShadowLocalMask;
};

// 화면 마스크를 만드는 CS들의 상수다(48 byte): virtualShadowMaskRun = (광원 번호, 마스크의 층,
// 잡음을 옮기는 프레임, 0), virtualShadowMaskRays = (광선의 수, 광선마다의 표본 수, 0, 0),
// virtualShadowMaskScale = (방향광의 각반지름에 곱하는 배율, 화면의 깊이를 따라가는 거리를 화면
// 세로 반폭으로 나눈 것, 0, 0). 지역 광원의 CS는 광원 번호와 층을 읽지 않는다.
ROCKS_SHADER_PARAMETERS(Name = "VirtualShadowMaskRoot", RootConstants)
struct alignas(16) VirtualShadowMaskConstants {
    shader::ShaderUint4 virtualShadowMaskRun;
    shader::ShaderUint4 virtualShadowMaskRays;
    shader::ShaderFloat4 virtualShadowMaskScale;
};

// 화소가 읽는 페이지를 색으로 보이는 CS의 자원이다(13.6절).
ROCKS_SHADER_PARAMETERS(Name = "VirtualShadowVisualizeResources")
struct alignas(16) VirtualShadowVisualizeParameters {
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> virtualShadowMaps;
    GraphTextureParameter<shader::ShaderTexture2DArray<uint32>> virtualShadowPool;
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderFloat4>> virtualShadowLightData;
    GraphBufferSrvParameter<shader::ShaderBuffer<uint32>> virtualShadowLightGrid;
    // 페이지 기록이다.
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> virtualShadowRecords;
    GraphTextureParameter<shader::ShaderTexture2D<float>> sceneDepth;
    GraphTextureParameter<shader::ShaderTexture2D<>> gbufferA;
    GraphTextureParameter<shader::ShaderTexture2D<>> gbufferB;
    GraphTextureUavParameter<
        shader::ShaderRWTexture2D<shader::ShaderFloat4, shader::ShaderImageRgba8>>
        virtualShadowVisualized;
};

// 위 CS의 상수다(16 byte): virtualShadowVisualize = (종류(Shared/VirtualShadowVisualizeLayout.h),
// 0, 결과의 폭, 높이).
ROCKS_SHADER_PARAMETERS(Name = "VirtualShadowVisualizeRoot", RootConstants)
struct alignas(16) VirtualShadowVisualizeConstants {
    shader::ShaderUint4 virtualShadowVisualize;
};

// 보통 메시를 페이지에 나눠 놓는 CS들의 자원이다(5.5절). 버퍼의 배치는
// Shared/VirtualShadowMeshLayout.h다. CS마다 저마다 일부만 쓴다.
ROCKS_SHADER_PARAMETERS(Name = "VirtualShadowMeshResources")
struct alignas(16) VirtualShadowMeshParameters {
    // GPU Scene과 인스턴스 묶음의 값이다.
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderFloat4>> virtualShadowScene;
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderFloat4>> virtualShadowInstanceGroups;
    // CPU가 올린 후보, 그리기 목록, 광원, 카메라, 그리기의 틀이다.
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> virtualShadowMeshInputs;
    // 맵 자료, 페이지 플래그, 페이지 표다.
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> virtualShadowMaps;
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> virtualShadowFlags;
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> virtualShadowTable;
    // (그리기, 창 크기) 자리마다 센 수의 앞쪽 합이다.
    GraphBufferSrvParameter<shader::ShaderBuffer<uint32>> virtualShadowOffsets;
    // 막는 물체의 HZB다(11장). 보지 않을 때는 1×1 텍스처다.
    GraphTextureSrvParameter<shader::ShaderTexture2D<float>> virtualShadowHzb;
    GraphBufferUavParameter<shader::ShaderRWByteAddressBuffer> virtualShadowRecords;
    // 상태, 고른 항목, 자리마다의 수, 간접 인자, 정점 셰이더가 읽는 인스턴스 목록이다.
    GraphBufferUavParameter<shader::ShaderRWByteAddressBuffer> virtualShadowMeshState;
    GraphBufferUavParameter<shader::ShaderRWByteAddressBuffer> virtualShadowMeshItems;
    GraphBufferUavParameter<shader::ShaderRWByteAddressBuffer> virtualShadowMeshCounts;
    GraphBufferUavParameter<shader::ShaderRWByteAddressBuffer> virtualShadowMeshArguments;
    GraphBufferUavParameter<shader::ShaderRWByteAddressBuffer> virtualShadowMeshInstances;
    // 넣으려 한 항목과 가려져 버린 것의 수를 CPU로 보내는 판이다.
    GraphTextureUavParameter<shader::ShaderRWTexture2D<uint32, shader::ShaderImageR32ui>>
        virtualShadowMeshStats;
};

// 그 상수다(80 byte — 뜻은 VirtualShadow/VirtualShadowMeshes.rsh).
ROCKS_SHADER_PARAMETERS(Name = "VirtualShadowMeshes", RootConstants)
struct alignas(16) VirtualShadowMeshConstants {
    shader::ShaderUint4 virtualShadowMeshSizes;
    shader::ShaderUint4 virtualShadowMeshPlaces;
    shader::ShaderUint4 virtualShadowMeshRuns;
    shader::ShaderFloat4 virtualShadowMeshCameraHigh;
    shader::ShaderFloat4 virtualShadowMeshCameraLow;
};

// 메시 pass가 풀에 그릴 때 더 묶는 자원이다(5.5·5.6절). 머티리얼 셰이더는 atlas에 그릴 때도 자리를
// 가지므로 그때는 빈 자원을 묶는다.
ROCKS_SHADER_PARAMETERS(Name = "VirtualShadowDrawResources")
struct alignas(16) VirtualShadowDrawParameters {
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> virtualShadowMaps;
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> virtualShadowTable;
    GraphTextureUavParameter<shader::ShaderRWTexture2DArray<uint32, shader::ShaderImageR32ui>>
        virtualShadowDepths;
};

} // namespace rocks::render
