#pragma once

#include <Base/Types.h>
#include <RenderGraph/Parameters/GraphBufferSrvParameter.h>
#include <RenderGraph/Parameters/GraphBufferUavParameter.h>
#include <RenderGraph/Parameters/GraphTextureParameter.h>
#include <RenderGraph/Parameters/GraphTextureSrvParameter.h>
#include <RenderGraph/Parameters/GraphTextureUavParameter.h>
#include <RendererShaders/RendererShaderParameters.h>
#include <ShaderCore/ShaderParameterTypes.h>
#include <ShaderCore/ShaderResourceTypes.h>

// 경로 추적 pass의 상수와 자원이다(Docs/Design/RayScene 10장). 빌드가
// PathTracingShaderParameters.shaderparams.h(생성 표)와
// /Engine/Generated/RendererShaders/<구조체 이름>.rsh(생성 HLSL)를 만든다. 버퍼의 배치는
// Shared/RaySceneLayout.h이고 채우는 쪽은 Renderer/PathTracingGpu다.
namespace rocks::render {

// 표본 하나를 구하는 CS 셋과 이력에 섞는 CS, 카메라의 매질을 구하는 CS 둘(엔진 타입
// PathTracingCameraRaysCompute, PathTracingTraceCompute, PathTracingShadeCompute,
// PathTracingAccumulateCompute, PathTracingStartMedium*Compute)과 하늘의 테이블을 만드는
// CS(PathTracingSkyTableCompute), 적응 표본의 통계를 줄이는 CS(PathTracingStatsReduceCompute)의
// 자원이다. CS마다 제가 쓰는 칸만 묶는다. 광원 자원의 이름은
// 화면의 직접광과 같고, 광원 데이터는 이 view의 카메라에 상대적이다.
ROCKS_SHADER_PARAMETERS(Name = "PathTracing")
struct alignas(16) PathTracingParameters {
    ForwardLightResources forwardLight;
    CloudShadowMapResources cloudShadowMaps;
    GraphTextureParameter<shader::ShaderTextureCube<>> radiaSkyCube;
    GraphBufferSrvParameter<shader::ShaderAccelerationStructure> rayScene;
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderUint4>> rayGeometries;
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> rayTriangles;
    // 광선 번호마다의 맞은 자리, 표면, 경로, 빛이다.
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> rayHits;
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> rayHitPlaces;
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> raySurfaces;
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> rayPaths;
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> pathTracingLights;
    // 카메라의 매질이다(PathTracingStartMediumBytes).
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> pathTracingStartMedium;
    // 하늘에서 방향을 고르는 테이블이다(PathTracing/PathTracingSkyTable.rsh).
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> pathTracingSkyTable;
    // 거친 유리의 알베도다(PathTracing/PathTracingEnergy.rsh).
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> pathTracingGlassEnergy;
    // 안개와 대기, 격자의 값이다(Renderer/PathTracingVolumes.h, 줄마다 float4).
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> pathTracingVolumes;
    // 이질 볼륨의 격자다(PathTracing/PathTracingVoxelGrid.rsh): 큰 칸, 그 안의 칸, 큰 칸마다의 가장
    // 큰 소멸, voxel의 소멸, 산란, 발광. 뒤의 둘은 추적하는 CS만 읽는다.
    GraphBufferSrvParameter<shader::ShaderBuffer<uint32>> pathTracingGridTop;
    GraphBufferSrvParameter<shader::ShaderBuffer<uint32>> pathTracingGridIndirection;
    GraphBufferSrvParameter<shader::ShaderBuffer<uint32>> pathTracingGridDensest;
    GraphBufferSrvParameter<shader::ShaderBuffer<uint32>> pathTracingGridExtinction;
    GraphBufferSrvParameter<shader::ShaderBuffer<uint32>> pathTracingGridScattering;
    GraphBufferSrvParameter<shader::ShaderBuffer<uint32>> pathTracingGridEmission;
    GraphBufferUavParameter<shader::ShaderRWByteAddressBuffer> rayHitsOutput;
    GraphBufferUavParameter<shader::ShaderRWByteAddressBuffer> rayHitPlacesOutput;
    GraphBufferUavParameter<shader::ShaderRWByteAddressBuffer> rayPathsOutput;
    GraphBufferUavParameter<shader::ShaderRWByteAddressBuffer> pathTracingLightsOutput;
    GraphBufferUavParameter<shader::ShaderRWByteAddressBuffer> pathTracingStartMediumOutput;
    GraphBufferUavParameter<shader::ShaderRWByteAddressBuffer> pathTracingSkyTableOutput;
    // 지난 표본까지의 평균 둘(색, 배경의 투과와 깊이)과, 새 표본을 섞은 것이다.
    GraphTextureParameter<shader::ShaderTexture2D<>> pathTracingHistoryColor;
    GraphTextureParameter<shader::ShaderTexture2D<>> pathTracingHistoryBackground;
    GraphTextureUavParameter<
        shader::ShaderRWTexture2D<shader::ShaderFloat4, shader::ShaderImageRgba32f>>
        pathTracingColorOutput;
    GraphTextureUavParameter<
        shader::ShaderRWTexture2D<shader::ShaderFloat4, shader::ShaderImageRgba32f>>
        pathTracingBackgroundOutput;
    // 적응 표본의 통계다(PathTracing/PathTracingAdaptive.rsh): 지난 표본까지의 것(mip 전부), 새
    // 표본을 섞은 것이나 줄인 mip, 줄일 mip.
    GraphTextureParameter<shader::ShaderTexture2D<>> pathTracingHistoryStats;
    GraphTextureUavParameter<
        shader::ShaderRWTexture2D<shader::ShaderFloat4, shader::ShaderImageRgba32f>>
        pathTracingStatsOutput;
    GraphTextureSrvParameter<shader::ShaderTexture2D<>> pathTracingStatsSource;
    // 잡음 제거의 안내 그림 둘(색, world 법선)이다: 지난 표본까지의 평균, 새 표본을 섞은 것.
    GraphTextureParameter<shader::ShaderTexture2D<>> pathTracingHistoryAlbedo;
    GraphTextureParameter<shader::ShaderTexture2D<>> pathTracingHistoryNormal;
    GraphTextureUavParameter<
        shader::ShaderRWTexture2D<shader::ShaderFloat4, shader::ShaderImageRgba32f>>
        pathTracingAlbedoOutput;
    GraphTextureUavParameter<
        shader::ShaderRWTexture2D<shader::ShaderFloat4, shader::ShaderImageRgba32f>>
        pathTracingNormalOutput;
};

// 그 상수다(112 byte): pathTracingControl = (view의 폭, 띠의 첫 줄, 표본 번호, 추적의 번호),
// pathTracingState = (광원 수, 띠의 광선 수, PathTracing* flag, 최대 튕김 수), pathTracingScale =
// (픽셀 필터의 폭(픽셀), 튕긴 빛의 상한(노출을 곱한 값, 0이면 자르지 않음), 광선의 길이(cm), 새
// 표본의 비율), pathTracingSky = (하늘의 테이블의 단계 수(0이면 없음), 테이블을 만드는 CS의 할 일과
// 쓰는 단계, 볼륨에서 걷는 걸음의 상한), pathTracingLens = (렌즈의 가로와 세로 반지름, 초점
// 거리(cm, 0이면 렌즈 없음), Petzval 사각형의 모서리 반경), pathTracingPetzval = (세기, 감쇠 지수,
// 제외 사각형의 반 크기 x와 y), pathTracingAdaptive = (적응 표본의 오차 문턱, 표면 아래를 걷는
// 걸음의 상한(0이면 걷지 않음), 들어온 면 쪽으로 이끄는 비율, 하늘빛이 매질에서 산란하는 배율)이다.
// 통계를 줄이는 CS의 pathTracingControl은 (읽는 mip의 크기, 쓰는 mip의 크기)다.
ROCKS_SHADER_PARAMETERS(Name = "PathTracingRoot", RootConstants)
struct alignas(16) PathTracingConstants {
    shader::ShaderUint4 pathTracingControl;
    shader::ShaderUint4 pathTracingState;
    shader::ShaderFloat4 pathTracingScale;
    shader::ShaderUint4 pathTracingSky;
    shader::ShaderFloat4 pathTracingLens;
    shader::ShaderFloat4 pathTracingPetzval;
    shader::ShaderFloat4 pathTracingAdaptive;
};

// 구름 머티리얼의 CS 셋(PathTracing/PathTracingCloud.rsf)이 받는 상수다. 그 CS의 root 상수는
// MeshDraw라서 PathTracingConstants의 값을 이름이 같은 칸으로 다시 준다. pathTracingCloudMapping =
// (구름 맵의 칸마다 머티리얼을 재는 횟수, 다중 산란의 옥타브 수(첫 산란 포함), 0, 0)이다.
ROCKS_SHADER_PARAMETERS(Name = "PathTracingCloud")
struct alignas(16) PathTracingCloudConstants {
    shader::ShaderUint4 pathTracingCloudControl;
    shader::ShaderUint4 pathTracingCloudState;
    shader::ShaderFloat4 pathTracingCloudScale;
    shader::ShaderUint4 pathTracingCloudSky;
    shader::ShaderFloat4 pathTracingCloudAdaptive;
    shader::ShaderUint4 pathTracingCloudMapping;
};

// 쌓은 그림을 장면 색과 깊이에 합치는 PS의 자원이다(엔진 타입 PathTracingCompositePixel). 밝기는
// pathTracingRadiance(잡음을 없앤 그림이 없으면 pathTracingColor와 같다), 덮인 비율은
// pathTracingColor의 것이다.
ROCKS_SHADER_PARAMETERS(Name = "PathTracingComposite")
struct alignas(16) PathTracingCompositeParameters {
    GraphTextureParameter<shader::ShaderTexture2D<>> pathTracingColor;
    GraphTextureParameter<shader::ShaderTexture2D<>> pathTracingRadiance;
    GraphTextureParameter<shader::ShaderTexture2D<>> pathTracingBackground;
    GraphTextureParameter<shader::ShaderTexture3D<>> aerialPerspectiveVolume;
};

} // namespace rocks::render
