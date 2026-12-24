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

// Radia surface cache 조명 pass의 상수와 자원이다(Docs/Design/Renderer 37.5h절). 빌드가
// RadiaLightingShaderParameters.shaderparams.h(생성 표)와
// /Engine/Generated/RendererShaders/<구조체 이름>.rsh(생성 HLSL)를 만든다. 버퍼의 배치는
// Shared/RadiaLightingLayout.h이고 채우는 쪽은 Renderer/RadiaLightingGpu다.
namespace rocks::render {

// 다시 찍은 페이지의 조명을 옮기는 두 CS의 자원이다(엔진 타입 RadiaLightingMoveCompute·
// RadiaLightingPlaceCompute — 4.1절). 앞의 셋은 페이지, 타일(페이지 << 8 | y << 4 | x), 옛 페이지의
// 왼쪽 위다. Move는 직접광 atlas(짝 샘플러 bilinear clamp)를 임시 텍스처로 읽고, Place는 그것을 새
// 자리에 쓴다.
ROCKS_SHADER_PARAMETERS(Name = "RadiaLightingMove")
struct alignas(16) RadiaLightingMoveParameters {
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderUint4>> radiaMovePages;
    GraphBufferSrvParameter<shader::ShaderBuffer<uint32>> radiaMoveTiles;
    GraphBufferSrvParameter<shader::ShaderBuffer<uint32>> radiaPreviousPages;
    GraphTextureParameter<shader::ShaderTexture2D<shader::ShaderFloat4>> radiaDirectLighting;
    GraphTextureUavParameter<
        shader::ShaderRWTexture2D<shader::ShaderFloat3, shader::ShaderImageR11g11b10f>>
        radiaMovedLighting;
};

ROCKS_SHADER_PARAMETERS(Name = "RadiaLightingPlace")
struct alignas(16) RadiaLightingPlaceParameters {
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderUint4>> radiaMovePages;
    GraphBufferSrvParameter<shader::ShaderBuffer<uint32>> radiaMoveTiles;
    GraphTextureSrvParameter<shader::ShaderTexture2D<shader::ShaderFloat4>> radiaMovedSource;
    GraphTextureSrvParameter<shader::ShaderTexture2D<shader::ShaderFloat4>> radiaSurfaceAlbedo;
    GraphTextureSrvParameter<shader::ShaderTexture2D<shader::ShaderFloat4>> radiaSurfaceEmissive;
    GraphTextureUavParameter<
        shader::ShaderRWTexture2D<shader::ShaderFloat3, shader::ShaderImageR11g11b10f>>
        radiaDirectTarget;
    GraphTextureUavParameter<
        shader::ShaderRWTexture2D<shader::ShaderFloat3, shader::ShaderImageR11g11b10f>>
        radiaFinalTarget;
    GraphBufferUavParameter<shader::ShaderRWByteAddressBuffer> radiaPageUpdates;
};

// 두 CS의 상수다(32 byte): moveControl = (타일 수, 0, 0, 0), moveAtlas = (1 ÷ atlas의 폭·높이, 0,
// 0)이다.
ROCKS_SHADER_PARAMETERS(Name = "RadiaLightingMoveRoot", RootConstants)
struct alignas(16) RadiaLightingMoveConstants {
    shader::ShaderUint4 moveControl;
    shader::ShaderFloat4 moveAtlas;
};

// 비출 타일을 고르는 세 CS의 자원이다(엔진 타입 RadiaLightingHistogramCompute·
// RadiaLightingBucketCompute·RadiaLightingTilesCompute — 4.2절). 가운데 것은 상태만 쓴다.
ROCKS_SHADER_PARAMETERS(Name = "RadiaLightingSelect")
struct alignas(16) RadiaLightingSelectParameters {
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderUint4>> radiaCards;
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderUint4>> radiaCardPages;
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderFloat4>> radiaLightingViews;
    GraphBufferUavParameter<shader::ShaderRWByteAddressBuffer> radiaLightingState;
    GraphBufferUavParameter<shader::ShaderRWByteAddressBuffer> radiaPageUpdates;
    GraphBufferUavParameter<shader::ShaderRWByteAddressBuffer> radiaLightingTiles;
};

// 그 상수다(32 byte): selectControl = (페이지 번호의 끝, 갱신하는 타일 수, 프레임(1 이상), view
// 수), selectSpeed = (1 ÷ 첫 clipmap의 반 크기(cm), 0, 0, 0)이다.
ROCKS_SHADER_PARAMETERS(Name = "RadiaLightingSelectRoot", RootConstants)
struct alignas(16) RadiaLightingSelectConstants {
    shader::ShaderUint4 selectControl;
    shader::ShaderFloat4 selectSpeed;
};

// 상태의 개수로 간접 dispatch 인자를 쓰는 CS다(엔진 타입 RadiaLightingArgumentsCompute).
ROCKS_SHADER_PARAMETERS(Name = "RadiaLightingArguments")
struct alignas(16) RadiaLightingArgumentsParameters {
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> radiaLightingCounts;
    GraphBufferUavParameter<shader::ShaderRWByteAddressBuffer> radiaLightingArguments;
};

// 그 상수다(16 byte): argumentsControl = (상태의 첫 칸, 개수의 수, 개수의 상한(넘으면
// 0으로 본다), 0)이다.
ROCKS_SHADER_PARAMETERS(Name = "RadiaLightingArgumentsRoot", RootConstants)
struct alignas(16) RadiaLightingArgumentsConstants {
    shader::ShaderUint4 argumentsControl;
};

// 타일을 비추는 세 CS의 자원이다(엔진 타입 RadiaTileLightsCompute·RadiaLightShadowCompute·
// RadiaDirectLightingCompute — 4.4–4.6절). 셋이 저마다 일부만 읽는다. 광원 자원의 이름은 화면의
// 직접광과 같고(Lighting/DirectLighting.rsh), 전역 거리장 다섯은 추적하는 view의 것이다(짝 샘플러는
// bilinear clamp). 장면 거리장 넷과 그림자 격자의 목록 둘은 RadiaLightShadowCompute의 메시 추적
// 퍼뮤테이션만 읽는다(37.5i절).
ROCKS_SHADER_PARAMETERS(Name = "RadiaLighting")
struct alignas(16) RadiaLightingParameters {
    ForwardLightResources forwardLight;
    CloudShadowMapResources cloudShadowMaps;
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderUint4>> radiaCards;
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderUint4>> radiaCardPages;
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderFloat4>> radiaLightingViews;
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> radiaTileList;
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> radiaPageUpdateList;
    GraphTextureSrvParameter<shader::ShaderTexture2D<shader::ShaderFloat4>> radiaSurfaceDepth;
    GraphTextureSrvParameter<shader::ShaderTexture2D<shader::ShaderFloat4>> radiaSurfaceNormal;
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderFloat4>> globalDistanceFieldClipmaps;
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> globalDistanceFieldPageTable;
    GraphTextureParameter<shader::ShaderTexture3D<float>> globalDistanceFieldPageAtlas;
    GraphTextureParameter<shader::ShaderTexture3D<float>> globalDistanceFieldCoverageAtlas;
    GraphTextureParameter<shader::ShaderTexture3D<float>> globalDistanceFieldMip;
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderFloat4>> distanceFieldObjects;
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderFloat4>> distanceFieldAssets;
    GraphBufferSrvParameter<shader::ShaderBuffer<uint32>> distanceFieldIndirection;
    GraphTextureParameter<shader::ShaderTexture3D<float>> distanceFieldAtlas;
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> radiaShadowTileList;
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> radiaShadowObjectList;
    GraphBufferUavParameter<shader::ShaderRWByteAddressBuffer> radiaLightingState;
    GraphBufferUavParameter<shader::ShaderRWByteAddressBuffer> radiaTileLights;
    GraphBufferUavParameter<shader::ShaderRWByteAddressBuffer> radiaLightTiles;
    GraphBufferUavParameter<shader::ShaderRWByteAddressBuffer> radiaLightVisibility;
    GraphTextureUavParameter<
        shader::ShaderRWTexture2D<shader::ShaderFloat3, shader::ShaderImageR11g11b10f>>
        radiaDirectTarget;
};

// 그 상수다(64 byte): lightingControl = (광원 수, view 수, 프레임, 추적하는 view), lightingLimits =
// (갱신하는 타일 수의 상한, 그림자 격자 수, view 표에서 격자 표의 시작, 0), lightingScale = (고정
// 노출 배율, 그림자 광선의 치우침(voxel 반 개 대비), directional 광선의 최대 거리(cm), atlas 한
// 변의 texel 수), lightingMesh = (메시 거리장 광선의 치우침(cm), 0, 0, 0)이다.
ROCKS_SHADER_PARAMETERS(Name = "RadiaLightingRoot", RootConstants)
struct alignas(16) RadiaLightingConstants {
    shader::ShaderUint4 lightingControl;
    shader::ShaderUint4 lightingLimits;
    shader::ShaderFloat4 lightingScale;
    shader::ShaderFloat4 lightingMesh;
};

// directional 광원의 그림자 격자를 채우는 세 CS의 자원이다(엔진 타입 RadiaShadowObjectsCompute·
// RadiaShadowTilesCompute·RadiaShadowOffsetsCompute — 37.5i절). 셋이 저마다 일부만 쓴다. 배치는
// Shared/RadiaShadowLayout.h다. radiaLightingViews는 view 표와 그 뒤의 격자 표다.
ROCKS_SHADER_PARAMETERS(Name = "RadiaShadowGrid")
struct alignas(16) RadiaShadowGridParameters {
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderFloat4>> radiaLightingViews;
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderFloat4>> distanceFieldObjects;
    GraphBufferUavParameter<shader::ShaderRWByteAddressBuffer> radiaShadowState;
    GraphBufferUavParameter<shader::ShaderRWByteAddressBuffer> radiaShadowBlocks;
    GraphBufferUavParameter<shader::ShaderRWByteAddressBuffer> radiaShadowTiles;
    GraphBufferUavParameter<shader::ShaderRWByteAddressBuffer> radiaShadowObjects;
};

// 그 상수다(32 byte): shadowControl = (객체 수, 격자 수, view 표에서 격자 표의 시작, 묶음 목록의 칸
// 수), shadowLimits = (모든 격자의 타일 수, 객체 목록의 칸 수, 0이면 세고 1이면 쓴다, 0)이다.
ROCKS_SHADER_PARAMETERS(Name = "RadiaShadowRoot", RootConstants)
struct alignas(16) RadiaShadowGridConstants {
    shader::ShaderUint4 shadowControl;
    shader::ShaderUint4 shadowLimits;
};

// 최종 조명을 다시 합치는 CS의 자원이다(엔진 타입 RadiaLightingCombineCompute — 4.6절).
ROCKS_SHADER_PARAMETERS(Name = "RadiaLightingCombine")
struct alignas(16) RadiaLightingCombineParameters {
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderUint4>> radiaCardPages;
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> radiaTileList;
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> radiaLightingCounts;
    GraphTextureSrvParameter<shader::ShaderTexture2D<shader::ShaderFloat4>> radiaDirectLighting;
    GraphTextureSrvParameter<shader::ShaderTexture2D<shader::ShaderFloat4>> radiaSurfaceAlbedo;
    GraphTextureSrvParameter<shader::ShaderTexture2D<shader::ShaderFloat4>> radiaSurfaceEmissive;
    GraphTextureUavParameter<
        shader::ShaderRWTexture2D<shader::ShaderFloat3, shader::ShaderImageR11g11b10f>>
        radiaFinalTarget;
};

// 그 상수다(16 byte): combineAtlas = (atlas 한 변의 texel 수, 0, 0, 0)이다.
ROCKS_SHADER_PARAMETERS(Name = "RadiaLightingCombineRoot", RootConstants)
struct alignas(16) RadiaLightingCombineConstants {
    shader::ShaderFloat4 combineAtlas;
};

} // namespace rocks::render
