#pragma once

#include <Base/Types.h>
#include <RenderGraph/Parameters/GraphBufferSrvParameter.h>
#include <RenderGraph/Parameters/GraphBufferUavParameter.h>
#include <RenderGraph/Parameters/GraphTextureParameter.h>
#include <RenderGraph/Parameters/GraphTextureUavParameter.h>
#include <ShaderCore/ShaderParameterTypes.h>
#include <ShaderCore/ShaderResourceTypes.h>

// 지형을 전역 거리장에 합치는 CS들의 자원이다(Docs/Design/Renderer 37.5s절 3.2). 빌드가
// GlobalDistanceFieldTerrainShaderParameters.shaderparams.h(생성 표)와
// /Engine/Generated/RendererShaders/<구조체 이름>.rsh(생성 HLSL)를 만든다. dispatch별 상수는
// GlobalDistanceFieldUpdateConstants(RendererShaderParameters.h)를 함께 쓴다.
namespace rocks::render {

// 지형이 가까운 page를 표시하는 CS의 자원이다(엔진 타입 GlobalDistanceFieldTerrainPagesCompute):
// 지형 목록과 두 텍스처, 갱신하는 page 목록(raw), page 표의 자리마다 word 하나인 쓰기 view다. 구멍
// 텍스처의 짝 샘플러는 bilinear clamp고, 구멍이 없으면 heightmap을 묶는다.
ROCKS_SHADER_PARAMETERS(Name = "GlobalDistanceFieldTerrainPages")
struct alignas(16) GlobalDistanceFieldTerrainPagesParameters {
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderFloat4>> globalFieldTerrains;
    GraphTextureParameter<shader::ShaderTexture2D<shader::ShaderFloat4>>
        globalFieldTerrainHeightmap;
    GraphTextureParameter<shader::ShaderTexture2D<shader::ShaderFloat4>> globalFieldTerrainHoles;
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> globalFieldPages;
    GraphBufferUavParameter<shader::ShaderRWByteAddressBuffer> globalFieldTerrainPagesOutput;
};

// 지형까지의 거리를 page에 합치는 CS의 자원이다(엔진 타입
// GlobalDistanceFieldTerrainCompositeCompute): 지형 목록과 두 텍스처, 합칠 page 목록과 page
// 표(raw), 거리·coverage atlas(R8Unorm 3D) 쓰기 view다. 거리 atlas는 같은 셰이더가 읽기도 한다.
ROCKS_SHADER_PARAMETERS(Name = "GlobalDistanceFieldTerrainComposite")
struct alignas(16) GlobalDistanceFieldTerrainCompositeParameters {
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderFloat4>> globalFieldTerrains;
    GraphTextureParameter<shader::ShaderTexture2D<shader::ShaderFloat4>>
        globalFieldTerrainHeightmap;
    GraphTextureParameter<shader::ShaderTexture2D<shader::ShaderFloat4>> globalFieldTerrainHoles;
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> globalFieldComposite;
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> globalDistanceFieldPageTable;
    GraphTextureUavParameter<shader::ShaderRWTexture3D<float, shader::ShaderImageR8>>
        globalFieldPageAtlasOutput;
    GraphTextureUavParameter<shader::ShaderRWTexture3D<float, shader::ShaderImageR8>>
        globalFieldCoverageAtlasOutput;
};

// 객체 격자에 가까운 지형을 끼우는 CS의 자원이다(엔진 타입
// GlobalDistanceFieldTerrainObjectsCompute): 지형 목록과 두 텍스처, 합칠 page 목록과 page 표(raw),
// 객체 격자 쓰기 view(읽기도 한다)다.
ROCKS_SHADER_PARAMETERS(Name = "GlobalDistanceFieldTerrainObjects")
struct alignas(16) GlobalDistanceFieldTerrainObjectsParameters {
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderFloat4>> globalFieldTerrains;
    GraphTextureParameter<shader::ShaderTexture2D<shader::ShaderFloat4>>
        globalFieldTerrainHeightmap;
    GraphTextureParameter<shader::ShaderTexture2D<shader::ShaderFloat4>> globalFieldTerrainHoles;
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> globalFieldComposite;
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> globalDistanceFieldPageTable;
    GraphBufferUavParameter<shader::ShaderRWByteAddressBuffer> globalFieldPageObjectsOutput;
};

} // namespace rocks::render
