#pragma once

#include <Base/Types.h>
#include <RenderGraph/Parameters/GraphBufferSrvParameter.h>
#include <RenderGraph/Parameters/GraphBufferUavParameter.h>
#include <RenderGraph/Parameters/GraphTextureParameter.h>
#include <RenderGraph/Parameters/GraphTextureSrvParameter.h>
#include <RenderGraph/Parameters/GraphTextureUavParameter.h>
#include <ShaderCore/ShaderParameterTypes.h>
#include <ShaderCore/ShaderResourceTypes.h>

// 광선 추적 장면을 만들고 읽는 pass의 상수와 자원이다(Docs/Design/RayScene 4장). 빌드가
// RaySceneShaderParameters.shaderparams.h(생성 표)와
// /Engine/Generated/RendererShaders/<구조체 이름>.rsh(생성 HLSL)를 만든다. 채우는 쪽은
// Renderer/RaySceneGpu, Renderer/RaySceneVisualizeGpu, Renderer/RayHitGatherGpu,
// Renderer/RayShadowGpu다.
namespace rocks::render {

// 삼각형 테이블을 쓰는 CS의 자원이다(엔진 타입 RayTriangleBuildCompute). 셋 다 raw 버퍼다.
ROCKS_SHADER_PARAMETERS(Name = "RayTriangleBuild")
struct alignas(16) RayTriangleBuildParameters {
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> rayMeshVertices;
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> rayMeshIndices;
    GraphBufferUavParameter<shader::ShaderRWByteAddressBuffer> rayTrianglesOutput;
};

// 그 dispatch별 상수다(32 byte — 셰이더는 RayTriangleBuildRoot.<멤버>): triangleRange = (쓰는 첫
// 삼각형, 삼각형 수, 첫 index의 byte, index 하나의 byte), vertexRange = (첫 위치의 byte, 정점 사이
// byte, 앞면이 시계 방향이면 1, 0)이다.
ROCKS_SHADER_PARAMETERS(Name = "RayTriangleBuildRoot", RootConstants)
struct alignas(16) RayTriangleBuildConstants {
    shader::ShaderUint4 triangleRange;
    shader::ShaderUint4 vertexRange;
};

// RayInstance 배열을 채우는 CS의 자원이다(엔진 타입 RayInstanceFillCompute): CPU 서술자, GPU Scene
// 항목, 채울 raw 버퍼다.
ROCKS_SHADER_PARAMETERS(Name = "RayInstanceFill")
struct alignas(16) RayInstanceFillParameters {
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderUint4>> rayInstanceInputs;
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderFloat4>> gpuSceneInstances;
    GraphBufferUavParameter<shader::ShaderRWByteAddressBuffer> rayInstancesOutput;
};

// 그 dispatch별 상수다(48 byte): instanceControl = (인스턴스 수, 0, 0, 0), originHigh·originLow =
// 추적 공간의 원점(world — SplitDoubleFloat)이다.
ROCKS_SHADER_PARAMETERS(Name = "RayInstanceFillRoot", RootConstants)
struct alignas(16) RayInstanceFillConstants {
    shader::ShaderUint4 instanceControl;
    shader::ShaderFloat4 originHigh;
    shader::ShaderFloat4 originLow;
};

// 추적 대조 CS의 자원이다(엔진 타입 RaySceneTraceSampleCompute). 앞의 셋은
// RayTracing/RaySceneCommon.rsh가 읽는 이름이고, 뒤의 둘은 광선 입력(48 byte)과 결과(48 byte)인
// raw 버퍼다.
ROCKS_SHADER_PARAMETERS(Name = "RaySceneTraceSample")
struct alignas(16) RaySceneTraceSampleParameters {
    GraphBufferSrvParameter<shader::ShaderAccelerationStructure> rayScene;
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderUint4>> rayGeometries;
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> rayTriangles;
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> raySceneTraceInputs;
    GraphBufferUavParameter<shader::ShaderRWByteAddressBuffer> raySceneTraceResults;
};

// 그 dispatch별 상수다(16 byte): sampleControl = (광선 수, 0, 0, 0)이다.
ROCKS_SHADER_PARAMETERS(Name = "RaySceneTraceSampleRoot", RootConstants)
struct alignas(16) RaySceneTraceSampleConstants {
    shader::ShaderUint4 sampleControl;
};

// 시각화 CS의 자원이다(엔진 타입 RaySceneVisualizeCompute — View 공유 상수도 읽는다).
ROCKS_SHADER_PARAMETERS(Name = "RaySceneVisualize")
struct alignas(16) RaySceneVisualizeParameters {
    GraphBufferSrvParameter<shader::ShaderAccelerationStructure> rayScene;
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderUint4>> rayGeometries;
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> rayTriangles;
    GraphTextureUavParameter<
        shader::ShaderRWTexture2D<shader::ShaderFloat4, shader::ShaderImageRgba16f>>
        raySceneVisualizeOutput;
};

// 그 dispatch별 상수다(16 byte): visualizeControl = (그림의 폭, 높이, RaySceneVisualize*, 0)이다.
ROCKS_SHADER_PARAMETERS(Name = "RaySceneVisualizeRoot", RootConstants)
struct alignas(16) RaySceneVisualizeConstants {
    shader::ShaderUint4 visualizeControl;
};

// 히트의 표면을 그리는 CS 둘의 자원이다(엔진 타입 RayHitTraceViewCompute,
// RaySurfaceVisualizeCompute — 8.3.5절, View 공유 상수도 읽는다). 상수는
// RaySceneVisualizeConstants다. 앞의 CS는 장면 셋을 읽고 rayHitsOutput을 쓰고, 뒤의 CS는 rayHits와
// raySurfaces를 읽고 그림을 쓴다.
ROCKS_SHADER_PARAMETERS(Name = "RaySurfaceVisualize")
struct alignas(16) RaySurfaceVisualizeParameters {
    GraphBufferSrvParameter<shader::ShaderAccelerationStructure> rayScene;
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderUint4>> rayGeometries;
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> rayTriangles;
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> rayHits;
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> raySurfaces;
    GraphBufferUavParameter<shader::ShaderRWByteAddressBuffer> rayHitsOutput;
    GraphTextureUavParameter<
        shader::ShaderRWTexture2D<shader::ShaderFloat4, shader::ShaderImageRgba16f>>
        raySceneVisualizeOutput;
};

// 히트를 머티리얼 묶음마다 모으는 CS 셋의 자원이다(엔진 타입 RayHitCountCompute,
// RayHitPlaceCompute, RayHitListCompute — 8.3.2절). 셋이 저마다 쓰는 것만 읽는다. rayGeometries
// 말고는 raw 버퍼다.
ROCKS_SHADER_PARAMETERS(Name = "RayHitGather")
struct alignas(16) RayHitGatherParameters {
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderUint4>> rayGeometries;
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> rayHits;
    GraphBufferUavParameter<shader::ShaderRWByteAddressBuffer> rayHitListsOutput;
    GraphBufferUavParameter<shader::ShaderRWByteAddressBuffer> raySurfacesOutput;
    GraphBufferUavParameter<shader::ShaderRWByteAddressBuffer> rayHitArgumentsOutput;
};

// 그 dispatch별 상수다(32 byte): gatherControl = (광선 수, 묶음 수, 표면 버퍼에서 투과와 세부의 첫
// byte, 데칼 기록의 첫 byte), gatherChoice = (여러 겹 표면의 closure 하나를 고르는 씨, 0, 0,
// 0)이다. 첫 byte가 0이면 그것이 없고, 씨가 0이면 고르지 않는다.
ROCKS_SHADER_PARAMETERS(Name = "RayHitGatherRoot", RootConstants)
struct alignas(16) RayHitGatherConstants {
    shader::ShaderUint4 gatherControl;
    shader::ShaderUint4 gatherChoice;
};

// 광선이 맞은 자리에 데칼을 쌓을 준비를 하는 CS의 자원이다(엔진 타입 RayDecalPrepareCompute —
// 10.15.3절). rayDecalBoxes는 데칼마다 float4 RayDecalBoxFloat4Count개이고, 인자는 데칼마다
// RayHitArgumentBytes다.
ROCKS_SHADER_PARAMETERS(Name = "RayDecalPrepare")
struct alignas(16) RayDecalPrepareParameters {
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderUint4>> rayGeometries;
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> rayHits;
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> rayHitPlaces;
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> rayPaths;
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderFloat4>> rayDecalBoxes;
    GraphBufferUavParameter<shader::ShaderRWByteAddressBuffer> raySurfacesOutput;
    GraphBufferUavParameter<shader::ShaderRWByteAddressBuffer> rayDecalArgumentsOutput;
};

// 그 dispatch별 상수다(48 byte): decalControl = (광선 수, 데칼 수, 기록의 첫 byte, 0),
// decalGroups = (데칼 하나가 부르는 묶음 수 셋, 0), decalLimits = (데칼을 보는 경로의 거칠기 상한,
// 0, 0, 0)이다.
ROCKS_SHADER_PARAMETERS(Name = "RayDecalPrepareRoot", RootConstants)
struct alignas(16) RayDecalPrepareConstants {
    shader::ShaderUint4 decalControl;
    shader::ShaderUint4 decalGroups;
    shader::ShaderFloat4 decalLimits;
};

// 광선 추적 그림자 CS의 자원이다(엔진 타입 RayShadowTraceCompute — 7장, View 공유 상수도 읽는다).
// rayShadowLightData는 light grid의 광원 데이터이고 텍스처는 모두 Load로 읽는다.
ROCKS_SHADER_PARAMETERS(Name = "RayShadowTrace")
struct alignas(16) RayShadowTraceParameters {
    GraphBufferSrvParameter<shader::ShaderAccelerationStructure> rayScene;
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderUint4>> rayGeometries;
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> rayTriangles;
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderFloat4>> rayShadowLightData;
    GraphTextureParameter<shader::ShaderTexture2D<float>> sceneDepth;
    GraphTextureParameter<shader::ShaderTexture2D<>> gbufferA;
    GraphTextureParameter<shader::ShaderTexture2D<>> gbufferB;
    GraphTextureParameter<shader::ShaderTexture2DArray<>> gbufferD;
    GraphTextureParameter<shader::ShaderTexture2D<>> subsurfaceProfileAtlas;
    // RayShadowSurfaceErrorCompute의 결과다. 배율이 0이면 아무 텍스처이고 읽지 않는다.
    GraphTextureParameter<shader::ShaderTexture2D<float>> rayShadowSurfaceError;
    GraphTextureUavParameter<
        shader::ShaderRWTexture2DArray<shader::ShaderFloat2, shader::ShaderImageRg16f>>
        rayShadowMaskOutput;
    GraphTextureUavParameter<shader::ShaderRWTexture2DArray<float, shader::ShaderImageR16f>>
        rayShadowDistanceOutput;
};

// 그 dispatch별 상수다(48 byte — 광원마다 하나): rayShadowControl = (광원 번호, 픽셀마다의 광선 수,
// 마스크의 층, RayShadow* flag), rayShadowBias = (법선 치우침, 뒷면을 지나치는 거리, 거꾸로 쏘는
// 길이, sourceRadius의 배율), rayShadowFade = (투과로 바뀌는 구간의 처음, 끝, 표면의 어긋남에
// 곱하는 배율, 그렇게 늘린 거리의 상한)이다.
ROCKS_SHADER_PARAMETERS(Name = "RayShadowTraceRoot", RootConstants)
struct alignas(16) RayShadowTraceConstants {
    shader::ShaderUint4 rayShadowControl;
    shader::ShaderFloat4 rayShadowBias;
    shader::ShaderFloat4 rayShadowFade;
};

// Polyte로 그린 표면과 광선이 닿는 대체 메시가 어긋난 크기를 구하는 CS의 자원이다(엔진 타입
// RayShadowSurfaceErrorCompute — 7.3.1절, View 공유 상수도 읽는다). Polyte 자원의 이름은
// PolyteShaderParameters.h와 같다.
ROCKS_SHADER_PARAMETERS(Name = "RayShadowSurfaceError")
struct alignas(16) RayShadowSurfaceErrorParameters {
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderFloat4>> polyteScene;
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderFloat4>> polyteInstanceCustomData;
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> polytePages;
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderUint4>> polyteMeshes;
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> polyteVisibleRead;
    GraphTextureSrvParameter<shader::ShaderTexture2D<shader::ShaderUint2>> polyteVisibilityRead;
    GraphTextureParameter<shader::ShaderTexture2D<float>> sceneDepth;
    GraphTextureUavParameter<shader::ShaderRWTexture2D<float, shader::ShaderImageR16f>>
        rayShadowSurfaceErrorOutput;
};

// 그림자의 잡음을 없애는 CS들이다(7.5절). 표면 텍스처를 만드는 CS의 자원이다(엔진 타입
// RayShadowSurfaceCompute).
ROCKS_SHADER_PARAMETERS(Name = "RayShadowSurface")
struct alignas(16) RayShadowSurfaceParameters {
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderFloat4>> rayShadowLightData;
    GraphTextureParameter<shader::ShaderTexture2D<float>> sceneDepth;
    GraphTextureParameter<shader::ShaderTexture2D<>> gbufferA;
    GraphTextureParameter<shader::ShaderTexture2D<>> gbufferB;
    GraphTextureUavParameter<
        shader::ShaderRWTexture2D<shader::ShaderFloat2, shader::ShaderImageRg32f>>
        rayShadowSurfaceOutput;
};

// 마스크와 거리를 신호로 바꾸는 CS의 자원이다(엔진 타입 RayShadowPrepareCompute).
ROCKS_SHADER_PARAMETERS(Name = "RayShadowPrepare")
struct alignas(16) RayShadowPrepareParameters {
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderFloat4>> rayShadowLightData;
    GraphTextureParameter<shader::ShaderTexture2D<shader::ShaderFloat2>> rayShadowSurface;
    GraphTextureParameter<shader::ShaderTexture2DArray<shader::ShaderFloat2>> rayShadowMask;
    GraphTextureParameter<shader::ShaderTexture2DArray<float>> rayShadowDistance;
    GraphTextureUavParameter<
        shader::ShaderRWTexture2DArray<shader::ShaderFloat4, shader::ShaderImageRgba16f>>
        rayShadowSignalOutput;
};

// 신호를 이웃과 섞는 CS의 자원이다(엔진 타입 RayShadowFilterCompute).
ROCKS_SHADER_PARAMETERS(Name = "RayShadowFilter")
struct alignas(16) RayShadowFilterParameters {
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderFloat4>> rayShadowLightData;
    GraphTextureParameter<shader::ShaderTexture2D<shader::ShaderFloat2>> rayShadowSurface;
    GraphTextureParameter<shader::ShaderTexture2DArray<>> rayShadowSignal;
    GraphTextureUavParameter<
        shader::ShaderRWTexture2DArray<shader::ShaderFloat4, shader::ShaderImageRgba16f>>
        rayShadowSignalOutput;
};

// 신호를 지난 프레임과 섞는 CS의 자원이다(엔진 타입 RayShadowTemporalCompute). 이력이 없으면
// rayShadowPrevious*는 1 × 1 텍스처이고 읽지 않는다. velocity가 없으면 sceneVelocity는 아무
// 텍스처다.
ROCKS_SHADER_PARAMETERS(Name = "RayShadowTemporal")
struct alignas(16) RayShadowTemporalParameters {
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderFloat4>> rayShadowLightData;
    GraphTextureParameter<shader::ShaderTexture2D<>> sceneVelocity;
    GraphTextureParameter<shader::ShaderTexture2D<shader::ShaderFloat2>> rayShadowSurface;
    GraphTextureParameter<shader::ShaderTexture2DArray<>> rayShadowSignal;
    GraphTextureParameter<shader::ShaderTexture2D<shader::ShaderFloat2>> rayShadowPreviousSurface;
    GraphTextureParameter<shader::ShaderTexture2DArray<>> rayShadowPreviousSignal;
    GraphTextureUavParameter<
        shader::ShaderRWTexture2DArray<shader::ShaderFloat4, shader::ShaderImageRgba16f>>
        rayShadowSignalOutput;
};

// 조명이 읽는 마스크를 쓰는 CS의 자원이다(엔진 타입 RayShadowResolveCompute).
ROCKS_SHADER_PARAMETERS(Name = "RayShadowResolve")
struct alignas(16) RayShadowResolveParameters {
    GraphTextureParameter<shader::ShaderTexture2DArray<shader::ShaderFloat2>> rayShadowMask;
    GraphTextureParameter<shader::ShaderTexture2DArray<>> rayShadowSignal;
    GraphTextureUavParameter<
        shader::ShaderRWTexture2DArray<shader::ShaderFloat2, shader::ShaderImageRg16f>>
        rayShadowMaskOutput;
};

// 위의 네 CS(표면 제외)가 함께 쓰는 dispatch별 상수다(32 byte — 광원마다 하나):
// rayShadowDenoiseControl = (광원 번호, 읽는 층, 쓰는 층, 단계의 flag), rayShadowDenoiseKernel =
// (무늬의 간격(픽셀), 표본 수의 상한, sourceRadius의 배율, 0)이다. RayShadowPrepare의 읽는 층은
// 마스크의 층, RayShadowResolve의 쓰는 층은 마스크의 층이다.
ROCKS_SHADER_PARAMETERS(Name = "RayShadowDenoiseRoot", RootConstants)
struct alignas(16) RayShadowDenoiseConstants {
    shader::ShaderUint4 rayShadowDenoiseControl;
    shader::ShaderFloat4 rayShadowDenoiseKernel;
};

} // namespace rocks::render
