#pragma once

#include <Base/Types.h>
#include <RenderGraph/Parameters/GraphBufferSrvParameter.h>
#include <RenderGraph/Parameters/GraphBufferUavParameter.h>
#include <RenderGraph/Parameters/GraphTextureParameter.h>
#include <RenderGraph/Parameters/GraphTextureUavParameter.h>
#include <ShaderCore/ShaderParameterTypes.h>
#include <ShaderCore/ShaderResourceTypes.h>

// 광선 추적 장면을 만들고 읽는 pass의 상수와 자원이다(Docs/Design/RayScene 4장). 빌드가
// RaySceneShaderParameters.shaderparams.h(생성 표)와
// /Engine/Generated/RendererShaders/<구조체 이름>.rsh(생성 HLSL)를 만든다. 채우는 쪽은
// Renderer/RaySceneGpu, Renderer/RaySceneVisualizeGpu, Renderer/RayShadowGpu다.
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
// byte, 0, 0)이다.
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
    GraphTextureParameter<shader::ShaderTexture2D<>> gbufferD;
    GraphTextureParameter<shader::ShaderTexture2D<>> subsurfaceProfileAtlas;
    GraphTextureUavParameter<
        shader::ShaderRWTexture2DArray<shader::ShaderFloat2, shader::ShaderImageRg16f>>
        rayShadowMaskOutput;
};

// 그 dispatch별 상수다(48 byte — 광원마다 하나): rayShadowControl = (광원 번호, 픽셀마다의 광선 수,
// 마스크의 층, RayShadow* flag), rayShadowBias = (법선 치우침, 뒷면을 지나치는 거리, 거꾸로 쏘는
// 길이, sourceRadius의 배율), rayShadowFade = (투과로 바뀌는 구간의 처음, 끝, 0, 0)이다.
ROCKS_SHADER_PARAMETERS(Name = "RayShadowTraceRoot", RootConstants)
struct alignas(16) RayShadowTraceConstants {
    shader::ShaderUint4 rayShadowControl;
    shader::ShaderFloat4 rayShadowBias;
    shader::ShaderFloat4 rayShadowFade;
};

} // namespace rocks::render
