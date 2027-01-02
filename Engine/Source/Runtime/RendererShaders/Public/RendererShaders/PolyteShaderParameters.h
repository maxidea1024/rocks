#pragma once

#include <Base/Types.h>
#include <RenderGraph/Parameters/GraphBufferSrvParameter.h>
#include <RenderGraph/Parameters/GraphBufferUavParameter.h>
#include <RenderGraph/Parameters/GraphTextureParameter.h>
#include <RenderGraph/Parameters/GraphTextureSrvParameter.h>
#include <RenderGraph/Parameters/GraphTextureUavParameter.h>
#include <ShaderCore/ShaderParameterTypes.h>
#include <ShaderCore/ShaderResourceTypes.h>

// Polyte 엔진 셰이더의 상수와 자원이다(Docs/Design/Polyte 5장). 빌드가
// PolyteShaderParameters.shaderparams.h(생성 표)와 /Engine/Generated/RendererShaders/<구조체
// 이름>.rsh(생성 HLSL)를 만든다. 버퍼의 배치는 Shared/PolyteLayout.h와
// Shared/PolyteCullLayout.h, Shared/PolyteVisibilityLayout.h, Shared/PolyteShadingLayout.h,
// Shared/PolyteTessellationLayout.h, Shared/PolyteMaterialRasterLayout.h이고 채우는 쪽은
// Renderer/PolyteCullGpu, Renderer/PolyteRasterGpu, Renderer/PolyteMaterialClusterGpu,
// Renderer/PolyteTessellateGpu, Renderer/PolyteExportGpu, Renderer/PolyteVisualizeGpu,
// Renderer/PolyteShadingGpu와 메시 pass다.
namespace rocks::render {

// culling CS들의 자원이다. CS마다 저마다 일부만 쓴다.
ROCKS_SHADER_PARAMETERS(Name = "PolyteCullResources")
struct alignas(16) PolyteCullParameters {
    // GPU Scene 항목, 인스턴스 후보, view 표다.
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderFloat4>> polyteScene;
    // skin 자료(RGBA32Float — Renderer SkinRecords.h)다. 스킨 메시가 없으면 0 하나다(8.5절).
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderFloat4>> polyteSkin;
    // 조립 메시의 붙임 표다(RGBA32Float — 11.4.1절). 조립 메시가 없으면 0 하나다.
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderFloat4>> polyteAttachments;
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> polyteCandidates;
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderFloat4>> polyteViews;
    // 메시의 page와 표다(PolyteGpu).
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> polytePages;
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderUint4>> polyteHierarchy;
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderUint4>> polyteMeshes;
    GraphBufferSrvParameter<shader::ShaderBuffer<uint32>> polyteLeaves;
    // 섹션 상태 표다(Shared/PolyteVisibilityLayout.h). 변위가 사라진 cluster를 가려낼 때만 읽는다.
    GraphBufferSrvParameter<shader::ShaderBuffer<uint32>> polyteSections;
    // 인스턴스 묶음의 값이다(Shared/InstanceGroupLayout.h).
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderFloat4>> polyteInstanceGroups;
    // 스플라인 메시의 값이다(Shared/SplineMeshLayout.h).
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderFloat4>> polyteInstanceCustomData;
    // 가상 그림자의 맵 자료, 페이지 플래그, 페이지 표다(Shared/VirtualShadowPageLayout.h). 가상
    // 그림자의 view를 고를 때만 있다.
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> virtualShadowMaps;
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> virtualShadowFlags;
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> virtualShadowTable;
    // Main은 이전 프레임의, Post는 현재의 furthest 피라미드다.
    GraphTextureSrvParameter<shader::ShaderTexture2D<float>> polyteHzb;
    // 카운터, 노드 목록, cluster 후보 목록, 보이는 cluster 목록, 보류한 인스턴스, 간접 dispatch
    // 인자다.
    GraphBufferUavParameter<shader::ShaderRWByteAddressBuffer> polyteState;
    GraphBufferUavParameter<shader::ShaderRWByteAddressBuffer> polyteNodes;
    GraphBufferUavParameter<shader::ShaderRWByteAddressBuffer> polyteClusters;
    GraphBufferUavParameter<shader::ShaderRWByteAddressBuffer> polyteVisible;
    GraphBufferUavParameter<shader::ShaderRWByteAddressBuffer> polytePostInstances;
    GraphBufferUavParameter<shader::ShaderRWByteAddressBuffer> polyteArguments;
    // 가상 그림자의 페이지 기록이다.
    GraphBufferUavParameter<shader::ShaderRWByteAddressBuffer> virtualShadowRecords;
    // 카운터를 CPU로 보내는 판이다.
    GraphTextureUavParameter<
        shader::ShaderRWTexture2D<shader::ShaderFloat4, shader::ShaderImageRgba8>>
        polyteCounterTarget;
    // 필요한 page를 적는 판이다(4.2절).
    GraphTextureUavParameter<shader::ShaderRWTexture2D<uint32, shader::ShaderImageR32ui>>
        polytePageRequests;
};

// 그 상수다(48 byte — 뜻은 Polyte/PolyteCull.rsh).
ROCKS_SHADER_PARAMETERS(Name = "PolyteCull", RootConstants)
struct alignas(16) PolyteCullConstants {
    shader::ShaderUint4 polyteControl;
    shader::ShaderUint4 polyteCapacity;
    shader::ShaderUint4 polyteShadowPool;
};

// 래스터 셰이더들의 자원이다(5.5절). 셰이더마다 저마다 일부만 쓴다.
ROCKS_SHADER_PARAMETERS(Name = "PolyteRasterResources")
struct alignas(16) PolyteRasterParameters {
    // culling과 같은 GPU Scene 항목, view 표, 스플라인 메시의 값이다.
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderFloat4>> polyteScene;
    // skin 자료(RGBA32Float — Renderer SkinRecords.h)다. 스킨 메시가 없으면 0 하나다(8.5절).
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderFloat4>> polyteSkin;
    // 조립 메시의 붙임 표다(RGBA32Float — 11.4.1절). 조립 메시가 없으면 0 하나다.
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderFloat4>> polyteAttachments;
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderFloat4>> polyteViews;
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderFloat4>> polyteInstanceCustomData;
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> polytePages;
    // 섹션의 상태다(6.3절).
    GraphBufferSrvParameter<shader::ShaderBuffer<uint32>> polyteSections;
    // culling의 카운터와 보이는 cluster 목록이다.
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> polyteStateRead;
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> polyteVisibleRead;
    // 간접 dispatch와 draw의 인자다.
    GraphBufferUavParameter<shader::ShaderRWByteAddressBuffer> polyteRasterArguments;
    // 픽셀마다 가장 가까운 삼각형이다.
    GraphTextureUavParameter<shader::ShaderRWTexture2D<uint64, shader::ShaderImageR64ui>>
        polyteVisibility;
};

// 그 상수다(16 byte — 뜻은 Polyte/PolyteRaster.rsh).
ROCKS_SHADER_PARAMETERS(Name = "PolyteRaster", RootConstants)
struct alignas(16) PolyteRasterConstants {
    shader::ShaderUint4 polyteRasterSize;
};

// 고른 cluster를 그릴 셰이더마다의 목록으로 나누는 셰이더들의 자원이다(5.7.2절과 5.8.1절).
// 셰이더마다 저마다 일부만 쓴다.
ROCKS_SHADER_PARAMETERS(Name = "PolyteMaterialClusterResources")
struct alignas(16) PolyteMaterialClusterParameters {
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderFloat4>> polyteScene;
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> polytePages;
    GraphBufferSrvParameter<shader::ShaderBuffer<uint32>> polyteSections;
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> polyteStateRead;
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> polyteVisibleRead;
    // 셰이딩 bin 번호를 칸 번호로 바꾸는 표다. 깊이만 그리는 view가 읽는다(5.8.1절).
    GraphBufferSrvParameter<shader::ShaderBuffer<uint32>> polyteBinRemap;
    // 줄마다의 상태와 그 뒤의 목록, 줄마다의 간접 인자, culling의 카운터다.
    GraphBufferUavParameter<shader::ShaderRWByteAddressBuffer> polyteBinState;
    GraphBufferUavParameter<shader::ShaderRWByteAddressBuffer> polyteBinArguments;
    GraphBufferUavParameter<shader::ShaderRWByteAddressBuffer> polyteState;
};

// 그 상수다(16 byte — 뜻은 Polyte/PolyteMaterialClusters.rsf).
ROCKS_SHADER_PARAMETERS(Name = "PolyteMaterialClusters", RootConstants)
struct alignas(16) PolyteMaterialClusterConstants {
    shader::ShaderUint4 polyteMaterialClusterSizes;
};

// 변위 섹션의 삼각형을 나누는 셰이더들의 자원이다(9.4절). 셰이더마다 저마다 일부만 쓴다.
ROCKS_SHADER_PARAMETERS(Name = "PolyteTessellateResources")
struct alignas(16) PolyteTessellateParameters {
    // culling과 같은 GPU Scene 항목, skin 자료, 스플라인 메시 값, view 표다.
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderFloat4>> polyteScene;
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderFloat4>> polyteSkin;
    // 조립 메시의 붙임 표다(RGBA32Float — 11.4.1절). 조립 메시가 없으면 0 하나다.
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderFloat4>> polyteAttachments;
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderFloat4>> polyteInstanceCustomData;
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderFloat4>> polyteViews;
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> polytePages;
    GraphBufferSrvParameter<shader::ShaderBuffer<uint32>> polyteSections;
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> polyteStateRead;
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> polyteVisibleRead;
    // 셰이딩 bin 번호를 칸 번호로 바꾸는 표다. 깊이만 그리는 view가 읽는다(5.8.1절).
    GraphBufferSrvParameter<shader::ShaderBuffer<uint32>> polyteBinRemap;
    // 줄마다의 변위 값이다(Shared/PolyteTessellationLayout.h).
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderFloat4>> polyteDisplacement;
    // 변위 patch의 나누기 표다(Shared/PolytePatchTableLayout.h).
    GraphBufferSrvParameter<shader::ShaderBuffer<uint32>> polytePatchTable;
    // 통계를 셀 때만 읽는 이번 프레임의 furthest 피라미드다.
    GraphTextureSrvParameter<shader::ShaderTexture2D<float>> polyteHzb;
    // 카운터와 목록, 간접 dispatch의 인자, 줄마다의 간접 그리기 인자, culling의 카운터다.
    GraphBufferUavParameter<shader::ShaderRWByteAddressBuffer> polyteTessellation;
    GraphBufferUavParameter<shader::ShaderRWByteAddressBuffer> polyteArguments;
    GraphBufferUavParameter<shader::ShaderRWByteAddressBuffer> polyteBinArguments;
    GraphBufferUavParameter<shader::ShaderRWByteAddressBuffer> polyteState;
};

// 그 상수다(48 byte — 뜻은 Polyte/PolyteTessellate.rsf).
ROCKS_SHADER_PARAMETERS(Name = "PolyteTessellate", RootConstants)
struct alignas(16) PolyteTessellateConstants {
    shader::ShaderUint4 polyteTessellationSizes;
    shader::ShaderUint4 polyteTessellationPlaces;
    shader::ShaderUint4 polyteTessellationLimits;
};

// 머티리얼 셰이더가 visibility buffer에 그리는 자원이다(정점 입력 Polyte의 depth pass — 5.7절).
// 메시 pass의 파라미터와 따로 묶는 까닭은 PolyteSurfaceParameters와 같다.
ROCKS_SHADER_PARAMETERS(Name = "PolyteMaterialRasterResources")
struct alignas(16) PolyteMaterialRasterParameters {
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> polytePages;
    // 조립 메시의 붙임 표다(RGBA32Float — 11.4.1절). 조립 메시가 없으면 0 하나다.
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderFloat4>> polyteAttachments;
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> polyteVisibleRead;
    // bin마다의 상태와 cluster 목록이다.
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> polyteBinStateRead;
    GraphBufferSrvParameter<shader::ShaderBuffer<uint32>> polyteSections;
    // 표면을 미는 머티리얼만 읽는다: 작은 삼각형의 목록, 줄마다의 변위 값(9.4절), patch의 나누기
    // 표(13.5절)다.
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> polyteTessellationRead;
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderFloat4>> polyteDisplacement;
    GraphBufferSrvParameter<shader::ShaderBuffer<uint32>> polytePatchTable;
    GraphTextureUavParameter<shader::ShaderRWTexture2D<uint64, shader::ShaderImageR64ui>>
        polyteVisibility;
};

// 표면을 미는 머티리얼을 compute로 visibility buffer에 그리는 셰이더 둘의 자원이다(13.4절).
// cluster 셰이더는 큰 patch를 polytePatchSplit의 대기열에 넣고, patch 셰이더는 줄마다 모은 patch를
// polytePatchSplitRead에서 읽는다. 둘은 같은 버퍼라 셰이더마다 하나만 묶는다.
ROCKS_SHADER_PARAMETERS(Name = "PolyteMaterialComputeResources")
struct alignas(16) PolyteMaterialComputeParameters {
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> polytePages;
    // 조립 메시의 붙임 표다(RGBA32Float — 11.4.1절). 조립 메시가 없으면 0 하나다.
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderFloat4>> polyteAttachments;
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> polyteVisibleRead;
    // 줄마다의 상태와 cluster 목록이다. compute로 그리는 줄은 bin 줄들의 뒤에 있다(13.4.6절).
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> polyteBinStateRead;
    GraphBufferSrvParameter<shader::ShaderBuffer<uint32>> polyteSections;
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderFloat4>> polyteViews;
    // 줄마다의 변위 값(9.4절)과 patch의 나누기 표(13.5절)다.
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderFloat4>> polyteDisplacement;
    GraphBufferSrvParameter<shader::ShaderBuffer<uint32>> polytePatchTable;
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> polytePatchSplitRead;
    GraphBufferUavParameter<shader::ShaderRWByteAddressBuffer> polytePatchSplit;
    GraphTextureUavParameter<shader::ShaderRWTexture2D<uint64, shader::ShaderImageR64ui>>
        polyteVisibility;
};

// 같은 셰이더 둘이 가상 그림자의 풀에 그릴 때의 자원이다(13.4.3절). visibility buffer 대신 맵
// 자료와 페이지 표(Shared/VirtualShadowPageLayout.h)를 읽고 깊이의 풀에 쓴다.
ROCKS_SHADER_PARAMETERS(Name = "PolyteShadowMaterialComputeResources")
struct alignas(16) PolyteShadowMaterialComputeParameters {
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> polytePages;
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderFloat4>> polyteAttachments;
    // 창의 자리도 이 버퍼에 있다(PolyteCullOutput::windowStart).
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> polyteVisibleRead;
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> polyteBinStateRead;
    GraphBufferSrvParameter<shader::ShaderBuffer<uint32>> polyteSections;
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderFloat4>> polyteViews;
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderFloat4>> polyteDisplacement;
    GraphBufferSrvParameter<shader::ShaderBuffer<uint32>> polytePatchTable;
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> polytePatchSplitRead;
    GraphBufferUavParameter<shader::ShaderRWByteAddressBuffer> polytePatchSplit;
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> virtualShadowMaps;
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> virtualShadowTable;
    GraphTextureUavParameter<shader::ShaderRWTexture2DArray<uint32, shader::ShaderImageR32ui>>
        virtualShadowDepths;
};

// compute로 그릴 변위 patch를 나누고 줄마다 모으는 셰이더들의 자원이다(13.4.7절). 셰이더마다
// 저마다 일부만 쓴다.
ROCKS_SHADER_PARAMETERS(Name = "PolytePatchSplitResources")
struct alignas(16) PolytePatchSplitParameters {
    // culling과 같은 GPU Scene 항목, skin 자료, 붙임 표, 스플라인 메시 값이다.
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderFloat4>> polyteScene;
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderFloat4>> polyteSkin;
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderFloat4>> polyteAttachments;
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderFloat4>> polyteInstanceCustomData;
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> polytePages;
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> polyteVisibleRead;
    GraphBufferSrvParameter<shader::ShaderBuffer<uint32>> polyteSections;
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderFloat4>> polyteViews;
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderFloat4>> polyteDisplacement;
    GraphBufferSrvParameter<shader::ShaderBuffer<uint32>> polytePatchTable;
    // 이번 단계의 인자다. 간접 dispatch의 인자와 같은 버퍼이고, 다음 단계의 인자는 다른 버퍼에
    // 적는다(한 pass가 같은 버퍼를 읽으며 쓸 수 없다, UE SplitWorkQueue의 간접 인자 둘).
    GraphBufferSrvParameter<shader::ShaderBuffer<uint32>> polytePatchArguments;
    // 카운터, 대기열, 완성 patch, 줄 상태, 줄마다 모은 patch다
    // (Shared/PolyteMaterialRasterLayout.h).
    GraphBufferUavParameter<shader::ShaderRWByteAddressBuffer> polytePatchSplit;
    GraphBufferUavParameter<shader::ShaderRWBuffer<uint32, shader::ShaderImageR32ui>>
        polytePatchFirstArguments;
    GraphBufferUavParameter<shader::ShaderRWBuffer<uint32, shader::ShaderImageR32ui>>
        polytePatchNextArguments;
    // 줄마다 patch 래스터의 간접 dispatch 인자 하나다.
    GraphBufferUavParameter<shader::ShaderRWBuffer<uint32, shader::ShaderImageR32ui>>
        polytePatchRowArguments;
    // culling의 카운터다. 이 단계의 수를 남긴다.
    GraphBufferUavParameter<shader::ShaderRWByteAddressBuffer> polyteState;
    // Main은 이전 프레임의, Post는 현재의 furthest 피라미드다.
    GraphTextureSrvParameter<shader::ShaderTexture2D<float>> polyteHzb;
    // Main에서 가려진 patch를 넣는 Post의 polytePatchSplit이다. 다른 단계는 적지 않는다.
    GraphBufferUavParameter<shader::ShaderRWByteAddressBuffer> polytePatchOccluded;
    // 가상 그림자에 그릴 patch만 본다: 셰이딩 bin 번호를 칸 번호로 바꾸는 표와, culling이 읽는 것과
    // 같은 페이지 자료다.
    GraphBufferSrvParameter<shader::ShaderBuffer<uint32>> polyteBinRemap;
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> virtualShadowMaps;
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> virtualShadowFlags;
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> virtualShadowTable;
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> virtualShadowRecords;
};

// 그 상수다(32 byte — 뜻은 Polyte/PolytePatchSplit.rsf).
ROCKS_SHADER_PARAMETERS(Name = "PolytePatchSplit", RootConstants)
struct alignas(16) PolytePatchSplitConstants {
    shader::ShaderUint4 polytePatchSplitSizes;
    // 가상 그림자에 그릴 때만 본다.
    shader::ShaderUint4 polytePatchSplitShadow;
};

// 머티리얼 셰이더가 목록의 cluster를 대상에 바로 그리는 자원이다(깊이만 그리는 view — 5.8절).
// 메시 pass의 파라미터와 따로 묶는 까닭은 PolyteSurfaceParameters와 같다.
ROCKS_SHADER_PARAMETERS(Name = "PolyteClusterListResources")
struct alignas(16) PolyteClusterListParameters {
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> polytePages;
    // 조립 메시의 붙임 표다(RGBA32Float — 11.4.1절). 조립 메시가 없으면 0 하나다.
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderFloat4>> polyteAttachments;
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> polyteVisibleRead;
    // 줄마다의 상태와 cluster 목록이다.
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> polyteBinStateRead;
    GraphBufferSrvParameter<shader::ShaderBuffer<uint32>> polyteSections;
    // 표면을 미는 머티리얼만 읽는다: 작은 삼각형의 목록, 줄마다의 변위 값(9.4절), patch의 나누기
    // 표(13.5절)다.
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> polyteTessellationRead;
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderFloat4>> polyteDisplacement;
    GraphBufferSrvParameter<shader::ShaderBuffer<uint32>> polytePatchTable;
    // 그림자만 읽고 쓴다(PolyteVirtualShadowParameters의 것과 같다). 풀에 그리지 않아도 셰이더가
    // 자리를 가지므로 빈 자원을 묶는다.
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> virtualShadowMaps;
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> virtualShadowTable;
    GraphTextureUavParameter<shader::ShaderRWTexture2DArray<uint32, shader::ShaderImageR32ui>>
        virtualShadowDepths;
};

// 엔진 셰이더가 같은 목록을 그리는 자원이다(고정 기능 칸 — 5.8절).
ROCKS_SHADER_PARAMETERS(Name = "PolyteListDrawResources")
struct alignas(16) PolyteListDrawParameters {
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderFloat4>> polyteScene;
    // skin 자료(RGBA32Float — Renderer SkinRecords.h)다. 스킨 메시가 없으면 0 하나다(8.5절).
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderFloat4>> polyteSkin;
    // 조립 메시의 붙임 표다(RGBA32Float — 11.4.1절). 조립 메시가 없으면 0 하나다.
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderFloat4>> polyteAttachments;
    // 스플라인 메시의 값이다(Shared/SplineMeshLayout.h).
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderFloat4>> polyteInstanceCustomData;
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> polytePages;
    GraphBufferSrvParameter<shader::ShaderBuffer<uint32>> polyteSections;
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> polyteVisibleRead;
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> polyteBinStateRead;
    GraphBufferSrvParameter<shader::ShaderBuffer<uint32>> polyteBinRemap;
};

// 같은 목록을 가상 그림자의 풀에 그리는 자원이다(Docs/Design/VirtualShadows 5.4절).
ROCKS_SHADER_PARAMETERS(Name = "PolyteVirtualShadowResources")
struct alignas(16) PolyteVirtualShadowParameters {
    // PolyteListDrawParameters와 같은 것이다.
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderFloat4>> polyteScene;
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderFloat4>> polyteSkin;
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderFloat4>> polyteAttachments;
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderFloat4>> polyteInstanceCustomData;
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> polytePages;
    GraphBufferSrvParameter<shader::ShaderBuffer<uint32>> polyteSections;
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> polyteVisibleRead;
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> polyteBinStateRead;
    GraphBufferSrvParameter<shader::ShaderBuffer<uint32>> polyteBinRemap;
    // 맵 자료와 페이지 표(Shared/VirtualShadowPageLayout.h), 깊이의 풀이다.
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> virtualShadowMaps;
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> virtualShadowTable;
    GraphTextureUavParameter<shader::ShaderRWTexture2DArray<uint32, shader::ShaderImageR32ui>>
        virtualShadowDepths;
};

// 작은 삼각형을 그 풀에 직접 채우는 CS의 자원이다(VirtualShadows 12장). 목록 대신 보이는 cluster의
// 앞쪽을 차례로 읽는다.
ROCKS_SHADER_PARAMETERS(Name = "PolyteVirtualShadowRasterResources")
struct alignas(16) PolyteVirtualShadowRasterParameters {
    // PolyteVirtualShadowParameters와 같은 것이다.
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderFloat4>> polyteScene;
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderFloat4>> polyteSkin;
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderFloat4>> polyteAttachments;
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderFloat4>> polyteInstanceCustomData;
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> polytePages;
    GraphBufferSrvParameter<shader::ShaderBuffer<uint32>> polyteSections;
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> polyteVisibleRead;
    GraphBufferSrvParameter<shader::ShaderBuffer<uint32>> polyteBinRemap;
    // 이번 단계의 시작과 끝이다(Shared/PolyteCullLayout.h).
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> polyteStateRead;
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> virtualShadowMaps;
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> virtualShadowTable;
    GraphTextureUavParameter<shader::ShaderRWTexture2DArray<uint32, shader::ShaderImageR32ui>>
        virtualShadowDepths;
};

// 그 상수다(16 byte — 뜻은 Polyte/PolyteListItem.rsh와 Polyte/PolyteListBrick.rsh,
// Polyte/PolyteVirtualShadow.rsh).
ROCKS_SHADER_PARAMETERS(Name = "PolyteListDraw", RootConstants)
struct alignas(16) PolyteListDrawConstants {
    shader::ShaderUint4 polyteListDrawControl;
};

// visibility buffer를 읽어 장면 깊이와 velocity를 쓰는 PS들의 자원이다(6.1절). 깊이는
// polyteVisibilityRead만 쓴다.
ROCKS_SHADER_PARAMETERS(Name = "PolyteExportResources")
struct alignas(16) PolyteExportParameters {
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderFloat4>> polyteScene;
    // skin 자료(RGBA32Float — Renderer SkinRecords.h)다. 스킨 메시가 없으면 0 하나다(8.5절).
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderFloat4>> polyteSkin;
    // 조립 메시의 붙임 표다(RGBA32Float — 11.4.1절). 조립 메시가 없으면 0 하나다.
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderFloat4>> polyteAttachments;
    // 스플라인 메시의 값이다(Shared/SplineMeshLayout.h).
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderFloat4>> polyteInstanceCustomData;
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> polytePages;
    GraphBufferSrvParameter<shader::ShaderBuffer<uint32>> polyteSections;
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> polyteVisibleRead;
    // 현재와 이전의 카메라다(PolyteExportCameraFloat4Count행).
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderFloat4>> polyteExportCamera;
    GraphTextureSrvParameter<shader::ShaderTexture2D<shader::ShaderUint2>> polyteVisibilityRead;
};

// 그 상수다(16 byte — 뜻은 Polyte/PolyteExport.rsf).
ROCKS_SHADER_PARAMETERS(Name = "PolyteExport", RootConstants)
struct alignas(16) PolyteExportConstants {
    shader::ShaderUint4 polyteExportRect;
};

// 셰이딩할 픽셀을 bin과 타일로 나누는 셰이더들의 자원이다(6.2.2절). 셰이더마다 저마다 일부만 쓴다.
ROCKS_SHADER_PARAMETERS(Name = "PolyteShadingResources")
struct alignas(16) PolyteShadingParameters {
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderFloat4>> polyteScene;
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> polytePages;
    GraphBufferSrvParameter<shader::ShaderBuffer<uint32>> polyteSections;
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> polyteVisibleRead;
    // bin마다의 플래그다(PolyteBinReceivesDecals).
    GraphBufferSrvParameter<shader::ShaderBuffer<uint32>> polyteBinFlags;
    GraphTextureSrvParameter<shader::ShaderTexture2D<shader::ShaderUint2>> polyteVisibilityRead;
    GraphTextureParameter<shader::ShaderTexture2D<float>> polyteSceneDepth;
    // 픽셀의 bin을 담은 깊이다.
    GraphTextureParameter<shader::ShaderTexture2D<float>> polyteMaterialDepth;
    // bin마다의 상태와 간접 인자, 타일 목록이다.
    GraphBufferUavParameter<shader::ShaderRWByteAddressBuffer> polyteBinState;
    GraphBufferUavParameter<shader::ShaderRWByteAddressBuffer> polyteBinArguments;
    GraphBufferUavParameter<shader::ShaderRWByteAddressBuffer> polyteTileList;
};

// 그 상수다(32 byte — 뜻은 Polyte/PolyteShading.rsh).
ROCKS_SHADER_PARAMETERS(Name = "PolyteShading", RootConstants)
struct alignas(16) PolyteShadingConstants {
    shader::ShaderUint4 polyteShadingRect;
    shader::ShaderUint4 polyteShadingBins;
};

// 머티리얼 셰이더가 표면을 되찾아 셰이딩하는 자원이다(정점 입력 Polyte — 6.2.3절). 메시 pass의
// 파라미터와 따로 묶는다. visibility buffer가 없는 형식의 메시 pass에 끼지 않게 한다.
ROCKS_SHADER_PARAMETERS(Name = "PolyteSurfaceResources")
struct alignas(16) PolyteSurfaceParameters {
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> polytePages;
    // 조립 메시의 붙임 표다(RGBA32Float — 11.4.1절). 조립 메시가 없으면 0 하나다.
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderFloat4>> polyteAttachments;
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> polyteVisibleRead;
    // bin마다의 상태와 타일 목록이다(VS가 읽는다).
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> polyteBinStateRead;
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> polyteTileListRead;
    // 섹션마다의 UV 밀도와, 보이는 법선을 고르는 파란 잡음(BlueNoise2D)이다. voxel만
    // 읽는다(10.7절).
    GraphBufferSrvParameter<shader::ShaderBuffer<uint32>> polyteSections;
    GraphTextureSrvParameter<shader::ShaderTexture2D<float>> polyteBlueNoise;
    GraphTextureSrvParameter<shader::ShaderTexture2D<shader::ShaderUint2>> polyteVisibilityRead;
};

// visibility buffer를 색으로 보이는 PS의 자원이다(6.5절).
ROCKS_SHADER_PARAMETERS(Name = "PolyteVisualizeResources")
struct alignas(16) PolyteVisualizeParameters {
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderFloat4>> polyteScene;
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> polytePages;
    GraphBufferSrvParameter<shader::ShaderBuffer<uint32>> polyteSections;
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> polyteVisibleRead;
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderFloat4>> polyteAttachments;
    GraphTextureSrvParameter<shader::ShaderTexture2D<shader::ShaderUint2>> polyteVisibilityRead;
    // 칠하기 전의 화면과 장면 깊이다.
    GraphTextureParameter<shader::ShaderTexture2D<>> polyteSceneColor;
    GraphTextureParameter<shader::ShaderTexture2D<float>> polyteSceneDepth;
    // 픽셀마다 덮은 삼각형 수다(6.5.1절).
    GraphTextureParameter<shader::ShaderTexture2D<float>> polyteOverdraw;
};

// 보통 메시로 그린 인스턴스의 상자를 칠하는 셰이더의 자원이다(6.5.2절). 상수는 PolyteVisualize다.
ROCKS_SHADER_PARAMETERS(Name = "PolyteFallbackResources")
struct alignas(16) PolyteFallbackParameters {
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderFloat4>> polyteScene;
    // 상자의 행과 색, 카메라의 행이다(Shared/PolyteVisibilityLayout.h PolyteFallback…).
    GraphBufferSrvParameter<shader::ShaderBuffer<uint32>> polyteFallbackBoxes;
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderFloat4>> polyteFallbackCamera;
    GraphTextureSrvParameter<shader::ShaderTexture2D<shader::ShaderUint2>> polyteVisibilityRead;
    GraphTextureParameter<shader::ShaderTexture2D<>> polyteSceneColor;
    GraphTextureParameter<shader::ShaderTexture2D<float>> polyteSceneDepth;
};

// 시각화의 상수다(64 byte — 뜻은 Polyte/PolyteVisualize.rsf).
ROCKS_SHADER_PARAMETERS(Name = "PolyteVisualize", RootConstants)
struct alignas(16) PolyteVisualizeConstants {
    shader::ShaderUint4 polyteVisualizeDepth;
    shader::ShaderUint4 polyteVisualizeTarget;
    shader::ShaderFloat4 polyteVisualizeProjection;
    shader::ShaderFloat4 polyteVisualizePlane;
};

} // namespace rocks::render
