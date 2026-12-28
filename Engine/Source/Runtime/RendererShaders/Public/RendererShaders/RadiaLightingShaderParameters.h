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
// 왼쪽 위다. Move는 직접광과 간접광 atlas(짝 샘플러 bilinear clamp)를 임시 텍스처로 읽고, Place는
// 그것을 새 자리에 쓴다.
ROCKS_SHADER_PARAMETERS(Name = "RadiaLightingMove")
struct alignas(16) RadiaLightingMoveParameters {
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderUint4>> radiaMovePages;
    GraphBufferSrvParameter<shader::ShaderBuffer<uint32>> radiaMoveTiles;
    GraphBufferSrvParameter<shader::ShaderBuffer<uint32>> radiaPreviousPages;
    GraphTextureParameter<shader::ShaderTexture2D<shader::ShaderFloat4>> radiaDirectLighting;
    GraphTextureParameter<shader::ShaderTexture2D<shader::ShaderFloat4>> radiaIndirectLighting;
    GraphTextureUavParameter<
        shader::ShaderRWTexture2D<shader::ShaderFloat3, shader::ShaderImageR11g11b10f>>
        radiaMovedLighting;
    GraphTextureUavParameter<
        shader::ShaderRWTexture2D<shader::ShaderFloat3, shader::ShaderImageR11g11b10f>>
        radiaMovedIndirect;
};

ROCKS_SHADER_PARAMETERS(Name = "RadiaLightingPlace")
struct alignas(16) RadiaLightingPlaceParameters {
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderUint4>> radiaMovePages;
    GraphBufferSrvParameter<shader::ShaderBuffer<uint32>> radiaMoveTiles;
    GraphTextureSrvParameter<shader::ShaderTexture2D<shader::ShaderFloat4>> radiaMovedSource;
    GraphTextureSrvParameter<shader::ShaderTexture2D<shader::ShaderFloat4>>
        radiaMovedIndirectSource;
    GraphTextureSrvParameter<shader::ShaderTexture2D<shader::ShaderFloat4>> radiaSurfaceAlbedo;
    GraphTextureSrvParameter<shader::ShaderTexture2D<shader::ShaderFloat4>> radiaSurfaceEmissive;
    GraphTextureUavParameter<
        shader::ShaderRWTexture2D<shader::ShaderFloat3, shader::ShaderImageR11g11b10f>>
        radiaDirectTarget;
    GraphTextureUavParameter<
        shader::ShaderRWTexture2D<shader::ShaderFloat3, shader::ShaderImageR11g11b10f>>
        radiaIndirectTarget;
    GraphTextureUavParameter<
        shader::ShaderRWTexture2D<shader::ShaderFloat3, shader::ShaderImageR11g11b10f>>
        radiaFinalTarget;
    GraphBufferUavParameter<shader::ShaderRWByteAddressBuffer> radiaPageUpdates;
};

// 두 CS의 상수다(32 byte): moveControl = (타일 수, 0, 0, 0), moveAtlas = (1 ÷ atlas의 폭·높이, 1 ÷
// 확산색을 밝게 하는 값(BoostRadiaAlbedo), 0)이다.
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

// 그 상수다(48 byte): selectControl = (페이지 번호의 끝, 갱신하는 타일 수, 프레임(1 이상), view
// 수), selectOptions = (갱신 표에서 고르는 조명의 첫 칸, 시간 누적에 셀 수 있는 수(직접광은 0), 0,
// 0), selectSpeed = (1 ÷ 첫 clipmap의 반 크기(cm), 0, 0, 0)이다.
ROCKS_SHADER_PARAMETERS(Name = "RadiaLightingSelectRoot", RootConstants)
struct alignas(16) RadiaLightingSelectConstants {
    shader::ShaderUint4 selectControl;
    shader::ShaderUint4 selectOptions;
    shader::ShaderFloat4 selectSpeed;
};

// 상태의 개수로 간접 dispatch 인자를 쓰는 CS다(엔진 타입 RadiaLightingArgumentsCompute).
ROCKS_SHADER_PARAMETERS(Name = "RadiaLightingArguments")
struct alignas(16) RadiaLightingArgumentsParameters {
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> radiaLightingCounts;
    GraphBufferUavParameter<shader::ShaderRWByteAddressBuffer> radiaLightingArguments;
};

// 그 상수다(16 byte): argumentsControl = (상태의 첫 칸, 개수의 수, 개수의 상한(넘으면 0으로 본다),
// 개수에 곱하는 수(1 이상))이다.
ROCKS_SHADER_PARAMETERS(Name = "RadiaLightingArgumentsRoot", RootConstants)
struct alignas(16) RadiaLightingArgumentsConstants {
    shader::ShaderUint4 argumentsControl;
};

// 타일을 비추는 세 CS의 자원이다(엔진 타입 RadiaTileLightsCompute·RadiaLightShadowCompute·
// RadiaDirectLightingCompute — 4.4–4.6절). 셋이 저마다 일부만 읽는다. 광원 자원의 이름은 화면의
// 직접광과 같고(Lighting/DirectLighting.rsh), 전역 거리장 다섯은 추적하는 view의 것이다(짝 샘플러는
// bilinear clamp). 장면 거리장 넷과 그림자 격자의 목록 둘, radiaPages(지형의 카드 — 37.5s절 5)는
// RadiaLightShadowCompute의 메시 추적 퍼뮤테이션만 읽는다(37.5i절).
ROCKS_SHADER_PARAMETERS(Name = "RadiaLighting")
struct alignas(16) RadiaLightingParameters {
    ForwardLightResources forwardLight;
    CloudShadowMapResources cloudShadowMaps;
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderUint4>> radiaCards;
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderUint2>> radiaPages;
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
    // 하드웨어 광선 추적의 장면이다(RayTracing/RaySceneCommon.rsh). RadiaLightRayShadowCompute만
    // 읽는다.
    GraphBufferSrvParameter<shader::ShaderAccelerationStructure> rayScene;
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderUint4>> rayGeometries;
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> rayTriangles;
    GraphBufferUavParameter<shader::ShaderRWByteAddressBuffer> radiaLightingState;
    GraphBufferUavParameter<shader::ShaderRWByteAddressBuffer> radiaTileLights;
    GraphBufferUavParameter<shader::ShaderRWByteAddressBuffer> radiaLightTiles;
    GraphBufferUavParameter<shader::ShaderRWByteAddressBuffer> radiaLightVisibility;
    GraphTextureUavParameter<
        shader::ShaderRWTexture2D<shader::ShaderFloat3, shader::ShaderImageR11g11b10f>>
        radiaDirectTarget;
};

// 그 상수다(64 byte): lightingControl = (광원 수, view 수, 프레임, 추적하는 view), lightingLimits =
// (갱신하는 타일 수의 상한, 그림자 격자 수, view 표에서 격자 표의 시작, 지형 카드를 추적하는 걸음
// 수), lightingScale = (고정
// 노출 배율, 그림자 광선의 치우침(voxel 반 개 대비), directional 광선의 최대 거리(cm), atlas 한
// 변의 texel 수), lightingMesh = (메시 거리장 광선의 치우침(cm), 하드웨어 광선의
// 치우침(cm), 지역 광원에 닿기 전에 멈추는 거리(cm), 지형 카드 광선의 치우침(texel의 배수))이다.
ROCKS_SHADER_PARAMETERS(Name = "RadiaLightingRoot", RootConstants)
struct alignas(16) RadiaLightingConstants {
    shader::ShaderUint4 lightingControl;
    shader::ShaderUint4 lightingLimits;
    shader::ShaderFloat4 lightingScale;
    shader::ShaderFloat4 lightingMesh;
};

// directional 광원의 그림자 격자를 채우는 세 CS의 자원이다(엔진 타입 RadiaShadowObjectsCompute·
// RadiaShadowTilesCompute·RadiaShadowOffsetsCompute — 37.5i절). 셋이 저마다 일부만 쓴다. 배치는
// Shared/RadiaShadowLayout.h다. radiaLightingViews는 view 표와 그 뒤의 격자 표,
// radiaHeightfields는 카드를 둔 지형의 목록(Shared/RadiaSceneLayout.h)이다.
ROCKS_SHADER_PARAMETERS(Name = "RadiaShadowGrid")
struct alignas(16) RadiaShadowGridParameters {
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderFloat4>> radiaLightingViews;
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderFloat4>> distanceFieldObjects;
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderUint4>> radiaCards;
    GraphBufferSrvParameter<shader::ShaderBuffer<uint32>> radiaHeightfields;
    GraphBufferUavParameter<shader::ShaderRWByteAddressBuffer> radiaShadowState;
    GraphBufferUavParameter<shader::ShaderRWByteAddressBuffer> radiaShadowBlocks;
    GraphBufferUavParameter<shader::ShaderRWByteAddressBuffer> radiaShadowTiles;
    GraphBufferUavParameter<shader::ShaderRWByteAddressBuffer> radiaShadowObjects;
};

// 그 상수다(32 byte): shadowControl = (객체 수, 격자 수, view 표에서 격자 표의 시작, 묶음 목록의 칸
// 수), shadowLimits = (모든 격자의 타일 수, 객체 목록의 칸 수, 0이면 세고 1이면 쓴다, 지형 수)이다.
ROCKS_SHADER_PARAMETERS(Name = "RadiaShadowRoot", RootConstants)
struct alignas(16) RadiaShadowGridConstants {
    shader::ShaderUint4 shadowControl;
    shader::ShaderUint4 shadowLimits;
};

// 간접광 CS 다섯의 자원이다(엔진 타입 RadiaRadiosityTilesCompute·RadiaRadiosityTraceCompute·
// RadiaRadiosityFilterCompute·RadiaRadiosityProbesCompute·RadiaRadiosityIntegrateCompute
// — 37.5k절). 다섯이 저마다 일부만 쓴다. 전역 거리장과 객체 격자는 추적하는 view의 것이고(짝
// 샘플러는 bilinear clamp), radiaSurfaceValues는 최종 조명 atlas, 그것과 깊이의 짝 샘플러는 point
// clamp다. radiosityState와 radiosityCounts, radiosityViewTiles와 radiosityViewTileList는 같은
// 버퍼의 쓰기와 읽기다.
ROCKS_SHADER_PARAMETERS(Name = "RadiaRadiosity")
struct alignas(16) RadiaRadiosityParameters {
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderUint4>> radiaCards;
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderUint4>> radiaMeshCards;
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderUint2>> radiaPages;
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderUint4>> radiaCardPages;
    GraphBufferSrvParameter<shader::ShaderBuffer<uint32>> radiaInstances;
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderFloat4>> radiaLightingViews;
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> radiaTileList;
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> radiaPageUpdateList;
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> radiosityCounts;
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> radiosityViewTileList;
    GraphTextureParameter<shader::ShaderTexture2D<>> radiaSurfaceDepth;
    GraphTextureParameter<shader::ShaderTexture2D<>> radiaSurfaceValues;
    GraphTextureSrvParameter<shader::ShaderTexture2D<shader::ShaderFloat4>> radiaSurfaceNormal;
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderFloat4>> globalDistanceFieldClipmaps;
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> globalDistanceFieldPageTable;
    GraphTextureParameter<shader::ShaderTexture3D<float>> globalDistanceFieldPageAtlas;
    GraphTextureParameter<shader::ShaderTexture3D<float>> globalDistanceFieldCoverageAtlas;
    GraphTextureParameter<shader::ShaderTexture3D<float>> globalDistanceFieldMip;
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> globalDistanceFieldPageObjects;
    // 하드웨어 광선 추적의 장면이다(RayTracing/RaySceneCommon.rsh). RadiaRadiosityRayTraceCompute만
    // 읽는다.
    GraphBufferSrvParameter<shader::ShaderAccelerationStructure> rayScene;
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderUint4>> rayGeometries;
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> rayTriangles;
    GraphTextureParameter<shader::ShaderTextureCube<>> radiaSkyCube;
    GraphTextureSrvParameter<shader::ShaderTexture2D<shader::ShaderFloat4>> radiosityRays;
    GraphTextureSrvParameter<shader::ShaderTexture2D<shader::ShaderFloat4>> radiosityFiltered;
    GraphTextureSrvParameter<shader::ShaderTexture2D<shader::ShaderFloat4>> radiosityRed;
    GraphTextureSrvParameter<shader::ShaderTexture2D<shader::ShaderFloat4>> radiosityGreen;
    GraphTextureSrvParameter<shader::ShaderTexture2D<shader::ShaderFloat4>> radiosityBlue;
    GraphTextureSrvParameter<shader::ShaderTexture2D<shader::ShaderFloat4>> radiaIndirectLighting;
    GraphBufferUavParameter<shader::ShaderRWByteAddressBuffer> radiosityState;
    GraphBufferUavParameter<shader::ShaderRWByteAddressBuffer> radiosityViewTiles;
    GraphTextureUavParameter<
        shader::ShaderRWTexture2D<shader::ShaderFloat3, shader::ShaderImageR11g11b10f>>
        radiosityRaysTarget;
    GraphTextureUavParameter<
        shader::ShaderRWTexture2D<shader::ShaderFloat3, shader::ShaderImageR11g11b10f>>
        radiosityFilteredTarget;
    GraphTextureUavParameter<
        shader::ShaderRWTexture2D<shader::ShaderFloat4, shader::ShaderImageRgba16f>>
        radiosityRedTarget;
    GraphTextureUavParameter<
        shader::ShaderRWTexture2D<shader::ShaderFloat4, shader::ShaderImageRgba16f>>
        radiosityGreenTarget;
    GraphTextureUavParameter<
        shader::ShaderRWTexture2D<shader::ShaderFloat4, shader::ShaderImageRgba16f>>
        radiosityBlueTarget;
    GraphTextureUavParameter<
        shader::ShaderRWTexture2D<shader::ShaderFloat3, shader::ShaderImageR11g11b10f>>
        radiaIndirectUpdateTarget;
};

// 그 상수다(96 byte — 뜻은 Radia/RadiaRadiosityCommon.rsh).
ROCKS_SHADER_PARAMETERS(Name = "RadiaRadiosityRoot", RootConstants)
struct alignas(16) RadiaRadiosityConstants {
    shader::ShaderUint4 radiosityControl;
    shader::ShaderUint4 radiosityLayout;
    shader::ShaderUint4 radiosityOptions;
    shader::ShaderFloat4 radiosityTrace;
    shader::ShaderFloat4 radiosityScale;
    shader::ShaderUint4 radiosityHistory;
};

// 광선이 맞은 자리를 비추는 CS의 자원이다(엔진 타입 RadiaRayHitLightingCompute —
// Docs/Design/RayScene 8.4절). 광원 자원의 이름은 화면의 직접광과 같고 광원 데이터는 이 view의
// 카메라에 상대적이다. radiaSurfaceValues는 간접 조명 atlas이고, 그것과 깊이의 짝 샘플러는 point
// clamp다. 튕긴 광선을 쏘는 CS(RadiaRayBounceTraceCompute — 8.4.7절)도 이 구조체를 쓴다.
// rayPaths부터는 여러 번 튕기는 반사만 읽는다. radiaSurfaceFinal은 최종 조명 atlas이고 짝
// 샘플러도 같다.
ROCKS_SHADER_PARAMETERS(Name = "RadiaRayHitLighting")
struct alignas(16) RadiaRayHitLightingParameters {
    ForwardLightResources forwardLight;
    CloudShadowMapResources cloudShadowMaps;
    GraphBufferSrvParameter<shader::ShaderAccelerationStructure> rayScene;
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderUint4>> rayGeometries;
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> rayTriangles;
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> rayHits;
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> rayHitPlaces;
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> raySurfaces;
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderUint4>> radiaCards;
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderUint4>> radiaMeshCards;
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderUint2>> radiaPages;
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderUint4>> radiaCardPages;
    GraphBufferSrvParameter<shader::ShaderBuffer<uint32>> radiaInstances;
    GraphTextureParameter<shader::ShaderTexture2D<>> radiaSurfaceDepth;
    GraphTextureParameter<shader::ShaderTexture2D<>> radiaSurfaceValues;
    GraphBufferUavParameter<shader::ShaderRWByteAddressBuffer> rayHitLightsOutput;
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> rayPaths;
    GraphTextureParameter<shader::ShaderTexture2D<>> radiaSurfaceFinal;
    GraphTextureParameter<shader::ShaderTextureCube<>> radiaSkyCube;
    GraphBufferUavParameter<shader::ShaderRWByteAddressBuffer> rayPathsOutput;
    GraphBufferUavParameter<shader::ShaderRWByteAddressBuffer> rayHitsOutput;
    GraphBufferUavParameter<shader::ShaderRWByteAddressBuffer> rayHitPlacesOutput;
};

// 그 상수다(48 byte): hitLightingControl = (광원 수, 그림자 방식(RayHitShadows*), surface cache 한
// 변의 texel 수, RayPath*와 RayHitSkyLit), hitLightingScale = (1 ÷ 고정 노출
// 배율, 1 ÷ 확산색을 밝게 하는 값(BoostRadiaAlbedo), 광선의 길이(cm), 장면을 담은 구의 반지름(cm)),
// hitLightingBounce = (추적하는 거칠기의 상한, 1 ÷ 옅어지는 폭, 1 − GGX 꼬리를 자르는 비율,
// 화면에서 떠나는 광선이 맞기 시작하는 거리(cm))이다.
ROCKS_SHADER_PARAMETERS(Name = "RadiaRayHitLightingRoot", RootConstants)
struct alignas(16) RadiaRayHitLightingConstants {
    shader::ShaderUint4 hitLightingControl;
    shader::ShaderFloat4 hitLightingScale;
    shader::ShaderFloat4 hitLightingBounce;
};

// 최종 조명을 다시 합치는 CS의 자원이다(엔진 타입 RadiaLightingCombineCompute — 4.6절). 간접광은
// atlas에서 읽고, RADIA_STORE_INDIRECT 퍼뮤테이션은 radiaIndirectUpdate(갱신하는 타일만 담은
// 텍스처)에서 읽어 atlas에도 쓴다.
ROCKS_SHADER_PARAMETERS(Name = "RadiaLightingCombine")
struct alignas(16) RadiaLightingCombineParameters {
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderUint4>> radiaCardPages;
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> radiaTileList;
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> radiaLightingCounts;
    GraphTextureSrvParameter<shader::ShaderTexture2D<shader::ShaderFloat4>> radiaDirectLighting;
    GraphTextureSrvParameter<shader::ShaderTexture2D<shader::ShaderFloat4>> radiaIndirectLighting;
    GraphTextureSrvParameter<shader::ShaderTexture2D<shader::ShaderFloat4>> radiaIndirectUpdate;
    GraphTextureSrvParameter<shader::ShaderTexture2D<shader::ShaderFloat4>> radiaSurfaceAlbedo;
    GraphTextureSrvParameter<shader::ShaderTexture2D<shader::ShaderFloat4>> radiaSurfaceEmissive;
    GraphTextureUavParameter<
        shader::ShaderRWTexture2D<shader::ShaderFloat3, shader::ShaderImageR11g11b10f>>
        radiaFinalTarget;
    GraphTextureUavParameter<
        shader::ShaderRWTexture2D<shader::ShaderFloat3, shader::ShaderImageR11g11b10f>>
        radiaIndirectTarget;
};

// 그 상수다(16 byte): combineAtlas = (atlas 한 변의 texel 수, radiaIndirectUpdate 한 줄의 타일 수,
// 1 ÷ 확산색을 밝게 하는 값(BoostRadiaAlbedo), 0)이다.
ROCKS_SHADER_PARAMETERS(Name = "RadiaLightingCombineRoot", RootConstants)
struct alignas(16) RadiaLightingCombineConstants {
    shader::ShaderFloat4 combineAtlas;
};

} // namespace rocks::render
