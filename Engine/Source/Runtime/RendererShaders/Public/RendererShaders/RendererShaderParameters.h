#pragma once

#include <Base/Types.h>
#include <RenderGraph/Parameters/GraphBufferSrvParameter.h>
#include <RenderGraph/Parameters/GraphBufferUavParameter.h>
#include <RenderGraph/Parameters/GraphTextureParameter.h>
#include <RenderGraph/Parameters/GraphTextureSrvParameter.h>
#include <RenderGraph/Parameters/GraphTextureUavParameter.h>
#include <ShaderCore/ShaderParameterTypes.h>
#include <ShaderCore/ShaderResourceTypes.h>

// 렌더러 공유 상수 slot과 공유 자원 구조체의 RS0 멤버다(Docs/Design/Renderer 15.2절·21.8절,
// RenderBase 9.5·9.6절). 빌드가 RendererShaderParameters.shaderparams.h(생성 테이블)와
// /Engine/Generated/ RendererShaders/<이름>.rsh(생성 HLSL)를 만든다. 셰이더는 `View`·`Scene` 멤버를
// 전역 이름으로(생성 cbuffer는 멤버를 펼친다), 루트 상수는 MeshDraw.<멤버>, 포함 자원은
// sceneResources_<멤버>로 읽는다(포함 멤버 이름 sceneResources — RenderBase 9.6절 표준 이름).
//
// 행렬은 행 벡터 p·M(행 우선)이다(셰이더 시스템 7.2절 6항). 위치는 카메라 상대 world(translated
// world, cm)이고, 큰 월드는 double-float 상위·하위로 둔다(21.7절 — UE GPU Scene과 같다).
//
// 사용 예(렌더러가 view마다 채운다):
//   render::ViewConstants view;
//   view.translatedWorldToClip = ToShader(jitteredViewProjection);
//   view.cameraPositionHigh = {high.x, high.y, high.z};
namespace rocks::render {

// view 상수 slot `View`다(RenderBase 9.5절 테이블, 수명 PerFrame, view마다). 값은 UE View 균일
// 버퍼와 같은 뜻이다(Renderer 21.6.1·21.8절, UE SceneView.cpp:2740–2830). 단계마다 달라질
// 값(노출·temporal· resolution fraction 등)도 칸으로 두어 렌더러 단계가 바뀌어도 머티리얼 셰이더가
// 다시 컴파일되지 않게 한다(21.6.1절 원칙).
ROCKS_SHADER_PARAMETERS(Name = "View")
struct alignas(16) ViewConstants {
    // 카메라 상대 world(translated world) → clip(jitter 포함·없음)과 그 역이다.
    shader::ShaderFloat4x4 translatedWorldToClip;
    shader::ShaderFloat4x4 translatedWorldToClipNoJitter;
    shader::ShaderFloat4x4 clipToTranslatedWorld;
    // view 공간 변환이다(UE overridden view — 그림자 pass가 바꾼다). 일반 view는 카메라 view와
    // 같다.
    shader::ShaderFloat4x4 translatedWorldToView;
    shader::ShaderFloat4x4 viewToTranslatedWorld;
    // 카메라 view 공간 변환이다(UE TranslatedWorldToCameraView·CameraViewToTranslatedWorld).
    shader::ShaderFloat4x4 translatedWorldToCameraView;
    shader::ShaderFloat4x4 cameraViewToTranslatedWorld;
    // 투영과 그 역이다. 직교 여부는 viewToClip._44 ≥ 1이다(UE IsOrthoProjection).
    shader::ShaderFloat4x4 viewToClip;
    shader::ShaderFloat4x4 clipToView;
    // 이전 프레임의 같은 행렬이다(velocity·이전 변환 공급 함수).
    shader::ShaderFloat4x4 prevTranslatedWorldToClip;
    shader::ShaderFloat4x4 prevTranslatedWorldToClipNoJitter;
    shader::ShaderFloat4x4 prevClipToTranslatedWorld;
    shader::ShaderFloat4x4 prevTranslatedWorldToView;
    shader::ShaderFloat4x4 prevViewToTranslatedWorld;
    shader::ShaderFloat4x4 prevTranslatedWorldToCameraView;
    shader::ShaderFloat4x4 prevCameraViewToTranslatedWorld;
    shader::ShaderFloat4x4 prevViewToClip;
    shader::ShaderFloat4x4 prevClipToView;
    // 화각 반의 tan(x, y)과 그 역수(z, w)다(UE TanAndInvTanHalfFOV — 직교면 1). 이전 프레임 값이다.
    shader::ShaderFloat4 tanAndInvTanHalfFov;
    shader::ShaderFloat4 prevTanAndInvTanHalfFov;
    // 1인칭 화각의 같은 값이다. 1인칭 설정이 없으면 장면 값과 같다(UE
    // GetFirstPersonTanAndInvTanHalfFOV).
    shader::ShaderFloat4 firstPersonTanAndInvTanHalfFov;
    shader::ShaderFloat4 prevFirstPersonTanAndInvTanHalfFov;
    // temporal AA 표본 번호·개수·offset(x, y)이다(UE TemporalAAParams — TAA가 없으면 (0, 1, 0, 0)).
    shader::ShaderFloat4 temporalAaParams = {0.0f, 1.0f, 0.0f, 0.0f};
    // device Z → view 깊이 변환이다(UE InvDeviceZToWorldZTransform — 깊이 = z·x + y + 1 / (z·z' −
    // w), 원근 (0, 0, 1/M32, M22/M32 − 1e-13), 직교 (1/M22, −M32/M22 + 1, 0, 1)).
    shader::ShaderFloat4 invDeviceZToWorldZTransform;
    // 카메라 world 위치의 double-float 상위·하위(cm)다. translated world = world − 카메라.
    shader::ShaderFloat3 cameraPositionHigh;
    shader::ShaderFloat3 cameraPositionLow;
    shader::ShaderFloat3 prevCameraPositionHigh;
    shader::ShaderFloat3 prevCameraPositionLow;
    // render 크기(픽셀)와 역수, view 사각형 왼쪽 위(픽셀), render target 버퍼 크기의 역수다.
    shader::ShaderFloat2 renderSize;
    shader::ShaderFloat2 invRenderSize;
    shader::ShaderFloat2 viewRectMin;
    shader::ShaderFloat2 invBufferSize;
    // 화각 전체 각(라디안, x·y — UE FieldOfViewWideAngles)과 1인칭 화각이다. 이전 프레임 값이다.
    shader::ShaderFloat2 fieldOfView;
    shader::ShaderFloat2 prevFieldOfView;
    shader::ShaderFloat2 firstPersonFieldOfView;
    shader::ShaderFloat2 prevFirstPersonFieldOfView;
    // 해상도 비율과 그 역수다(UE ResolutionFractionAndInv — 동적 해상도가 없으면 (1, 1)).
    shader::ShaderFloat2 resolutionFraction = {1.0f, 1.0f};
    // 게임 시간(초, 일시 정지에 멈춘다 — UE GameTime)·실시간(초)과 이전 프레임 값, 프레임
    // 간격(초)이다.
    float time = 0.0f;
    float prevTime = 0.0f;
    float realTime = 0.0f;
    float prevRealTime = 0.0f;
    float deltaTime = 0.0f;
    // 가까운 평면(cm — UE NearPlane)이다.
    float nearPlane = 0.0f;
    // 머티리얼 노드 DepthOfFieldFunction의 초점 거리(cm)다(Renderer 51.5.9절 PP2d — UE
    // DepthOfFieldFocalDistance). 나머지 여섯 값은
    // depthOfFieldFocalRegionBits·depthOfFieldNearTransitionBits와 간접광 배율
    // 셋·lightGridZParams의 w다. GLES compute uniform 상한 때문에 View를 늘리지 않고 빈 칸을 쓴다.
    float depthOfFieldFocalDistance = 0.0f;
    // 노출 전 배율과 그 역수다(RS6 노출 전에는 1).
    float preExposure = 1.0f;
    float oneOverPreExposure = 1.0f;
    // 1인칭 scale(1인칭 설정이 없으면 1 — UE GetFirstPersonScale)과 이전 프레임 값이다.
    float firstPersonScale = 1.0f;
    float prevFirstPersonScale = 1.0f;
    // 머티리얼 텍스처 mip bias와 미분 배율이다(UE MaterialTextureMipBias 0·DerivativeMultiply 1).
    float materialTextureMipBias = 0.0f;
    float materialTextureDerivativeMultiply = 1.0f;
    // Subsurface 모델의 subsurface 색을 투과율로 보는 거리(m — Renderer 32.3절 RS9a1, UE
    // SubSurfaceColorAsTransmittanceAtDistanceInMeters, CVar
    // render.subsurface.transmittance_distance)다.
    float subsurfaceTransmittanceDistance = 0.15f;
    // 프레임 번호(UE StateFrameIndex)와 mod 8, 후처리 볼륨 사용자 플래그 비트(UE
    // PostVolumeUserFlags)다.
    uint32 stateFrameIndex = 0;
    uint32 frameIndexMod8 = 0;
    uint32 postVolumeUserFlags = 0;
    // 이 View로 그리는 mesh pass 대상의 표본 수다(UE NumSceneColorMSAASamples — Renderer 31.10절
    // RS8c1, masked coverage). 대상 attachment 표본 수와 같아야 한다(14장 계약 — 다른 표본 수의
    // 대상에 그리는 pass는 1로 채운 View를 쓴다).
    uint32 msaaSampleCount = 1;
    // view 마커 bit word다(46.5절 HO2가 subsurface 마커 word를 넓혔다). bit 1·2는
    // Shared/SubsurfaceProfileLayout.h SubsurfaceView*(Renderer 32.6.13절 RS9b2a — Deferred view는
    // SubsurfaceViewDualSpecular, profile 이중 반사 lobe — UE FORWARD_SHADING 0)이고, bit 4는
    // ViewFlagPrimitiveAlphaHoldout(primitive alpha holdout — 46.5절 HO2)이다. bit 8·16·32·64는
    // ViewFlagPropagateAlpha와 환경 holdout ViewFlag*Holdout이다(46.6절 HO3). bit 128·256은
    // ViewFlagDeferred·ViewFlagMirrored다(51.5.9절 PP2d). bit 512는 ViewFlagRadiaGather다.
    uint32 viewFlags = 0;
    // 초점 구간(cm — 초점 뒤로 선명한 길이, UE DepthOfFieldFocalRegion)의 float bit다(상수 칸
    // 하나에 형을 섞지 못한다 — 셰이더는 asfloat).
    uint32 depthOfFieldFocalRegionBits = 0;
    // 편집 보기 모드(RenderViewMode 값 — Renderer 42.5a절 RN6a)다. 스칼라 묶음 끝의 빈 칸이라 벡터
    // 수가 늘지 않는다(GLES uniform 상한).
    uint32 viewMode = 0;
    // 초점 앞쪽 전이 거리(cm, 0.01 이상 — UE DepthOfFieldNearTransitionRegion)의
    // float bit다(기본값은 0.01).
    uint32 depthOfFieldNearTransitionBits = 0x3c23d70au;
    // 간접광 배율(선형 RGB — Renderer 35.2절 RS11a, UE IndirectLightingColorScale·
    // PrecomputedIndirectLightingColorScale·PrecomputedIndirectSpecularColorScale)이다: 후처리
    // 간접광 색 × 세기, 정적 간접 diffuse 몫(Radia GI면 0), 반사 capture 몫(Radia 반사면 0). w는
    // DepthOfFieldFunction 값이다: 초점 뒤쪽 전이 거리(cm, 0.01 이상), 무한 배경의 흐림 반경, 1 ÷
    // 거리 흐림 절반 거리(cm).
    shader::ShaderFloat4 indirectLightingColorScale = {1.0f, 1.0f, 1.0f, 0.01f};
    shader::ShaderFloat4 precomputedIndirectLightingColorScale = {1.0f, 1.0f, 1.0f, 0.0f};
    shader::ShaderFloat4 precomputedIndirectSpecularColorScale = {1.0f, 1.0f, 1.0f, 0.0f};
    // Forward+ 광원(Renderer 24.5절 RS1d): directional 수, local 수(0이면 grid를 읽지 않는다),
    // light grid pixel size, 반투명 그림자 표의 그림자 수(Renderer 52.12절 TLV6c3 — 0이면 없음)다
    // (UE ForwardLightStruct NumDirectionalLights·NumLocalLights·LightGridPixelSizeShift — 셀
    // 좌표는 나눗셈).
    shader::ShaderUint4 forwardLightCounts;
    // light grid 셀 수 x·y·z와 반투명 그림자 표의 광원 데이터 안 첫 float4 위치(52.12절 TLV6c3)다
    // (UE CulledGridSize).
    shader::ShaderUint4 lightGridSize;
    // light grid Z 분포 b·o·s(UE LightGridZParams)와 DepthOfFieldFunction의 거리 흐림 반경이다.
    shader::ShaderFloat4 lightGridZParams;
    // 반사 capture(Renderer 30.3절 RS7b): x = 이 view가 capture face view인가(1이면 표면
    // fully-rough· 하늘 원반 끔 — UE RenderingReflectionCaptureMask), y = 셰이딩 capture 수, z =
    // capture 데이터의 광원 데이터 버퍼 float4 시작, w = capture cube 최대 mip(log₂N — UE
    // ReflectionCubemapMaxMip)이다.
    shader::ShaderUint4 reflectionCaptureParameters;
};

// 장면 상수 slot `Scene`이다(RenderBase 9.5절 테이블, 수명 PerFrame, ViewSet마다).
ROCKS_SHADER_PARAMETERS(Name = "Scene")
struct alignas(16) SceneConstants {
    // GPU Scene 인스턴스 수다(21.7절 항목 수).
    uint32 instanceCount = 0;
    // 볼륨 라이트맵 행의 번호 + 1이다(30.6.10절 RS7e4 — 0이면 켜진 볼륨이 없다).
    uint32 volumeLightmapRow = 0;
    // 보기 모드 Lightmap Density의 기준 둘(한 변 밀도 texel ÷ cm의 제곱)의 float
    // bit다(Ignis 14.19.3절 — 상수 칸 하나에 형을 섞지 못한다, 셰이더는 asfloat).
    uint32 lightmapDensityIdealSquaredBits = 0;
    uint32 lightmapDensityMaxSquaredBits = 0;
    // 대기 광원 0·1이다(53.6절 — 머티리얼의 대기 광원 노드, UE View.AtmosphereLight*). 방향은 광원
    // 쪽 단위 벡터(없으면 (0, 0, 1), 0번은 대표 directional), 지면 조도는 색 × 지면 투과율(대기가
    // 없으면 색), 우주 조도는 색이다. w는 0이다.
    shader::ShaderFloat4 sceneAtmosphereLight0Direction = {0.0f, 0.0f, 1.0f, 0.0f};
    shader::ShaderFloat4 sceneAtmosphereLight0Ground;
    shader::ShaderFloat4 sceneAtmosphereLight0OuterSpace;
    shader::ShaderFloat4 sceneAtmosphereLight1Direction = {0.0f, 0.0f, 1.0f, 0.0f};
    shader::ShaderFloat4 sceneAtmosphereLight1Ground;
    shader::ShaderFloat4 sceneAtmosphereLight1OuterSpace;
    // 대표 directional의 조명 색과 광원 쪽 단위 벡터다(UE MainDirectionalLight 노드). 없으면 0과
    // (0, 0, 1)이다.
    shader::ShaderFloat4 sceneMainLightIlluminance;
    shader::ShaderFloat4 sceneMainLightDirection = {0.0f, 0.0f, 1.0f, 0.0f};
};

// 장면 공유 자원 구조체다(RenderBase 9.6절 SharedResourceStruct — 상수 없음). pass 파라미터
// 구조체가 멤버 이름 sceneResources로 포함하면 HLSL 이름은 sceneResources_instanceData·
// sceneResources_instanceIndices다.
ROCKS_SHADER_PARAMETERS()
struct alignas(16) SceneResources {
    // GPU Scene 인스턴스 항목(인스턴스마다 float4 11개, 21.7절)이다.
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderFloat4>> instanceData;
    // 그리기 항목마다의 인스턴스 번호 목록이다(RenderBase 10.5절).
    GraphBufferSrvParameter<shader::ShaderBuffer<uint32>> instanceIndices;
    // skinned 인스턴스 skin 레코드(헤더 + 현재·이전 본 — Renderer 38.5a절 RS12a, RenderBase 결정
    // R18)다. skinned 그리기가 없으면 1원소 0이다. SkinnedMesh 정점 입력만 읽는다.
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderFloat4>> skinData;
    // morph 변화량 합(R32Uint — 정점마다 위치 xyz·0·법선 xyz·0의 float 비트, Renderer 38.5c절
    // RS12c)이다. morph 그리기가 없으면 1원소 0이다. SkinnedMeshMorph 정점 입력만 읽는다.
    GraphBufferSrvParameter<shader::ShaderBuffer<uint32>> morphDeltas;
    // 천 결과(R32Uint — 천 섹션 정점마다 현재 (P′.xyz, w_t)·(X_c.xyz, 0)·(Z_c.xyz, 0), 이전 구간은
    // 정점마다 (P′_prev.xyz, w_t_prev)의 float 비트, Renderer 38.5e절 RS12e)다. 천 그리기가 없으면
    // 1원소 0이다. SkinnedMeshCloth 정점 입력만 읽는다.
    GraphBufferSrvParameter<shader::ShaderBuffer<uint32>> clothVertices;
    // 인스턴스 묶음마다의 값(묶음마다 float4 InstanceGroupFloat4Count개 — Renderer 55.4절)과
    // 인스턴스마다의 custom data다. 묶음이 없으면 1원소 0이다. 정적 메시와 Polyte 정점 입력만
    // 읽는다.
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderFloat4>> instanceGroups;
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderFloat4>> instanceCustomData;
    // 지형 자료(Renderer 45.2.9절 TNR1b3 — Renderer::Terrain())다: [LOD 영역 — view 블록을 view
    // 순서로 잇고 float 넷을 원소 하나에 담는다, 빈 칸 −1] + [레코드 — component마다 float4
    // TerrainRecordFloat4Count개, 정수값은 정수값 float, GPU Scene 행 칸은 bit]. Terrain 정점
    // 입력만 읽는다: 레코드는 MeshDrawConstants::vertexInputRecord, LOD 블록 시작(float 번호)은
    // MeshDrawConstants::instanceListOffset이다.
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderFloat4>> terrainData;
    // 입자 자료(RGBA32Uint — Renderer 53.13절 FU13a·53.13b절, Renderer::Particles())다: 묶음
    // 레코드(ParticleSpriteRecordLayout.h·ParticleRibbonRecordLayout.h)와 그 레코드가 가리키는
    // float·half 값, cutout 정점, ribbon 표다. 입자 그리기가 없으면 1원소 0이다. 입자 정점 입력만
    // 읽는다: 레코드는 MeshDrawConstants::vertexInputRecord다.
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderUint4>> particleData;
};

// Forward+ 광원 공유 자원 구조체다(Renderer 24.5절 RS1d — 상수 없음). 메시 pass 파라미터가 멤버
// 이름 forwardLight로 포함하면 HLSL 이름은 forwardLight_lightData·forwardLight_lightGrid다. base
// pass만 읽는다(view마다 다르다).
ROCKS_SHADER_PARAMETERS()
struct alignas(16) ForwardLightResources {
    // GPU 광원 데이터(directional 다음 local, 광원당 float4 6개 — 24.4절 테이블)다.
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderFloat4>> lightData;
    // light grid(셀 헤더 2·셀 수 + local index 목록 — 24.4절)다.
    GraphBufferSrvParameter<shader::ShaderBuffer<uint32>> lightGrid;
    // 장면 그림자 atlas(보통 Z 선형 깊이 — Gather로 읽는다, 26.7절)다. 그림자가 없으면 1×1 clear-1
    // atlas다. 그림자 view 데이터는 lightData 뒤에 붙는다(광원 그림자 칸이 그 위치를 가리킨다).
    GraphTextureParameter<shader::ShaderTexture2D<float>> shadowAtlas;
    // sky light convolved cube(trilinear clamp)와 SH(8×1 RGBA32Float — Load)다(30.2절 RS7a2). sky
    // light가 없으면 검은 cube·0 텍스처다.
    GraphTextureParameter<shader::ShaderTextureCube<>> skyLightCube;
    GraphTextureParameter<shader::ShaderTexture2D<>> skyIrradiance;
    // PreintegratedGF(128×32 RG16Unorm — Deferred만 Load bilinear로 읽는다)다.
    GraphTextureParameter<shader::ShaderTexture2D<>> preintegratedGf;
    // 반사 capture cube array(trilinear clamp — 30.3절 RS7b3, 층 = slot × 6 + face)다. capture가
    // 없는 장면·capture face view는 1층 검은 배열이다.
    GraphTextureParameter<shader::ShaderTextureCubeArray<>> reflectionCubeArray;
    // Forward+ 화면 AO(R — UE OpaqueBasePass.IndirectOcclusionTexture, 30.4절 RS7c2)다.
    // 불투명·마스크 base pass만 읽는다(정수 Load). AO가 없는 view와 투명 pass는 흰 1×1이다.
    // Deferred 조명 pass는 이 칸을 읽지 않고 이미 묶은 화면 AO를 그대로 둔다.
    GraphTextureParameter<shader::ShaderTexture2D<>> indirectOcclusion;
    // 화면 간접 확산 irradiance(RGBA16Float — VoxelConeTracing 모드 ≥ 1은 Renderer 36.4b절 VC4c,
    // Radia는 37.5m절 6, 그 밖의 view는 1×1 검은 텍스처)다. Forward+ 불투명 base pass와 Deferred
    // sky·반사 합성 PS가 확산색에 곱해 더한다(정수 Load — Lighting/ScreenIndirectDiffuse.rsh).
    GraphTextureParameter<shader::ShaderTexture2D<>> indirectIrradiance;
    // subsurface profile atlas(Renderer 32.6.10절 배치 — Load, 32.6.13절 RS9b2a)다. 장면 atlas가
    // 아직 없으면 기본 profile 한 행 atlas다(범위 밖 Load를 막는다).
    GraphTextureParameter<shader::ShaderTexture2D<>> subsurfaceProfileAtlas;
    // 광원 profile atlas(Renderer 32.14.6절 RS9e3 — RGBA16Float 2D 배열, bilinear clamp): slice 0
    // 왼쪽 위 64 × 128이 rect light GGX LTC 테이블(위 절반 역행렬 UE GGXLTCMat, 아래 절반 진폭 UE
    // GGXLTCAmp — 32.14절 RS9e2b), slice 1부터 IES profile(.r — UE IESAtlas)이다. 한 배열이라
    // GLES 텍스처 16개 한도 안이다(7.4절).
    GraphTextureParameter<shader::ShaderTexture2DArray<>> lightProfileAtlas;
    // rect light source texture atlas(Renderer 32.14.5절 RS9e2c — RG11B10Ufloat, mip 있음,
    // trilinear clamp, UE View.RectLightAtlasTexture)다. texture 있는 rect가 없으면 1×1 검은
    // 텍스처다. GLES 형식은 읽지 않는다(UE 모바일 USE_SOURCE_TEXTURE 0).
    GraphTextureParameter<shader::ShaderTexture2D<>> rectLightAtlas;
    // toon profile atlas(Docs/Design/ToonShading 5절 — RGBA16Float 2D 배열, 정수 Load)다. Toon
    // 머티리얼의 base pass·투명 pass와 Deferred Toon 조명 pass만 읽는다.
    GraphTextureParameter<shader::ShaderTexture2DArray<>> toonProfileAtlas;
    // specular profile atlas(Docs/Design/LayeredSurface 12.3절 — RGBA16Float 2D 배열, 정수 Load)다.
    // specular profile이 있는 머티리얼의 base pass·투명 pass와 closure 조명 pass만 읽는다.
    GraphTextureParameter<shader::ShaderTexture2DArray<>> specularProfileAtlas;
    // Radia view의 반투명과 볼륨 안개가 읽는 간접광 볼륨의 배치(Shared/RadiaTranslucencyLayout.h —
    // 볼륨은 indirectIrradiance다)와, 그 world probe의 표와 칸(Shared/RadiaWorldProbeLayout.h)이다
    // (37.5p절). 그 두 pass만 읽고, 볼륨이 없으면 모두 0이다. 이때 indirectIrradiance의 짝
    // 샘플러는 bilinear clamp다. GLES 형식은 읽지 않는다.
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderFloat4>> radiaTranslucency;
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderFloat4>> radiaWorldProbeTable;
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> radiaWorldProbeCells;
    // 가상 그림자의 페이지 표와 그 끝에 이어진 맵 자료, 그리고 깊이의
    // 풀이다(Docs/Design/VirtualShadows 8.3절). 가상 그림자를 읽는 조명·반투명·물·안개·구름만
    // 읽는다. 쓰지 않는 화면은 맵 하나보다 작은 버퍼와 1×1 풀이고, 풀에 그리지 않는 형식은 읽지
    // 않는다.
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> virtualShadowPages;
    GraphTextureParameter<shader::ShaderTexture2DArray<uint32>> virtualShadowPool;
};

// rect light atlas 채우기·필터 PS의 draw 상수다(64 byte, Renderer 32.14.5절 RS9e2c — 셰이더는
// RectLightAtlas.<멤버>). Renderer RendererRectLightAtlas가 채운다.
ROCKS_SHADER_PARAMETERS(Name = "RectLightAtlas", RootConstants)
struct alignas(16) RectLightAtlasConstants {
    // 쓰는 mip의 슬롯 사각형(원점 x·y, 크기 x·y — px)이다.
    shader::ShaderFloat4 targetRect;
    // 채우기: 원 UV 배율 xy·offset zw(UE SourceTextureScale·Offset)다. 필터: 읽는 mip의 슬롯 사각형
    // (원점 x·y, 크기 x·y — px)이다.
    shader::ShaderFloat4 sourceRect;
    // 채우기: 쿠킹 swizzle 출처 번호 넷(GraphicsTypes SwizzleSource)이다.
    shader::ShaderFloat4 swizzle;
    // x = 원 텍스처 mip bias(채우기 — UE InTextureMIPBias), y = 읽기 view 기준 mip(필터 —
    // GraphPassContext::ViewBaseMip), zw = 0이다.
    shader::ShaderFloat4 controls;
};

// rect light atlas 채우기·필터 PS의 자원이다(Renderer 32.14.5절 RS9e2c — 엔진 타입
// RectLightAtlasFillPixel·RectLightAtlasFilterPixel). 채우기는 원 texture(bilinear clamp — UE 소스
// sampler)를, 필터는 앞 mip 읽기 view(정수 Load)를 읽는다.
ROCKS_SHADER_PARAMETERS(Name = "RectLightAtlasResources")
struct alignas(16) RectLightAtlasParameters {
    GraphTextureParameter<shader::ShaderTexture2D<>> sourceTexture;
    GraphTextureSrvParameter<shader::ShaderTexture2D<>> sourceAtlas;
};

// 광원 profile atlas 채우기 PS의 draw 상수다(16 byte, Renderer 32.14.6절 RS9e3 — 셰이더는
// LightProfileAtlas.<멤버>). Renderer LightProfileAtlasGpu가 채운다.
ROCKS_SHADER_PARAMETERS(Name = "LightProfileAtlas", RootConstants)
struct alignas(16) LightProfileAtlasConstants {
    // x = 모드(0 LTC 테이블 Load, 1 IES 표본), yz = LTC 테이블의 마지막 texel(x·y — LTC 모드), w =
    // atlas 한 변(px)이다.
    shader::ShaderFloat4 controls;
};

// 광원 profile atlas 채우기 PS의 자원이다(Renderer 32.14.6절 RS9e3 — 엔진 타입
// LightProfileAtlasFillPixel). LTC 모드는 올린 LTC 테이블을 Load로, IES 모드는 원 profile을
// bilinear clamp로 읽는다.
ROCKS_SHADER_PARAMETERS(Name = "LightProfileAtlasResources")
struct alignas(16) LightProfileAtlasParameters {
    GraphTextureParameter<shader::ShaderTexture2D<>> sourceTexture;
};

// toon profile atlas 채우기 PS의 draw 상수다(Docs/Design/ToonShading 5절). Renderer
// ToonProfileAtlasGpu가 채운다.
ROCKS_SHADER_PARAMETERS(Name = "ToonProfileAtlas", RootConstants)
struct alignas(16) ToonProfileAtlasConstants {
    // x = atlas 폭 N, y = 행 texture에서 이 slice의 첫 행이다.
    shader::ShaderInt4 atlas;
    // 읽을 밉이다(x = 확산 offset, y = 반사 offset, z = 빗금).
    shader::ShaderFloat4 patternMips;
};

// toon profile atlas 채우기 PS의 자원이다(엔진 타입 ToonProfileAtlasFillPixel). 행 texture는 정수
// Load로, 패턴 셋은 trilinear wrap으로 읽는다.
ROCKS_SHADER_PARAMETERS(Name = "ToonProfileAtlasResources")
struct alignas(16) ToonProfileAtlasParameters {
    GraphTextureParameter<shader::ShaderTexture2D<>> diffuseOffsetTexture;
    GraphTextureParameter<shader::ShaderTexture2D<>> specularOffsetTexture;
    GraphTextureParameter<shader::ShaderTexture2D<>> hatchingTexture;
    GraphTextureSrvParameter<shader::ShaderTexture2D<>> profileRows;
};

// specular profile atlas 채우기 PS의 draw 상수다(Docs/Design/LayeredSurface 12.3절). Renderer
// SpecularProfileAtlasGpu가 채운다.
ROCKS_SHADER_PARAMETERS(Name = "SpecularProfileAtlas", RootConstants)
struct alignas(16) SpecularProfileAtlasConstants {
    // x = atlas 폭 N, y = 곡선 텍스처에서 이 slice의 첫 행, z = 찾는 방식
    // (Shared/SpecularProfileLayout.h), w = 곡선 표본 수다.
    shader::ShaderInt4 atlas;
    // x = 원본 텍스처에서 읽을 밉, y = 원본 텍스처를 쓴다(1·0), z = 환경광 표의 GGX 표본 수다.
    shader::ShaderFloat4 source;
};

// specular profile atlas 채우기 PS의 자원이다(엔진 타입 SpecularProfileAtlasFillPixel). 곡선은 정수
// Load로, 원본 텍스처는 trilinear clamp로 읽는다.
ROCKS_SHADER_PARAMETERS(Name = "SpecularProfileAtlasResources")
struct alignas(16) SpecularProfileAtlasParameters {
    GraphTextureParameter<shader::ShaderTexture2D<>> profileTexture;
    GraphTextureSrvParameter<shader::ShaderTexture2D<>> profileCurves;
};

// sky light 셰이딩 상수 slot `SkyLight`다(Renderer 30.2절 RS7a2 — 장면마다 블록 하나, HLSL 이름은
// 멤버 이름 그대로).
ROCKS_SHADER_PARAMETERS(Name = "SkyLight")
struct alignas(16) SkyLightConstants {
    // (색 × 세기 × capture 보정, 셰이딩 있음 1·0)이다.
    shader::ShaderFloat4 skyLightColor;
    // (cube 최대 mip log₂N — UE SkyLightParameters.x, 확산을 더하는 방식
    // render::RenderSkyLightDiffuse 값 — 30.6.9절 RS7e1, 라이트맵의 하늘 가림을 곱함 1·0 —
    // RS7e2d, 0)이다.
    shader::ShaderFloat4 skyLightParameters;
};

// 물체별 반투명 그림자 깊이 상수 slot `TranslucentShadowDepth`다(Renderer 52.12절 TLV6c2 — 반투명
// 그림자마다 블록 하나, 수명 PerFrame, Renderer/TranslucentShadows.h PackTranslucentShadowData의 행
// 0–3). 셰이더 /Engine/Private/Shadow/TranslucentShadowDepth.rsf가 읽는다.
ROCKS_SHADER_PARAMETERS(Name = "TranslucentShadowDepth")
struct alignas(16) TranslucentShadowDepthConstants {
    // translated world → 그림자 타일 clip x·y·w 행이다(clip = dot(float4(p, 1), 행)).
    shader::ShaderFloat4 translucentShadowClipX;
    shader::ShaderFloat4 translucentShadowClipY;
    shader::ShaderFloat4 translucentShadowClipW;
    // 선형 정규화 깊이 행(d = dot(float4(p, 1), 행))이다.
    shader::ShaderFloat4 translucentShadowDepth;
    // (1 ÷ subject 깊이 폭 — 머티리얼 시작 offset을 깊이 단위로, translucentShadowCullCameras에 든
    // 카메라 수, 0, 0)이다.
    shader::ShaderFloat4 translucentShadowParameters;
    // 인스턴스마다의 그리기 거리를 재는 카메라다. 뜻은 ShadowDepthConstants::shadowCullCameras와
    // 같다.
    shader::ShaderFloat4 translucentShadowCullCameras[4];
};

// 그림자 depth 상수 slot `ShadowDepth`다(Renderer 26.6절 RS3b — 그림자 view마다 블록 하나, 수명
// PerFrame). HLSL 이름은 멤버 이름 그대로다(셰이더 /Engine/Private/Shadow/ShadowDepthCommon.rsh).
ROCKS_SHADER_PARAMETERS(Name = "ShadowDepth")
struct alignas(16) ShadowDepthConstants {
    // translated world → 그림자 타일 clip(Renderer/ShadowSetup.h TranslatedWorldToShadowClip)이다.
    shader::ShaderFloat4x4 shadowTranslatedWorldToClip;
    // 빛이 나아가는 방향(xyz)과 directional이면 1(w — 근평면 pancaking·clip z 깊이)이다.
    shader::ShaderFloat4 shadowLightAxis;
    // (깊이 bias, slope bias, slope 상한, 0)이다(26.3절 UE 식).
    shader::ShaderFloat4 shadowDepthBias;
    // (local 선형 깊이의 near, 1 ÷ (far − near), shadowCullCameras에서 쓰는 수, 0)이다.
    shader::ShaderFloat4 shadowLinearDepth;
    // 인스턴스마다의 그리기 거리를 재는 카메라다(Renderer 55.5절). xyz는 카메라 위치 − 이 그림자의
    // 정점 셰이더가 쓰는 카메라 위치다. 수가 0이면 거리로 버리지 않는다. 크기는
    // MaxShadowCullCameras다.
    shader::ShaderFloat4 shadowCullCameras[4];
    // 가상 그림자의 풀에 그리면 (1, 보이는 목록의 창이 시작하는 word, 0,
    // 0)이다(Docs/Design/VirtualShadows 5.6절). 이때 위의 값은 읽지 않는다.
    shader::ShaderUint4 shadowPool;
};

// VoxelConeTracing 재질 voxel화 slice 상수 slot `VoxelMaterial`이다(Renderer 36.4b절 VC4a —
// slice마다 블록 하나, 수명 PerFrame). 셰이더
// /Engine/Private/VoxelConeTracing/VoxelizeMaterial.rsf.
ROCKS_SHADER_PARAMETERS(Name = "VoxelMaterial")
struct alignas(16) VoxelMaterialConstants {
    // view 0 translated world → slice clip이다(x·y: brick 면 16 voxel이 [−1, 1], z: slice 두께가
    // [0, 1] — 행 벡터 p·M).
    shader::ShaderFloat4x4 voxelTranslatedWorldToClip;
};

// 후처리 머티리얼 상수 slot `PostMaterial`이다(Renderer 51.9.6절 PP6c — pass마다 블록 하나, 수명
// PerFrame). Renderer/PostMaterials.h가 채운다. 입력 칸 열은 PostProcessInput0–4와 사용자 텍스처
// 0–4다. 셰이더 /Engine/Private/PostProcess/PostMaterialSupply.rsh.
ROCKS_SHADER_PARAMETERS(Name = "PostMaterial")
struct alignas(16) PostMaterialConstants {
    // 출력 사각형의 (왼쪽 위 x·y, 1 ÷ 크기 x·y)다.
    shader::ShaderFloat4 postMaterialOutput;
    // (emissive 배율, 알파가 opacity면 1·이어 받는 입력의 알파면 0, 0, 0)이다.
    shader::ShaderFloat4 postMaterialScale;
    // 스텐실 시험의 (기준 값, 통과 관계 mask — 1 같음·2 기준이 작음·4 기준이 큼, 켬, 0)이다.
    shader::ShaderUint4 postMaterialStencil;
    // (velocity 텍스처 있음, 노출 텍스처 있음, 이어 받는 입력 칸, 0)이다. 이어 받는 입력은 앞
    // 머티리얼의 결과가 들어오는 칸이다(보통 0, TranslucencyAfterDof는 1).
    shader::ShaderUint4 postMaterialFlags;
    // 현재 → 이전 jitter 없는 clip(행 벡터 p·M)이다.
    shader::ShaderFloat4x4 postMaterialClipToPrevClip;
    // 칸마다 (사각형 왼쪽 위 x·y, 크기 x·y)와 (텍스처 크기 x·y, 역수 x·y)다.
    shader::ShaderFloat4 postMaterialRegions[10];
    shader::ShaderFloat4 postMaterialExtents[10];
};

// 볼륨 구름 상수 slot `VolumetricCloud`다(Renderer 44.5b절 VC2 — view마다 블록 하나, 수명 PerFrame,
// UE FVolumetricCloudCommonShaderParameters·FRenderVolumetricCloudGlobalParameters). Renderer/
// VolumetricCloud.h ComputeVolumetricCloudConstants가 채운다. 거리는 이름의 단위다(km·cm). 셰이더
// /Engine/Private/Fog/VolumetricCloudCommon.rsh.
ROCKS_SHADER_PARAMETERS(Name = "VolumetricCloud")
struct alignas(16) VolumetricCloudConstants {
    // (층 중심 — 카메라 기준 km xyz, 행성 반지름 km)다.
    shader::ShaderFloat4 cloudLayerCenterKm;
    // (바닥 반지름 km, 꼭대기 반지름 km, 추적 시작 최대 거리 cm, 카메라에서 추적 시작 거리 cm)다.
    shader::ShaderFloat4 cloudLayerRadiiKm;
    // (추적 최대 거리 cm, 표본 수 최대, 1 ÷ 표본 수 거리 cm, 투과율 멈춤 문턱)이다.
    shader::ShaderFloat4 cloudTracing;
    // (그림자 추적 거리 cm, 그림자 표본 수, sky light 바닥 가시성, 대기 있음 1·0)이다.
    shader::ShaderFloat4 cloudShadow;
    // (최대 거리 방식, 표본 수 최소, 표본 수 clamp, 보수 밀도 0 건너뛰기 표본 수)다.
    shader::ShaderUint4 cloudControl;
    // (지면 albedo rgb — 선형, 0)이다.
    shader::ShaderFloat4 cloudGroundAlbedo;
    // 대기 광원 0·1의 (광원 쪽 단위 벡터 xyz, 켬 1·0)이다.
    shader::ShaderFloat4 cloudLight0Direction;
    shader::ShaderFloat4 cloudLight1Direction;
    // 대기 광원 0·1의 (지면 투과율 뒤 조도 × 구름 산란 배율 rgb, 0)이다.
    shader::ShaderFloat4 cloudLight0Illuminance;
    shader::ShaderFloat4 cloudLight1Illuminance;
    // (먼 sky light 휘도 rgb — 대기 경로, 먼 sky light 켬 1·0)이다. 대기가 없으면 셰이더가 sky
    // light SH로 정한다.
    shader::ShaderFloat4 cloudDistantSkyLuminance;
    // 추적 텍스처 (크기 xy, 1 ÷ 크기 zw)다.
    shader::ShaderFloat4 cloudTraceSize;
    // 합성이 읽는 구름 텍스처(Mode 0 재구성·Mode 1 추적 — ceil(view / 2))의 (크기 xy, 1 ÷ 크기
    // zw)다(44.5c절 VC3).
    shader::ShaderFloat4 cloudReconstructSize;
    // 추적 픽셀 t(정수) → 장면 픽셀 위치 t·S + B의 (S xy, B zw)다.
    shader::ShaderFloat4 cloudTraceMap;
    // (1/2 깊이 좌표 배율 Z, 1/2 깊이 오프셋 x, y, 파란 잡음 jitter 켬 1·0)이다.
    shader::ShaderUint4 cloudTraceDepthMap;
    // (추적 깊이 끝 x, 끝 y — 포함, 재구성 → 추적 배수 — Mode 0은 2·Mode 2는 4·그 밖 1, 합성의 물
    // 픽셀 판정)이다(44.5g절 VC8e1). 물 픽셀 판정(44.5f절 VC6j 개정 515 — UE bIsWaterPixel)은 0이면
    // GBuffer B shading model이 SingleLayerWater인 픽셀(Deferred), 1이면 모든 픽셀(Forward+ — UE
    // ForwardShadingEnable)이다.
    shader::ShaderUint4 cloudTraceLayout;
    // 재구성 (픽셀 오프셋 x, y, history 있음 1·0, 상자 제약 1·0)이다.
    shader::ShaderUint4 cloudReconstructControl;
    // 재구성 (history 노출 전 배율 보정 — 이번 ÷ 직전, 재투영 최소 거리 km, disocclusion 끄는 거리
    // km — min/max 재구성·합성(44.5g절 VC8c), 0)이다.
    shader::ShaderFloat4 cloudReconstructHistory;
    // 현재 clip → 직전 clip이다(RenderViewResult::clipToPrevClip — 행 벡터 p·M).
    shader::ShaderFloat4x4 cloudClipToPrevClip;
    // TAA jitter를 뺀 clip → translated world다(추적 광선·깊이 복원·재구성 픽셀 거리 — UE 추적
    // view, 44.5c절 개정 424).
    shader::ShaderFloat4x4 cloudClipToTranslatedWorld;
    // 대기 광원 0의 불투명 그림자(44.5d절 VC4b2 — UE Light0Shadow): (고른 cascade 그림자 view
    // 데이터의 광원 데이터 float4 위치, 거리 fade 배율, 거리 fade 오프셋, 켬 1·0)이다. 렌더러
    // 그림자 frame이 채운다(끄면 0).
    shader::ShaderFloat4 cloudOpaqueShadow;
    // 가상 그림자로 읽을 때 표본 위치에 더하는 값(cm, w는 0)이다: 단계를 고르는 점, 투영하는
    // 점(Docs/Design/VirtualShadows 8.4절). 지금 화면의 구름은 둘 다 0이다. 하늘빛 capture의 구름은
    // capture의 위치에서 재므로 화면의 카메라와 지난 맵 자료의 카메라까지의 차이다.
    shader::ShaderFloat4 cloudOpaqueShadowLevelOffset;
    shader::ShaderFloat4 cloudOpaqueShadowMapOffset;
    // 공중 원근(44.5f절 VC6a — UE EnableAerialPerspectiveSampling): (켬 1·0, 0, 0, 0)이다. 켜도
    // 대기가 없거나 표면 AP 마커가 꺼졌으면(SkyAerialPerspectiveOnSurfaces 거짓) 셰이더가 AP를 읽지
    // 않는다.
    shader::ShaderFloat4 cloudAerialPerspective;
    // Mie·Rayleigh 분리 공중 원근(44.5f절 VC6a2 — UE
    // AerialPerspective*OnlyStart·FadeDistanceKmInv): (Rayleigh 시작 km, Rayleigh 1 ÷ max(fade km,
    // 1e-5), Mie 시작 km, Mie 1 ÷ max(fade km, 1e-5))다. SkyAtmosphere 분리 마커가 켜졌을 때만
    // 쓴다(시작은 셰이더가 view AP 시작 거리와 max).
    shader::ShaderFloat4 cloudAerialPerspectiveDistances;
    // 구름 안개(44.5f절 VC6b — UE EnableHeightFog·FogStruct.ApplyVolumetricFog·FApplyFog): (추적 안
    // height fog 0·1·2 — 2는 모든 추적 픽셀, 추적 안 볼륨 안개 1·0, 합성 늦은 안개 1·0, 머티리얼
    // 발광 상한 — 0이면 기본 상한, 실시간 sky light capture는 64512 — 44.5f절 VC6d1 UE
    // MaterialMaxEmissiveValue)다.
    shader::ShaderFloat4 cloudFog;
    // 투영(44.5f절 VC6e — UE IsOrthoProjection·View.OrthoFarPlane): (직교 1·0, 직교 먼 평면 cm —
    // 카메라 기준, 0, 0)이다. 직교면 추적 광선 원점이 픽셀 근평면 점이다.
    shader::ShaderFloat4 cloudProjection;
    // 대기 광원 0·1의 raw 조도(44.5f절 VC6f — UE Light0Illuminance·Light1Illuminance: 산란
    // 배율·표본 켬을 곱하기 전, 지면 기여만 쓴다, 광원이 없으면 0)다. 광원 0의 w는 표본마다 대기
    // 투과율(UE CLOUD_PER_SAMPLE_ATMOSPHERE_TRANSMITTANCE) 1·0, 광원 1의 w는 0이다.
    shader::ShaderFloat4 cloudLight0RawIlluminance;
    shader::ShaderFloat4 cloudLight1RawIlluminance;
    // 고품질 공중 원근(44.5f절 VC6h1 — UE r.VolumetricCloud.HighQualityAerialPerspective): (켬 1·0,
    // 대기를 주 pass에 그림 1·0, 0, 0)이다. 켜면 추적 AP·추적 안 안개 칸이 0이고 AP pass가 y를
    // 읽는다.
    shader::ShaderFloat4 cloudHighQuality;
    // 추적 출력(44.5g절 VC8b — UE bBlendCloudColor): (직접 배치 섞기 1·0, 추적 안 지역 안개 볼륨
    // 1·0, holdout 덮개 누적 1·0, local 광원 그림자 표본 수 — 44.5h절 VC7b, local 광원 퍼뮤테이션만
    // 읽는다)이다. x가 1이면 추적 CS가 쓰기 대상(장면 색)을 읽어 rgb = 현재 ×
    // 투과율 + 구름을 쓰고 알파는 그대로 둔다. y가 1이면 추적 CS가 추적 안 안개에 지역 안개 볼륨을
    // 덮는다(VC8d — UE FCloudLocalFogVolume). z가 1이면 추적 CS가 덮개를 쓰기 slot 2에 쓴다(VC8e2 —
    // UE bAccumulateAlphaHoldOut, Mode 3). PS는 셋 다 읽지 않는다(고정 섞기, UE도 CS 전용).
    shader::ShaderFloat4 cloudTraceOutput;
    // 빈 공간 건너뛰기(44.5h절 VC7a — UE EmptySpaceSkippingSliceDepth·StartTracingSliceBias·
    // SampleCorners): (slice 깊이 cm, 시작 slice bias, 모서리 표본 1·0, 0)이다. 추적 주 행진의
    // 머티리얼 구 반지름(0.5 × slice × 1.73)은 켬과 무관하게 x를 쓰고, 빈 공간 건너뛰기 CS가 셋을
    // 읽는다.
    shader::ShaderFloat4 cloudEmptySpaceSkipping;
};

// 볼륨 구름 그림자 맵 상수 slot `VolumetricCloudShadow`다(Renderer 44.5d절 VC4 — view·광원마다
// 블록 하나, 수명 PerFrame, UE FVolumetricCloudCommonShaderParameters의 CloudShadowmap* 몫).
// Renderer/VolumetricCloudShadow.h VolumetricCloudShadowMapOf가 값을 정한다. 셰이더
// /Engine/Private/Fog/VolumetricCloudShadow.rsf.
ROCKS_SHADER_PARAMETERS(Name = "VolumetricCloudShadow")
struct alignas(16) VolumetricCloudShadowConstants {
    // 광원 clip(UE ReversedZOrtho — near z 1) → translated world다(추적 광원의 near 평면 점).
    shader::ShaderFloat4x4 cloudShadowClipToTranslated;
    // (far 깊이 km, 세기, 앞 깊이 bias km, 추적 표본 수 — float)다.
    shader::ShaderFloat4 cloudShadowTrace;
    // (추적 배율, 오프셋 x, 오프셋 y, 1 ÷ 맵 해상도)다(UE CloudShadowmapTracingPixelScaleOffset).
    shader::ShaderFloat4 cloudShadowTracing;
    // (광원이 나아가는 단위 방향 xyz, 맵 해상도)다.
    shader::ShaderFloat4 cloudShadowDirection;
    // 층 기하다(구름 상수와 같은 값 — 맵은 view 그래프 앞에서 만들어 구름 블록보다 먼저 쓴다): (층
    // 중심 — 카메라 기준 km xyz, 행성 반지름 km), (바닥 반지름 km, 꼭대기 반지름 km, 0, 0).
    shader::ShaderFloat4 cloudShadowLayerCenterKm;
    shader::ShaderFloat4 cloudShadowLayerRadiiKm;
};

// 볼륨 구름 그림자 맵을 읽는 쪽 상수 slot `CloudShadowSampling`이다(Renderer 44.5d절 VC4b —
// view마다 블록 하나, 수명 PerFrame, UE FLightCloudTransmittanceParameters의 상수 몫). 대기 광원
// 0·1마다 translated world → 광원 clip(행 벡터 p·M)과 (far km, 표면 강도, 대기 강도, 있음 1·0)이다.
// 맵이 없는 광원은 단위 행렬·(1, 0, 0, 0)이다. 표면 광원 칸(44.5d절 VC4b3)은 (대기 광원 0·1의 view
// directional 광원 데이터 번호 — 맵이 있고 표면 강도 > 0일 때만, 아니면 −1, 정점 경로 대표 맵
// 번호(0·1, 없으면 −1), 정점 경로 마커 — bit 0 반투명·bit 1 물)이다.
// Renderer/VolumetricCloudShadow.h ComputeCloudShadowSamplingConstants가 채우고
// /Engine/Private/Fog/VolumetricCloudShadowSample.rsh가 읽는다.
ROCKS_SHADER_PARAMETERS(Name = "CloudShadowSampling")
struct alignas(16) CloudShadowSamplingConstants {
    shader::ShaderFloat4x4 cloudShadowTranslatedToClip0;
    shader::ShaderFloat4x4 cloudShadowTranslatedToClip1;
    shader::ShaderFloat4 cloudShadowSampling0;
    shader::ShaderFloat4 cloudShadowSampling1;
    shader::ShaderFloat4 cloudShadowLights;
    // 대기 광원 0·1이 대기에 드리우는 불투명 그림자(53.6절 — UE bCastShadowsOnAtmosphere)다:
    // (배치된 가장 먼 cascade 데이터의 view 광원 데이터 float4 위치, 거리 fade 배율, 오프셋, 켬).
    // 끄면 0이고 렌더러가 view 그림자를 만든 뒤 채운다(셰이더 Lighting/AtmosphereOpaqueShadow.rsh).
    shader::ShaderFloat4 skyOpaqueShadow0;
    shader::ShaderFloat4 skyOpaqueShadow1;
    // 대기의 표본 위치에서 가상 그림자의 맵 자료를 잰 카메라까지의 차이(cm, w는 0)다. 화면의 표를
    // 만들기 전에 도는 대기 LUT만 0이 아니다(Docs/Design/VirtualShadows 8.4절).
    shader::ShaderFloat4 skyOpaqueShadowMapOffset;
};

// 구름 sky AO 맵을 읽는 쪽 상수 slot `CloudSkyAoSampling`이다(Renderer 44.5e절 VC5b — view마다 블록
// 하나, 수명 PerFrame, UE FVolumetricCloudCommonShaderParameters CloudSkyAO 몫). translated world →
// sky AO 맵 clip(행 벡터 p·M)과 (far km, 있음 1·0, 0, 0)이다. 맵이 없으면 단위 행렬·(1, 0, 0,
// 0)이다. 하늘 PS만 이 slot을 읽고 LUT·capture CS는 같은 값을 구름 그림자 표본 buffer 11–15칸으로
// 읽는다 (Renderer/VolumetricCloudShadow.h
// ComputeCloudSkyAoSamplingConstants·PackCloudShadowSamplingBuffer).
ROCKS_SHADER_PARAMETERS(Name = "CloudSkyAoSampling")
struct alignas(16) CloudSkyAoSamplingConstants {
    shader::ShaderFloat4x4 cloudSkyAoTranslatedToClip;
    shader::ShaderFloat4 cloudSkyAoSampling;
};

// 반투명 조명 볼륨 상수 slot `TranslucencyLightingVolume`이다(Renderer 52.5절 TLV1 — view마다 블록
// 하나, 수명 PerFrame, UE View.TranslucencyLightingVolumeMin·InvSize). UE는 View 균일 버퍼에 두지만
// Rocks View는 GLES compute uniform 상한(128 vec4 — View 99)에 가까워 따로 둔다(이름 있는 차이).
// cascade 0(inner)·1(outer)마다 min = (translated min, 1 ÷ Dim), invSize = (1 ÷ 크기, voxel
// 크기)이고 parameters = (위치 offset 반경 cm, 0, 0, 0)이다. Renderer/TranslucencyLightingVolume.h
// FillTranslucencyLightingVolumeConstants가 채우고 /Engine/Private/Lighting/
// TranslucencyVolumeCommon.rsh가 읽는다.
ROCKS_SHADER_PARAMETERS(Name = "TranslucencyLightingVolume")
struct alignas(16) TranslucencyLightingVolumeConstants {
    shader::ShaderFloat4 translucencyLightingVolumeMinInner;
    shader::ShaderFloat4 translucencyLightingVolumeMinOuter;
    shader::ShaderFloat4 translucencyLightingVolumeInvSizeInner;
    shader::ShaderFloat4 translucencyLightingVolumeInvSizeOuter;
    shader::ShaderFloat4 translucencyLightingVolumeParameters;
};

// 반투명 조명 볼륨 voxel 표지 상수 slot `TranslucencyVolumeMark`다(Renderer 52.11절 TLV5b2 —
// view마다 블록 하나, 수명 PerFrame, UE FLumenTranslucencyRadianceCacheMarkPassUniformParameters의
// HZB·볼륨 몫). Renderer/TranslucencyLightingVolume.h FillTranslucencyVolumeMarkConstants가 채우고
// 표지 pass /Engine/Private/Lighting/TranslucencyVolumeMark.rsf가 읽는다.
ROCKS_SHADER_PARAMETERS(Name = "TranslucencyVolumeMark")
struct alignas(16) TranslucencyVolumeMarkConstants {
    // (viewport UV → HZB UV 배율 x·y — UE ViewportUVToHZBBufferUV, 시험 HZB mip 크기 x·y)다.
    shader::ShaderFloat4 translucencyVolumeMarkHzbUvFactorAndSize;
    // (HZB 시험 켬 0·1 — UE UseHZBTest, HZB mip — UE HZBMipLevel, 볼륨 Dim, 0)이다.
    shader::ShaderUint4 translucencyVolumeMarkParameters;
};

// 반투명 조명 볼륨 공유 자원 구조체다(Renderer 52.5절 TLV1 — 상수 없음, UE
// FTranslucencyLightingVolumeParameters). cascade마다 ambient(SH L0 rgb, a = 방향 광원 기여)·
// directional(SH L1 단색 벡터) RGBA16Float 3D이고 bilinear clamp로 읽는다. 볼륨이 없는 view는 검정
// 1³(TranslucentVolumeBlack)이다. pass 파라미터가 멤버 이름 translucencyLightingVolume으로 포함하면
// HLSL 이름은 translucencyLightingVolume_ambientInner 등이다.
ROCKS_SHADER_PARAMETERS()
struct alignas(16) TranslucencyLightingVolumeResources {
    GraphTextureParameter<shader::ShaderTexture3D<>> ambientInner;
    GraphTextureParameter<shader::ShaderTexture3D<>> ambientOuter;
    GraphTextureParameter<shader::ShaderTexture3D<>> directionalInner;
    GraphTextureParameter<shader::ShaderTexture3D<>> directionalOuter;
};

// 물체별 반투명 그림자 atlas 자원 구조체다(Renderer 52.12절 TLV6c3 — 상수 없음, UE
// FTranslucentSelfShadowUniformParameters Transmission0·1). Fourier 계수 두 면을 담은 RGBA16Float
// 2D 배열 하나(층 = 2 × atlas 번호 + 면 — D3D11 SRV 예산 때문에 한 장)이고 bilinear clamp로 읽는다.
// 그림자가 없는 프레임은 0인 1 × 1(층 둘)이다. pass 파라미터가 멤버 이름 translucentShadow로
// 포함하면 HLSL 이름은 translucentShadow_atlas·translucentShadow_atlasSampler다.
ROCKS_SHADER_PARAMETERS()
struct alignas(16) TranslucentShadowResources {
    GraphTextureParameter<shader::ShaderTexture2DArray<>> atlas;
};

// height fog 상수 slot `Fog`다(Renderer 28.2절 RS5a — view마다 블록 하나, 수명 PerFrame, UE
// FFogUniformParameters). 값은 UE InitFogConstants(FogRendering.cpp:371–445)와 같은 뜻이고
// Renderer/HeightFog.h ComputeHeightFogConstants가 채운다. HLSL 이름은 멤버 이름 그대로다(셰이더
// /Engine/Private/Fog/HeightFog.rsh).
ROCKS_SHADER_PARAMETERS(Name = "Fog")
struct alignas(16) HeightFogConstants {
    // (첫 층 원점 접기 — 밀도 × 2^(−falloff × (관측 높이 − 층 높이)), 첫 층 falloff, 관측 높이
    // 상한, 시작 거리)다(UE ExponentialFogParameters).
    shader::ShaderFloat4 exponentialFogParameters;
    // (둘째 층 원점 접기, falloff, 밀도, 높이)다(UE ExponentialFogParameters2).
    shader::ShaderFloat4 exponentialFogParameters2;
    // (첫 층 밀도, 높이, inscattering cubemap 0, cutoff 거리)다(UE ExponentialFogParameters3).
    shader::ShaderFloat4 exponentialFogParameters3;
    // (inscattering 색, 1 − 최대 불투명도)다(UE ExponentialFogColorParameter).
    shader::ShaderFloat4 exponentialFogColorParameter;
    // 방향성 광원 쪽 단위 벡터(xyz)와 방향성 시작 거리(w — 방향성이 없으면 −1)다.
    shader::ShaderFloat4 inscatteringLightDirection;
    // 방향성 inscattering 색(× 광원 휘도)과 exponent(w)다.
    shader::ShaderFloat4 directionalInscatteringColor;
    // (끝 거리 — 0이면 없음, 하늘 픽셀 거리, 카메라 world Z — cm, 주 pass 숨김 1·0 — 44.5f절
    // VC6c1)다.
    shader::ShaderFloat4 fogDistances;
    // 대기 하늘 ambient(rgb — 색 배율 × 대기 heightFogContribution, 대기가 없으면 0)다(28.8절 —
    // 셰이더가 먼 하늘빛 LUT를 곱해 안개 색에 더한다).
    shader::ShaderFloat4 skyAtmosphereAmbient;
    // 대기 광원 0·1의 방향성 몫(rgb — 대기 heightFogContribution × 지면 transmittance 뒤 조도, a —
    // 광원이 있으면 1)이다(28.8절, UE AtmosphereLightIlluminanceOnGroundPostTransmittance).
    shader::ShaderFloat4 atmosphereLightInscattering0;
    shader::ShaderFloat4 atmosphereLightInscattering1;
    // 대기 광원 1 쪽 단위 벡터(xyz)다(광원 0은 inscatteringLightDirection).
    shader::ShaderFloat4 atmosphereLightDirection1;
    // 볼륨 안개(Renderer 40.5b절 VF2 — UE FVolumetricFogGlobalData·FogStruct)다. 적용
    // 마커(controls.x)가 0이면 나머지는 읽지 않는다. 격자 크기(xyz)와 grid pixel 크기(w)다.
    shader::ShaderUint4 volumetricFogGridSize;
    // Z 분포 (B, O, S)와 원평면(w — cm, UE VolumetricFogMaxDistance)이다.
    shader::ShaderFloat4 volumetricFogGridZParams;
    // view 사각형 기준 SV 위치 → 볼륨 UV 배율(xy)과 UV 상한(zw — 격자가 view 밖으로 넘친 몫)이다.
    shader::ShaderFloat4 volumetricFogSvPosToVolumeUv;
    // albedo(rgb, 선형)와 소멸 배율(w)이다.
    shader::ShaderFloat4 volumetricFogAlbedo;
    // 발광(rgb — 발광 끔이면 0)과 위상 g(w)다.
    shader::ShaderFloat4 volumetricFogEmissive;
    // (적용 1·0, 시작 거리 cm, 근접 fade 역수, sky 산란 배율)이다.
    shader::ShaderFloat4 volumetricFogControls;
    // (역제곱 거리 bias 배율, 광원 색을 안개 inscattering 색으로 바꿈 1·0, 볼륨 라이트맵 산란 배율,
    // 볼륨 라이트맵의 하늘 가림을 곱함 1·0)이다. 뒤의 둘은 볼륨이 없으면 0이다(30.7.3절 RS7e5a).
    shader::ShaderFloat4 volumetricFogLighting;
    // 볼륨 안개 시간 재투영(40.5c절 VF3 — UE UnjitteredClipToTranslatedWorld)이다: jitter 없는 현재
    // clip → translated world다. 이전 프레임 clip은 View 상수의 이전 jitter 없는 행렬에 카메라
    // 이동을 더해 셰이더가 만든다(GLES uniform 벡터 상한 128 때문에 행렬을 더 두지 않는다).
    shader::ShaderFloat4x4 volumetricFogClipToTranslatedWorld;
    // (jitter frame, history miss supersample 수, 마커 — VolumetricFogFlag*, 0)이다.
    shader::ShaderUint4 volumetricFogTemporal;
    // (history 가중치, 노출 비 — 지금 / history, 깊이 제약 offset slice — 음수면 끔, 깊이 제약
    // 문턱 slice)이다.
    shader::ShaderFloat4 volumetricFogHistory;
    // 화면이 덮는 격자 UV 비(xy — history 거부 상한, UE VolumetricFogPrevUVMaxForTemporalBlend)다.
    shader::ShaderFloat4 volumetricFogHistoryUv;
    // 반투명 위 구름(Renderer 44.5f절 VC6h2 — UE TranslucentBasePass
    // ApplyVolumetricCloudOnTransparent· SoftBlendingDistanceKm·VolumetricCloudColorUVMax)이다:
    // (적용 1·0, soft blending 거리 km, 구름 버퍼 UV 상한 x·y). 적용이 0이면 나머지는 읽지 않는다.
    // 구름 버퍼는 메시 pass 파라미터 cloudOnTranslucentColor·Depth다.
    shader::ShaderFloat4 cloudOnTranslucent;
    // 반투명 위 이종 볼륨(Renderer 47.5e절 HV6c1 — UE TranslucentBasePass HeterogeneousVolumes
    // 합성·DistortionPass 굴절 AVSM 문턱, Renderer/HeterogeneousVolumeShadow.h
    // HeterogeneousVolumeOnTranslucentConstants가 채운다): (카메라 맵 기록 위치 — forward light
    // data float4 번호, 휘도 UV 배율 x·y — 1/(축소 배율·휘도 타깃 크기), 굴절 투과율 문턱)이다.
    // 배율 x가 0이면 합성하지 않고, 문턱이 0 이하면 굴절을 거르지 않는다. 휘도는 메시 pass
    // 파라미터 heterogeneousVolumeOnTranslucentRadiance다.
    shader::ShaderFloat4 heterogeneousVolumeOnTranslucent;
};

// 볼륨 안개 시간 마커(volumetricFogTemporal.z — 40.5c절 VF3)다: jitter, 시간 재투영 켬(history가
// 없으면 가중치 0 — 그 셀은 supersample, UE와 같다), 보수 깊이, 이전 보수 깊이 있음.
inline constexpr uint32 VolumetricFogFlagJitter = 1u << 0;
inline constexpr uint32 VolumetricFogFlagTemporal = 1u << 1;
inline constexpr uint32 VolumetricFogFlagConservativeDepth = 1u << 2;
inline constexpr uint32 VolumetricFogFlagPrevConservativeDepth = 1u << 3;

// sky atmosphere 상수 atmosphereFlags.x의 마커 bit다(HLSL은 Sky/SkyAtmosphereBase.rsh에 같은 값):
// 표면(반투명·구름)에 카메라 AP를 적용하는가(Renderer 44.5f절 — UE IsSkyAtmosphereRenderedInMain ∨
// 반사 capture view, SkyAtmosphereCommon.ush:54)와 AP CS가 Mie·Rayleigh 분리 볼륨을 쓰는가(44.5f절
// VC6a2 — 구름 렌더 값의 공중 원근 Mie·Rayleigh 시작 거리 > 0)다. 360은 AP 볼륨이 위도·경도
// 셀인가다 (44.5f절 VC6d2 — 실시간 sky light capture 구름의 capture 위치 볼륨, UE
// RealTimeReflection360Mode). SkipSkyPixels는 하늘 메시가 보이는 view라 대기 pass가 깊이 0인 화소를
// 그대로 두는가다(53.2절 FU2). Orthographic은 직교 view라 광선이 화소마다 근평면에서 같은 방향으로
// 나가는가다(53.6절).
inline constexpr uint32 SkyAtmosphereFlagAerialPerspectiveOnSurfaces = 1u << 0;
inline constexpr uint32 SkyAtmosphereFlagSeparatedAerialPerspective = 1u << 1;
inline constexpr uint32 SkyAtmosphereFlag360AerialPerspective = 1u << 2;
inline constexpr uint32 SkyAtmosphereFlagSkipSkyPixels = 1u << 3;
inline constexpr uint32 SkyAtmosphereFlagOrthographic = 1u << 4;

// sky atmosphere 상수 slot `SkyAtmosphere`다(Renderer 28.5절 RS5d2 — view마다 블록 하나, 수명
// PerFrame, UE FAtmosphereUniformShaderParameters·FSkyAtmosphereInternalCommonParameters·view 몫을
// 한 블록으로). Renderer/SkyAtmosphere.h ComputeSkyAtmosphereConstants가 채운다. 대기가 없는 view는
// 0이다. HLSL 이름은 멤버 이름 그대로다(셰이더 /Engine/Private/Sky/SkyAtmosphereCommon.rsh). 거리는
// 이름에 Km가 있으면 km, 없으면 cm다.
ROCKS_SHADER_PARAMETERS(Name = "SkyAtmosphere")
struct alignas(16) SkyAtmosphereConstants {
    // (바닥 반경, 꼭대기 반경, 다중 산란 배율, Mie 위상 g)다(km).
    shader::ShaderFloat4 atmospherePlanetKm;
    // Rayleigh 산란(xyz, 1/km)과 밀도 지수(w — −1/분포)다.
    shader::ShaderFloat4 atmosphereRayleigh;
    // Mie 산란(xyz)과 밀도 지수(w)다.
    shader::ShaderFloat4 atmosphereMieScattering;
    // Mie 소광(xyz)과 AP 거리 배율(w)이다.
    shader::ShaderFloat4 atmosphereMieExtinction;
    // 흡수(오존) 소광(xyz)과 텐트 층 폭(w, km)이다.
    shader::ShaderFloat4 atmosphereAbsorption;
    // 흡수 밀도 두 직선(0번 상수·선형, 1번 상수·선형)이다.
    shader::ShaderFloat4 atmosphereAbsorptionDensity;
    // 선형 지면 albedo(xyz)와 0이다.
    shader::ShaderFloat4 atmosphereGroundAlbedo;
    // 하늘 휘도 배율(xyz)과 0이다.
    shader::ShaderFloat4 atmosphereSkyLuminanceFactor;
    // (하늘 최대 표본, sky view 최대 표본, AP 조각당 표본, AP 시작 깊이 km)다.
    shader::ShaderFloat4 atmosphereSampleCounts;
    // 행성 중심 → 하늘 카메라(km, xyz)와 그 길이(w)다.
    shader::ShaderFloat4 atmosphereCameraPlanetKm;
    // 하늘 카메라의 translated 위치(cm, xyz)다. w는 직교 view의 하늘 카메라에서 근평면까지 view
    // 방향 거리(km, 원근은 0)다(53.6절).
    shader::ShaderFloat4 atmosphereSkyCameraTranslated;
    // sky view LUT 기준 축(Forward·Left·Up 행)이다. w 셋은 직교 view의 광선 방향 x·y·z(원근은 0)다.
    shader::ShaderFloat4 atmosphereReferentialForward;
    shader::ShaderFloat4 atmosphereReferentialLeft;
    shader::ShaderFloat4 atmosphereReferentialUp;
    // 대기 광원 0·1: 광원 쪽 단위 방향(xyz)과 원반 cos 반각(w — 없으면 1), 우주 조도 × 하늘·AP 휘도
    // 배율(xyz — 없으면 0), 원반 휘도(xyz — 없으면 0)다.
    shader::ShaderFloat4 atmosphereLight0Direction;
    shader::ShaderFloat4 atmosphereLight0Illuminance;
    shader::ShaderFloat4 atmosphereLight0DiskLuminance;
    shader::ShaderFloat4 atmosphereLight1Direction;
    shader::ShaderFloat4 atmosphereLight1Illuminance;
    shader::ShaderFloat4 atmosphereLight1DiskLuminance;
    // 마커 bit(x — SkyAtmosphereFlag*)와 0 셋이다.
    shader::ShaderUint4 atmosphereFlags;
};

// 그리기 flag bit: 이 base pass 묶음의 인스턴스가 decal을 받는다(Renderer 30.5절 RS7d3 — UE
// PRIMITIVE_SCENE_DATA_FLAG_DECAL_RECEIVER, HLSL은 Shared/DecalDefinitions.h
// MESH_DRAW_FLAG_RECEIVES_DECALS). Forward+ base pass가 DBuffer를 적용할지 정한다.
inline constexpr uint32 MeshDrawFlagReceivesDecals = 1u << 0;
// 그리기 flag bit: 이 base pass 묶음의 인스턴스가 contact shadow를 드리운다(Renderer 34.2절 RS10e1
// — UE PRIMITIVE_SCENE_DATA_FLAG_HAS_CAST_CONTACT_SHADOW, HLSL MESH_DRAW_FLAG_CAST_CONTACT_SHADOW).
// GBuffer pass가 GBuffer A.a per-object 값의 bit 0으로 싣는다.
inline constexpr uint32 MeshDrawFlagCastContactShadow = 1u << 1;
// 그리기 flag bit: 이 base pass 묶음의 인스턴스가 holdout이다(Renderer 46.5절 HO2 — UE
// PRIMITIVE_SCENE_DATA_FLAG_HOLDOUT, HLSL Shared/AlphaHoldoutDefinitions.h
// MESH_DRAW_FLAG_ALPHA_HOLDOUT). View에 ViewFlagPrimitiveAlphaHoldout이 있으면 base pass가 장면 색
// (0, 0, 0, 1)과 Unlit GBuffer를 쓴다.
inline constexpr uint32 MeshDrawFlagAlphaHoldout = 1u << 2;
// 그리기 flag bit: 이 반투명 그리기가 holdout 누적 pass다(Renderer 46.7절 HO4 — UE
// TPT_TranslucencyHoldout, HLSL MESH_DRAW_FLAG_TRANSLUCENT_HOLDOUT_PASS). 셰이더가 배경 가시도·경로
// 투과를 낸다.
inline constexpr uint32 MeshDrawFlagTranslucentHoldoutPass = 1u << 3;
// 그리기 flag bit: 이 base pass 묶음의 인스턴스가 자기 전용 물체별 그림자를 받는다(Renderer 53.3절
// — UE bSelfShadowOnly, HLSL MESH_DRAW_FLAG_SELF_SHADOW_ONLY). GBuffer pass가 A.a의 bit 1로 싣고
// Forward+ 불투명 pass는 바로 읽는다.
inline constexpr uint32 MeshDrawFlagSelfShadowOnly = 1u << 4;
// 입자 그리기에 색인 목록이 없다(입자 번호 = 인스턴스 번호 — 53.13절 FU13, 셰이더
// MESH_DRAW_FLAG_PARTICLE_IDENTITY).
inline constexpr uint32 MeshDrawFlagParticleIdentity = 1u << 5;
// 볼륨 안개 voxel화의 instanceListOffset이 목록 자리가 아니라 GPU Scene 행 번호다(ribbon·mesh 입자
// — 53.13d절 FU13d, 셰이더 MESH_DRAW_FLAG_OBJECT_ROW).
inline constexpr uint32 MeshDrawFlagObjectRow = 1u << 6;
// 그리기 flag bit: 이 velocity 그리기의 머티리얼이 화면에서 움직이는 무늬를 가진다(Renderer 54.1절
// 5 — UE HasPixelAnimation, HLSL MESH_DRAW_FLAG_PIXEL_ANIMATION). velocity w에 표시를 쓴다.
inline constexpr uint32 MeshDrawFlagPixelAnimation = 1u << 7;
// 그리기 flag bit: 이 반투명 velocity 그리기가 깊이만 쓰고 velocity에 "쓰지 않음" 표지를
// 쓴다(Renderer 54.6절 TS5a — HLSL MESH_DRAW_FLAG_VELOCITY_FROM_DEPTH).
inline constexpr uint32 MeshDrawFlagVelocityFromDepth = 1u << 8;
// View 상수 viewFlags bit: 이 view가 primitive alpha holdout을 한다(Renderer 46.5절 HO2 — UE
// View.bPrimitiveAlphaHoldoutEnabled, HLSL VIEW_FLAG_PRIMITIVE_ALPHA_HOLDOUT). bit 1·2는
// SubsurfaceView*다.
inline constexpr uint32 ViewFlagPrimitiveAlphaHoldout = 1u << 2;
// View 상수 viewFlags bit: 이 view가 출력 알파를 전파하고 반사 capture view가
// 아니다(Renderer 46.6절 HO3 — UE bPropagateAlphaNonReflection, HLSL VIEW_FLAG_PROPAGATE_ALPHA).
inline constexpr uint32 ViewFlagPropagateAlpha = 1u << 3;
// View 상수 viewFlags bit: 장면의 하늘 대기·볼륨 구름·height fog가 holdout이다(Renderer 46.6절 HO3
// — UE EnvironmentComponentsFlags, HLSL VIEW_FLAG_*_HOLDOUT). view가 holdout을 허용하지 않거나
// capture view면 0이다.
inline constexpr uint32 ViewFlagSkyAtmosphereHoldout = 1u << 4;
inline constexpr uint32 ViewFlagVolumetricCloudHoldout = 1u << 5;
inline constexpr uint32 ViewFlagHeightFogHoldout = 1u << 6;
// View 상수 viewFlags bit: 이 view가 Deferred다(UE FORWARD_SHADING 0, HLSL VIEW_FLAG_DEFERRED —
// Renderer 34.2절 RS10f: 두 경로가 같이 쓰는 반투명 pass가 Deferred view에서만 머티리얼 contact
// shadow를 추적한다).
inline constexpr uint32 ViewFlagDeferred = 1u << 7;
// View 상수 viewFlags bit: 이 view가 거울 view다(UE CullingSign −1, HLSL VIEW_FLAG_MIRRORED). 양면
// 머티리얼의 facing 부호를 뒤집는다.
inline constexpr uint32 ViewFlagMirrored = 1u << 8;
// View 상수 viewFlags bit: Radia가 이 view의 간접 확산광을 만든다(37.5m절 6, HLSL
// VIEW_FLAG_RADIA_GATHER). 불투명 표면은 sky light의 확산을 더하지 않고 ForwardLightResources의
// indirectIrradiance를 view 사각형 크기 둘로 읽는다.
inline constexpr uint32 ViewFlagRadiaGather = 1u << 9;
// View 상수 viewFlags bit: 이 view가 겉층의 거친 굴절을 저장하고 흐린다(LayeredSurface 11.2절, HLSL
// VIEW_FLAG_LAYERED_ROUGH_REFRACTION).
inline constexpr uint32 ViewFlagLayeredRoughRefraction = 1u << 10;
// View 상수 viewFlags bit: 이 view의 직접광이 거친 확산을 쓴다(LayeredSurface 12.1절, HLSL
// VIEW_FLAG_ROUGH_DIFFUSE).
inline constexpr uint32 ViewFlagRoughDiffuse = 1u << 11;
// View 상수 viewFlags bit: 장면에 구운 조명이 있다(HLSL VIEW_FLAG_BAKED_LIGHTING —
// Renderer 30.6.8절 RS7e3). GBuffer C 알파가 AO 대신 간접 조도이고, 반사 capture를 그 조도와
// 섞는다.
inline constexpr uint32 ViewFlagBakedLighting = 1u << 12;
// View 상수 viewFlags bit: 이 view는 가상 텍스처의 두 level을 섞는 대신 level에 noise를 더해 하나만
// 읽는다(Docs/Design/VirtualTexture 7.8절, HLSL VIEW_FLAG_VIRTUAL_TEXTURE_NOISE).
inline constexpr uint32 ViewFlagVirtualTextureNoise = 1u << 13;

// 메시 pass 루트 상수의 앞 16 byte다(RenderBase 10.5절 루트 상수 배치). 나머지 112 byte는 pass가
// 쓴다.
ROCKS_SHADER_PARAMETERS(Name = "MeshDraw", RootConstants)
struct alignas(16) MeshDrawConstants {
    // 이 그리기의 인스턴스 번호 목록 시작이다. 정점 입력 Terrain에서는 이 그리기가 읽을 LOD 블록
    // 시작(SceneResources::terrainData 안 float 번호 — Renderer 45.2.9절)이다: 지형은 instance
    // 목록을 읽지 않고 GPU Scene 행을 레코드에서 읽는다(뜻은 vertexInputRecord처럼 정점 입력이
    // 정한다).
    uint32 instanceListOffset = 0;
    // 이 그리기 메시의 UV 채널 수다(0–8). 셰이더가 머티리얼이 읽는 채널을 이 수로 clamp한다(UE
    // LocalVertexFactory의 VF_NumTexcoords — Renderer 21.5절).
    uint32 texCoordCount = 0;
    // 아래 16 bit는 MeshDrawFlag* bit(base pass 밖은 0), 위 16 bit는 편집 hit proxy pass의 섹션 + 1
    // (Shared/EditorPickLayout.h EditorPickDrawSectionShift — 다른 pass는 0, Renderer 49.10절)이다.
    uint32 drawFlags = 0;
    // 정점 입력 레코드 위치다(Renderer 45.2.8 TNR1b2 — skinned는 skin 레코드 헤더 원소 번호(38.5a절
    // RS12a), 지형은 지형 레코드 첫 원소(45.2.7), 정적 메시는 0이고 읽지 않는다).
    uint32 vertexInputRecord = 0;
};

// HZB 생성 CS의 dispatch별 상수다(32 byte, Renderer 22.9.1절 개정 30 — 생성 HLSL
// /Engine/Generated/RendererShaders/HzbBuildConstants.rsh, 셰이더는 HzbBuild.<멤버>로 읽는다).
//
// 사용 예(mip 0 — view 사각형에서):
//   render::HzbBuildConstants constants;
//   constants.sourceRect = {minX, minY, minX + width, minY + height};
//   constants.destination = {hzbWidth, hzbHeight, baseMip, 1};
ROCKS_SHADER_PARAMETERS(Name = "HzbBuild", RootConstants)
struct alignas(16) HzbBuildConstants {
    // 원본 사각형 min x·y와 끝 x·y(끝은 제외)다(mip 0은 view 사각형, mip k는 앞 mip 전체).
    shader::ShaderInt4 sourceRect;
    // 대상 mip 폭·높이, 원본 view 기준 mip(TextureViewBaseMip), fp16 맞춤 여부(mip 0만 — furthest
    // 내림·closest 올림 1)다.
    shader::ShaderUint4 destination;
};

// light grid 셀 판정 CS(개수·쓰기)의 dispatch별 상수다(96 byte, Renderer 24.4절 RS1c2 — 생성 HLSL
// /Engine/Generated/RendererShaders/LightGridConstants.rsh, 셰이더는 LightGrid.<멤버>로 읽는다).
//
// 사용 예:
//   render::LightGridConstants constants;
//   constants.gridSize = {layout.sizeX, layout.sizeY, layout.sizeZ, layout.pixelSize};
ROCKS_SHADER_PARAMETERS(Name = "LightGrid", RootConstants)
struct alignas(16) LightGridConstants {
    // 셀 수 x·y·z와 pixel size다.
    shader::ShaderUint4 gridSize;
    // Z 분포 b·o·s(slice = log2(z·b + o)·s)와 near(cm)다.
    shader::ShaderFloat4 zParams;
    // 셀 bounds 투영 계수 x축 a·b·c·d와 y축 같은 넷이다(view x = ndc·(z·a + b) + (z·c + d) —
    // LightGridProjectionOf).
    shader::ShaderFloat4 projectionX;
    shader::ShaderFloat4 projectionY;
    // 타일 ndc 크기 x(2·pixel/폭)·y(−2·pixel/높이), 마지막 단 깊이(cm), 예약 0이다.
    shader::ShaderFloat4 tile;
    // local 광원 수, 목록 용량, 셀 수, 반사 capture 수(30.3절 RS7b3 — 0보다 크면 헤더가 두 벌: 가상
    // 셀 c ≥ 셀 수는 셀 c − 셀 수의 capture 목록, culling 항목은 local 뒤)다.
    shader::ShaderUint4 counts;
};

// 단순 요소 합성 PS의 그리기별 상수다(64 byte, Renderer 39.5b절 RS13b — 셰이더는
// SimpleElementComposite.<멤버>로 읽는다).
ROCKS_SHADER_PARAMETERS(Name = "SimpleElementComposite", RootConstants)
struct alignas(16) SimpleElementCompositeConstants {
    // 표시 대상 출력 사각형(min x·y, 크기 x·y)과 장면 깊이의 render 사각형(min x·y, 크기 x·y)이다.
    shader::ShaderInt4 outputRect;
    shader::ShaderInt4 sceneRect;
    // x: 장면 깊이 판정(World 늘 1, Foreground는 PC9a 1·PC9b 0), y: 가려진 조각을 어둡게 dither
    // 할지(PC9a Foreground 1, 그 밖 0 — 버림), 예약 0 둘이다(렌더러 개정 485 — UE와 같이 가려진
    // World는 늘 버린다).
    shader::ShaderUint4 flags;
    // x·y: 장면 깊이의 TAA jitter(render 픽셀 — TAA가 아니면 0)다. 합성 정점은 jitter가 없으므로
    // 장면 깊이를 jitter만큼 옮긴 자리에서 읽는다(UE DepthTextureJitter). z·w: 그룹 깊이 여유다
    // (39.5f절 — 조각 깊이 × z + w보다 뒤면 가려진다).
    shader::ShaderFloat4 depthOffsets;
};

// morph gather CS의 dispatch별 상수다(32 byte, Renderer 38.5c절 RS12c — 셰이더는
// MorphGather.<멤버>로 읽는다).
//
// 사용 예:
//   render::MorphGatherConstants constants;
//   constants.counts = {job.vertexCount, job.morphCount, job.weightFirst, job.deltaFirst};
ROCKS_SHADER_PARAMETERS(Name = "MorphGather", RootConstants)
struct alignas(16) MorphGatherConstants {
    // 정점 수, morph 수, 가중치 첫 원소(MorphWeights), 변화량 첫 uint 원소(MorphDeltasOut)다.
    shader::ShaderUint4 counts;
    // 메시 morphOffsets·morphEntries 버퍼 안 시작 원소(byte offset / 원소 크기)와 예약 0 둘이다.
    shader::ShaderUint4 sources;
};

// 천 변형 CS의 dispatch별 상수다(32 byte, Renderer 38.5e절 RS12e — 셰이더는 ClothDeform.<멤버>로
// 읽는다).
//
// 사용 예:
//   render::ClothDeformConstants constants;
//   constants.counts = {job.vertexCount, job.influenceCount, job.simFirst, job.outputFirst};
//   constants.sources = {mappingFirst, job.simVertexCount, job.outputQuads, 0};
ROCKS_SHADER_PARAMETERS(Name = "ClothDeform", RootConstants)
struct alignas(16) ClothDeformConstants {
    // 정점 수, 정점당 매핑(영향) 수, 시뮬레이션 자료 작업 헤더 원소(ClothSimData), 출력 첫 uint
    // 원소(ClothVerticesOut)다.
    shader::ShaderUint4 counts;
    // 메시 버퍼 안 매핑 첫 uint 원소(byte offset / 4), 시뮬레이션 정점 수, 정점당 출력 quad 수(3
    // 현재·1 이전), 예약 0이다.
    shader::ShaderUint4 sources;
};

// light grid 다단계 scan CS(그룹 prefix·그룹 합 더하기)의 dispatch별 상수다(16 byte, 24.4절 RS1c2 —
// 셰이더는 LightGridScan.<멤버>로 읽는다).
ROCKS_SHADER_PARAMETERS(Name = "LightGridScan", RootConstants)
struct alignas(16) LightGridScanConstants {
    // 이 단계의 원소 수와 예약 0 셋이다.
    shader::ShaderUint4 counts;
};

// 인스턴스 HZB occlusion 판정 CS의 dispatch별 상수다(48 byte, Renderer 27.6절 RS4b — 셰이더는
// InstanceCull.<멤버>로 읽는다).
ROCKS_SHADER_PARAMETERS(Name = "InstanceCull", RootConstants)
struct alignas(16) InstanceCullConstants {
    // 후보 수, 단계(1 직전 HZB·이전 변환, 2 현재), occlusion 허용(0·1), HZB mip 수다.
    shader::ShaderUint4 counts;
    // view renderSize x·y와 HZB 크기 x·y다(판정 사각형은 view 상대 — 27.3절).
    shader::ShaderInt4 sizes;
    // 단계 viewToClip의 M22·M32, 직교 여부(1), 예약 0이다.
    shader::ShaderFloat4 projection;
};

// 인스턴스 목록 간추리기 CS(선택·쓰기·간접 인자)의 dispatch별 상수다(32 byte, Renderer 27.4절 —
// 셰이더는 InstanceList.<멤버>로 읽는다).
ROCKS_SHADER_PARAMETERS(Name = "InstanceList", RootConstants)
struct alignas(16) InstanceListConstants {
    // view 항목 범위 시작(InstanceIndices 안 절대 위치), 항목 수, 마커 마스크(1 P1·2 P2·3 F), 묶음
    // 비트(InstanceCandidateDepthGroup·FinalGroup)다.
    shader::ShaderUint4 counts;
    // 그리기 수와 예약 0 셋이다.
    shader::ShaderUint4 draws;
};

// 시스템 텍스처 공유 자원 구조체다(Renderer 21.13절 — 머티리얼 noise LUT, UE View
// PerlinNoiseGradientTexture·PerlinNoise3DTexture). 메시 pass 파라미터가 멤버 이름 systemTextures로
// 포함하면 HLSL 이름은 systemTextures_perlinNoiseGradient·systemTextures_perlinNoise3D(짝 샘플러
// …Sampler — 값은 텍스처 desc 기본: 2D point·wrap, 3D bilinear·wrap)다. 내용은 RenderBase 11.5절
// 내장 팩 텍스처다. blueNoise는 파란 잡음(RenderBase 11.6절 — 정수 Load, UE View BlueNoise)이고
// 지금은 볼륨 구름 추적 pass(44.5c절 VC3)만 묶는다.
ROCKS_SHADER_PARAMETERS()
struct alignas(16) SystemTextureResources {
    GraphTextureParameter<shader::ShaderTexture2D<>> perlinNoiseGradient;
    GraphTextureParameter<shader::ShaderTexture3D<>> perlinNoise3D;
    GraphTextureParameter<shader::ShaderTexture2D<float>> blueNoise;
};

// 구름 그림자 맵 묶음이다(Renderer 44.5d절 VC4b — 대기 광원 0·1의 최종 맵, RGBA16Float (앞 깊이 km,
// 평균 소멸 1/m, 최대 광학 깊이)). 맵이 없는 광원은 1×1 검정(광학 깊이 0)이고 짝 샘플러는
// bilinear·clamp(UE GetCloudVolumetricShadow)다. 파라미터 구조체가 멤버 이름 cloudShadowMaps로
// 포함하면 HLSL 이름은 cloudShadowMaps_map0·cloudShadowMaps_map1(짝 …Sampler)이다.
ROCKS_SHADER_PARAMETERS()
struct alignas(16) CloudShadowMapResources {
    GraphTextureParameter<shader::ShaderTexture2D<>> map0;
    GraphTextureParameter<shader::ShaderTexture2D<>> map1;
};

// 후처리 머티리얼 입력이다(Renderer 51.9.6절 PP6c). 입력과 사용자 텍스처는 bilinear clamp로 읽고,
// 없는 입력은 1×1 검정이다. velocity와 노출은 정수 Load다(있는지는 PostMaterial 상수). 파라미터
// 구조체가 멤버 이름 postMaterial로 포함하면 HLSL 이름은 postMaterial_input0 등이다.
ROCKS_SHADER_PARAMETERS()
struct alignas(16) PostMaterialResources {
    GraphTextureParameter<shader::ShaderTexture2D<>> input0;
    GraphTextureParameter<shader::ShaderTexture2D<>> input1;
    GraphTextureParameter<shader::ShaderTexture2D<>> input2;
    GraphTextureParameter<shader::ShaderTexture2D<>> input3;
    GraphTextureParameter<shader::ShaderTexture2D<>> input4;
    GraphTextureParameter<shader::ShaderTexture2D<>> user0;
    GraphTextureParameter<shader::ShaderTexture2D<>> user1;
    GraphTextureParameter<shader::ShaderTexture2D<>> user2;
    GraphTextureParameter<shader::ShaderTexture2D<>> user3;
    GraphTextureParameter<shader::ShaderTexture2D<>> user4;
    GraphTextureParameter<shader::ShaderTexture2D<>> velocity;
    GraphTextureParameter<shader::ShaderTexture2D<>> exposure;
};

// 메시 pass 파라미터 구조체다: 장면 자원을 표준 이름으로 포함한다.
ROCKS_SHADER_PARAMETERS(Name = "MeshPass")
struct alignas(16) MeshPassParameters {
    SceneResources sceneResources;
    ForwardLightResources forwardLight;
    // 머티리얼 noise LUT 시스템 텍스처(21.13절 — 모든 메시 pass가 넣는다)다.
    SystemTextureResources systemTextures;
    // 장면 깊이(reversed-Z, 1표본 — 굴절 누적 pass(Renderer 28.4절 RS5c)와 scene을 읽는 투명
    // pass(28.7절 RS5f — MSAA view는 resolve된 깊이)가 묶는다, 정수 Load)다.
    GraphTextureParameter<shader::ShaderTexture2D<float>> sceneDepth;
    // 부호화 장면 색 복사본(RGBA8 — Renderer 28.7절 RS5f, 짝 샘플러 bilinear clamp)이다. scene을
    // 읽는 투명 pass가 묶고, 굴절 누적 pass는 1×1 검정(SceneColor 0 — UE와 같다)을 묶는다.
    GraphTextureParameter<shader::ShaderTexture2D<>> sceneColorCopy;
    // scene texture GBuffer A–D(Renderer 28.7.1절 RS5f2a — scene을 읽는 투명 pass와 굴절 누적
    // pass가 묶는다, 정수 Load). Deferred view는 그 view의 GBuffer(1표본)이고, Forward+ view와 D가
    // 없는 프레임은 1×1 검정(UE SystemTextures.Black — 셰이더가 늘 해독해 UE 대체 값이 된다)이다.
    GraphTextureParameter<shader::ShaderTexture2D<>> sceneGBufferA;
    GraphTextureParameter<shader::ShaderTexture2D<>> sceneGBufferB;
    GraphTextureParameter<shader::ShaderTexture2D<>> sceneGBufferC;
    GraphTextureParameter<shader::ShaderTexture2DArray<>> sceneGBufferD;
    // SceneTextureLookup AmbientOcclusion id의 화면 AO(r — 같은 두 pass가 묶는다, 정수 Load)다.
    // AO가 꺼졌거나 그리지 못한 view는 흰 1×1(UE GetScreenSpaceAOFallback)이다. 투명 조명의
    // forwardLight.indirectOcclusion(흰 자리)과 다른 자원이다.
    GraphTextureParameter<shader::ShaderTexture2D<>> sceneAmbientOcclusion;
    // SceneTextureLookup CustomDepth·CustomStencil id(Renderer 51.9.5절 PP6b — 투명·굴절·물 pass가
    // 묶는다, 정수 Load)다. 깊이는 device Z, 스텐실은 정수 값이 G 채널이다. custom depth가 없으면
    // 0인 1×1이다.
    GraphTextureParameter<shader::ShaderTexture2D<float>> sceneCustomDepth;
    GraphTextureSrvParameter<shader::ShaderTexture2D<shader::ShaderUint2>> sceneCustomStencil;
    // 카메라 AP 볼륨(색을 내는 base pass와 반투명·물 pass가 묶는다, Renderer 28.5절 RS5d3·53.6절 —
    // 대기가 없는 view는 셰이더가 읽지 않는 1×1×1 빈 볼륨)이다.
    GraphTextureParameter<shader::ShaderTexture3D<>> aerialPerspectiveVolume;
    // Mie·Rayleigh 분리 AP 볼륨(볼륨 구름 추적만 묶는다 — Renderer 44.5f절 VC6a2, Mie slice
    // 0–15·Rayleigh 16–31, 분리하지 않으면 셰이더가 읽지 않는 1×1×2)이다.
    GraphTextureParameter<shader::ShaderTexture3D<>> aerialPerspectiveSeparated;
    // 먼 하늘빛 LUT(AP 볼륨과 같은 pass가 묶는다 — Renderer 28.8절 RS5g·53.6절, 대기가 없는 view는
    // 1×1 검정)다. 투명 안개(Fog/HeightFog.rsh)가 Load로 읽는다.
    GraphTextureParameter<shader::ShaderTexture2D<>> skyDistantLightLut;
    // 대기 투과율 LUT(볼륨 구름 추적과 AP 볼륨을 묶는 pass가 묶는다 — Renderer 44.5f절 VC6f·53.6절,
    // 대기가 없으면 셰이더가 읽지 않는 1×1 검정, 정수 Load bilinear)다.
    GraphTextureParameter<shader::ShaderTexture2D<>> skyTransmittanceLut;
    // sky view LUT(Renderer 53.6절 — 머티리얼의 하늘 휘도 노드, 색을 내는 base pass와 반투명·물
    // pass가 묶는다, 대기가 없으면 1×1 검정, 정수 Load bilinear)다.
    GraphTextureParameter<shader::ShaderTexture2D<>> skyViewLut;
    // 볼륨 안개 적분 볼륨(투명 pass만 묶는다 — Renderer 40.5b절 VF2, 꺼지면 1×1×1)이다.
    GraphTextureParameter<shader::ShaderTexture3D<>> volumetricFogIntegrated;
    // DBuffer A·B·C(Forward+ base pass만 묶는다, Renderer 30.5절 RS7d3 — 정수 Load, DBuffer decal이
    // 없는 view는 clear 값의 1×1). decal에 응답하는 머티리얼 셰이더만 읽는다.
    GraphTextureParameter<shader::ShaderTexture2D<>> dbufferA;
    GraphTextureParameter<shader::ShaderTexture2D<>> dbufferB;
    GraphTextureParameter<shader::ShaderTexture2D<>> dbufferC;
    // Forward+ screen-space 반사의 HZB furthest(R — prepass면 이번 프레임, 아니면 이전 프레임)와
    // 추적 색(그 view의 이전 프레임 history, 점 Load)이다(Renderer 34.2절 RS10d — Forward+ base
    // pass만 묶는다, 없으면 1×1). 설정을 켜고 컴파일한 머티리얼만 읽는다.
    GraphTextureParameter<shader::ShaderTexture2D<float>> forwardSsrHzb;
    GraphTextureParameter<shader::ShaderTexture2D<>> forwardSsrColor;
    // 구름 그림자 맵(Renderer 44.5d절 VC4b — 공유 slot CloudShadowSampling과 짝, 볼륨 구름 추적
    // pass와 반투명·물 pass — VC4b3b 정점 표본 — 가 묶는다)이다.
    CloudShadowMapResources cloudShadowMaps;
    // 반투명 위 구름 버퍼(Renderer 44.5f절 VC6h2 — 반투명 pass만 묶는다, 짝 샘플러 bilinear·clamp):
    // (휘도 × 노출 배율, 투과율)과 (앞 깊이 km, 추적 깊이 km)다. VRT Mode 1은 추적 결과, Mode 0은
    // 재구성 결과이고, 구름을 그리지 못한 view는 1×1 (0, 0, 0, 1)·0이다. 머티리얼 정의
    // MATERIAL_CLOUD_FOGGING이 켜진 셰이더만 읽는다.
    GraphTextureParameter<shader::ShaderTexture2D<>> cloudOnTranslucentColor;
    GraphTextureParameter<shader::ShaderTexture2D<>> cloudOnTranslucentDepth;
    // 1/4 장면 깊이 min/max(Renderer 44.5g절 VC8c — RG16Float (min, max) device Z, 정수 Load)다.
    // min/max 추적 CS(VolumetricCloudTraceMinMaxCompute)만 묶는다.
    GraphTextureParameter<shader::ShaderTexture2D<>> cloudSceneDepthMinMax;
    // 빈 공간 건너뛰기 앞 깊이(Renderer 44.5h절 VC7a — R16Float 32 × 32 km, 정수 Load)다. 추적 CS
    // 둘이 머티리얼에 빈 공간 건너뛰기 출력이 있을 때 읽는다(끄면 1 × 1 검정 — 0이라 건너뛰지
    // 않는다).
    GraphTextureParameter<shader::ShaderTexture2D<float>> cloudStartTracingDistance;
    // 추적 안 지역 안개 볼륨(Renderer 44.5g절 VC8d — UE FCloudLocalFogVolume): view의 지역 안개
    // 볼륨 값(머리 float4 다섯 + 볼륨마다 일곱)과 tile 목록이다. 추적 CS 둘만 묶는다(이름 표가
    // skin·morph slot 4·5를 이 둘로 바꾼다 — 추적 CS는 정점 입력이 없다).
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderFloat4>> cloudLocalFogVolumeData;
    GraphBufferSrvParameter<shader::ShaderBuffer<uint32>> cloudLocalFogVolumeTiles;
    // 이종 볼륨 광원 번호 목록(Renderer 47.5b절 HV2 — view 광원 데이터 번호, 볼륨마다 offset·수는
    // HeterogeneousVolume 상수)이다. 단일 산란 CS만 묶는다(이름 테이블이 skin slot 4를 이것으로
    // 바꾼다).
    GraphBufferSrvParameter<shader::ShaderBuffer<uint32>> heterogeneousVolumeLights;
    // 이종 볼륨 조명 캐시(Renderer 47.5c절 HV3 — RGBA16Float 3D, 방식 2는 입사 × 노출 전 배율, 방식
    // 1은 광원 투과율, 정수 Load 삼선형)다. 단일 산란 CS만 묶는다(캐시를 쓰지 않으면 셰이더가 읽지
    // 않는 1×1×1).
    GraphTextureParameter<shader::ShaderTexture3D<>> heterogeneousVolumeLightingCache;
    // 이종 볼륨이 스스로 가리는 간접광의 비율(Renderer 47.5h절 HV4 — RGBA16Float 3D의 r, 정수 Load
    // 삼선형)이다. 단일 산란·조명 캐시 CS만 묶는다(가림이 없으면 읽지 않는 1×1×1).
    GraphTextureParameter<shader::ShaderTexture3D<>> heterogeneousVolumeAmbientOcclusion;
    // 이종 볼륨 Beer 그림자 맵 배열(Renderer 47.5e절 HV6a — RGBA16Float 또는 RGBA32Float, 층마다 맵
    // 하나, 짝 샘플러 bilinear clamp)이다. 반투명 pass와 이종 볼륨 단일 산란·캐시 CS(자기 그림자 —
    // 47.5e절 HV6b)가 묶어 읽는다(광원 칸 10.y ≥ 0인 광원 — 맵이 없는 view는 1×1×1 0).
    GraphTextureParameter<shader::ShaderTexture2DArray<>> heterogeneousVolumeShadowMaps;
    // 이종 볼륨 AVSM 버퍼(47.5e절 HV6b — R32Uint, indirection 4·r²·Σn 뒤 표본 r²·Σn·S)다. Beer
    // 맵과 같은 소비처가 버퍼 view slot 7(HeterogeneousVolumeShadowAvsmName)로 읽는다(AVSM 맵이
    // 없는 view는 원소 넷 0).
    GraphBufferSrvParameter<shader::ShaderBuffer<uint32>> heterogeneousVolumeShadowAvsm;
    // 이종 볼륨 preshading의 구운 소멸·발광·albedo(Renderer 47.5f절 HV7a — 3D, 굽기 형식, mip 하나,
    // 짝 샘플러 bilinear clamp)다. preshaded 조명 캐시·단일 산란 엔진 CS만 읽는다(이종 볼륨 pass의
    // 다른 CS에는 1×1×1 빈 볼륨을 묶는다).
    GraphTextureParameter<shader::ShaderTexture3D<>> heterogeneousVolumePreshadedExtinction;
    GraphTextureParameter<shader::ShaderTexture3D<>> heterogeneousVolumePreshadedEmission;
    GraphTextureParameter<shader::ShaderTexture3D<>> heterogeneousVolumePreshadedAlbedo;
    // 반투명 위 이종 볼륨 휘도(47.5e절 HV6c1 — 업샘플 뒤 휘도 타깃, rgb 휘도 × 노출 전 배율·a
    // 투과율, 짝 샘플러 bilinear clamp)다. 반투명 pass만 묶고 Fog 상수
    // heterogeneousVolumeOnTranslucent.y가 0이면 읽지 않는다(그리지 않은 view는 1×1 검정).
    GraphTextureParameter<shader::ShaderTexture2D<>> heterogeneousVolumeOnTranslucentRadiance;
    // 반투명 조명 볼륨 voxel 표지의 furthest HZB(Renderer 52.11절 TLV5b2 — 그 view의 최종 HZB, 정수
    // Load로 point clamp 표본, UE FurthestHZBTexture)다. 표지 pass만 묶는다(HZB가 없는 capture face
    // view는 HZB 시험 끔과 1 × 1 자리).
    GraphTextureParameter<shader::ShaderTexture2D<float>> translucencyVolumeMarkHzb;
    // 반투명 조명 볼륨 넷(Renderer 52.12절 TLV6a — 그 view의 최종 볼륨, bilinear clamp, 볼륨이 없는
    // view는 검정 1³)이다. 볼륨 조명 투명 pass(TranslucentVolumeVertex·Pixel)만 묶어 읽는다(HLSL
    // 이름 translucencyLightingVolume_ambientInner 등).
    TranslucencyLightingVolumeResources translucencyLightingVolume;
    // 물체별 반투명 그림자 atlas(Renderer 52.12절 TLV6c3·c4)다. 볼륨 조명 투명 pass(self-shadow)와
    // Forward+ 불투명 pass(불투명 받기 — OpenGL ES 형식 밖)가 묶어 읽는다(HLSL 이름
    // translucentShadow_atlas).
    TranslucentShadowResources translucentShadow;
    // 후처리 머티리얼 입력(Renderer 51.9.6절 PP6c — PostMaterialPixel만 묶어 읽는다)이다.
    PostMaterialResources postMaterial;
    // 구운 라이트맵의 texel 상태(Ignis 14.19.6절 — 보기 모드 Lightmap Density·LightmapTexels의
    // pass만 묶는다, RenderLightmapTexelTable의 배치)다.
    GraphBufferSrvParameter<shader::ShaderBuffer<uint32>> lightmapTexelMarks;
    // 광선 추적 장면의 움직이는 정점, 불투명도 테이블, 히트의 표면(Docs/Design/RayScene 4.7·8.2·
    // 8.3절)이다: 메시의 정점 버퍼(raw)와 dispatch 레코드(Shared/RaySceneLayout.h), index
    // 버퍼(raw), 히트 기록(raw)과 묶음 목록(raw). RayVertexDeformCompute, RayOpacityCompute,
    // RayHitSurfaceCompute만 묶는다(이름 테이블이 Forward+ 광원 slot 둘과 간접광 볼륨 slot 셋을
    // 이것으로 바꾼다).
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> rayDeformVertices;
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderUint4>> rayDeformRecords;
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> rayDeformIndices;
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> rayHits;
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> rayHitLists;
    // 경로가 걷는 볼륨의 자료, 이질 볼륨의 격자, 구름 맵, 적응 표본의 통계(Docs/Design/RayScene
    // 13.9절)다. 이름과 뜻은 PathTracingParameters와 같고, 구름 머티리얼의
    // PathTracingCloud*Compute만 묶는다.
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> pathTracingVolumes;
    GraphBufferSrvParameter<shader::ShaderBuffer<uint32>> pathTracingGridTop;
    GraphBufferSrvParameter<shader::ShaderBuffer<uint32>> pathTracingGridIndirection;
    GraphBufferSrvParameter<shader::ShaderBuffer<uint32>> pathTracingGridDensest;
    GraphBufferSrvParameter<shader::ShaderBuffer<uint32>> pathTracingGridExtinction;
    GraphBufferSrvParameter<shader::ShaderBuffer<uint32>> pathTracingGridScattering;
    GraphBufferSrvParameter<shader::ShaderBuffer<uint32>> pathTracingGridEmission;
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> pathTracingCloudMap;
    GraphTextureParameter<shader::ShaderTexture2D<>> pathTracingHistoryStats;
};

// Forward+ screen-space 반사 상수 slot `ForwardScreenSpaceReflections`다(Renderer 34.2절 RS10d — UE
// 모바일 base pass SSR 상수 MobileSSR.cpp:78–138, view마다 블록 하나, HLSL 이름은 멤버 이름
// 그대로).
ROCKS_SHADER_PARAMETERS(Name = "ForwardScreenSpaceReflections")
struct alignas(16) ForwardScreenSpaceReflectionConstants {
    // 현재 jitter 없는 clip → 이전 jitter 없는 clip(행 벡터 p·M)이다.
    shader::ShaderFloat4x4 forwardSsrClipToPrevClip;
    // 이전 화면 → 추적 색 UV(UE PrevScreenPositionScaleBias)와 그 bilinear 자르기 min·max(UE
    // PrevSceneColorBilinearUVMinMax)다.
    shader::ShaderFloat4 forwardSsrPrevScaleBias;
    shader::ShaderFloat4 forwardSsrPrevUvMinMax;
    // viewport UV → HZB UV 배율 x·y와 그 역(UE HZBUvFactorAndInvFactor)이다.
    shader::ShaderFloat4 forwardSsrHzbUvFactor;
    // (세기 — 0이면 끔, 1/이전 preExposure, roughness 한계 Z, fade 배율 W = 2/Z)다.
    shader::ShaderFloat4 forwardSsrIntensity;
    // (noise 번호 — 시간 AA면 프레임 mod 32, 아니면 0, 0, 0, 0)이다.
    shader::ShaderUint4 forwardSsrControl;
};

// Deferred 조명 pass 파라미터 구조체다(Renderer 25.4절 RS2b — 엔진 타입 DeferredLightingPixel).
// 텍스처는 Load로 읽는다(짝 샘플러는 셰이더가 쓰지 않아 묶이지 않는다). 광원 자원은 Forward+와 같은
// 구조체라 HLSL 이름(forwardLight_lightData·forwardLight_lightGrid)도 같다.
ROCKS_SHADER_PARAMETERS(Name = "DeferredLighting")
struct alignas(16) DeferredLightingParameters {
    // 장면 깊이(reversed-Z — 0이면 하늘)다.
    GraphTextureParameter<shader::ShaderTexture2D<float>> sceneDepth;
    // GBuffer A·B·C(Renderer/GBufferEncoding.h 배치)다.
    GraphTextureParameter<shader::ShaderTexture2D<>> gbufferA;
    GraphTextureParameter<shader::ShaderTexture2D<>> gbufferB;
    GraphTextureParameter<shader::ShaderTexture2D<>> gbufferC;
    // GBuffer D(RGBA8Unorm — Renderer 32.3절 RS9a1, D를 쓰는 그리기가 없는 view는 1×1 0 텍스처)다.
    GraphTextureParameter<shader::ShaderTexture2DArray<>> gbufferD;
    // 화면 AO(R — Renderer 30.4절 RS7c1, 꺼지면 1×1 흰 텍스처)다.
    GraphTextureParameter<shader::ShaderTexture2D<>> screenAmbientOcclusion;
    // screen-space 반사(34.2절 RS10b — 반사 합성 PS만 읽는다, 없으면 1×1 0)다.
    GraphTextureParameter<shader::ShaderTexture2D<>> screenSpaceReflections;
    // voxel 반사(36.4d절 VC6 — RGBA16Float premultiplied, 모드 2가 아니면 1×1 0)다. 반사 합성 PS가
    // SSR 뒤 층으로 얹는다.
    GraphTextureParameter<shader::ShaderTexture2D<>> screenVoxelSpecular;
    ForwardLightResources forwardLight;
    // 대기 광원 0·1의 구름 그림자 맵(44.5d절 VC4b3 — 직접광 PS가 directional 기여에 곱한다, 없으면
    // 1×1 검정)이다.
    CloudShadowMapResources cloudShadowMaps;
    // 이종 볼륨 Beer 그림자 맵 배열(47.5e절 HV6a — 직접광 PS가 광원 칸 10.y ≥ 0인 광원 기여에
    // 곱한다, 짝 샘플러 bilinear clamp, 맵이 없는 view는 1×1×1 0)이다.
    GraphTextureParameter<shader::ShaderTexture2DArray<>> heterogeneousVolumeShadowMaps;
    // 이종 볼륨 AVSM 버퍼(47.5e절 HV6b — 직접광 PS, 버퍼 view slot 2, AVSM 맵이 없는 view는
    // 원소 넷 0)다.
    GraphBufferSrvParameter<shader::ShaderBuffer<uint32>> heterogeneousVolumeShadowAvsm;
    // 물체별 반투명 그림자 atlas(Renderer 52.12절 TLV6c4 — 직접광 PS가 그림자 광원의 표면 그림자에
    // 건다, 짝 샘플러 bilinear clamp, 그림자가 없는 프레임은 빈 atlas)다.
    TranslucentShadowResources translucentShadow;
    // 광선 추적 그림자 마스크(RG16Float 배열 — Docs/Design/RayScene 7.2절)다. 하드웨어 광선 추적이
    // 있는 형식의 직접광 PS만 Load로 읽는다. 마스크가 없는 프레임은 1×1×1이다.
    GraphTextureParameter<shader::ShaderTexture2DArray<shader::ShaderFloat2>> rayShadowMask;
    // 가상 그림자의 화면 마스크다(Docs/Design/VirtualShadows 6.1절): 방향광마다 층 하나(R16Float)와
    // 지역 광원 열여섯의 4 bit 값(RGBA16Uint). 풀을 읽는 형식의 직접광 PS만 Load로 읽는다. 없는
    // 프레임은 비우고, 장치가 대신 묶는 1×1이면 셰이더가 읽지 않는다.
    GraphTextureParameter<shader::ShaderTexture2DArray<float>> virtualShadowDirectionalMask;
    GraphTextureParameter<shader::ShaderTexture2D<shader::ShaderUint4>> virtualShadowLocalMask;
    // 다층 표면 화소 데이터의 단어 배열(LayeredSurface 8.7절)이다. closure 조명 PS
    // (LayeredClosureLightingPixel·LayeredClosureReflectionPixel)만 읽고, 다른 진입점에서는 비운다.
    GraphTextureParameter<shader::ShaderTexture2DArray<uint32>> layeredSurface;
};

// 물 반사 합성 pass 파라미터 구조체다(Renderer 32.13절 RS9d3c — 엔진 타입
// SingleLayerWaterCompositePixel, UE SingleLayerWaterComposite.usf). 모두 Load로 읽는다.
ROCKS_SHADER_PARAMETERS(Name = "SingleLayerWaterComposite")
struct alignas(16) SingleLayerWaterCompositeParameters {
    // 물까지 그린 장면 깊이(reversed-Z)다.
    GraphTextureParameter<shader::ShaderTexture2D<float>> sceneDepth;
    // 물 없는 장면 깊이(R32Float — 물 pass 앞 복사본)다.
    GraphTextureParameter<shader::ShaderTexture2D<float>> sceneDepthWithoutWater;
    // GBuffer A·B·C(물 pass가 쓴 물 픽셀 — 모델 SingleLayerWater)다.
    GraphTextureParameter<shader::ShaderTexture2D<>> gbufferA;
    GraphTextureParameter<shader::ShaderTexture2D<>> gbufferB;
    GraphTextureParameter<shader::ShaderTexture2D<>> gbufferC;
    // 수면의 screen-space 반사(32.13.5절 RS9d3d — rgb preExposure 곱, a는 덮는 비율)다. SSR이 없는
    // view는 1×1 0이다.
    GraphTextureParameter<shader::ShaderTexture2D<>> screenSpaceReflections;
    ForwardLightResources forwardLight;
};

// SubsurfaceProfile 재합성 PS의 draw 상수다(48 byte, Renderer 32.8.5절 RS9b3c — 셰이더는
// SubsurfaceRecombine.<멤버>). Renderer SubsurfaceRecombineGpu가 채운다.
ROCKS_SHADER_PARAMETERS(Name = "SubsurfaceRecombine", RootConstants)
struct alignas(16) SubsurfaceRecombineConstants {
    // SubpassTwo viewport bilinear UV(min x·y, max x·y — UE
    // SubsurfaceInput1_UVViewportBilinearMin·Max)다. Bypass는 0이다.
    shader::ShaderFloat4 scatterBilinear;
    // (1 ÷ 산란 extent x·y, SSSScaleX, 0)이다. Bypass는 0이다.
    shader::ShaderFloat4 scatterExtent;
    // (모드 SubsurfaceRecombineMode*, 0, 0, 0)이다.
    shader::ShaderUint4 controls;
};

// SubsurfaceProfile 재합성 pass 파라미터 구조체다(Renderer 32.6.13절 RS9b2b·32.8.5절 RS9b3c —
// 엔진 타입 SubsurfaceRecombinePixel). 장면 해상도 텍스처는 Load로 읽고(같은 extent — 짝 샘플러는
// 묶이지 않는다), 산란 결과(subsurfaceScatter — SubpassTwo)는 짝 샘플러(bilinear, Border — UE
// BilinearBorderSampler)로 읽는다. Bypass는 subsurfaceScatter 자리에 입력 SceneColor를 묶고 읽지
// 않는다.
ROCKS_SHADER_PARAMETERS(Name = "SubsurfaceRecombineResources")
struct alignas(16) SubsurfaceRecombineParameters {
    // Deferred 조명 pass 뒤 SceneColor(rgb 조명 × preExposure, a = 산란 휘도 × preExposure)다.
    GraphTextureParameter<shader::ShaderTexture2D<>> sceneColorInput;
    // GBuffer B(shading model)·C(저장 base color)·D(r profile, a opacity —
    // Renderer/GBufferEncoding.h 배치)다.
    GraphTextureParameter<shader::ShaderTexture2D<>> gbufferB;
    GraphTextureParameter<shader::ShaderTexture2D<>> gbufferC;
    GraphTextureParameter<shader::ShaderTexture2DArray<>> gbufferD;
    // 장면 깊이(reversed-Z — HalfRes LerpFactor의 선형 깊이)와 profile atlas(Tint·커널)다.
    GraphTextureParameter<shader::ShaderTexture2D<float>> sceneDepth;
    GraphTextureParameter<shader::ShaderTexture2D<>> subsurfaceProfileAtlas;
    GraphTextureParameter<shader::ShaderTexture2D<>> subsurfaceScatter;
};

// 화면 공간 산란 타일 분류 CS 둘의 dispatch별 상수다(80 byte, Renderer 32.8.3절 RS9b3a — 셰이더는
// SubsurfaceTile.<멤버>). Renderer SubsurfaceTilesGpu가 채운다.
ROCKS_SHADER_PARAMETERS(Name = "SubsurfaceTile", RootConstants)
struct alignas(16) SubsurfaceTileConstants {
    // 산란 viewport(min x·y, max x·y — 픽셀)다.
    shader::ShaderInt4 outputRect;
    // (1 ÷ 산란 extent x·y, 산란 extent x·y)다.
    shader::ShaderFloat4 outputExtents;
    // (1 ÷ 장면 extent x·y, 장면 view 사각형 끝 bilinear UV x·y)다.
    shader::ShaderFloat4 sceneExtents;
    // (SSSScaleX, passthrough 문턱, HalfRes 1·FullRes 0, 0)다.
    shader::ShaderFloat4 controls;
    // (타일 차원 x·y, 타일 수, 0)이다(멤버 이름은 GLSL 예약어를 피한다 — output 등).
    shader::ShaderUint4 tileGrid;
};

// 화면 공간 산란 타일 분류 CS 둘의 자원이다(Renderer 32.8.3절 RS9b3a). mark는 깊이·GBuffer
// B·D·profile atlas를 읽어 tileFlags에 쓰고, list는 tileFlagsInput을 읽어 tileLists(종류 × 타일
// 수)· tileCounts(종류 5칸)·tileDispatch(종류마다 간접 dispatch 인자 x·y·z — R32Uint)에 쓴다.
ROCKS_SHADER_PARAMETERS(Name = "SubsurfaceTileResources")
struct alignas(16) SubsurfaceTileParameters {
    GraphTextureParameter<shader::ShaderTexture2D<float>> sceneDepth;
    GraphTextureParameter<shader::ShaderTexture2D<>> gbufferB;
    GraphTextureParameter<shader::ShaderTexture2DArray<>> gbufferD;
    GraphTextureParameter<shader::ShaderTexture2D<>> subsurfaceProfileAtlas;
    GraphBufferSrvParameter<shader::ShaderBuffer<uint32>> tileFlagsInput;
    // 종류 목록 CS(SubsurfaceTileTypeListCompute — 32.9절 RS9b4)가 읽는 타일 종류 OR(Burley setup이
    // 쓴다)다.
    GraphBufferSrvParameter<shader::ShaderBuffer<uint32>> tileTypeFlagsInput;
    GraphBufferUavParameter<shader::ShaderRWBuffer<uint32, shader::ShaderImageR32ui>> tileFlags;
    GraphBufferUavParameter<shader::ShaderRWBuffer<uint32, shader::ShaderImageR32ui>> tileLists;
    GraphBufferUavParameter<shader::ShaderRWBuffer<uint32, shader::ShaderImageR32ui>> tileCounts;
    GraphBufferUavParameter<shader::ShaderRWBuffer<uint32, shader::ShaderImageR32ui>> tileDispatch;
};

// 화면 공간 산란 setup·분리형 CS 둘의 dispatch별 상수다(96 byte, Renderer 32.8.4절 RS9b3b —
// 셰이더는 SubsurfaceSeparable.<멤버>). Renderer SubsurfaceSeparableGpu가 채운다.
ROCKS_SHADER_PARAMETERS(Name = "SubsurfaceSeparable", RootConstants)
struct alignas(16) SubsurfaceSeparableConstants {
    // 산란 viewport(min x·y, max x·y — 픽셀)다.
    shader::ShaderInt4 outputRect;
    // (1 ÷ 산란 extent x·y, 산란 extent x·y)다.
    shader::ShaderFloat4 outputExtents;
    // setup: (1 ÷ 장면 extent x·y, 장면 view 사각형 끝 bilinear UV x·y)다.
    shader::ShaderFloat4 sceneExtents;
    // 분리형: 입력(산란 텍스처) viewport bilinear UV(min x·y, max x·y — UE
    // UVViewportBilinearMin·Max)다.
    shader::ShaderFloat4 inputBilinear;
    // 분리형: (방향 UV x·y, SSSScaleX, SSSScaleZ)다.
    shader::ShaderFloat4 kernelStep;
    // (목록 시작 원소 — 종류 × 타일 수, 마커 SubsurfaceSeparableFlag*, 커널 열 시작, 커널 표본
    // 수)다.
    shader::ShaderUint4 controls;
};

// 화면 공간 산란 setup·분리형 CS 둘의 자원이다(Renderer 32.8.4절 RS9b3b — 한 원문이라 구조체 하나,
// CS마다 쓰는 멤버만 묶는다). setup은 장면 색·깊이·GBuffer B를 Load로 읽고, 분리형은
// subsurfaceInput을 짝 샘플러(설정 filter의 bilinear·point, Border)로 읽고 GBuffer B·D·profile
// atlas를 Load로 읽는다. 둘 다 타일 목록(tileList — RS9b3a 목록 버퍼)의 한 종류를 간접 dispatch로
// 돌며 subsurfaceTarget에 쓴다(RGBA16Float).
ROCKS_SHADER_PARAMETERS(Name = "SubsurfaceSeparableResources")
struct alignas(16) SubsurfaceSeparableParameters {
    GraphTextureParameter<shader::ShaderTexture2D<float>> sceneDepth;
    GraphTextureParameter<shader::ShaderTexture2D<>> sceneColorInput;
    GraphTextureParameter<shader::ShaderTexture2D<>> gbufferB;
    GraphTextureParameter<shader::ShaderTexture2DArray<>> gbufferD;
    GraphTextureParameter<shader::ShaderTexture2D<>> subsurfaceProfileAtlas;
    GraphTextureParameter<shader::ShaderTexture2D<>> subsurfaceInput;
    GraphBufferSrvParameter<shader::ShaderBuffer<uint32>> tileList;
    GraphTextureUavParameter<
        shader::ShaderRWTexture2D<shader::ShaderFloat4, shader::ShaderImageRgba16f>>
        subsurfaceTarget;
    // Burley setup(SubsurfaceBurleySetupCompute — 32.9절 RS9b4)만: 타일 종류 OR(타일 수 칸, 비트
    // SubsurfacePixelType*)과 profile id cache(산란 extent, R32Uint)다.
    GraphBufferUavParameter<shader::ShaderRWBuffer<uint32, shader::ShaderImageR32ui>> tileTypeFlags;
    GraphTextureUavParameter<shader::ShaderRWTexture2D<uint32, shader::ShaderImageR32ui>>
        burleyProfileIdTarget;
};

// 화면 공간 산란 Burley AFIS CS 넷의 dispatch별 상수다(128 byte, Renderer 32.9절 RS9b4 — 셰이더는
// SubsurfaceBurley.<멤버>). Renderer SubsurfaceBurleyGpu가 채운다. 산란 viewport UV(UE
// UVViewportMin·Max)는 셰이더가 outputRect × outputExtents.xy로 계산한다(32.9.5절 RS9b4b).
ROCKS_SHADER_PARAMETERS(Name = "SubsurfaceBurley", RootConstants)
struct alignas(16) SubsurfaceBurleyConstants {
    // 산란 viewport(min x·y, max x·y — 픽셀)다. mip CS는 (대상 mip 폭·높이, 원본 mip 폭·높이)다.
    shader::ShaderInt4 outputRect;
    // (1 ÷ 산란 extent x·y, 산란 extent x·y)다.
    shader::ShaderFloat4 outputExtents;
    // 산란 viewport bilinear UV(min x·y, max x·y — UE UVViewportBilinearMin·Max)다.
    shader::ShaderFloat4 inputBilinear;
    // (SSSScaleX, 산란 viewport 폭, jitter 산란 UV x·y — UE BufferUVJitter)다.
    shader::ShaderFloat4 burley;
    // (목록 시작 원소 — 종류 × 타일 수, 마커 SubsurfaceBurleyFlag*, 표본 수 고정값(0이면 history),
    // mip을 쓰는 최소 AFIS 타일 수)다.
    shader::ShaderUint4 controls;
    // 현재 jitter 없는 clip → 이전 clip(UE View.ClipToPrevClip, 행 벡터 p·M — historyReset이면
    // 항등)의 열 0·1·3이다(이전 clip x·y·w).
    shader::ShaderFloat4 prevClipX;
    shader::ShaderFloat4 prevClipY;
    shader::ShaderFloat4 prevClipW;
};

// 화면 공간 산란 Burley AFIS CS 넷의 자원이다(Renderer 32.9절 RS9b4 — 한 원문이라 구조체 하나,
// CS마다 쓰는 멤버만 묶는다). 모두 정수 Load로 읽는다(짝 샘플러는 묶이지 않는다): 장면 GBuffer
// A(법선)·B(shading model)·D(profile·opacity), profile atlas, Setup(burleySetup — PassOne은 mip
// 사슬, mip CS는 원본 mip 하나, PassTwo는 control variate), PassTwo 입력 SubpassOne(burleyInput),
// profile id cache(burleyProfileIds), AFIS 목록(tileList)·개수(tileCounts)다. 쓰기는
// burleyTarget(PassOne SubpassOne·PassTwo SubpassTwo·mip CS 대상 mip), historyTarget(PassTwo 새
// 품질 history), profileIdTarget(cache 지우기)이다. PassOne·PassTwo의 재투영(32.9.5절 RS9b4b)은
// 장면 깊이(device Z)·velocity·직전 품질 history(없으면 1×1 검정 — UE와 같다)를 읽는다.
ROCKS_SHADER_PARAMETERS(Name = "SubsurfaceBurleyResources")
struct alignas(16) SubsurfaceBurleyPassParameters {
    GraphTextureParameter<shader::ShaderTexture2D<float>> sceneDepth;
    GraphTextureParameter<shader::ShaderTexture2D<>> sceneVelocity;
    GraphTextureParameter<shader::ShaderTexture2D<>> burleyHistory;
    GraphTextureParameter<shader::ShaderTexture2D<>> gbufferA;
    GraphTextureParameter<shader::ShaderTexture2D<>> gbufferB;
    GraphTextureParameter<shader::ShaderTexture2DArray<>> gbufferD;
    GraphTextureParameter<shader::ShaderTexture2D<>> subsurfaceProfileAtlas;
    // Setup은 읽기 view다(mip CS가 같은 pass에서 mip k − 1을 읽고 mip k에 쓴다).
    GraphTextureSrvParameter<shader::ShaderTexture2D<>> burleySetup;
    GraphTextureParameter<shader::ShaderTexture2D<>> burleyInput;
    GraphTextureParameter<shader::ShaderTexture2D<uint32>> burleyProfileIds;
    GraphBufferSrvParameter<shader::ShaderBuffer<uint32>> tileList;
    GraphBufferSrvParameter<shader::ShaderBuffer<uint32>> tileCounts;
    GraphTextureUavParameter<
        shader::ShaderRWTexture2D<shader::ShaderFloat4, shader::ShaderImageRgba16f>>
        burleyTarget;
    GraphTextureUavParameter<
        shader::ShaderRWTexture2D<shader::ShaderFloat4, shader::ShaderImageRgba16f>>
        historyTarget;
    GraphTextureUavParameter<shader::ShaderRWTexture2D<uint32, shader::ShaderImageR32ui>>
        profileIdTarget;
};

// height fog pass 파라미터 구조체다(Renderer 28.2절 RS5a — 엔진 타입 HeightFogPixel). 깊이는 Load로
// 읽는다.
ROCKS_SHADER_PARAMETERS(Name = "HeightFog")
struct alignas(16) HeightFogParameters {
    // 장면 깊이(reversed-Z — 0이면 하늘)다.
    GraphTextureParameter<shader::ShaderTexture2D<float>> sceneDepth;
    // 먼 하늘빛 LUT(1×1 RGBA16Float — Renderer 28.8절 RS5g, UE DistantSkyLightLutBufferSRV)다.
    // 대기가 없는 view는 1×1 검정이다. 안개 평가(Fog/HeightFog.rsh)가 Load로 읽는다.
    GraphTextureParameter<shader::ShaderTexture2D<>> skyDistantLightLut;
    // 볼륨 안개 적분 볼륨(RGBA16Float 3D — Renderer 40.5b절 VF2, 꺼지면 1×1×1)이다. Load로 읽는다.
    GraphTextureParameter<shader::ShaderTexture3D<>> volumetricFogIntegrated;
    // 지역 안개 볼륨(Renderer 40.5e절 LFV1): 헤더 float4 넷 + 볼륨마다 일곱(RGBA32Float buffer —
    // PackLocalFogVolumeData), tile 목록(R32Uint buffer — tile마다 수와 번호), sky 조도 SH(forward
    // 광원과 같은 텍스처 — sky light가 없으면 0)다.
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderFloat4>> localFogVolumeData;
    GraphBufferSrvParameter<shader::ShaderBuffer<uint32>> localFogVolumeTiles;
    GraphTextureParameter<shader::ShaderTexture2D<>> localFogVolumeSkyIrradiance;
    // 광선 축 가림(Renderer 40.5g절 LS1b — 다운샘플 RGBA16Float, x가 가림, 없으면 1×1 흰색)이다. 짝
    // 샘플러(bilinear clamp)로 view UV를 반 texel 안쪽으로 잘라 읽고 안개 내산란에 곱한다.
    GraphTextureParameter<shader::ShaderTexture2D<>> lightShaftOcclusion;
};

// height fog pass의 표본별 판 파라미터 구조체다(Renderer 31.9절 RS8b1 — 엔진 타입
// HeightFogMsaaPixel). HLSL 이름은 1표본 판과 같고 깊이가 MSAA다(표본 번호로 Load).
ROCKS_SHADER_PARAMETERS(Name = "HeightFogMsaa")
struct alignas(16) HeightFogMsaaParameters {
    // MSAA 장면 깊이(reversed-Z — 0이면 하늘)다.
    GraphTextureParameter<shader::ShaderTexture2DMS<float>> sceneDepth;
    // 먼 하늘빛 LUT(1×1 RGBA16Float — Renderer 28.8절 RS5g, UE DistantSkyLightLutBufferSRV)다.
    // 대기가 없는 view는 1×1 검정이다. 안개 평가(Fog/HeightFog.rsh)가 Load로 읽는다.
    GraphTextureParameter<shader::ShaderTexture2D<>> skyDistantLightLut;
    // 볼륨 안개 적분 볼륨(1표본 판과 같다)이다.
    GraphTextureParameter<shader::ShaderTexture3D<>> volumetricFogIntegrated;
    // 지역 안개 볼륨(1표본 판과 같다)이다.
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderFloat4>> localFogVolumeData;
    GraphBufferSrvParameter<shader::ShaderBuffer<uint32>> localFogVolumeTiles;
    GraphTextureParameter<shader::ShaderTexture2D<>> localFogVolumeSkyIrradiance;
    // 광선 축 가림(1표본 판과 같다)이다.
    GraphTextureParameter<shader::ShaderTexture2D<>> lightShaftOcclusion;
};

// 광선 축 PS 다섯의 draw 상수다(112 byte, Renderer 40.5g절 LS1b — 셰이더는 LightShaft.<멤버>).
// Renderer LightShaftGpu가 CPU 셰이더 값(Renderer/LightShaft.h LightShaftParameters)으로 채운다.
ROCKS_SHADER_PARAMETERS(Name = "LightShaft", RootConstants)
struct alignas(16) LightShaftConstants {
    // (흐림 원점 xy, 1 ÷ 가림 깊이 범위, bloom 배율)다.
    shader::ShaderFloat4 originAndScales;
    // (종횡비 xy, 역수 zw)다.
    shader::ShaderFloat4 aspectRatio;
    // bilinear 안전 UV 최소(xy)·최대(zw)다.
    shader::ShaderFloat4 uvMinMax;
    // (bloom tint rgb — 선형, bloom 문턱)이다.
    shader::ShaderFloat4 bloomTintAndThreshold;
    // (bloom 최대 밝기, 가림 어둡기, 첫 pass 거리, 흐림 pass 번호)다.
    shader::ShaderFloat4 controls;
    // 장면 view 사각형(min xy, 크기 zw — 픽셀)이다.
    shader::ShaderFloat4 sceneRect;
    // 출력 원점(xy — 픽셀)과 1 ÷ 출력 크기(zw)다.
    shader::ShaderFloat4 outputRect;
};

// 광선 축 PS 다섯의 자원이다(Renderer 40.5g절 LS1b). 장면 깊이(reversed-Z)·장면 색은 Load로, 앞
// pass 결과(lightShaftSource)는 짝 샘플러(bilinear clamp)로 읽는다. pass마다 읽는 것만 묶는다.
ROCKS_SHADER_PARAMETERS(Name = "LightShaftPass")
struct alignas(16) LightShaftPassParameters {
    GraphTextureParameter<shader::ShaderTexture2D<float>> sceneDepth;
    GraphTextureParameter<shader::ShaderTexture2D<>> sceneColor;
    GraphTextureParameter<shader::ShaderTexture2D<>> lightShaftSource;
};

// 볼륨 구름 깊이 축소 PS의 자원이다(Renderer 44.5b절 VC2 — 장면 깊이 reversed-Z, 정수 Load).
// minMaxDepth는 1/2 min/max → 1/4 축소 PS(44.5g절 VC8c — RG16Float (min, max) device Z, 정수
// Load)만 읽고, 장면 깊이를 읽는 두 PS(1/2 checkerboard·1/2 min/max)는 읽지 않는다.
ROCKS_SHADER_PARAMETERS(Name = "VolumetricCloudDepthDownsample")
struct alignas(16) VolumetricCloudDepthDownsampleParameters {
    GraphTextureParameter<shader::ShaderTexture2D<float>> sceneDepth;
    GraphTextureParameter<shader::ShaderTexture2D<>> minMaxDepth;
};

// 볼륨 구름 합성 PS의 자원이다(Renderer 44.5b절 VC2): 장면 깊이(전체 해상도, 정수 Load), 추적
// 결과(휘도·투과율 — 짝 샘플러 bilinear clamp)와 깊이(앞 깊이 km x, 추적 깊이 km y — 정수 Load,
// 늦은 안개의 bilinear 갈래는 짝 샘플러)다. 늦은 안개(44.5f절 VC6b — 공유 slot Fog와 짝)는 height
// fog pass와 같은 먼 하늘빛 LUT·볼륨 안개 적분 볼륨·지역 안개 볼륨 셋을 읽는다(늦은 안개 마커가
// 꺼지면 읽지 않는다). cloudSecondary는 min/max 합성(44.5g절 VC8c — closest 휘도·투과율, 정수
// Load)만 읽고, 깊이는 그때 (앞, 장면, closest, furthest)다. gbufferB(정수 Load)는 Deferred view의
// 물 픽셀 판정(44.5f절 VC6j 개정 515 — 구름 상수 cloudTraceLayout.w 0)만 읽는다.
ROCKS_SHADER_PARAMETERS(Name = "VolumetricCloudCompose")
struct alignas(16) VolumetricCloudComposeParameters {
    GraphTextureParameter<shader::ShaderTexture2D<float>> sceneDepth;
    GraphTextureParameter<shader::ShaderTexture2D<>> gbufferB;
    GraphTextureParameter<shader::ShaderTexture2D<>> cloudColor;
    GraphTextureParameter<shader::ShaderTexture2D<>> cloudDepth;
    GraphTextureParameter<shader::ShaderTexture2D<>> cloudSecondary;
    GraphTextureParameter<shader::ShaderTexture2D<>> skyDistantLightLut;
    GraphTextureParameter<shader::ShaderTexture3D<>> volumetricFogIntegrated;
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderFloat4>> localFogVolumeData;
    GraphBufferSrvParameter<shader::ShaderBuffer<uint32>> localFogVolumeTiles;
    GraphTextureParameter<shader::ShaderTexture2D<>> localFogVolumeSkyIrradiance;
};

// 이종 볼륨 합성 PS의 파라미터 구조체다(Renderer 47.5b절 HV2 — 엔진 타입
// HeterogeneousVolumeComposePixel·HeterogeneousVolumeHoldoutComposePixel): 휘도 타깃(rgb 휘도 ×
// 노출 전 배율, a 투과율 — 정수 Load)과 holdout 타깃(47.5d절 HV5 — R32Float, holdout PS만
// 읽는다)이다. 반투명 합성 카메라 맵(47.5e절 HV6c1 — 합성 PS만, 그리기별 상수 factors.z ≥ 0일
// 때)은 장면 깊이(1표본 reversed-Z) 점의 투과율을 광원 데이터(카메라 기록 — 버퍼 view slot 0)와
// view AVSM 버퍼(slot 1)에서 읽는다(이름 표 HeterogeneousVolumeComposeBindingNames).
ROCKS_SHADER_PARAMETERS(Name = "HeterogeneousVolumeCompose")
struct alignas(16) HeterogeneousVolumeComposeParameters {
    GraphTextureParameter<shader::ShaderTexture2D<>> heterogeneousVolumeRadiance;
    GraphTextureParameter<shader::ShaderTexture2D<float>> heterogeneousVolumeHoldout;
    GraphTextureParameter<shader::ShaderTexture2D<float>> heterogeneousVolumeSceneDepth;
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderFloat4>>
        heterogeneousVolumeComposeLightData;
    GraphBufferSrvParameter<shader::ShaderBuffer<uint32>> heterogeneousVolumeShadowAvsm;
};

// 이종 볼륨 합성 PS의 그리기별 상수다(16 byte, Renderer 47.5d절 HV5 — 셰이더는
// HeterogeneousVolumeComposeRoot.<멤버>). factors = (휘도를 읽는 배율 — 업샘플 뒤 남은 배율,
// holdout을 읽는 배율 — 처음 축소 배율, 카메라 맵 기록 위치 — 없으면 −1(47.5e절 HV6c1), 반투명
// 합성 켬 1/0)이다. view 픽셀 ÷ 배율에서 정수 Load한다. 반투명 합성이 켜져 있으면 투과율은 카메라
// 맵 표본이고 맵이 없으면 1이다(UE 그대로).
ROCKS_SHADER_PARAMETERS(Name = "HeterogeneousVolumeComposeRoot", RootConstants)
struct alignas(16) HeterogeneousVolumeComposeConstants {
    shader::ShaderInt4 factors;
};

// 이종 볼륨 업샘플·필터 CS의 파라미터 구조체다(Renderer 47.5d절 HV5 — 엔진 타입
// HeterogeneousVolumeUpsampleCompute·HeterogeneousVolumeFilterCompute): 원본(정수 Load)과
// 대상(RGBA16Float — 휘도 타깃과 같은 형식)이다.
ROCKS_SHADER_PARAMETERS(Name = "HeterogeneousVolumeUpsample")
struct alignas(16) HeterogeneousVolumeUpsampleParameters {
    GraphTextureParameter<shader::ShaderTexture2D<>> heterogeneousVolumeUpsampleSource;
    GraphTextureUavParameter<
        shader::ShaderRWTexture2D<shader::ShaderFloat4, shader::ShaderImageRgba16f>>
        heterogeneousVolumeUpsampleTarget;
};

// 업샘플·필터 CS의 dispatch별 상수다(48 byte — 셰이더는 HeterogeneousVolumeUpsampleRoot.<멤버>).
// rect = (업샘플 사각형 min x·y, 크기 x·y — UE UpsampledViewRectMin·UpsampledViewRect),
// controls = (이번 배율 i, 방식 — 업샘플 1 최근접·2 bilinear, 필터 1 bilateral·2 Gaussian 3×3·3
// Gaussian 5×5, bilateral 폭, 0), extent = (대상 폭, 높이 — UE UpsampledResolution, 원본 폭,
// 높이)다.
ROCKS_SHADER_PARAMETERS(Name = "HeterogeneousVolumeUpsampleRoot", RootConstants)
struct alignas(16) HeterogeneousVolumeUpsampleConstants {
    shader::ShaderInt4 rect;
    shader::ShaderInt4 controls;
    shader::ShaderInt4 extent;
};

// 이종 볼륨 AVSM 합치기·압축·Beer 변환 CS의 자원이다(Renderer 47.5e절 HV6b·HV6c1 — 엔진 타입
// HeterogeneousVolumeAvsmCombineCompute·HeterogeneousVolumeAvsmCompressCompute·
// HeterogeneousVolumeBeerToAvsmCompute). 합치기는 list 둘(input 0·1 — 원소 2·r²·n·M)을 읽어 새
// list(output)에, 압축은 list 하나(input 0)를 읽어 view AVSM 버퍼(output)에 쓴다. 모두
// R32Uint다. Beer 변환은 Beer 카메라 텍스처(RGBA16Float (T₀, T₁, τ₀, τ₁) — 정수 Load)를 읽어 view
// AVSM 버퍼의 카메라 구역에 쓴다.
ROCKS_SHADER_PARAMETERS(Name = "HeterogeneousVolumeAvsm")
struct alignas(16) HeterogeneousVolumeAvsmParameters {
    GraphBufferSrvParameter<shader::ShaderBuffer<uint32>> heterogeneousVolumeAvsmListInput0;
    GraphBufferSrvParameter<shader::ShaderBuffer<uint32>> heterogeneousVolumeAvsmListInput1;
    GraphBufferUavParameter<shader::ShaderRWBuffer<uint32, shader::ShaderImageR32ui>>
        heterogeneousVolumeAvsmOutput;
    GraphTextureParameter<shader::ShaderTexture2D<>> heterogeneousVolumeBeerCameraInput;
};

// AVSM 합치기·압축·Beer 변환 CS의 dispatch별 상수다(32 byte — 셰이더는
// HeterogeneousVolumeAvsmRoot.<멤버>). avsmMap = (폭 w, 높이 h, 면 수 n, 노드 수 M),
// avsmControl = (압축 0/1, indirection 시작 원소, 표본 시작 원소, Beer 텍셀 offset x | y <<
// 16)이다. 광원 맵은 (r, r, n, M)과 (압축, 4·r²·s, 4·r²·Σn + r²·s·S, 0), 카메라 맵은 (w, h, 1, 2)와
// (0, R, R + 4·w·h, offset)이다(s 맵 면 칸 시작, Σn view 면 칸 수, R 카메라 구역 시작 — 47.5e절).
ROCKS_SHADER_PARAMETERS(Name = "HeterogeneousVolumeAvsmRoot", RootConstants)
struct alignas(16) HeterogeneousVolumeAvsmConstants {
    shader::ShaderUint4 avsmMap;
    shader::ShaderUint4 avsmControl;
};

// 이종 볼륨 voxel 격자 만들기 CS의 자원이다(Renderer 47.5f절 HV7b1 — 엔진 타입
// HeterogeneousVolumeVoxelGridVoxelSizeCompute·…AllocateCompute·…RasterTilesCompute·
// …IndirectArgsCompute). table은 view·볼륨 테이블(float4 — view마다 일곱, 볼륨마다 둘), 나머지는
// R32Uint 쓰기 buffer다: top(N), indirection(N·64), indirection 할당자(2), raster tile(2·tile
// 상한), tile 할당자(1), 간접 인자(3)다.
ROCKS_SHADER_PARAMETERS(Name = "HeterogeneousVolumeVoxelGrid")
struct alignas(16) HeterogeneousVolumeVoxelGridParameters {
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderFloat4>>
        heterogeneousVolumeGridTable;
    GraphBufferUavParameter<shader::ShaderRWBuffer<uint32, shader::ShaderImageR32ui>>
        heterogeneousVolumeGridTop;
    GraphBufferUavParameter<shader::ShaderRWBuffer<uint32, shader::ShaderImageR32ui>>
        heterogeneousVolumeGridIndirection;
    GraphBufferUavParameter<shader::ShaderRWBuffer<uint32, shader::ShaderImageR32ui>>
        heterogeneousVolumeGridIndirectionAllocator;
    GraphBufferUavParameter<shader::ShaderRWBuffer<uint32, shader::ShaderImageR32ui>>
        heterogeneousVolumeGridRasterTiles;
    GraphBufferUavParameter<shader::ShaderRWBuffer<uint32, shader::ShaderImageR32ui>>
        heterogeneousVolumeGridRasterTileAllocator;
    GraphBufferUavParameter<shader::ShaderRWBuffer<uint32, shader::ShaderImageR32ui>>
        heterogeneousVolumeGridIndirectArgs;
};

// 격자 만들기 CS의 dispatch별 상수다(96 byte — 셰이더는 HeterogeneousVolumeVoxelGridRoot.<멤버>).
// 위치는 격자 공간(world − 격자 원점 O)이다: gridMin = (격자 min − O, 0), gridSize = (2E, 0),
// gridTop = (R_top xyz, N), gridCounts = (view 수, 볼륨 수, bottom 해상도, indirection 0/1),
// gridRates = (frustum 안 rate, 밖 rate, 안 최소 voxel, 밖 최소 voxel), gridLimits = (indirection
// 원소 수, raster tile 상한, 장치 dispatch 축 상한 x, y)다.
ROCKS_SHADER_PARAMETERS(Name = "HeterogeneousVolumeVoxelGridRoot", RootConstants)
struct alignas(16) HeterogeneousVolumeVoxelGridConstants {
    shader::ShaderFloat4 gridMin;
    shader::ShaderFloat4 gridSize;
    shader::ShaderUint4 gridTop;
    shader::ShaderUint4 gridCounts;
    shader::ShaderFloat4 gridRates;
    shader::ShaderUint4 gridLimits;
};

// 격자 광원·카메라 맵 CS의 자원이다(Renderer 47.5f절 HV7b1 — 엔진 타입
// HeterogeneousVolumeVoxelGridShadowMapCompute). shadowData는 기록이 붙은 view 광원 데이터(float4),
// top·indirection·extinction은 격자 buffer(R32Uint — 그림자는 소멸만 읽는다), blueNoise는 파란
// 잡음(RenderBase 11.6절 — 정수 Load), list는 맵 list(R32Uint, 원소 2·w·h·n·M)다.
ROCKS_SHADER_PARAMETERS(Name = "HeterogeneousVolumeVoxelGridShadow")
struct alignas(16) HeterogeneousVolumeVoxelGridShadowParameters {
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderFloat4>>
        heterogeneousVolumeGridShadowData;
    GraphBufferSrvParameter<shader::ShaderBuffer<uint32>> heterogeneousVolumeGridTopInput;
    GraphBufferSrvParameter<shader::ShaderBuffer<uint32>> heterogeneousVolumeGridIndirectionInput;
    GraphBufferSrvParameter<shader::ShaderBuffer<uint32>> heterogeneousVolumeGridExtinctionInput;
    GraphTextureParameter<shader::ShaderTexture2D<float>> heterogeneousVolumeGridBlueNoise;
    GraphBufferUavParameter<shader::ShaderRWBuffer<uint32, shader::ShaderImageR32ui>>
        heterogeneousVolumeGridShadowList;
};

// 격자 광원·카메라 맵 CS의 dispatch별 상수다(96 byte — 셰이더는
// HeterogeneousVolumeVoxelGridShadowRoot.<멤버>). shadowGridMin = (격자 min — 그 view translated,
// step Δ), shadowGridSize = (2E, 최대 step 수), shadowGridTop = (R_top xyz, bottom 해상도 |
// indirection << 8), shadowGridControl = (기록 위치, jitter 0/1, 압축 0/1, frameIndexMod8),
// shadowGridError = (절대 오차 문턱, 상대 오차 문턱, 카메라 최대 추적 거리, 0), shadowGridJitter =
// (TAA jitter xy — 픽셀, 0, 0)다.
ROCKS_SHADER_PARAMETERS(Name = "HeterogeneousVolumeVoxelGridShadowRoot", RootConstants)
struct alignas(16) HeterogeneousVolumeVoxelGridShadowConstants {
    shader::ShaderFloat4 shadowGridMin;
    shader::ShaderFloat4 shadowGridSize;
    shader::ShaderUint4 shadowGridTop;
    shader::ShaderUint4 shadowGridControl;
    shader::ShaderFloat4 shadowGridError;
    shader::ShaderFloat4 shadowGridJitter;
};

// majorant 격자 CS의 자원이다(Renderer 47.5f절 HV7b2 — 엔진 타입
// HeterogeneousVolumeVoxelGridMajorantCompute·…MajorantDownsampleCompute·…MajorantCopyCompute).
// top·indirection·extinction은 격자 buffer(R32Uint — 읽기), input은 줄이기·복사가 읽는 앞 단계
// 결과(R32Uint, 원소 2·칸), output은 쓰는 단계 결과(R32Uint 쓰기, 원소 2·칸 — [0] = 0, [1] = asuint
// σ̄)다.
ROCKS_SHADER_PARAMETERS(Name = "HeterogeneousVolumeVoxelGridMajorant")
struct alignas(16) HeterogeneousVolumeVoxelGridMajorantParameters {
    GraphBufferSrvParameter<shader::ShaderBuffer<uint32>> heterogeneousVolumeMajorantTop;
    GraphBufferSrvParameter<shader::ShaderBuffer<uint32>> heterogeneousVolumeMajorantIndirection;
    GraphBufferSrvParameter<shader::ShaderBuffer<uint32>> heterogeneousVolumeMajorantExtinction;
    GraphBufferSrvParameter<shader::ShaderBuffer<uint32>> heterogeneousVolumeMajorantInput;
    GraphBufferUavParameter<shader::ShaderRWBuffer<uint32, shader::ShaderImageR32ui>>
        heterogeneousVolumeMajorantOutput;
};

// majorant 격자 CS의 dispatch별 상수다(32 byte — 셰이더는
// HeterogeneousVolumeVoxelGridMajorantRoot.<멤버>). majorantInput = (입력 해상도 xyz, indirection
// 0/1), majorantOutput = (출력 해상도 xyz, 0)이다.
ROCKS_SHADER_PARAMETERS(Name = "HeterogeneousVolumeVoxelGridMajorantRoot", RootConstants)
struct alignas(16) HeterogeneousVolumeVoxelGridMajorantConstants {
    shader::ShaderUint4 majorantInput;
    shader::ShaderUint4 majorantOutput;
};

// 격자 디버그 보기 CS의 자원이다(Renderer 47.5f절 HV7b2 — 엔진 타입
// HeterogeneousVolumeVoxelGridDebugCompute). depth는 장면 깊이, top·indirection·소멸·발광·산란은
// 격자 buffer(R32Uint — 읽기), majorant는 majorant 격자(R32Uint, 원소 2·칸 — 꺼지면 둘), output은
// 볼륨 radiance target(RGBA16Float 쓰기 — (radiance, Luminance(T)))이다.
ROCKS_SHADER_PARAMETERS(Name = "HeterogeneousVolumeVoxelGridDebug")
struct alignas(16) HeterogeneousVolumeVoxelGridDebugParameters {
    GraphTextureParameter<shader::ShaderTexture2D<float>> heterogeneousVolumeGridDebugDepth;
    GraphBufferSrvParameter<shader::ShaderBuffer<uint32>> heterogeneousVolumeGridDebugTop;
    GraphBufferSrvParameter<shader::ShaderBuffer<uint32>> heterogeneousVolumeGridDebugIndirection;
    GraphBufferSrvParameter<shader::ShaderBuffer<uint32>> heterogeneousVolumeGridDebugExtinction;
    GraphBufferSrvParameter<shader::ShaderBuffer<uint32>> heterogeneousVolumeGridDebugEmission;
    GraphBufferSrvParameter<shader::ShaderBuffer<uint32>> heterogeneousVolumeGridDebugScattering;
    GraphBufferSrvParameter<shader::ShaderBuffer<uint32>> heterogeneousVolumeGridDebugMajorant;
    GraphTextureUavParameter<
        shader::ShaderRWTexture2D<shader::ShaderFloat4, shader::ShaderImageRgba16f>>
        heterogeneousVolumeGridDebugOutput;
};

// 격자 디버그 보기 CS의 dispatch별 상수다(64 byte — 셰이더는
// HeterogeneousVolumeVoxelGridDebugRoot.<멤버>). debugGridMin = (격자 min — translated, 최대 추적
// 거리), debugGridSize = (2E, 0), debugGridTop = (R_top xyz, bottom 해상도 | indirection << 8),
// debugControl = (모드, 해상도 배율 f, majorant 칸 수, stateFrameIndex)다.
ROCKS_SHADER_PARAMETERS(Name = "HeterogeneousVolumeVoxelGridDebugRoot", RootConstants)
struct alignas(16) HeterogeneousVolumeVoxelGridDebugConstants {
    shader::ShaderFloat4 debugGridMin;
    shader::ShaderFloat4 debugGridSize;
    shader::ShaderUint4 debugGridTop;
    shader::ShaderUint4 debugControl;
};

// sparse volume texture tile 올리기 CS의 자원이다(Renderer 48.8절 7·8 — 엔진 타입
// SparseVolumeTextureUploadTilesCompute). 모두 raw 버퍼(읽기)다: 대상 slot 좌표(tile마다 8|8|8),
// occupancy(tile마다 183 word + 끝 0 word), tile 데이터 시작 voxel index, voxel 바이트(속성 형식).
// 쓰기 tile 텍스처는 형식 퍼뮤테이션이라 원문이 직접 선언한다(SparseVolumeTextureUploadTarget).
ROCKS_SHADER_PARAMETERS(Name = "SparseVolumeTextureUpload")
struct alignas(16) SparseVolumeTextureUploadParameters {
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> sparseVolumeUploadDstCoords;
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> sparseVolumeUploadOccupancy;
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> sparseVolumeUploadVoxelStarts;
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> sparseVolumeUploadVoxels;
};

// tile 올리기 CS의 dispatch별 상수다(32 byte — 셰이더는 SparseVolumeTextureUploadRoot.<멤버>).
// uploadTiles = (tile 수, dispatch한 묶음 수, BGRA 바이트 순서 0/1, 0), uploadFallback = 속성
// 형식으로 양자화한 빈 voxel 값이다.
ROCKS_SHADER_PARAMETERS(Name = "SparseVolumeTextureUploadRoot", RootConstants)
struct alignas(16) SparseVolumeTextureUploadConstants {
    shader::ShaderUint4 uploadTiles;
    shader::ShaderFloat4 uploadFallback;
};

// page table 갱신 CS의 자원이다(Renderer 48.8절 6·8 — 엔진 타입
// SparseVolumeTexturePageTableUpdateCompute). updates는 갱신마다 (좌표 11|11|10, 항목) uint 둘인
// raw 버퍼, pageTable은 page table mip 하나의 쓰기 view(R32Uint 3D)다.
ROCKS_SHADER_PARAMETERS(Name = "SparseVolumeTexturePageTableUpdate")
struct alignas(16) SparseVolumeTexturePageTableUpdateParameters {
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> sparseVolumePageTableUpdates;
    GraphTextureUavParameter<shader::ShaderRWTexture3D<uint32, shader::ShaderImageR32ui>>
        sparseVolumePageTable;
};

// page table 갱신 CS의 dispatch별 상수다(16 byte — 셰이더는
// SparseVolumeTexturePageTableUpdateRoot.<멤버>). pageTableUpdates = (갱신 수, 첫 갱신 번호, 0,
// 0)다.
ROCKS_SHADER_PARAMETERS(Name = "SparseVolumeTexturePageTableUpdateRoot", RootConstants)
struct alignas(16) SparseVolumeTexturePageTableUpdateConstants {
    shader::ShaderUint4 pageTableUpdates;
};

// sparse volume texture 표본 대조 CS의 자원이다(Renderer 48.10절 5 — 엔진 타입
// SparseVolumeTextureSampleCompute). page table(R32Uint 3D — 정수라 짝 샘플러 없음, Load)·tile
// 텍스처 A·B(짝 샘플러 bilinear clamp), 표본 입력 raw 버퍼(표본마다 (uvw, mip) float4)와 결과
// 쓰기 raw 버퍼(표본마다 A·B float4 둘 — 32 byte)다.
ROCKS_SHADER_PARAMETERS(Name = "SparseVolumeTextureSample")
struct alignas(16) SparseVolumeTextureSampleParameters {
    GraphTextureParameter<shader::ShaderTexture3D<uint32>> sparseVolumeSamplePageTable;
    GraphTextureParameter<shader::ShaderTexture3D<>> sparseVolumeSampleTileA;
    GraphTextureParameter<shader::ShaderTexture3D<>> sparseVolumeSampleTileB;
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> sparseVolumeSampleInputs;
    GraphBufferUavParameter<shader::ShaderRWByteAddressBuffer> sparseVolumeSampleResults;
};

// 표본 대조 CS의 dispatch별 상수다(48 byte — 셰이더는 SparseVolumeTextureSampleRoot.<멤버>).
// samplePacked0·samplePacked1 = SVT packed uniform 두 값(48.8절 9), sampleControl = (주소 U·V·W
// — Clamp 0·Wrap 1·Mirror 2, 표본 수)다.
ROCKS_SHADER_PARAMETERS(Name = "SparseVolumeTextureSampleRoot", RootConstants)
struct alignas(16) SparseVolumeTextureSampleConstants {
    shader::ShaderUint4 samplePacked0;
    shader::ShaderUint4 samplePacked1;
    shader::ShaderUint4 sampleControl;
};

// 거리장 brick 올리기 CS의 자원이다(Renderer 37.5b절 3.4 — 엔진 타입
// DistanceFieldAtlasUploadCompute): brick마다 atlas brick 번호와 voxel byte 512개인 raw 버퍼 둘,
// atlas(R8Unorm 3D) 쓰기 view다.
ROCKS_SHADER_PARAMETERS(Name = "DistanceFieldAtlasUpload")
struct alignas(16) DistanceFieldAtlasUploadParameters {
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> distanceFieldUploadBricks;
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> distanceFieldUploadData;
    GraphTextureUavParameter<shader::ShaderRWTexture3D<float, shader::ShaderImageR8>>
        distanceFieldUploadTarget;
};

// 그 dispatch별 상수다(16 byte — 셰이더는 DistanceFieldAtlasUploadRoot.<멤버>). uploadControl =
// (brick 수, 0, 0, 0)이다.
ROCKS_SHADER_PARAMETERS(Name = "DistanceFieldAtlasUploadRoot", RootConstants)
struct alignas(16) DistanceFieldAtlasUploadConstants {
    shader::ShaderUint4 uploadControl;
};

// 늘린 거리장 atlas로 옮기는 CS의 자원이다(Renderer 37.5b절 3.4 — 엔진 타입
// DistanceFieldAtlasCopyCompute): 이전 atlas(Load)와 새 atlas 쓰기 view다.
ROCKS_SHADER_PARAMETERS(Name = "DistanceFieldAtlasCopy")
struct alignas(16) DistanceFieldAtlasCopyParameters {
    GraphTextureParameter<shader::ShaderTexture3D<float>> distanceFieldCopySource;
    GraphTextureUavParameter<shader::ShaderRWTexture3D<float, shader::ShaderImageR8>>
        distanceFieldCopyTarget;
};

// 장면 거리장 표본 대조 CS의 자원이다(Renderer 37.5b절 4 — 엔진 타입
// DistanceFieldSampleCompute). 앞의 넷은 DistanceField/DistanceFieldSceneCommon.rsh가 읽는 이름이고
// (atlas의 짝 샘플러는 bilinear clamp), 뒤의 둘은 표본 입력과 결과(표본마다 32 byte)인 raw 버퍼다.
ROCKS_SHADER_PARAMETERS(Name = "DistanceFieldSample")
struct alignas(16) DistanceFieldSampleParameters {
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderFloat4>> distanceFieldObjects;
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderFloat4>> distanceFieldAssets;
    GraphBufferSrvParameter<shader::ShaderBuffer<uint32>> distanceFieldIndirection;
    GraphTextureParameter<shader::ShaderTexture3D<float>> distanceFieldAtlas;
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> distanceFieldSampleInputs;
    GraphBufferUavParameter<shader::ShaderRWByteAddressBuffer> distanceFieldSampleResults;
};

// 그 dispatch별 상수다(16 byte — 셰이더는 DistanceFieldSampleRoot.<멤버>). sampleControl = (표본
// 수, 0, 0, 0)이다.
ROCKS_SHADER_PARAMETERS(Name = "DistanceFieldSampleRoot", RootConstants)
struct alignas(16) DistanceFieldSampleConstants {
    shader::ShaderUint4 sampleControl;
};

// 전역 거리장 갱신 CS들의 dispatch별 상수다(Renderer 37.5c절 3.3, 96 byte — 셰이더는
// GlobalDistanceFieldUpdateRoot.<멤버>): clipmap 중심의 상위 xyz와 반 크기, 하위 xyz와 넣는 객체의
// 최소 반지름, page 표를 감싸 읽는 시작 xyz와 축마다 page 수, 이 층·움직이지 않는 층·읽는 표의
// 시작(word)과 층, 객체 수·갱신 상자 수·칸 객체 목록의 크기·atlas의 page 수, 이 pass가 보는 지형의
// 수·시작·지형을 표시했는가(37.5s절)다.
ROCKS_SHADER_PARAMETERS(Name = "GlobalDistanceFieldUpdateRoot", RootConstants)
struct alignas(16) GlobalDistanceFieldUpdateConstants {
    shader::ShaderFloat4 clipmapCenterHigh;
    shader::ShaderFloat4 clipmapCenterLow;
    shader::ShaderUint4 clipmapScroll;
    shader::ShaderUint4 pageTables;
    shader::ShaderUint4 counts;
    shader::ShaderUint4 terrains;
};

// 전역 거리장에 넣을 객체를 고르는 CS의 자원이다(엔진 타입 GlobalDistanceFieldObjectsCompute):
// 장면 거리장 객체 표와 목록(raw — word 0이 수) 쓰기 view다.
ROCKS_SHADER_PARAMETERS(Name = "GlobalDistanceFieldObjects")
struct alignas(16) GlobalDistanceFieldObjectsParameters {
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderFloat4>> distanceFieldObjects;
    GraphBufferUavParameter<shader::ShaderRWByteAddressBuffer> globalFieldObjectsOutput;
};

// 갱신할 cull 칸과 page를 고르는 CS의 자원이다(엔진 타입 GlobalDistanceFieldPageTilesCompute): 갱신
// 상자(상자마다 32 byte)와, 칸 목록·page 목록·간접 인자 쓰기 view다. 모두 raw 버퍼다.
ROCKS_SHADER_PARAMETERS(Name = "GlobalDistanceFieldPageTiles")
struct alignas(16) GlobalDistanceFieldPageTilesParameters {
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> globalFieldUpdateBoxes;
    GraphBufferUavParameter<shader::ShaderRWByteAddressBuffer> globalFieldCellsOutput;
    GraphBufferUavParameter<shader::ShaderRWByteAddressBuffer> globalFieldPagesOutput;
    GraphBufferUavParameter<shader::ShaderRWByteAddressBuffer> globalFieldArgumentsOutput;
};

// cull 칸마다 객체 목록을 만드는 CS의 자원이다(엔진 타입 GlobalDistanceFieldObjectGridCompute):
// 객체 표, 고른 객체 목록과 칸 목록, 칸 객체 목록 쓰기 view다.
ROCKS_SHADER_PARAMETERS(Name = "GlobalDistanceFieldObjectGrid")
struct alignas(16) GlobalDistanceFieldObjectGridParameters {
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderFloat4>> distanceFieldObjects;
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> globalFieldObjects;
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> globalFieldCells;
    GraphBufferUavParameter<shader::ShaderRWByteAddressBuffer> globalFieldCellObjectsOutput;
};

// page를 잡고 놓는 CS의 자원이다(엔진 타입 GlobalDistanceFieldPagesCompute): 앞의 넷은
// DistanceField/DistanceFieldSceneCommon.rsh가 읽는 이름이고, page 목록·칸 객체 목록·지형이 가까운
// page와, page 표·빈
// page 목록·놓은 page 목록·합칠 page 목록·간접 인자 쓰기 view다.
ROCKS_SHADER_PARAMETERS(Name = "GlobalDistanceFieldPages")
struct alignas(16) GlobalDistanceFieldPagesParameters {
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderFloat4>> distanceFieldObjects;
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderFloat4>> distanceFieldAssets;
    GraphBufferSrvParameter<shader::ShaderBuffer<uint32>> distanceFieldIndirection;
    GraphTextureParameter<shader::ShaderTexture3D<float>> distanceFieldAtlas;
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> globalFieldPages;
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> globalFieldCellObjects;
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> globalFieldTerrainPages;
    GraphBufferUavParameter<shader::ShaderRWByteAddressBuffer> globalFieldPageTableOutput;
    GraphBufferUavParameter<shader::ShaderRWByteAddressBuffer> globalFieldFreePagesOutput;
    GraphBufferUavParameter<shader::ShaderRWByteAddressBuffer> globalFieldReturnedOutput;
    GraphBufferUavParameter<shader::ShaderRWByteAddressBuffer> globalFieldCompositeOutput;
    GraphBufferUavParameter<shader::ShaderRWByteAddressBuffer> globalFieldArgumentsOutput;
};

// 놓은 page를 돌려줄 준비를 하는 CS의 자원이다(엔진 타입
// GlobalDistanceFieldReturnArgumentsCompute): 놓은 page 목록과, 빈 page 목록·간접 인자 쓰기 view다.
ROCKS_SHADER_PARAMETERS(Name = "GlobalDistanceFieldReturnArguments")
struct alignas(16) GlobalDistanceFieldReturnArgumentsParameters {
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> globalFieldReturned;
    GraphBufferUavParameter<shader::ShaderRWByteAddressBuffer> globalFieldFreePagesOutput;
    GraphBufferUavParameter<shader::ShaderRWByteAddressBuffer> globalFieldArgumentsOutput;
};

// 놓은 page를 돌려주는 CS의 자원이다(엔진 타입 GlobalDistanceFieldReturnCompute).
ROCKS_SHADER_PARAMETERS(Name = "GlobalDistanceFieldReturn")
struct alignas(16) GlobalDistanceFieldReturnParameters {
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> globalFieldReturned;
    GraphBufferUavParameter<shader::ShaderRWByteAddressBuffer> globalFieldFreePagesOutput;
};

// 빈 page 목록을 채우는 CS의 자원이다(엔진 타입 GlobalDistanceFieldInitializeCompute).
ROCKS_SHADER_PARAMETERS(Name = "GlobalDistanceFieldInitialize")
struct alignas(16) GlobalDistanceFieldInitializeParameters {
    GraphBufferUavParameter<shader::ShaderRWByteAddressBuffer> globalFieldFreePagesOutput;
};

// 그 dispatch별 상수다(16 byte). initializeControl = (page 수, 0, 0, 0)이다.
ROCKS_SHADER_PARAMETERS(Name = "GlobalDistanceFieldInitializeRoot", RootConstants)
struct alignas(16) GlobalDistanceFieldInitializeConstants {
    shader::ShaderUint4 initializeControl;
};

// 객체의 거리를 page에 합치는 CS의 자원이다(엔진 타입 GlobalDistanceFieldCompositeCompute): 장면
// 거리장 넷, 합칠 page 목록과 칸 객체 목록, page 표와 거리·coverage atlas(R8Unorm 3D) 쓰기 view다.
// 두 atlas는 같은 셰이더가 읽기도 한다.
ROCKS_SHADER_PARAMETERS(Name = "GlobalDistanceFieldComposite")
struct alignas(16) GlobalDistanceFieldCompositeParameters {
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderFloat4>> distanceFieldObjects;
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderFloat4>> distanceFieldAssets;
    GraphBufferSrvParameter<shader::ShaderBuffer<uint32>> distanceFieldIndirection;
    GraphTextureParameter<shader::ShaderTexture3D<float>> distanceFieldAtlas;
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> globalFieldComposite;
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> globalFieldCellObjects;
    GraphBufferUavParameter<shader::ShaderRWByteAddressBuffer> globalFieldPageTableOutput;
    GraphTextureUavParameter<shader::ShaderRWTexture3D<float, shader::ShaderImageR8>>
        globalFieldPageAtlasOutput;
    GraphTextureUavParameter<shader::ShaderRWTexture3D<float, shader::ShaderImageR8>>
        globalFieldCoverageAtlasOutput;
};

// page의 칸마다 가까운 객체를 적는 CS의 자원이다(엔진 타입 GlobalDistanceFieldPageObjectsCompute):
// 장면 거리장 넷, 합친 page 목록과 칸 객체 목록, page 표, 객체 격자 쓰기 view(읽기도 한다)다.
ROCKS_SHADER_PARAMETERS(Name = "GlobalDistanceFieldPageObjects")
struct alignas(16) GlobalDistanceFieldPageObjectsParameters {
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderFloat4>> distanceFieldObjects;
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderFloat4>> distanceFieldAssets;
    GraphBufferSrvParameter<shader::ShaderBuffer<uint32>> distanceFieldIndirection;
    GraphTextureParameter<shader::ShaderTexture3D<float>> distanceFieldAtlas;
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> globalFieldComposite;
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> globalFieldCellObjects;
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> globalDistanceFieldPageTable;
    GraphBufferUavParameter<shader::ShaderRWByteAddressBuffer> globalFieldPageObjectsOutput;
};

// page에서 거친 거리장을 만드는 CS의 자원이다(엔진 타입 GlobalDistanceFieldMipCompute): page
// 표(raw)와 거리 atlas(짝 샘플러 bilinear clamp), 거친 거리장 쓰기 view다.
ROCKS_SHADER_PARAMETERS(Name = "GlobalDistanceFieldMip")
struct alignas(16) GlobalDistanceFieldMipParameters {
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> globalDistanceFieldPageTable;
    GraphTextureParameter<shader::ShaderTexture3D<float>> globalDistanceFieldPageAtlas;
    GraphTextureUavParameter<shader::ShaderRWTexture3D<float, shader::ShaderImageR8>>
        globalFieldMipOutput;
};

// 거친 거리장을 한 단계 퍼뜨리는 CS의 자원이다(엔진 타입
// GlobalDistanceFieldMipPropagateCompute): 앞 단계의 결과(Load)와 쓰기 view다.
ROCKS_SHADER_PARAMETERS(Name = "GlobalDistanceFieldMipPropagate")
struct alignas(16) GlobalDistanceFieldMipPropagateParameters {
    GraphTextureParameter<shader::ShaderTexture3D<float>> globalFieldMipSource;
    GraphTextureUavParameter<shader::ShaderRWTexture3D<float, shader::ShaderImageR8>>
        globalFieldMipOutput;
};

// 두 CS의 dispatch별 상수다(48 byte — 셰이더는 GlobalDistanceFieldMipRoot.<멤버>): 축마다 texel
// 수·읽을 Z 시작·쓸 Z 시작·page 표의 시작(word), page 표를 감싸 읽는 시작 xyz와 축마다 page 수, 1 ÷
// page atlas의 texel 수 xyz와 1 ÷ mip 배율이다.
ROCKS_SHADER_PARAMETERS(Name = "GlobalDistanceFieldMipRoot", RootConstants)
struct alignas(16) GlobalDistanceFieldMipConstants {
    shader::ShaderUint4 mipControl;
    shader::ShaderUint4 mipScroll;
    shader::ShaderFloat4 mipPageAtlas;
};

// 전역 거리장 표본 대조 CS의 자원이다(엔진 타입 GlobalDistanceFieldSampleCompute). 앞의 다섯은
// DistanceField/GlobalDistanceFieldCommon.rsh가 읽는 이름이고(텍스처의 짝 샘플러는 bilinear clamp),
// 뒤의 둘은 표본 입력(표본마다 16 byte)과 결과(32 byte)인 raw 버퍼다.
ROCKS_SHADER_PARAMETERS(Name = "GlobalDistanceFieldSample")
struct alignas(16) GlobalDistanceFieldSampleParameters {
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderFloat4>> globalDistanceFieldClipmaps;
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> globalDistanceFieldPageTable;
    GraphTextureParameter<shader::ShaderTexture3D<float>> globalDistanceFieldPageAtlas;
    GraphTextureParameter<shader::ShaderTexture3D<float>> globalDistanceFieldCoverageAtlas;
    GraphTextureParameter<shader::ShaderTexture3D<float>> globalDistanceFieldMip;
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> globalFieldSampleInputs;
    GraphBufferUavParameter<shader::ShaderRWByteAddressBuffer> globalFieldSampleResults;
};

// 그 dispatch별 상수다(16 byte). sampleControl = (표본 수, 0, 0, 0)이다.
ROCKS_SHADER_PARAMETERS(Name = "GlobalDistanceFieldSampleRoot", RootConstants)
struct alignas(16) GlobalDistanceFieldSampleConstants {
    shader::ShaderUint4 sampleControl;
};

// 반투명 조명 볼륨 clear CS의 자원이다(Renderer 52.5절 TLV1 — 엔진 타입
// TranslucencyLightingVolumeClearCompute, UE FClearTranslucentLightingVolumeCS): cascade 둘의
// ambient·directional 쓰기 view(RGBA16Float 3D) 넷이다.
ROCKS_SHADER_PARAMETERS(Name = "TranslucencyLightingVolumeClear")
struct alignas(16) TranslucencyLightingVolumeClearParameters {
    GraphTextureUavParameter<
        shader::ShaderRWTexture3D<shader::ShaderFloat4, shader::ShaderImageRgba16f>>
        ambientInnerTarget;
    GraphTextureUavParameter<
        shader::ShaderRWTexture3D<shader::ShaderFloat4, shader::ShaderImageRgba16f>>
        ambientOuterTarget;
    GraphTextureUavParameter<
        shader::ShaderRWTexture3D<shader::ShaderFloat4, shader::ShaderImageRgba16f>>
        directionalInnerTarget;
    GraphTextureUavParameter<
        shader::ShaderRWTexture3D<shader::ShaderFloat4, shader::ShaderImageRgba16f>>
        directionalOuterTarget;
};

// 반투명 조명 볼륨 표본 대조 CS의 자원이다(Renderer 52.5절 TLV1 — 엔진 타입
// TranslucencyLightingVolumeProbeCompute): 볼륨 넷, 표본 입력 raw 버퍼(표본마다 (translated 위치,
// 0), (위치 offset — voxel 단위, 0), (법선, 방향 세기) float4 셋 — 48 byte), 결과 쓰기 raw
// 버퍼(표본마다 float4 여섯 — (inner UV, lerp), (outer UV, 0), ambient, (directional, 0),
// NonDirectional 조명, Directional 조명 — 96 byte)다.
ROCKS_SHADER_PARAMETERS(Name = "TranslucencyLightingVolumeProbe")
struct alignas(16) TranslucencyLightingVolumeProbeParameters {
    TranslucencyLightingVolumeResources translucencyLightingVolume;
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> translucencyVolumeProbeInputs;
    GraphBufferUavParameter<shader::ShaderRWByteAddressBuffer> translucencyVolumeProbeResults;
};

// 표본 대조 CS의 dispatch별 상수다(96 byte — 셰이더는 TranslucencyLightingVolumeProbeRoot.<멤버>).
// 볼륨 공간 다섯 칸은 상수 slot TranslucencyLightingVolume과 같은 값이고(시험이 slot 없이 부른다),
// probeControl = (표본 수, 0, 0, 0)이다.
ROCKS_SHADER_PARAMETERS(Name = "TranslucencyLightingVolumeProbeRoot", RootConstants)
struct alignas(16) TranslucencyLightingVolumeProbeConstants {
    shader::ShaderFloat4 probeMinInner;
    shader::ShaderFloat4 probeMinOuter;
    shader::ShaderFloat4 probeInvSizeInner;
    shader::ShaderFloat4 probeInvSizeOuter;
    shader::ShaderFloat4 probeParameters;
    shader::ShaderUint4 probeControl;
};

// 반투명 조명 볼륨 광원 주입 CS의 자원이다(Renderer 52.6절 TLV2 — 엔진 타입
// TranslucencyLightingVolumeInjectCompute, UE InjectBatchMainCS·InjectMainPS): 광원 자원(Deferred
// 조명과 같은 묶음 — 광원 데이터와 그림자 atlas, 52.7절 TLV3a), 주입 항목(항목마다 uint 여덟 — 광원
// 데이터 번호, voxel 범위 min xyz, max xyz 미포함, 선택 — 아래 16 bit 그림자 선택 0 = 없음·k + 1 =
// 그림자 view k, bit 16 batch 항목), 앞 ambient·directional(정수 Load)과 새로 쓰는
// ambient·directional(RGBA16Float 3D)이다. 공간 값은 상수 slot TranslucencyLightingVolume, 앞
// 방향은 View다. 광원 함수(forwardLight 광원 profile atlas)·구름 그림자 맵(상수 slot
// CloudShadowSampling)·HV 그림자 맵·AVSM 버퍼는 Deferred 조명과 같은 자원이다(52.8절 TLV3b).
// volumeLightmap 둘은 볼륨 라이트맵의 행(GpuSceneLayout.h GpuSceneVolumeLightmap*Float4)과 층
// 텍스처다(30.7.4절 RS7e5b — 볼륨이 없으면 0인 행).
ROCKS_SHADER_PARAMETERS(Name = "TranslucencyLightingVolumeInject")
struct alignas(16) TranslucencyLightingVolumeInjectParameters {
    ForwardLightResources forwardLight;
    CloudShadowMapResources cloudShadowMaps;
    GraphTextureParameter<shader::ShaderTexture2DArray<>> heterogeneousVolumeShadowMaps;
    GraphBufferSrvParameter<shader::ShaderBuffer<uint32>> heterogeneousVolumeShadowAvsm;
    GraphBufferSrvParameter<shader::ShaderBuffer<uint32>> translucencyVolumeInjectEntries;
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderFloat4>> volumeLightmapConstants;
    GraphTextureParameter<shader::ShaderTexture3D<>> volumeLightmapStack;
    GraphTextureParameter<shader::ShaderTexture3D<>> previousAmbient;
    GraphTextureParameter<shader::ShaderTexture3D<>> previousDirectional;
    GraphTextureUavParameter<
        shader::ShaderRWTexture3D<shader::ShaderFloat4, shader::ShaderImageRgba16f>>
        ambientTarget;
    GraphTextureUavParameter<
        shader::ShaderRWTexture3D<shader::ShaderFloat4, shader::ShaderImageRgba16f>>
        directionalTarget;
    // 표지된 voxel 목록(52.11절 TLV5b3 — 퍼뮤테이션 TRANSLUCENCY_VOLUME_INDIRECT_VOXELS만 읽는다:
    // 원소 0 개수, 1부터 x | y << 10 | z << 20)이다.
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> translucencyVolumeMarkedVoxels;
};

// 주입 CS의 dispatch별 상수다(16 byte — 셰이더는 TranslucencyLightingVolumeInjectRoot.<멤버>).
// injectControl = (cascade, 첫 항목, 항목 수, 표지 — bit 0 정확한 rect, bit 1 directional CSM)다.
ROCKS_SHADER_PARAMETERS(Name = "TranslucencyLightingVolumeInjectRoot", RootConstants)
struct alignas(16) TranslucencyLightingVolumeInjectConstants {
    shader::ShaderUint4 injectControl;
};

// 반투명 조명 볼륨 공간 필터 CS의 자원이다(Renderer 52.9절 TLV4a — 엔진 타입
// TranslucencyLightingVolumeFilterCompute, UE FFilterTranslucentVolumeCS USE_SPATIAL_FILTER): 앞
// ambient·directional(bilinear clamp 표본)과 새로 쓰는 ambient·directional(RGBA16Float 3D)이다.
ROCKS_SHADER_PARAMETERS(Name = "TranslucencyLightingVolumeFilter")
struct alignas(16) TranslucencyLightingVolumeFilterParameters {
    GraphTextureParameter<shader::ShaderTexture3D<>> filterAmbient;
    GraphTextureParameter<shader::ShaderTexture3D<>> filterDirectional;
    GraphTextureUavParameter<
        shader::ShaderRWTexture3D<shader::ShaderFloat4, shader::ShaderImageRgba16f>>
        ambientTarget;
    GraphTextureUavParameter<
        shader::ShaderRWTexture3D<shader::ShaderFloat4, shader::ShaderImageRgba16f>>
        directionalTarget;
    // voxel 표지(52.11절 TLV5b3 — 퍼뮤테이션 TRANSLUCENCY_VOLUME_MARK_TEXTURE만 읽는다)다.
    GraphTextureParameter<shader::ShaderTexture3D<uint32>> filterMarks;
};

// 반투명 조명 볼륨 ambient cubemap 주입 CS의 자원이다(Renderer 52.9절 TLV4b — 엔진 타입
// TranslucencyLightingVolumeAmbientCubemapCompute, UE InjectAmbientCubemapMainPS): 앞
// ambient(Load), cube(trilinear clamp 표본)와 새로 쓰는 ambient(RGBA16Float 3D)다.
ROCKS_SHADER_PARAMETERS(Name = "TranslucencyLightingVolumeAmbientCubemap")
struct alignas(16) TranslucencyLightingVolumeAmbientCubemapParameters {
    GraphTextureParameter<shader::ShaderTexture3D<>> previousAmbient;
    GraphTextureParameter<shader::ShaderTextureCube<>> ambientCubemap;
    GraphTextureUavParameter<
        shader::ShaderRWTexture3D<shader::ShaderFloat4, shader::ShaderImageRgba16f>>
        ambientTarget;
};

// ambient cubemap 주입 CS의 dispatch별 상수다(16 byte — 셰이더는
// TranslucencyLightingVolumeAmbientCubemapRoot.<멤버>). tintMulScale = (항목 색 배율 rgb, 0)이다.
ROCKS_SHADER_PARAMETERS(Name = "TranslucencyLightingVolumeAmbientCubemapRoot", RootConstants)
struct alignas(16) TranslucencyLightingVolumeAmbientCubemapConstants {
    shader::ShaderFloat4 tintMulScale;
};

// ambient cubemap 합성 PS의 자원이다(Renderer 52.9절 TLV4b — 엔진 타입
// AmbientCubemapCompositePixel, UE FAmbientCubemapCompositePS 비 Substrate MainPS).
// 깊이·GBuffer·화면 AO·PreintegratedGF는 Load로 읽고(Deferred 조명과 같은 값), cube는 trilinear
// clamp 표본이다.
ROCKS_SHADER_PARAMETERS(Name = "AmbientCubemapComposite")
struct alignas(16) AmbientCubemapCompositeParameters {
    GraphTextureParameter<shader::ShaderTexture2D<float>> sceneDepth;
    GraphTextureParameter<shader::ShaderTexture2D<>> gbufferA;
    GraphTextureParameter<shader::ShaderTexture2D<>> gbufferB;
    GraphTextureParameter<shader::ShaderTexture2D<>> gbufferC;
    // D가 없는 view는 1×1 0 텍스처다(Deferred 조명과 같다).
    GraphTextureParameter<shader::ShaderTexture2DArray<>> gbufferD;
    // 화면 AO(R — 꺼지면 1×1 흰 텍스처)다.
    GraphTextureParameter<shader::ShaderTexture2D<>> screenAmbientOcclusion;
    // PreintegratedGF(128×32 RG — sky 자원)다.
    GraphTextureParameter<shader::ShaderTexture2D<>> preintegratedGf;
    GraphTextureParameter<shader::ShaderTextureCube<>> ambientCubemap;
};

// ambient cubemap 합성 PS의 draw별 상수다(16 byte — 셰이더는 AmbientCubemapCompositeRoot.<멤버>).
// tintMulScale = (항목 색 배율 rgb, 0)이다(UE AmbientCubemapColor).
ROCKS_SHADER_PARAMETERS(Name = "AmbientCubemapCompositeRoot", RootConstants)
struct alignas(16) AmbientCubemapCompositeConstants {
    shader::ShaderFloat4 tintMulScale;
};

// 구운 조명에 화면 AO를 곱하는 PS의 자원이다(Renderer 30.6.8절 RS7e3 — 엔진 타입
// StaticAmbientOcclusionPixel). 둘 다 Load로 읽는다.
ROCKS_SHADER_PARAMETERS(Name = "StaticAmbientOcclusion")
struct alignas(16) StaticAmbientOcclusionParameters {
    GraphTextureParameter<shader::ShaderTexture2D<>> gbufferB;
    GraphTextureParameter<shader::ShaderTexture2D<>> screenAmbientOcclusion;
};

// 그 PS의 상수다. fraction.x = 후처리 설정 ambientOcclusionStaticFraction([0, 1])이다.
ROCKS_SHADER_PARAMETERS(Name = "StaticAmbientOcclusionRoot", RootConstants)
struct alignas(16) StaticAmbientOcclusionConstants {
    shader::ShaderFloat4 fraction;
};

// 편집 보기 모드 Stationary Light Overlap PS의 자원이다(Ignis 14.19.4절 — 엔진 타입
// StationaryLightOverlapPixel). 깊이는 Load로 읽는다. overlapLights는 광원마다 float4 둘이다
// (Renderer/StationaryLightOverlap.h PackStationaryLightOverlap).
ROCKS_SHADER_PARAMETERS(Name = "StationaryLightOverlap")
struct alignas(16) StationaryLightOverlapParameters {
    GraphTextureParameter<shader::ShaderTexture2D<float>> sceneDepth;
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderFloat4>> overlapLights;
};

// 그 PS의 상수다. counts = (광원 수, 채널을 받은 광원 수, 0, 0)이다.
ROCKS_SHADER_PARAMETERS(Name = "StationaryLightOverlapRoot", RootConstants)
struct alignas(16) StationaryLightOverlapConstants {
    shader::ShaderUint4 counts;
};

// 다층 표면 화소 데이터 해독 PS의 자원이다(LayeredSurface 8.7절 — 엔진 타입
// LayeredGBufferResolvePixel). 단어 배열(R32Uint, 장 배치는 Shared/LayeredSurfaceLayout.h)과 최상층
// 데이터(R32Uint)를 Load로 읽는다.
ROCKS_SHADER_PARAMETERS(Name = "LayeredGBufferResolve")
struct alignas(16) LayeredGBufferResolveParameters {
    GraphTextureParameter<shader::ShaderTexture2DArray<uint32>> layeredSurface;
    GraphTextureParameter<shader::ShaderTexture2D<uint32>> layeredTopLayer;
};

// 표면 저장 시각화 PS의 자원이다(LayeredSurface 13.4절 — 엔진 타입 LayeredVisualizePixel). view의
// 저장 방식이 아닌 쪽에는 읽지 않는 빈 텍스처를 묶는다.
ROCKS_SHADER_PARAMETERS(Name = "LayeredVisualizeResources")
struct alignas(16) LayeredVisualizeParameters {
    GraphTextureParameter<shader::ShaderTexture2DArray<uint32>> layeredSurface;
    GraphTextureParameter<shader::ShaderTexture2D<uint32>> layeredTopLayer;
    GraphTextureParameter<shader::ShaderTexture2D<>> layeredVisualizeGBufferA;
    GraphTextureParameter<shader::ShaderTexture2D<>> layeredVisualizeGBufferB;
    GraphTextureParameter<shader::ShaderTexture2D<>> layeredVisualizeGBufferC;
    GraphTextureParameter<shader::ShaderTexture2DArray<>> layeredVisualizeGBufferD;
    // 덮기 전의 화면(sRGB 부호 값)과 후처리 글자의 글꼴이다.
    GraphTextureParameter<shader::ShaderTexture2D<>> layeredVisualizeSceneColor;
    GraphTextureParameter<shader::ShaderTexture2D<>> layeredVisualizeFont;
};

// 표면 저장 시각화의 상수다(80 byte — 뜻은 Layered/LayeredVisualize.rsf).
ROCKS_SHADER_PARAMETERS(Name = "LayeredVisualize", RootConstants)
struct alignas(16) LayeredVisualizeConstants {
    shader::ShaderUint4 layeredVisualizeView;
    shader::ShaderUint4 layeredVisualizeTarget;
    shader::ShaderUint4 layeredVisualizeProbe;
    shader::ShaderUint4 layeredVisualizeTable;
    shader::ShaderFloat4 layeredVisualizeForward;
};

// 여러 겹 화소 조명 PS 둘의 draw 상수다(LayeredSurface 11.2절 — 셰이더는
// LayeredClosureLight.<멤버>).
ROCKS_SHADER_PARAMETERS(Name = "LayeredClosureLight", RootConstants)
struct alignas(16) LayeredClosureLightingConstants {
    // (더할 빛 LayeredLight*, 그릴 closure 번호의 처음과 끝, 묶은 간접광의 뜻 LayeredIndirect* —
    // Shared/LayeredSurfaceLayout.h)이다.
    shader::ShaderUint4 controls;
};

// closure 하나를 Radia가 읽는 GBuffer 칸으로 옮기는 PS의 draw 상수와 자원이다(LayeredSurface 14.2절
// — 엔진 타입 LayeredRadiaSurfacePixel). 자원은 모두 Load로 읽는다.
ROCKS_SHADER_PARAMETERS(Name = "LayeredRadiaSurface", RootConstants)
struct alignas(16) LayeredRadiaSurfaceConstants {
    // (closure 번호, 0, 0, 0)이다.
    shader::ShaderUint4 controls;
};

ROCKS_SHADER_PARAMETERS(Name = "LayeredRadiaSurfaceResources")
struct alignas(16) LayeredRadiaSurfaceParameters {
    GraphTextureParameter<shader::ShaderTexture2DArray<uint32>> layeredSurface;
    GraphTextureParameter<shader::ShaderTexture2D<>> layeredRadiaGBufferA;
    GraphTextureParameter<shader::ShaderTexture2D<>> layeredRadiaGBufferB;
    // GBuffer D가 있는 view의 퍼뮤테이션만 읽는다.
    GraphTextureParameter<shader::ShaderTexture2DArray<>> layeredRadiaGBufferD;
};

// 겉층의 거친 굴절을 흐리는 PS의 draw 상수와 자원이다(LayeredSurface 11.2절 — 엔진 타입
// LayeredRoughRefractionPixel).
ROCKS_SHADER_PARAMETERS(Name = "LayeredRoughRefraction", RootConstants)
struct alignas(16) LayeredRoughRefractionConstants {
    // (흐리는 축 x·y, 표준 편차 배율, 최상층 빛의 배율 — 세로 pass만 1)이다.
    shader::ShaderFloat4 blur;
    // view 사각형(min x·y, 끝 x·y — 픽셀)이다. 밖은 읽지 않는다.
    shader::ShaderInt4 viewRect;
};

ROCKS_SHADER_PARAMETERS(Name = "LayeredRoughRefractionResources")
struct alignas(16) LayeredRoughRefractionParameters {
    // 화면 공간 산란까지 끝난 장면 색, 거친 굴절 화소의 최상층 빛, 장면 깊이(reversed-Z), 단어
    // 배열이다. 모두 Load로 읽는다.
    GraphTextureParameter<shader::ShaderTexture2D<>> sceneColorInput;
    GraphTextureParameter<shader::ShaderTexture2D<>> layeredTopLight;
    GraphTextureParameter<shader::ShaderTexture2D<float>> sceneDepth;
    GraphTextureParameter<shader::ShaderTexture2DArray<uint32>> layeredSurface;
};

// 반투명 조명 볼륨 temporal CS의 자원이다(Renderer 52.10절 TLV5a — 엔진 타입
// TranslucencyLightingVolumeTemporalCompute, UE FFilterTranslucentVolumeCS USE_TEMPORAL_FILTER):
// 이번 ambient·directional과 직전 history ambient·directional(Load)을 읽어 새 ambient·directional
// (RGBA16Float 3D)에 쓴다.
ROCKS_SHADER_PARAMETERS(Name = "TranslucencyLightingVolumeTemporal")
struct alignas(16) TranslucencyLightingVolumeTemporalParameters {
    GraphTextureParameter<shader::ShaderTexture3D<>> currentAmbient;
    GraphTextureParameter<shader::ShaderTexture3D<>> currentDirectional;
    GraphTextureParameter<shader::ShaderTexture3D<>> historyAmbient;
    GraphTextureParameter<shader::ShaderTexture3D<>> historyDirectional;
    GraphTextureUavParameter<
        shader::ShaderRWTexture3D<shader::ShaderFloat4, shader::ShaderImageRgba16f>>
        ambientTarget;
    GraphTextureUavParameter<
        shader::ShaderRWTexture3D<shader::ShaderFloat4, shader::ShaderImageRgba16f>>
        directionalTarget;
    // 이번·직전 voxel 표지(52.11절 TLV5b3 — 퍼뮤테이션 TRANSLUCENCY_VOLUME_MARK_TEXTURE만 읽는다.
    // 직전 표지가 없으면 이번 표지가 자리를 채운다 — 읽지 않는다)다.
    GraphTextureParameter<shader::ShaderTexture3D<uint32>> temporalMarks;
    GraphTextureParameter<shader::ShaderTexture3D<uint32>> temporalHistoryMarks;
};

// temporal CS의 dispatch별 상수다(64 byte — 셰이더는
// TranslucencyLightingVolumeTemporalRoot.<멤버>). currentMin = (이번 cascade translated min, 1 ÷
// Dim), previousMin = (직전 translated min, 0), temporalControl = (직전 voxel 크기, 이번 voxel
// 크기, history 가중, cascade 번호)다(UE
// SetReprojectionParameters·HistoryWeight·VolumeCascadeIndex). temporalMarkControl = (직전 표지
// 있음 0/1, 0, 0, 0)이다(52.11절 TLV5b3 — UE HasMarkHistory).
ROCKS_SHADER_PARAMETERS(Name = "TranslucencyLightingVolumeTemporalRoot", RootConstants)
struct alignas(16) TranslucencyLightingVolumeTemporalConstants {
    shader::ShaderFloat4 currentMin;
    shader::ShaderFloat4 previousMin;
    shader::ShaderFloat4 temporalControl;
    shader::ShaderUint4 temporalMarkControl;
};

// 반투명 조명 볼륨 voxel 구 시각화 VS·PS의 자원이다(Renderer 52.12절 TLV7a — 엔진 타입
// TranslucencyLightingVolumeVisualizeVertex·Pixel, UE FVisualizeTranslucencyVolumePS): 그리는
// cascade의 ambient·directional(Load — PS만 읽는다)이다.
ROCKS_SHADER_PARAMETERS(Name = "TranslucencyLightingVolumeVisualize")
struct alignas(16) TranslucencyLightingVolumeVisualizeParameters {
    GraphTextureParameter<shader::ShaderTexture3D<>> visualizeAmbient;
    GraphTextureParameter<shader::ShaderTexture3D<>> visualizeDirectional;
};

// 시각화 draw 상수다(96 byte — 셰이더는 TranslucencyLightingVolumeVisualizeRoot.<멤버>).
// visualizeToClip = translated world → clip, visualizeMin = (cascade translated min, voxel 크기
// cm), visualizeParameters = (구 반지름 cm, preExposure, Dim, 0)이다.
ROCKS_SHADER_PARAMETERS(Name = "TranslucencyLightingVolumeVisualizeRoot", RootConstants)
struct alignas(16) TranslucencyLightingVolumeVisualizeConstants {
    shader::ShaderFloat4x4 visualizeToClip;
    shader::ShaderFloat4 visualizeMin;
    shader::ShaderFloat4 visualizeParameters;
};

// 보이는 voxel 수 CS의 자원·상수다(Renderer 52.12절 TLV7b2 — 엔진 타입
// TranslucencyVolumeFrustumCullCompute, UE FFrustumCullVoxelsCS). 수는 raw 버퍼 uint 둘(inner·
// outer)이다. 상수는 translated world 평면 다섯(n, d), cascade (min, voxel 크기), (Dim, 0, 0,
// 0)이다.
ROCKS_SHADER_PARAMETERS(Name = "TranslucencyVolumeFrustumCull")
struct alignas(16) TranslucencyVolumeFrustumCullParameters {
    GraphBufferUavParameter<shader::ShaderRWByteAddressBuffer> cullVisibleCounts;
};

ROCKS_SHADER_PARAMETERS(Name = "TranslucencyVolumeFrustumCullRoot", RootConstants)
struct alignas(16) TranslucencyVolumeFrustumCullConstants {
    shader::ShaderFloat4 cullPlane0;
    shader::ShaderFloat4 cullPlane1;
    shader::ShaderFloat4 cullPlane2;
    shader::ShaderFloat4 cullPlane3;
    shader::ShaderFloat4 cullPlane4;
    shader::ShaderFloat4 cullMinInner;
    shader::ShaderFloat4 cullMinOuter;
    shader::ShaderUint4 cullControl;
};

// debug 출력 CS의 자원·상수다(Renderer 52.12절 TLV7b2 — 엔진 타입
// TranslucencyLightingVolumeDebugCompute, UE FDebugTranslucencyLightingVolumeCS): cascade의 소비
// 표지 둘, 표지된 voxel 목록 둘(원소 0 개수), 보이는 voxel 수, 셰이더 print 항목 버퍼다. 상수는
// cascade (min, voxel 크기)와 (Dim, 표지 있음, 0, 0)이다.
ROCKS_SHADER_PARAMETERS(Name = "TranslucencyLightingVolumeDebug")
struct alignas(16) TranslucencyLightingVolumeDebugParameters {
    GraphTextureParameter<shader::ShaderTexture3D<uint32>> debugMarksInner;
    GraphTextureParameter<shader::ShaderTexture3D<uint32>> debugMarksOuter;
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> debugVoxelsInner;
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> debugVoxelsOuter;
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> debugVisibleCounts;
    GraphBufferUavParameter<shader::ShaderRWByteAddressBuffer> debugPrintEntries;
};

ROCKS_SHADER_PARAMETERS(Name = "TranslucencyLightingVolumeDebugRoot", RootConstants)
struct alignas(16) TranslucencyLightingVolumeDebugConstants {
    shader::ShaderFloat4 debugMinInner;
    shader::ShaderFloat4 debugMinOuter;
    shader::ShaderUint4 debugControl;
};

// 셰이더 print(Renderer 52.12절 TLV7b1 — 원문 Debug/DebugPrint*.rsf, 버퍼 배치
// Shared/DebugPrintLayout.h) 타입들의 자원·상수다. 머리 쓰기 CS: 항목 버퍼(raw)와 (해상도 xy, 0,
// 0), 글자 (크기 xy, 간격 xy — 해상도로 나눈 값), 최대 (문자, 선, 삼각형, glyph)다.
ROCKS_SHADER_PARAMETERS(Name = "DebugPrintClear")
struct alignas(16) DebugPrintClearParameters {
    GraphBufferUavParameter<shader::ShaderRWByteAddressBuffer> printClearEntries;
};

ROCKS_SHADER_PARAMETERS(Name = "DebugPrintClearRoot", RootConstants)
struct alignas(16) DebugPrintClearConstants {
    shader::ShaderUint4 clearResolution;
    shader::ShaderFloat4 clearFont;
    shader::ShaderUint4 clearLimits;
};

// 숫자 펼치기 CS: 문자 칸을 읽고 glyph 칸에 쓴다(같은 버퍼).
ROCKS_SHADER_PARAMETERS(Name = "DebugPrintExpand")
struct alignas(16) DebugPrintExpandParameters {
    GraphBufferUavParameter<shader::ShaderRWByteAddressBuffer> printExpandEntries;
};

// 간접 인자 CS: 수 칸에서 DrawIndirectArguments 셋(선·삼각형·glyph)을 쓴다.
ROCKS_SHADER_PARAMETERS(Name = "DebugPrintArgs")
struct alignas(16) DebugPrintArgsParameters {
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> printArgsEntries;
    GraphBufferUavParameter<shader::ShaderRWBuffer<uint32, shader::ShaderImageR32ui>>
        printArgsTarget;
};

// 선·삼각형 VS·PS: 항목 버퍼는 typed R32Uint view(VS)고 장면 깊이는 PS가 Load로 읽는다.
ROCKS_SHADER_PARAMETERS(Name = "DebugPrintPrimitive")
struct alignas(16) DebugPrintPrimitiveParameters {
    GraphBufferSrvParameter<shader::ShaderBuffer<uint32>> printEntries;
    GraphTextureParameter<shader::ShaderTexture2D<float>> printSceneDepth;
};

// 선·삼각형 draw 상수다(112 byte): translated world → clip(jitter 없음), 출력·장면 사각형(min,
// 크기), (장면 깊이 jitter 픽셀 xy, 종류 DebugPrintPrimitive*, 가려진 도형 그림 0·1)이다.
ROCKS_SHADER_PARAMETERS(Name = "DebugPrintPrimitiveRoot", RootConstants)
struct alignas(16) DebugPrintPrimitiveConstants {
    shader::ShaderFloat4x4 printToClip;
    shader::ShaderInt4 printOutputRect;
    shader::ShaderInt4 printSceneRect;
    shader::ShaderFloat4 printDraw;
};

// 글자 VS·PS: 항목 버퍼(VS)와 mini font(PS, R8Unorm 768 × 8)다.
ROCKS_SHADER_PARAMETERS(Name = "DebugPrintText")
struct alignas(16) DebugPrintTextParameters {
    GraphBufferSrvParameter<shader::ShaderBuffer<uint32>> printTextEntries;
    GraphTextureParameter<shader::ShaderTexture2D<>> printTextFont;
};

// 필터 CS의 dispatch별 상수다(16 byte — 셰이더는 TranslucencyLightingVolumeFilterRoot.<멤버>).
// filterControl = (1 ÷ Dim, 0, 0, 0)이다(UE TexelSize).
ROCKS_SHADER_PARAMETERS(Name = "TranslucencyLightingVolumeFilterRoot", RootConstants)
struct alignas(16) TranslucencyLightingVolumeFilterConstants {
    shader::ShaderFloat4 filterControl;
};

// voxel 표지 소비 CS 넷의 자원이다(Renderer 52.11절 TLV5b3 — 원문
// Lighting/TranslucencyVolumeMarkDilate·Gather·IndirectArgs·Copy.rsf, UE
// TranslucentLightingShaders.usf DilateMarkedVoxelsCS·GatherMarkedVoxelsCS·InitIndirectArgsCS).
// 표지는 R32Uint 3D(0·255), voxel 목록은 raw 버퍼(uint 원소 0 개수, 1부터 x | y << 10 | z << 20 —
// 할당자·목록을 합친 이름 있는 차이, OpenGL ES에서는 SSBO 원자), 간접 인자는 R32Uint 셋(x·y·z 그룹
// 수)이다. dilate: 표지 → 새 표지(자기와 대각 여덟에 255).
ROCKS_SHADER_PARAMETERS(Name = "TranslucencyVolumeMarkDilate")
struct alignas(16) TranslucencyVolumeMarkDilateParameters {
    GraphTextureParameter<shader::ShaderTexture3D<uint32>> dilateSource;
    GraphTextureUavParameter<shader::ShaderRWTexture3D<uint32, shader::ShaderImageR32ui>>
        dilateTarget;
};

// gather: 표지된 voxel마다 목록 원소 0을 원자로 올려 자리를 얻는다.
ROCKS_SHADER_PARAMETERS(Name = "TranslucencyVolumeMarkGather")
struct alignas(16) TranslucencyVolumeMarkGatherParameters {
    GraphTextureParameter<shader::ShaderTexture3D<uint32>> gatherMarks;
    GraphBufferUavParameter<shader::ShaderRWByteAddressBuffer> gatherVoxels;
};

// 간접 인자: 목록 개수(원소 0)에서 64 스레드 그룹 수(감싼 x·y)를 쓴다.
ROCKS_SHADER_PARAMETERS(Name = "TranslucencyVolumeMarkIndirectArgs")
struct alignas(16) TranslucencyVolumeMarkIndirectArgsParameters {
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> argsVoxels;
    GraphBufferUavParameter<shader::ShaderRWBuffer<uint32, shader::ShaderImageR32ui>> argsTarget;
};

// 표지 밖 복사: 표지 0 voxel에 앞 ambient·directional을 옮긴다(표지 voxel은 indirect 주입이
// 쓴다 — UE typed UAV load 갈래의 "건드리지 않음"과 같은 결과).
ROCKS_SHADER_PARAMETERS(Name = "TranslucencyVolumeMarkCopy")
struct alignas(16) TranslucencyVolumeMarkCopyParameters {
    GraphTextureParameter<shader::ShaderTexture3D<uint32>> copyMarks;
    GraphTextureParameter<shader::ShaderTexture3D<>> copyAmbient;
    GraphTextureParameter<shader::ShaderTexture3D<>> copyDirectional;
    GraphTextureUavParameter<
        shader::ShaderRWTexture3D<shader::ShaderFloat4, shader::ShaderImageRgba16f>>
        ambientTarget;
    GraphTextureUavParameter<
        shader::ShaderRWTexture3D<shader::ShaderFloat4, shader::ShaderImageRgba16f>>
        directionalTarget;
};

// 볼륨 구름 합성 PS의 표본별 판 파라미터 구조체다(Renderer 44.5f절 VC6g — 엔진 타입
// VolumetricCloudComposeMsaaPixel). HLSL 이름은 1표본 판과 같고 장면 깊이만 MSAA다(표본 번호로
// Load).
ROCKS_SHADER_PARAMETERS(Name = "VolumetricCloudComposeMsaa")
struct alignas(16) VolumetricCloudComposeMsaaParameters {
    GraphTextureParameter<shader::ShaderTexture2DMS<float>> sceneDepth;
    GraphTextureParameter<shader::ShaderTexture2D<>> gbufferB;
    GraphTextureParameter<shader::ShaderTexture2D<>> cloudColor;
    GraphTextureParameter<shader::ShaderTexture2D<>> cloudDepth;
    GraphTextureParameter<shader::ShaderTexture2D<>> cloudSecondary;
    GraphTextureParameter<shader::ShaderTexture2D<>> skyDistantLightLut;
    GraphTextureParameter<shader::ShaderTexture3D<>> volumetricFogIntegrated;
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderFloat4>> localFogVolumeData;
    GraphBufferSrvParameter<shader::ShaderBuffer<uint32>> localFogVolumeTiles;
    GraphTextureParameter<shader::ShaderTexture2D<>> localFogVolumeSkyIrradiance;
};

// 볼륨 구름 재구성 PS의 자원이다(Renderer 44.5c절 VC3): 추적 결과 둘(1/4 — 짝 샘플러 bilinear
// clamp, 정수 Load도 한다), 직전 재구성 결과 둘(history — 없으면 추적 결과를 묶고 읽지 않는다),
// 1/2 깊이(checkerboard — 정수 Load)다. min/max 판(44.5g절 VC8c)은 1/2 깊이 대신 closest 결과
// 둘(traceSecondary·historySecondary — 같은 샘플러)을 읽고 깊이가 넷이다.
ROCKS_SHADER_PARAMETERS(Name = "VolumetricCloudReconstruct")
struct alignas(16) VolumetricCloudReconstructParameters {
    GraphTextureParameter<shader::ShaderTexture2D<>> traceColor;
    GraphTextureParameter<shader::ShaderTexture2D<>> traceDepth;
    GraphTextureParameter<shader::ShaderTexture2D<>> historyColor;
    GraphTextureParameter<shader::ShaderTexture2D<>> historyDepth;
    GraphTextureParameter<shader::ShaderTexture2D<float>> halfDepth;
    GraphTextureParameter<shader::ShaderTexture2D<>> traceSecondary;
    GraphTextureParameter<shader::ShaderTexture2D<>> historySecondary;
};

// 볼륨 구름 재구성 PS 안개 판의 자원이다(Renderer 44.5f절 VC6h3 — 엔진 타입
// VolumetricCloudReconstructFogPixel, 공유 slot Fog와 짝): 재구성 다섯과 합성의 늦은 안개 다섯(먼
// 하늘빛 LUT·볼륨 안개 적분 볼륨·지역 안개 볼륨 셋 — 합성과 같은 HLSL 이름)이다.
ROCKS_SHADER_PARAMETERS(Name = "VolumetricCloudReconstructFog")
struct alignas(16) VolumetricCloudReconstructFogParameters {
    GraphTextureParameter<shader::ShaderTexture2D<>> traceColor;
    GraphTextureParameter<shader::ShaderTexture2D<>> traceDepth;
    GraphTextureParameter<shader::ShaderTexture2D<>> historyColor;
    GraphTextureParameter<shader::ShaderTexture2D<>> historyDepth;
    GraphTextureParameter<shader::ShaderTexture2D<float>> halfDepth;
    GraphTextureParameter<shader::ShaderTexture2D<>> traceSecondary;
    GraphTextureParameter<shader::ShaderTexture2D<>> historySecondary;
    GraphTextureParameter<shader::ShaderTexture2D<>> skyDistantLightLut;
    GraphTextureParameter<shader::ShaderTexture3D<>> volumetricFogIntegrated;
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderFloat4>> localFogVolumeData;
    GraphBufferSrvParameter<shader::ShaderBuffer<uint32>> localFogVolumeTiles;
    GraphTextureParameter<shader::ShaderTexture2D<>> localFogVolumeSkyIrradiance;
};

// 볼륨 구름 그림자 맵 CS 둘의 자원이다(Renderer 44.5d절 VC4 — 엔진 타입
// VolumetricCloudShadowFilterCompute(2×2 축소)·VolumetricCloudShadowTemporalCompute(1/2 추적
// 복제)). 원본은 정수 Load로 읽고 대상은 RGBA16Float(앞 깊이 km, 평균 소멸 1/m, 최대 광학 깊이,
// 0)다.
ROCKS_SHADER_PARAMETERS(Name = "VolumetricCloudShadowFilter")
struct alignas(16) VolumetricCloudShadowFilterParameters {
    GraphTextureParameter<shader::ShaderTexture2D<>> cloudShadowSource;
    GraphTextureUavParameter<
        shader::ShaderRWTexture2D<shader::ShaderFloat4, shader::ShaderImageRgba16f>>
        cloudShadowTarget;
};

// 구름 sky AO 필터 CS의 dispatch별 상수다(Renderer 44.5e절 VC5b — 엔진 타입
// VolumetricCloudSkyAoFilterCompute, 셰이더는 VolumetricCloudSkyAoFilter.skyAoFilter). 자원은
// VolumetricCloudShadowFilterParameters(원본은 bilinear·clamp 짝 샘플러로 읽는다)다.
// Renderer/VolumetricCloudShadow.h ComputeVolumetricCloudSkyAoFilterConstants가 채운다.
ROCKS_SHADER_PARAMETERS(Name = "VolumetricCloudSkyAoFilter", RootConstants)
struct alignas(16) VolumetricCloudSkyAoFilterConstants {
    // (맵 해상도, 1 ÷ (texel 세계 크기 cm × 해상도), 층 바닥 고도 cm, aperture 배율)다.
    shader::ShaderFloat4 skyAoFilter;
};

// 볼륨 안개 CS 셋의 자원이다(Renderer 40.5b절 VF2 — 엔진 타입 VolumetricFogMaterialSetupCompute·
// VolumetricFogLightScatteringCompute·VolumetricFogFinalIntegrationCompute). 모두 3D
// RGBA16Float이다: VBufferA(산란, 소멸)·VBufferB(노출을 곱한 발광과 구운 산란광, 묶은 가림 둘)를
// MaterialSetup이 쓰고 LightScattering이 읽으며, LightScattering이 쓴 산란을 FinalIntegration이
// 읽어 적분 볼륨을 쓴다. 광원 자원은 Deferred 조명과 같은 구조체다.
ROCKS_SHADER_PARAMETERS(Name = "VolumetricFog")
struct alignas(16) VolumetricFogParameters {
    GraphTextureUavParameter<
        shader::ShaderRWTexture3D<shader::ShaderFloat4, shader::ShaderImageRgba16f>>
        vBufferATarget;
    GraphTextureUavParameter<
        shader::ShaderRWTexture3D<shader::ShaderFloat4, shader::ShaderImageRgba16f>>
        vBufferBTarget;
    GraphTextureUavParameter<
        shader::ShaderRWTexture3D<shader::ShaderFloat4, shader::ShaderImageRgba16f>>
        lightScatteringTarget;
    GraphTextureUavParameter<
        shader::ShaderRWTexture3D<shader::ShaderFloat4, shader::ShaderImageRgba16f>>
        integratedTarget;
    GraphTextureParameter<shader::ShaderTexture3D<>> vBufferA;
    GraphTextureParameter<shader::ShaderTexture3D<>> vBufferB;
    GraphTextureParameter<shader::ShaderTexture3D<>> lightScattering;
    // 시간 재투영·보수 깊이(40.5c절 VF3)다: 보수 깊이 쓰기 대상(격자 XY, R32Float — GLES 3.1 image
    // 형식에 r16f가 없어 UE R16F 대신), 이번·이전 보수 깊이, 장면 깊이(깊이 제약), 이전 산란
    // history.
    GraphTextureUavParameter<shader::ShaderRWTexture2D<float, shader::ShaderImageR32f>>
        conservativeDepthTarget;
    GraphTextureParameter<shader::ShaderTexture2D<float>> conservativeDepth;
    GraphTextureParameter<shader::ShaderTexture2D<float>> prevConservativeDepth;
    GraphTextureParameter<shader::ShaderTexture2D<float>> sceneDepth;
    GraphTextureParameter<shader::ShaderTexture3D<>> lightScatteringHistory;
    // 먼 하늘빛 LUT(1×1 — 덮어쓰기 sky의 대기 ambient, 40.5b절 VF2r — LightScattering만 Load로
    // 읽는다)다.
    GraphTextureParameter<shader::ShaderTexture2D<>> skyDistantLightLut;
    // 지역 안개 볼륨(40.5f절 LFV2 — 안개 pass와 같은 buffer, MaterialSetup만 읽는다)이다.
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderFloat4>> localFogVolumeData;
    GraphBufferSrvParameter<shader::ShaderBuffer<uint32>> localFogVolumeTiles;
    // 볼륨 머티리얼 voxel화 atlas 둘(40.5i절 VF5 — MaterialSetup이 Load로 더한다, 없으면 1×1
    // 검정)이다.
    GraphTextureParameter<shader::ShaderTexture2D<>> voxelScattering;
    GraphTextureParameter<shader::ShaderTexture2D<>> voxelEmissive;
    // 볼륨 라이트맵(30.7.3절 RS7e5a — MaterialSetup만 읽는다)이다: 볼륨 행 float4 12칸(GPU Scene의
    // 볼륨 행과 같은 값), 층을 쌓은 텍스처, ambient. 볼륨이 없으면 0과 빈 볼륨이고 읽지 않는다.
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderFloat4>> volumeLightmapConstants;
    GraphTextureParameter<shader::ShaderTexture3D<>> volumeLightmapStack;
    GraphTextureParameter<shader::ShaderTexture3D<>> volumeLightmapAmbient;
    ForwardLightResources forwardLight;
    // 대기 광원 0·1의 구름 그림자 맵(44.5d절 VC4b4 — LightScattering이 대표 directional에 곱한다,
    // 없으면 1×1 검정)과 표본 값이다. 표본 값은 CloudShadowSamplingConstants·
    // CloudSkyAoSamplingConstants byte를 float4 18칸으로 올린 buffer다(상수 slot을 더하면 GLES
    // compute uniform 상한 128을 넘는다 — Renderer/VolumetricCloudShadow.h
    // PackCloudShadowSamplingBuffer, sky AO 칸은 읽지 않는다).
    CloudShadowMapResources cloudShadowMaps;
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderFloat4>> cloudShadowSamplingData;
};

// sky atmosphere LUT CS 다섯의 파라미터 구조체다(Renderer 28.5절 RS5d2·28.8절 RS5g — 엔진 타입
// SkyTransmittanceLut·SkyMultiScatteringLut·SkyViewLut·SkyAerialPerspectiveVolume·SkyDistantLightLut
// Compute). 입력 LUT는 Load로 읽고(짝 샘플러는 쓰지 않는다), 타입마다 쓰기 대상 하나(2D는
// lutTarget, AP는 volumeTarget)만 쓴다.
ROCKS_SHADER_PARAMETERS(Name = "SkyAtmosphereLuts")
struct alignas(16) SkyAtmosphereLutParameters {
    // transmittance LUT(√ 인코딩)와 다중 산란 LUT다(RGBA16Float).
    GraphTextureParameter<shader::ShaderTexture2D<>> transmittanceLut;
    GraphTextureParameter<shader::ShaderTexture2D<>> multiScatteringLut;
    // 2D LUT와 AP 볼륨 쓰기 대상이다(RGBA16Float).
    GraphTextureUavParameter<
        shader::ShaderRWTexture2D<shader::ShaderFloat4, shader::ShaderImageRgba16f>>
        lutTarget;
    GraphTextureUavParameter<
        shader::ShaderRWTexture3D<shader::ShaderFloat4, shader::ShaderImageRgba16f>>
        volumeTarget;
    // AP CS의 Mie·Rayleigh 분리 볼륨 쓰기 대상이다(Renderer 44.5f절 VC6a2 — 크기 32 × 32 × 32: Mie
    // slice 0–15, Rayleigh 16–31, 분리하지 않으면 쓰지 않는 1 × 1 × 1).
    GraphTextureUavParameter<
        shader::ShaderRWTexture3D<shader::ShaderFloat4, shader::ShaderImageRgba16f>>
        volumeTargetSeparated;
    // 대기 광원 0·1의 구름 그림자 맵(44.5d절 VC4b5 — sky view LUT·AP 볼륨이 행성 그림자 항에
    // 곱한다, 없으면 1×1 검정)과 표본 값이다. 표본 값은 CloudShadowSamplingConstants·
    // CloudSkyAoSamplingConstants byte를 float4 18칸으로 올린 buffer다(상수 slot을 더하면 GLES
    // compute uniform 상한 128을 넘는다 — View 99 + SkyAtmosphere 21 + 18).
    CloudShadowMapResources cloudShadowMaps;
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderFloat4>> cloudShadowSamplingData;
    // 구름 sky AO 맵(44.5e절 VC5b — sky view LUT·AP 볼륨이 대기 광원 0의 다중 산란 항에 곱한다,
    // 없으면 1×1 검정, 짝 샘플러 bilinear·clamp)이다.
    GraphTextureParameter<shader::ShaderTexture2D<>> cloudSkyAoMap;
    // 대기 광원의 불투명 그림자(53.6절 — 표본 값 buffer 16·17칸)가 읽는 view 광원 데이터와 그림자
    // atlas(Load)다.
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderFloat4>> opaqueShadowLightData;
    GraphTextureParameter<shader::ShaderTexture2D<float>> opaqueShadowAtlas;
    // 그 광원이 가상 그림자를 쓸 때 읽는 페이지 표와 풀이다(Docs/Design/VirtualShadows 8.8절).
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> opaqueShadowPages;
    GraphTextureParameter<shader::ShaderTexture2DArray<uint32>> opaqueShadowPool;
};

// sky light capture·축소·필터·SH CS의 dispatch별 상수다(Renderer 30.2절 RS7a1 — 셰이더는
// SkyLightPass.<멤버>, 한 타입에 root 상수 테이블은 하나라 네 CS가 같은 테이블을 쓴다).
ROCKS_SHADER_PARAMETERS(Name = "SkyLightPass", RootConstants)
struct alignas(16) SkyLightPassConstants {
    // capture: (cube 크기, capture 노출, 안개 있음 1·0, 대기 있음 1·0)다. 반사 capture face
    // 옮기기는 z가 깊이 이동(ReflectionCaptureFaceInputs::depthOffset — 53.9절)이다.
    shader::ShaderFloat4 capture;
    // capture: 아래 반구 색(rgb — 노출 전)과 덮는 비율(a — 음수면 덮지 않는다)이다.
    shader::ShaderFloat4 lowerHemisphere;
    // 축소·필터·SH: (쓰는 mip, cube mip 수, 쓰는 mip 크기, 원본 view의 기준 mip —
    // TextureViewBaseMip)다. SH는 x가 읽는 mip이다. 반사 capture 배열 복사는 z가 mip 크기다.
    shader::ShaderUint4 mip;
    // 반사 capture face 옮기기(30.3절 RS7b2): (face, 깊이 계수 depthScale(cm), sky light 있음 1·0,
    // sky 문턱 거리(cm))다. 실시간 capture 구름 합성 PS(44.5f절 VC6d1)는 (face, 구름 텍스처 있음
    // 1·0, 0, 0)이다.
    shader::ShaderFloat4 reflection;
    // 지정 cube 복사(30.3절 RS7b5b): (sin, cos — 원본 cube의 Z축 회전, 0, 0)이다(UE
    // SinCosSourceCubemapRotation).
    shader::ShaderFloat4 sourceRotation;
    // cubeTarget 쓰기: (쓰기 view의 기준 slice — TextureViewBaseSlice, 첫 면, 0, 0)이다. 셰이더는
    // 쓰기 층 번호에 x를 더한다(30.3절 RS-T21 해결). y는 capture·필터 CS의 첫 면(dispatch z가 면 수
    // — 43.5e절 BW4 시간 분할)이고 다른 CS는 0이다.
    shader::ShaderUint4 target;
};

// sky light capture·축소·필터·SH CS의 자원이다(한 원문이라 구조체 하나 — CS마다 쓰는 멤버만
// 묶는다). 대기 LUT는 Load로 읽고, cube 원본은 point 샘플러(UE SF_Point)다.
ROCKS_SHADER_PARAMETERS(Name = "SkyLightResources")
struct alignas(16) SkyLightParameters {
    GraphTextureParameter<shader::ShaderTexture2D<>> transmittanceLut;
    GraphTextureParameter<shader::ShaderTexture2D<>> multiScatteringLut;
    // capture cube mip 0(6면 — cube 쓰기 view는 2D 배열)이다(RGBA16Float).
    GraphTextureUavParameter<
        shader::ShaderRWTexture2DArray<shader::ShaderFloat4, shader::ShaderImageRgba16f>>
        captureTarget;
    GraphTextureSrvParameter<shader::ShaderTextureCube<>> cubeSource;
    GraphTextureUavParameter<
        shader::ShaderRWTexture2DArray<shader::ShaderFloat4, shader::ShaderImageRgba16f>>
        cubeTarget;
    // sky irradiance(SH 7 float4 + 평균 밝기 — 8×1 RGBA32Float, base pass 버퍼 view slot 한도 4를
    // 피해 텍스처)다.
    GraphTextureUavParameter<
        shader::ShaderRWTexture2D<shader::ShaderFloat4, shader::ShaderImageRgba32f>>
        irradianceTarget;
    // 반사 capture face view의 장면 색·깊이(30.3절 RS7b2 — Load, 깊이는 reversed-Z)다.
    GraphTextureParameter<shader::ShaderTexture2D<>> captureSceneColor;
    GraphTextureParameter<shader::ShaderTexture2D<float>> captureSceneDepth;
    // 반사 capture 배열 확장 복사의 원본(옛 cube array의 mip 하나 — cube array 그대로, point
    // 표본)이다. 2D 배열 view는 texture view가 없는 장치에서 차원 바꾸기라 만들 수 없다(30.3절
    // RS-T21 해결).
    GraphTextureSrvParameter<shader::ShaderTextureCubeArray<>> copySource;
    // 먼 하늘빛 LUT(capture CS만 묶는다 — Renderer 28.8절 RS5g, 대기가 없으면 1×1 검정)다. capture
    // 안개가 Load로 읽는다.
    GraphTextureParameter<shader::ShaderTexture2D<>> skyDistantLightLut;
    // 대기 광원 0·1의 구름 그림자 맵과 표본 값(capture CS만 묶는다 — 44.5d절 VC4b5b, 대기 ray
    // march가 행성 그림자 항에 곱한다)이다. 표본 값은 capture 위치 기준
    // CloudShadowSamplingConstants·CloudSkyAoSamplingConstants byte를 float4 18칸으로 올린
    // buffer다(GLES compute uniform 상한 — SkyAtmosphereLutParameters와 같다).
    CloudShadowMapResources cloudShadowMaps;
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderFloat4>> cloudShadowSamplingData;
    // 구름 sky AO 맵(capture CS만 묶는다 — 44.5e절 VC5b, 대기 광원 0의 다중 산란 항에 곱한다)이다.
    GraphTextureParameter<shader::ShaderTexture2D<>> cloudSkyAoMap;
    // 반사 capture slot마다의 평균 밝기(float bit — ReflectionCaptureBrightnessCompute만 묶는다,
    // 30.6.8절 RS7e3)다.
    GraphBufferUavParameter<shader::ShaderRWBuffer<uint32, shader::ShaderImageR32ui>>
        reflectionBrightnessTarget;
    // irradianceTarget에 쓴 조도 텍스처와, 그 값을 float bit로 옮길 버퍼(32칸 —
    // SkyIrradianceRowsCompute만 묶는다, 30.6.12절)다.
    GraphTextureParameter<shader::ShaderTexture2D<>> irradianceSource;
    GraphBufferUavParameter<shader::ShaderRWBuffer<uint32, shader::ShaderImageR32ui>>
        irradianceRowsTarget;
};

// 실시간 sky light capture 구름 합성 PS의 자원이다(Renderer 44.5f절 VC6d1 — 엔진 타입
// SkyCloudComposePixel, UE ApplyLowerHemisphereColorPS). face의 저해상도 구름(휘도, 투과율 —
// RGBA16Float, 짝 샘플러 bilinear clamp)이다. 구름이 없으면 1×1 (0, 0, 0, 1)을 묶고 읽지 않는다.
// dispatch별 상수는 SkyLightPassConstants(capture·lowerHemisphere·reflection)다.
ROCKS_SHADER_PARAMETERS(Name = "SkyCloudCompose")
struct alignas(16) SkyCloudComposeParameters {
    GraphTextureParameter<shader::ShaderTexture2D<>> skyCloudColor;
};

// 하늘 pass 파라미터 구조체다(Renderer 28.5절 RS5d2 — 엔진 타입 SkyAtmospherePixel). 모두 Load로
// 읽는다.
ROCKS_SHADER_PARAMETERS(Name = "SkyAtmospherePass")
struct alignas(16) SkyAtmospherePassParameters {
    // 장면 깊이(reversed-Z — 0이면 하늘)다.
    GraphTextureParameter<shader::ShaderTexture2D<float>> sceneDepth;
    GraphTextureParameter<shader::ShaderTexture2D<>> transmittanceLut;
    GraphTextureParameter<shader::ShaderTexture2D<>> multiScatteringLut;
    GraphTextureParameter<shader::ShaderTexture2D<>> skyViewLut;
    GraphTextureParameter<shader::ShaderTexture3D<>> aerialPerspectiveVolume;
    // 대기 광원 0·1의 구름 그림자 맵(44.5d절 VC4b5 — 대기 밖 카메라의 직접 ray march가 읽는다, 표본
    // 값은 공유 slot CloudShadowSampling)과 구름 sky AO 맵(44.5e절 VC5b — 표본 값은 공유 slot
    // CloudSkyAoSampling)이다.
    CloudShadowMapResources cloudShadowMaps;
    GraphTextureParameter<shader::ShaderTexture2D<>> cloudSkyAoMap;
    // 대기 광원의 불투명 그림자(53.6절 — 같은 ray march, 공유 slot CloudShadowSampling의
    // skyOpaqueShadow0·1)가 읽는 view 광원 데이터와 그림자 atlas다.
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderFloat4>> opaqueShadowLightData;
    GraphTextureParameter<shader::ShaderTexture2D<float>> opaqueShadowAtlas;
    // 그 광원이 가상 그림자를 쓸 때 읽는 페이지 표와 풀이다(Docs/Design/VirtualShadows 8.8절).
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> opaqueShadowPages;
    GraphTextureParameter<shader::ShaderTexture2DArray<uint32>> opaqueShadowPool;
};

// 하늘 pass의 표본별 판 파라미터 구조체다(Renderer 31.9절 RS8b1 — 엔진 타입
// SkyAtmosphereMsaaPixel). HLSL 이름은 1표본 판과 같고 깊이만 MSAA다(LUT는 그대로).
ROCKS_SHADER_PARAMETERS(Name = "SkyAtmospherePassMsaa")
struct alignas(16) SkyAtmospherePassMsaaParameters {
    // MSAA 장면 깊이(reversed-Z — 0이면 하늘)다.
    GraphTextureParameter<shader::ShaderTexture2DMS<float>> sceneDepth;
    GraphTextureParameter<shader::ShaderTexture2D<>> transmittanceLut;
    GraphTextureParameter<shader::ShaderTexture2D<>> multiScatteringLut;
    GraphTextureParameter<shader::ShaderTexture2D<>> skyViewLut;
    GraphTextureParameter<shader::ShaderTexture3D<>> aerialPerspectiveVolume;
    CloudShadowMapResources cloudShadowMaps;
    GraphTextureParameter<shader::ShaderTexture2D<>> cloudSkyAoMap;
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderFloat4>> opaqueShadowLightData;
    GraphTextureParameter<shader::ShaderTexture2D<float>> opaqueShadowAtlas;
    // 그 광원이 가상 그림자를 쓸 때 읽는 페이지 표와 풀이다(Docs/Design/VirtualShadows 8.8절).
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> opaqueShadowPages;
    GraphTextureParameter<shader::ShaderTexture2DArray<uint32>> opaqueShadowPool;
};

// 구름 위 고품질 공중 원근 PS의 자원이다(Renderer 44.5f절 VC6h1 — 엔진 타입
// VolumetricCloudAerialPerspectivePixel). 구름 (휘도, 투과율)·(앞 깊이 km, 추적 깊이 km)은 추적
// 크기이고 정수 Load로 읽는다. 대기 투과율·다중 산란 LUT와 대기 광원 0·1의 구름 그림자 맵·구름 sky
// AO 맵은 하늘 pass 직접 ray march와 같다(표본 값은 공유 slot CloudShadowSampling·
// CloudSkyAoSampling).
ROCKS_SHADER_PARAMETERS(Name = "VolumetricCloudAerialPerspective")
struct alignas(16) VolumetricCloudAerialPerspectiveParameters {
    GraphTextureParameter<shader::ShaderTexture2D<>> cloudColor;
    GraphTextureParameter<shader::ShaderTexture2D<>> cloudDepth;
    GraphTextureParameter<shader::ShaderTexture2D<>> transmittanceLut;
    GraphTextureParameter<shader::ShaderTexture2D<>> multiScatteringLut;
    CloudShadowMapResources cloudShadowMaps;
    GraphTextureParameter<shader::ShaderTexture2D<>> cloudSkyAoMap;
    // 대기 광원의 불투명 그림자(53.6절)가 읽는 view 광원 데이터와 그림자 atlas다.
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderFloat4>> opaqueShadowLightData;
    GraphTextureParameter<shader::ShaderTexture2D<float>> opaqueShadowAtlas;
    // 그 광원이 가상 그림자를 쓸 때 읽는 페이지 표와 풀이다(Docs/Design/VirtualShadows 8.8절).
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> opaqueShadowPages;
    GraphTextureParameter<shader::ShaderTexture2DArray<uint32>> opaqueShadowPool;
};

// 구름 위 안개 PS의 자원이다(Renderer 44.5f절 VC6h1 — 엔진 타입 VolumetricCloudFogPixel, 공유 slot
// Fog와 짝). 구름 두 텍스처는 AP pass와 같고, height fog의 먼 하늘빛 LUT(1×1)와 볼륨 안개 적분
// 볼륨(끄면 빈 볼륨 — 셰이더가 읽지 않는다)을 읽는다.
ROCKS_SHADER_PARAMETERS(Name = "VolumetricCloudFog")
struct alignas(16) VolumetricCloudFogParameters {
    GraphTextureParameter<shader::ShaderTexture2D<>> cloudColor;
    GraphTextureParameter<shader::ShaderTexture2D<>> cloudDepth;
    GraphTextureParameter<shader::ShaderTexture2D<>> skyDistantLightLut;
    GraphTextureParameter<shader::ShaderTexture3D<>> volumetricFogIntegrated;
};

// 굴절 적용 pass 파라미터 구조체다(Renderer 28.4절 RS5c — 엔진 타입 DistortionApplyPixel). 둘 다
// Load로 읽는다(UE 비-rough 경로와 같은 point 표본 — 28.4.1절).
ROCKS_SHADER_PARAMETERS(Name = "DistortionApply")
struct alignas(16) DistortionApplyParameters {
    // 누적 offset(RGBA16Float — 양수부 rg, 음수부 ba, × 4)이다.
    GraphTextureParameter<shader::ShaderTexture2D<>> distortion;
    // 투명 뒤 SceneColor의 복사본이다.
    GraphTextureParameter<shader::ShaderTexture2D<>> sceneColorCopy;
};

// 굴절 적용 pass의 표본별 판 파라미터 구조체다(Renderer 31.9절 RS8b1 — 엔진 타입
// DistortionApplyMsaaPixel). HLSL 이름은 1표본 판과 같고 둘 다 MSAA다(같은 표본 번호로 Load — UE
// DistortApplyScreenPS의 표본별 판).
ROCKS_SHADER_PARAMETERS(Name = "DistortionApplyMsaa")
struct alignas(16) DistortionApplyMsaaParameters {
    GraphTextureParameter<shader::ShaderTexture2DMS<>> distortion;
    GraphTextureParameter<shader::ShaderTexture2DMS<>> sceneColorCopy;
};

// 장면 색 복사 PS 파라미터 구조체다(Renderer 28.7절 RS5f — 엔진 타입 SceneColorCopyPixel). 입력
// 장면 색(RGBA16Float, 1표본)을 Load로 읽는다(UE point clamp).
ROCKS_SHADER_PARAMETERS(Name = "SceneColorCopy")
struct alignas(16) SceneColorCopyParameters {
    GraphTextureParameter<shader::ShaderTexture2D<>> sceneColorInput;
};

// 후처리 머티리얼 앞에 입력을 출력에 옮기는 PS의 그리기별 상수다(16 byte, Renderer 51.9.6절 PP6c —
// 셰이더는 PostMaterialCopy.<멤버>, 입력은 PostMaterialCopySource).
ROCKS_SHADER_PARAMETERS(Name = "PostMaterialCopy", RootConstants)
struct alignas(16) PostMaterialCopyConstants {
    // 출력 픽셀 중심 → 입력 texel의 (배율 x·y, 더하기 x·y)다. 크기가 같으면 배율이 1이다.
    shader::ShaderFloat4 transform;
};

// motion vector offset을 velocity에 합치는 PS의 그리기별 상수다(80 byte, Renderer 54.7절 TS5b —
// 셰이더는 MotionVectorOffset.<멤버>).
ROCKS_SHADER_PARAMETERS(Name = "MotionVectorOffset", RootConstants)
struct alignas(16) MotionVectorOffsetConstants {
    // view 사각형 min x·y와 폭·높이다.
    shader::ShaderInt4 viewRect;
    // 현재 clip → 이전 clip(jitter 없음)이다.
    shader::ShaderFloat4x4 clipToPrevClip;
};

// custom stencil 복사 PS 파라미터 구조체다(Renderer 51.9.5절 PP6b — 엔진 타입
// CustomStencilCopyPixel). 입력은 custom depth 텍스처의 스텐실 plane view다.
ROCKS_SHADER_PARAMETERS(Name = "CustomStencilCopy")
struct alignas(16) CustomStencilCopyParameters {
    GraphTextureSrvParameter<shader::ShaderTexture2D<shader::ShaderUint2>> customStencilInput;
};

// 장면 색 복사 PS의 MSAA 판 파라미터 구조체다(Renderer 28.7절 RS5f — 엔진 타입
// SceneColorCopyMsaaPixel). HLSL 이름은 1표본 판과 같고 MSAA 장면 색을 표본별로 Load한다.
ROCKS_SHADER_PARAMETERS(Name = "SceneColorCopyMsaa")
struct alignas(16) SceneColorCopyMsaaParameters {
    GraphTextureParameter<shader::ShaderTexture2DMS<>> sceneColorInput;
};

// 그림자 캐시 복사 PS 상수다(Renderer 43.5c절 BW3a — 엔진 타입 ShadowCacheCopyPixel, 그리기마다
// 루트 상수): atlas 타일 왼쪽 위 texel(xy)이다(zw 0).
ROCKS_SHADER_PARAMETERS(Name = "ShadowCacheCopy", RootConstants)
struct alignas(16) ShadowCacheCopyConstants {
    shader::ShaderInt4 tile;
};

// 그림자 캐시 복사 PS 자원이다(43.5c절 BW3a): 캐시 깊이(atlas 형식, 타일 크기)를 Load로 읽는다.
ROCKS_SHADER_PARAMETERS(Name = "ShadowCacheCopyResources")
struct alignas(16) ShadowCacheCopyParameters {
    GraphTextureParameter<shader::ShaderTexture2D<float>> shadowCacheDepth;
};

// illuminance 계 stamp PS 상수다(Renderer 51.4.5절 PP1e4 — 엔진 타입 IlluminanceMeterStampPixel·
// IlluminanceMeterStampGBufferDPixel, 그리기마다 루트 상수, 셰이더는 IlluminanceMeterStamp.<멤버>):
// meter = (계 가운데 x, y — 장면 텍스처 픽셀, 반변, 깊이 출력 device z)다. Renderer
// ComputeIlluminanceMeterStamp가 채운다.
ROCKS_SHADER_PARAMETERS(Name = "IlluminanceMeterStamp", RootConstants)
struct alignas(16) IlluminanceMeterStampConstants {
    shader::ShaderFloat4 meter;
};

// 편집 picking 모음 CS 상수다(Renderer 49.4절 SP-RN2a — 엔진 타입 EditorPickCompute, dispatch마다
// 루트 상수, 셰이더는 EditorPick.<멤버>). Renderer EditorPickGpu가 채운다.
ROCKS_SHADER_PARAMETERS(Name = "EditorPick", RootConstants)
struct alignas(16) EditorPickConstants {
    // (요청 번호 하위·상위 32 bit, view index, view generation)이다.
    shader::ShaderUint4 request;
    // 자른 영역(원점 x·y, 크기 x·y — 출력 사각형 기준 픽셀 = hit proxy texel)이다.
    shader::ShaderUint4 region;
    // (kind | status << 8, 결과 항목 용량, GPU Scene 행 수, 사각형 행 group 수)다.
    shader::ShaderUint4 info;
    // 점 요청의 클릭 픽셀(x, y)과 0, 0이다.
    shader::ShaderUint4 clickPoint;
    // hit proxy 깊이 → view 거리 변환(View invDeviceZToWorldZTransform과 같은 식)이다.
    shader::ShaderFloat4 depthTransform;
    // (판정 packet 프레임 번호 하위·상위 32 bit, 편집 요소 id 최대, 사각형 가상 행 수 = GPU Scene
    // 행 수 + 요소 id 최대)다(49.8절 SP-RN2c).
    shader::ShaderUint4 frameElements;
};

// 편집 picking 모음 CS 자원이다(49.4절 SP-RN2a). 단계마다 쓰는 멤버만 묶는다.
ROCKS_SHADER_PARAMETERS(Name = "EditorPickResources")
struct alignas(16) EditorPickParameters {
    // hit proxy 색(GPU Scene 행 + 1의 byte 넷 — RGBA8Unorm, 0 = 없음)과 깊이다(출력 크기).
    GraphTextureParameter<shader::ShaderTexture2D<>> hitProxyIds;
    GraphTextureParameter<shader::ShaderTexture2D<float>> hitProxyDepth;
    // 섹션 색(섹션 + 1의 byte 둘 — RGBA8Unorm, 0 = 없음, 49.10절 SP-RN2d)이다. 점 단계만 읽는다.
    GraphTextureParameter<shader::ShaderTexture2D<>> hitProxySections;
    // GPU Scene 행마다 (장면 행, generation) 두 칸이다(generation 0 = 빈 행).
    GraphBufferSrvParameter<shader::ShaderBuffer<uint32>> editorPickInstanceIds;
    // 사각형: 행마다 본 표시와 행 group마다 수(scan 뒤 시작 자리)다.
    GraphBufferUavParameter<shader::ShaderRWBuffer<uint32, shader::ShaderImageR32ui>>
        editorPickSeen;
    GraphBufferUavParameter<shader::ShaderRWBuffer<uint32, shader::ShaderImageR32ui>>
        editorPickGroupCounts;
    // 결과 텍스처(RGBA8Unorm — texel 하나 = uint32 하나, Shared/EditorPickLayout.h 배치)다.
    GraphTextureUavParameter<
        shader::ShaderRWTexture2D<shader::ShaderFloat4, shader::ShaderImageRgba8>>
        editorPickResult;
};

// 선택 외곽선 합성 PS 상수다(Renderer 49.5절 SP-RN2b — 엔진 타입 SelectionOutlinePixel, 루트 상수,
// 셰이더는 SelectionOutline.<멤버>).
ROCKS_SHADER_PARAMETERS(Name = "SelectionOutline", RootConstants)
struct alignas(16) SelectionOutlineConstants {
    // 표시 대상의 출력 사각형(왼쪽 위 x·y, 크기 x·y — 선택 대상은 이 크기, 원점 0)이다.
    shader::ShaderInt4 outputRect;
    // 장면 깊이의 view 사각형(왼쪽 위 x·y, render 크기 x·y)이다.
    shader::ShaderInt4 sceneRect;
    // 선택색(선형 rgb)과 안쪽 강조 세기(w — UE SelectionHighlightIntensity)다.
    shader::ShaderFloat4 selectionColor;
    // 하위 선택색(선형 rgb, w 0)이다.
    shader::ShaderFloat4 subduedColor;
};

// 선택 외곽선 합성 PS 자원이다(49.5절 SP-RN2b). 모두 Load로 읽는다.
ROCKS_SHADER_PARAMETERS(Name = "SelectionOutlineResources")
struct alignas(16) SelectionOutlineParameters {
    // 후처리 사슬 출력(표시 형식 — 표시 대상과 같은 좌표)이다.
    GraphTextureParameter<shader::ShaderTexture2D<>> selectionSceneColor;
    // 장면 깊이(render 크기)다.
    GraphTextureParameter<shader::ShaderTexture2D<float>> selectionSceneDepth;
    // 선택 깊이와 선택 코드(R8Unorm — 코드 ÷ 255)다(출력 크기).
    GraphTextureParameter<shader::ShaderTexture2D<float>> editorSelectionDepth;
    GraphTextureParameter<shader::ShaderTexture2D<>> editorSelectionCode;
};

// 굴절 적용 합성판 파라미터 구조체다(Renderer 28.4.1절 RS5c2 — 엔진 타입
// DistortionApplyCompositePixel, 1표본만). 모두 Load로 읽는다.
ROCKS_SHADER_PARAMETERS(Name = "DistortionApplyComposite")
struct alignas(16) DistortionApplyCompositeParameters {
    GraphTextureParameter<shader::ShaderTexture2D<>> distortion;
    // 반투명 없는 SceneColor의 복사본이다.
    GraphTextureParameter<shader::ShaderTexture2D<>> sceneColorCopy;
    // 분리 색(rgb C, α 배경 가시도 a — RGBA16Float, clear (0, 0, 0, 1))이다.
    GraphTextureParameter<shader::ShaderTexture2D<>> translucentColor;
    // Modulate 투과(rgb T — clear 흰색)이다. Modulate batch가 없으면 흰 1×1이다.
    GraphTextureParameter<shader::ShaderTexture2D<>> translucentTransmittance;
};

// 분리 반투명 합성 PS 파라미터 구조체다(Renderer 28.4.2절 RS5c3 — 엔진 타입
// TranslucencyComposePixel, UE ComposeSeparateTranslucency.usf MainPS). 모두 픽셀 Load로 읽는다.
ROCKS_SHADER_PARAMETERS(Name = "TranslucencyCompose")
struct alignas(16) TranslucencyComposeParameters {
    // 합성 앞 장면 색(RGBA16Float)이다.
    GraphTextureParameter<shader::ShaderTexture2D<>> sceneColorInput;
    // 분리 색(rgb C, α 배경 가시도 a — clear (0, 0, 0, 1))이다.
    GraphTextureParameter<shader::ShaderTexture2D<>> translucentColor;
    // Modulate 투과(rgb T — clear 흰색)다. Modulate batch가 없으면 흰 1×1이다.
    GraphTextureParameter<shader::ShaderTexture2D<>> translucentTransmittance;
};

// 분리 반투명 합성 PS의 MSAA 판 파라미터 구조체다(Renderer 28.4.2절 RS5c3 — 엔진 타입
// TranslucencyComposeMsaaPixel). HLSL 이름은 1표본 판과 같고 셋 모두 같은 표본 번호로 Load한다(흰
// 1×1 대체도 같은 표본 수다).
ROCKS_SHADER_PARAMETERS(Name = "TranslucencyComposeMsaa")
struct alignas(16) TranslucencyComposeMsaaParameters {
    GraphTextureParameter<shader::ShaderTexture2DMS<>> sceneColorInput;
    GraphTextureParameter<shader::ShaderTexture2DMS<>> translucentColor;
    GraphTextureParameter<shader::ShaderTexture2DMS<>> translucentTransmittance;
};

// 반투명 holdout 초기화·합성 PS 파라미터 구조체다(Renderer 46.7절 HO4 — 엔진 타입
// TranslucentHoldoutInitPixel·TranslucentHoldoutComposePixel이 같이 쓴다). 입력(초기화는 장면 색,
// 합성은 누적 텍스처 — RGBA16Float)을 픽셀 Load로 읽는다.
ROCKS_SHADER_PARAMETERS(Name = "TranslucentHoldoutInput")
struct alignas(16) TranslucentHoldoutInputParameters {
    GraphTextureParameter<shader::ShaderTexture2D<>> holdoutInput;
};

// 반투명 holdout 초기화·합성 PS의 표본별 판 파라미터 구조체다(Renderer 46.7절 HO4 — 엔진 타입
// *MsaaPixel). HLSL 이름은 1표본 판과 같고 같은 표본 번호로 Load한다.
ROCKS_SHADER_PARAMETERS(Name = "TranslucentHoldoutInputMsaa")
struct alignas(16) TranslucentHoldoutInputMsaaParameters {
    GraphTextureParameter<shader::ShaderTexture2DMS<>> holdoutInput;
};

// 화면 AO setup CS의 dispatch별 상수다(64 byte, Renderer 30.4절 RS7c1 — 셰이더는
// AmbientOcclusionSetup.<멤버>). Renderer/AmbientOcclusion.h AmbientOcclusionSetupParameters로
// 채운다.
ROCKS_SHADER_PARAMETERS(Name = "AmbientOcclusionSetup", RootConstants)
struct alignas(16) AmbientOcclusionSetupConstants {
    // 입력 사각형(min x·y, 크기 x·y)과 출력 사각형이다.
    shader::ShaderInt4 inputRect;
    shader::ShaderInt4 outputRect;
    // (1 / 입력 extent x·y, ThresholdInverse, 0)이다.
    shader::ShaderFloat4 extents;
    // (BufferBilinearUVMinMax.zw — 장면 사각형 끝 UV, 입력 크기 ÷ 출력 크기 x·y)다.
    shader::ShaderFloat4 bufferUv;
};

// 화면 AO step·final CS의 dispatch별 상수다(128 byte, Renderer 30.4절 RS7c1 — 셰이더는
// AmbientOcclusionPass.<멤버>, UE ScreenSpaceAOParams를 다시 묶음). Renderer/AmbientOcclusion.h
// AmbientOcclusionPassParameters로 채운다.
ROCKS_SHADER_PARAMETERS(Name = "AmbientOcclusionPass", RootConstants)
struct alignas(16) AmbientOcclusionPassConstants {
    // (Power, Bias ÷ 1000, Intensity, fade 곱)이다.
    shader::ShaderFloat4 params0;
    // (ViewportUVToRandomUV x·y, 반경, 비율)이다.
    shader::ShaderFloat4 params1;
    // (ScaleToFullRes, 깊이 경계 device Z 하한, 월드 공간 반경 0·1, lerp 비율)이다.
    shader::ShaderFloat4 params2;
    // (TAA offset x·y, fade 더함, InvTanHalfFov)이다.
    shader::ShaderFloat4 params3;
    // 화면 위치 → HZB UV(scale x·y, bias x·y)다.
    shader::ShaderFloat4 hzbRemap;
    // pass 사각형(min x·y, 크기 x·y)과 upsample 원본 사각형(min x·y, max x·y)이다.
    shader::ShaderInt4 rect;
    shader::ShaderInt4 downsampledRect;
    // (bit 묶음 — 0–2 셰이더 품질, 3 setup 입력, 4 upsample, 5 깊이 경계 시험, asuint(1 / extent
    // x·y), 0)이다(30.4절 개정 121).
    shader::ShaderUint4 flags;
};

// Deferred GTAO CS 셋(Combined·공간 필터·upsample)의 dispatch별 상수다(128 byte, Renderer 30.4절
// RS7c3 — 셰이더는 GroundTruthOcclusion.<멤버>, UE GTAOParams·ScreenSpaceAOParams·View 상수 중 쓰는
// 칸을 다시 묶음). Renderer/GroundTruthOcclusion.h GtaoParameters로 채운다.
ROCKS_SHADER_PARAMETERS(Name = "GroundTruthOcclusion", RootConstants)
struct alignas(16) GroundTruthOcclusionConstants {
    // (cos·sin 프레임 회전, 무작위 offset 더함, Thickness)다.
    shader::ShaderFloat4 rotation;
    // (방향 수, sin·cos(π ÷ 방향 수), FalloffEnd)다.
    shader::ShaderFloat4 angles;
    // 화면 UV → view(UE View.ScreenToViewSpace)다.
    shader::ShaderFloat4 screenToView;
    // (fade 곱, fade 더함, fade 거리, InvTanHalfFov)다.
    shader::ShaderFloat4 fade;
    // (1 ÷ 장면 extent x·y, 장면 UV → HZB UV 배율 x·y — 사각형 min UV를 뺀 뒤 곱한다)다. 이름은
    // GLSL 예약어 buffer를 피한다.
    shader::ShaderFloat4 extentScale;
    // (Power, Intensity, 장면 extent y, 0)이다.
    shader::ShaderFloat4 adjust;
    // 장면 사각형(min x·y, 크기 x·y)이다.
    shader::ShaderInt4 rect;
    // (셰이더 품질 0–4, 0, 0, 0)이다.
    shader::ShaderUint4 flags;
};

// Deferred GTAO 시간 필터 CS의 dispatch별 상수다(128 byte, Renderer 30.4절 RS7c3b — 셰이더는
// GtaoTemporal.<멤버>, UE GTAOTemporalFilterCS 파라미터 중 쓰는 칸).
// Renderer/GroundTruthOcclusion.h GtaoTemporalParameters로 채운다.
ROCKS_SHADER_PARAMETERS(Name = "GtaoTemporal", RootConstants)
struct alignas(16) GtaoTemporalConstants {
    // 현재 jitter 없는 clip → 이전 jitter 없는 clip(행 벡터 p·M — historyReset이면 항등)이다.
    shader::ShaderFloat4x4 clipToPrevClip;
    // 장면 사각형(min x·y, 크기 x·y)이다.
    shader::ShaderInt4 rect;
    // 이전 화면 → 이전 UV 배율 x·y, 더함 x·y(UE PrevScreenPositionScaleBias — 이력 viewport)다.
    shader::ShaderFloat4 prevScaleBias;
    // (1 ÷ 장면 extent x·y, 이력 텍스처 폭·높이)다.
    shader::ShaderFloat4 extents;
    // (마커 bit — 1 velocity 없음, blend weight float bit, 0, 0)이다.
    shader::ShaderUint4 control;
};

// screen-space 반사 상수다(Renderer 34.2절 RS10b — UE RenderScreenSpaceReflections, 128 byte 루트
// 상수).
ROCKS_SHADER_PARAMETERS(Name = "ScreenSpaceReflections", RootConstants)
struct alignas(16) ScreenSpaceReflectionConstants {
    // 현재 jitter 없는 clip → 이전 jitter 없는 clip(행 벡터 p·M — historyReset이면 항등)이다.
    shader::ShaderFloat4x4 clipToPrevClip;
    // 이전 화면 → 이전 UV(UE PrevScreenPositionScaleBias)다.
    shader::ShaderFloat4 prevScaleBias;
    // viewport UV → HZB UV 배율 x·y와 그 역 x·y(UE HZBUvFactorAndInvFactor)다.
    shader::ShaderFloat4 hzbUvFactor;
    // (세기, RoughnessMaskScale, 노출 보정, 비트 — 1 velocity 없음, 2 물 픽셀만)이다.
    shader::ShaderFloat4 parameters;
    // 장면 사각형(min x·y, 크기 x·y)이다.
    shader::ShaderInt4 rect;
};

// screen-space 반사 PS의 자원이다(34.2절 RS10b). 모두 Load로 읽는다(UE point 샘플러를 texel
// 계산으로 — HZB R32F는 GLES에서 필터 불가 형식).
ROCKS_SHADER_PARAMETERS(Name = "ScreenSpaceReflectionResources")
struct alignas(16) ScreenSpaceReflectionParameters {
    GraphTextureParameter<shader::ShaderTexture2D<float>> sceneDepth;
    GraphTextureParameter<shader::ShaderTexture2D<>> gbufferA;
    GraphTextureParameter<shader::ShaderTexture2D<>> gbufferB;
    GraphTextureParameter<shader::ShaderTexture2D<>> gbufferC;
    GraphTextureParameter<shader::ShaderTexture2DArray<>> gbufferD;
    // furthest HZB(mip 전체)·velocity(없으면 1×1 마커)·추적 색(이전 TAA history 또는 현재 장면
    // 색)이다.
    GraphTextureParameter<shader::ShaderTexture2D<float>> hzb;
    GraphTextureParameter<shader::ShaderTexture2D<>> sceneVelocity;
    GraphTextureParameter<shader::ShaderTexture2D<>> sceneColor;
};

// VoxelConeTracing voxel화 CS 상수다(Renderer 36.2절 VC2b — dispatch마다 루트 상수 48 byte).
ROCKS_SHADER_PARAMETERS(Name = "VoxelizePass", RootConstants)
struct alignas(16) VoxelizeConstants {
    // (위치 stream byte offset, 위치 stride, index byte offset, index 크기 2·4)다.
    shader::ShaderUint4 mesh;
    // (section의 첫 index, section의 삼각형 수, dispatch의 첫 인스턴스, 그 인스턴스의 첫
    // 삼각형)이다.
    shader::ShaderUint4 range;
    // brick atlas 안 brick 원점 texel(x, y, z)과 dispatch가 만드는 (인스턴스, 삼각형) 짝 수다.
    shader::ShaderUint4 brick;
};

// VoxelConeTracing voxel화 CS의 자원이다(36.2절 VC2b): 메시 정점·index 버퍼 raw
// view(MeshBufferReadUsage), 인스턴스마다 local 위치 → brick voxel 좌표 행렬의 세 행(float4 셋 —
// voxel = dot(행, (p, 1))), brick atlas(RGBA8 3D storage — r = opacity).
ROCKS_SHADER_PARAMETERS(Name = "VoxelizeResources")
struct alignas(16) VoxelizeParameters {
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> voxelPositions;
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> voxelIndices;
    GraphBufferSrvParameter<shader::ShaderByteAddressBuffer> voxelInstances;
    GraphTextureUavParameter<
        shader::ShaderRWTexture3D<shader::ShaderFloat4, shader::ShaderImageRgba8>>
        voxelBrickAtlas;
};

// VoxelConeTracing 지형 voxel화 CS 상수다(Renderer 45.2.12절 TNR1d3c — dispatch마다 루트 상수
// 112 byte). 값은 Renderer/TerrainVoxelPatch.h다.
ROCKS_SHADER_PARAMETERS(Name = "VoxelizeTerrainPass", RootConstants)
struct alignas(16) VoxelizeTerrainConstants {
    // component local 위치 → brick voxel 좌표 행렬의 세 행이다(voxel = dot(행, (p, 1))).
    shader::ShaderFloat4 localToVoxel0;
    shader::ShaderFloat4 localToVoxel1;
    shader::ShaderFloat4 localToVoxel2;
    // (subsection 원점의 local x·y, LOD 칸 하나의 local 폭 x·y)다.
    shader::ShaderFloat4 placement;
    // subsection 안 local 위치 → heightmap mip texel의 (scale x·y, bias x·y)다.
    shader::ShaderFloat4 texelScaleBias;
    // (첫 칸 x·y, 칸 수 x·y)다(subsection 안 LOD 칸).
    shader::ShaderUint4 quads;
    // brick atlas 안 brick 원점 texel(x, y, z)과 읽을 heightmap mip이다.
    shader::ShaderUint4 brick;
};

// VoxelConeTracing 지형 voxel화 CS의 자원이다: heightmap(BGRA8 — R·G가 높이 16 bit), brick atlas다.
ROCKS_SHADER_PARAMETERS(Name = "VoxelizeTerrainResources")
struct alignas(16) VoxelizeTerrainParameters {
    GraphTextureParameter<shader::ShaderTexture2D<>> voxelTerrainHeightmap;
    GraphTextureUavParameter<
        shader::ShaderRWTexture3D<shader::ShaderFloat4, shader::ShaderImageRgba8>>
        voxelBrickAtlas;
};

// VoxelConeTracing 재질 모으기 CS 상수다(Renderer 36.4b절 VC4a — 루트 상수 16 byte): atlas 안 brick
// 원점 texel(xyz)과 slice 대상 안 갱신 번호(w — 타일 행 3w·3w + 1·3w + 2)다.
ROCKS_SHADER_PARAMETERS(Name = "VoxelGatherPass", RootConstants)
struct alignas(16) VoxelGatherConstants {
    shader::ShaderUint4 brick;
};

// 재질 모으기 CS의 자원이다(36.4b절 VC4a): slice 대상 셋(RGBA16Float — 기본색 × 덮음·덮음, 법선
// 합, emissive 합), opacity atlas(읽기), albedo·법선(RGBA8)·emissive(RGBA16Float) atlas(쓰기)다.
ROCKS_SHADER_PARAMETERS(Name = "VoxelGatherResources")
struct alignas(16) VoxelGatherParameters {
    GraphTextureParameter<shader::ShaderTexture2D<>> voxelSliceBaseColor;
    GraphTextureParameter<shader::ShaderTexture2D<>> voxelSliceNormal;
    GraphTextureParameter<shader::ShaderTexture2D<>> voxelSliceEmissive;
    GraphTextureParameter<shader::ShaderTexture3D<>> voxelOpacityRead;
    GraphTextureUavParameter<
        shader::ShaderRWTexture3D<shader::ShaderFloat4, shader::ShaderImageRgba8>>
        voxelAlbedoAtlas;
    GraphTextureUavParameter<
        shader::ShaderRWTexture3D<shader::ShaderFloat4, shader::ShaderImageRgba8>>
        voxelNormalAtlas;
    GraphTextureUavParameter<
        shader::ShaderRWTexture3D<shader::ShaderFloat4, shader::ShaderImageRgba16f>>
        voxelEmissiveAtlas;
};

// VoxelConeTracing 직접광 주입 CS 상수다(Renderer 36.4b절 VC4b — 루트 상수 64 byte).
ROCKS_SHADER_PARAMETERS(Name = "VoxelInjectPass", RootConstants)
struct alignas(16) VoxelInjectConstants {
    // (단계 수, 페이지 수 P, brick pool 한 변, 광원 수)다.
    shader::ShaderUint4 grid;
    // (최소 voxel cm, directional 가시성 길이 cm, injectionMultiplier, emissiveMultiplier)다.
    shader::ShaderFloat4 trace;
    // atlas 안 brick 원점 texel(xyz)과 단계(w)다.
    shader::ShaderUint4 brick;
    // 페이지 최소 모서리(translated world xyz)와 닿는 광원 목록의 광원 테이블 안 자리(float4
    // 번호)다.
    shader::ShaderFloat4 pageMin;
};

// 직접광 주입 CS의 자원이다(36.4b절 VC4b): opacity·albedo·법선·emissive atlas(읽기), 페이지 테이블,
// 단계 테이블, 광원 테이블(RGBA32Float typed — 광원마다 float4 넷), radiance atlas(RGBA16Float
// 쓰기)다.
ROCKS_SHADER_PARAMETERS(Name = "VoxelInjectResources")
struct alignas(16) VoxelInjectParameters {
    GraphTextureParameter<shader::ShaderTexture3D<>> voxelBrickAtlasRead;
    GraphTextureParameter<shader::ShaderTexture3D<>> voxelAlbedoRead;
    GraphTextureParameter<shader::ShaderTexture3D<>> voxelNormalRead;
    GraphTextureParameter<shader::ShaderTexture3D<>> voxelEmissiveRead;
    GraphTextureParameter<shader::ShaderTexture3D<uint32>> voxelPageTable;
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderFloat4>> voxelLevels;
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderFloat4>> voxelLights;
    // 전파(36.4c절 VC5): 직전 radiance(cone 추적 — 주입 entry는 자리만)와 직접 주입 radiance R₀다.
    GraphTextureParameter<shader::ShaderTexture3D<>> voxelRadianceRead;
    GraphTextureParameter<shader::ShaderTexture3D<>> voxelDirectRadianceRead;
    // voxel 전용 태양 그림자 맵(Renderer 36.6e절 BW5e — 장면 그림자 atlas, Load)이다. 태양 맵이
    // 없으면(광원 테이블 뒤 헤더의 단계 마스크 0) 장면 그림자 atlas나 1×1 대체를 묶고 읽지 않는다.
    GraphTextureParameter<shader::ShaderTexture2D<float>> voxelSunDepth;
    GraphTextureUavParameter<
        shader::ShaderRWTexture3D<shader::ShaderFloat4, shader::ShaderImageRgba16f>>
        voxelRadianceAtlas;
};

// VoxelConeTracing voxel AO CS 상수다(Renderer 36.4a절 VC3b — 루트 상수 48 byte).
ROCKS_SHADER_PARAMETERS(Name = "VoxelAmbientOcclusionPass", RootConstants)
struct alignas(16) VoxelAmbientOcclusionConstants {
    // (단계 수, 페이지 수 P, brick pool 한 변, 법선 출처 — 0 GBuffer A·1 깊이 재구성)다. 이름은
    // GLSL 예약어(layout)를 피한다(GLES 상수 버퍼 emulation이 멤버 경로를 찾는다).
    shader::ShaderUint4 grid;
    // (최소 voxel cm, 원뿔 길이 cm, 거리 감쇠 λ 1/cm, ssaoAmount)다.
    shader::ShaderFloat4 trace;
    // view 사각형(최소 x, 최소 y, 크기 x, 크기 y — 픽셀)이다.
    shader::ShaderUint4 viewRect;
    // (radiance 누적 — 1이면 화면 irradiance도 쓴다(모드 ≥ 1, 36.4b절 VC4c), 반사 cone — 1이면
    // 화면 반사도 쓴다(모드 2 Deferred, 36.4d절 VC6), 반투명 볼륨 격자 X — 0이 아니면 볼륨
    // 모드(36.4e절 VC7a), history — 1이면 시간 필터가 history와 섞는다(36.4e절 VC7b))다.
    shader::ShaderUint4 options;
    // (specularAmplifier, 회전 cos θ, 회전 sin θ, history 섞기 가중)이다(36.4d절 VC6·36.4e절 VC7b).
    shader::ShaderFloat4 shading;
};

// VoxelConeTracing voxel AO CS의 자원이다(36.4a절 VC3b): 장면 깊이·GBuffer A(Forward+는 흰 1×1),
// 입력 화면 AO(SSAO·GTAO 결과 또는 흰 1×1), brick atlas(RGBA8 3D — Load만)·페이지 테이블(R32Uint
// 3D), 단계 테이블(RGBA32Float typed — 단계마다 (창 최소 translated world, voxel 크기), (창 원점
// mod P, 페이지 크기)), 출력 화면 AO(RGBA8 R)다.
ROCKS_SHADER_PARAMETERS(Name = "VoxelAmbientOcclusionResources")
struct alignas(16) VoxelAmbientOcclusionParameters {
    GraphTextureParameter<shader::ShaderTexture2D<float>> voxelSceneDepth;
    GraphTextureParameter<shader::ShaderTexture2D<>> voxelGBufferA;
    GraphTextureParameter<shader::ShaderTexture2D<>> voxelInputOcclusion;
    GraphTextureParameter<shader::ShaderTexture3D<>> voxelBrickAtlasRead;
    GraphTextureParameter<shader::ShaderTexture3D<uint32>> voxelPageTable;
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderFloat4>> voxelLevels;
    GraphTextureUavParameter<
        shader::ShaderRWTexture2D<shader::ShaderFloat4, shader::ShaderImageRgba8>>
        voxelOcclusionTarget;
    // radiance atlas(RGBA16Float 3D — 36.4b절 VC4c, 없으면 1×1×1 0)와 화면
    // irradiance(RGBA16Float)다.
    GraphTextureParameter<shader::ShaderTexture3D<>> voxelRadianceRead;
    GraphTextureUavParameter<
        shader::ShaderRWTexture2D<shader::ShaderFloat4, shader::ShaderImageRgba16f>>
        voxelIrradianceTarget;
    // GBuffer B(roughness — Deferred, Forward+는 흰 1×1)와 화면 반사(RGBA16Float premultiplied —
    // 36.4d절 VC6)다.
    GraphTextureParameter<shader::ShaderTexture2D<>> voxelGBufferB;
    GraphTextureUavParameter<
        shader::ShaderRWTexture2D<shader::ShaderFloat4, shader::ShaderImageRgba16f>>
        voxelSpecularTarget;
    // 시간 필터 history(36.4e절 VC7b — 직전 프레임 irradiance(rgb, a = V)·반사·device Z, 없으면
    // 검은 1×1)와 이번 device Z 대상(R32Float — 다음 프레임 history)이다.
    GraphTextureParameter<shader::ShaderTexture2D<>> voxelHistoryLighting;
    GraphTextureParameter<shader::ShaderTexture2D<>> voxelHistorySpecular;
    GraphTextureParameter<shader::ShaderTexture2D<float>> voxelHistoryDepth;
    GraphTextureUavParameter<shader::ShaderRWTexture2D<float, shader::ShaderImageR32f>>
        voxelDepthTarget;
    // 6방향 radiance·opacity(36.6d절 BW5d — 단계 홀짝 텍스처 둘, 끄면 radiance 자리를 묶는다)다.
    GraphTextureParameter<shader::ShaderTexture3D<>> voxelDirectionalOdd;
    GraphTextureParameter<shader::ShaderTexture3D<>> voxelDirectionalEven;
    // 장면 velocity다(36.8절 — 스스로 움직인 표면의 history 자리, 없으면 흰 1×1).
    GraphTextureParameter<shader::ShaderTexture2D<>> voxelSceneVelocity;
};

// VoxelConeTracing 6방향 축소 CS 상수다(Renderer 36.6d절 BW5d — 루트 상수 48 byte).
ROCKS_SHADER_PARAMETERS(Name = "VoxelReducePass", RootConstants)
struct alignas(16) VoxelReduceConstants {
    // (단계 수, 페이지 수 P, brick pool 한 변, 축소 영역 한 변 S)다.
    shader::ShaderUint4 grid;
    // (단계 k, 자식이 아래 단계 축소 영역을 읽는가 1·0, 아래 단계 slab 기준 z, 이 단계 slab 기준
    // z)다.
    shader::ShaderUint4 level;
    // 단계 k − 1 창 local voxel → 단계 k − 1 축소 영역 local voxel 차(창 최소 페이지 × 16 − 아래 창
    // 최소 페이지 × 8)다.
    shader::ShaderInt4 childOffset;
};

// 6방향 축소 CS의 자원이다(36.6d절 BW5d): opacity atlas·페이지 테이블·단계 테이블·radiance
// atlas(읽기), 아래 단계 방향 텍스처(읽기 — 단계 1은 자리), 이 단계 방향 텍스처(RGBA16Float
// 쓰기)다.
ROCKS_SHADER_PARAMETERS(Name = "VoxelReduceResources")
struct alignas(16) VoxelReduceParameters {
    GraphTextureParameter<shader::ShaderTexture3D<>> voxelBrickAtlasRead;
    GraphTextureParameter<shader::ShaderTexture3D<uint32>> voxelPageTable;
    GraphBufferSrvParameter<shader::ShaderBuffer<shader::ShaderFloat4>> voxelLevels;
    GraphTextureParameter<shader::ShaderTexture3D<>> voxelRadianceRead;
    GraphTextureParameter<shader::ShaderTexture3D<>> voxelDirectionalRead;
    GraphTextureUavParameter<
        shader::ShaderRWTexture3D<shader::ShaderFloat4, shader::ShaderImageRgba16f>>
        voxelDirectionalTarget;
};

// SSR 시간 필터 상수다(Renderer 34.2절 RS10c — UE ETAAPassConfig::ScreenSpaceReflections, 128 byte
// 루트 상수).
ROCKS_SHADER_PARAMETERS(Name = "ScreenSpaceReflectionsTemporal", RootConstants)
struct alignas(16) ScreenSpaceReflectionTemporalConstants {
    // 현재 jitter 없는 clip → 이전 jitter 없는 clip(행 벡터 p·M)이다.
    shader::ShaderFloat4x4 clipToPrevClip;
    // 화면 위치 → 이전 history UV(UE ScreenPosToHistoryBufferUV)다.
    shader::ShaderFloat4 historyUv;
    // (화면 위치 자르기 한계 x·y(UE ScreenPosAbsMax), history 노출 보정, 1/preExposure)다.
    shader::ShaderFloat4 parameters;
    // (jitter x·y 픽셀, 프레임 번호 mod 8, 마커 bit)다.
    shader::ShaderFloat4 control;
    // view 사각형(min x·y, 크기 x·y)이다.
    shader::ShaderInt4 rect;
};

// SSR 시간 필터 PS의 자원이다(34.2절 RS10c). 모두 Load로 읽는다. velocity·history·노출이 없으면
// 마커 bit가 막고 그 자리는 reflections를 묶는다.
ROCKS_SHADER_PARAMETERS(Name = "ScreenSpaceReflectionTemporalResources")
struct alignas(16) ScreenSpaceReflectionTemporalParameters {
    GraphTextureParameter<shader::ShaderTexture2D<float>> sceneDepth;
    GraphTextureParameter<shader::ShaderTexture2D<>> sceneVelocity;
    // 이번 프레임 SSR(장면 extent)·이전 출력(그 extent)·직전 노출(1×1 RGBA32Float)이다.
    GraphTextureParameter<shader::ShaderTexture2D<>> reflections;
    GraphTextureParameter<shader::ShaderTexture2D<>> historyTexture;
    GraphTextureParameter<shader::ShaderTexture2D<>> exposure;
};

// 화면 AO CS 둘의 자원이다(Renderer 30.4절 RS7c1 — CS마다 쓰는 멤버만 묶는다). 모두 Load로
// 읽는다(UE point 샘플러를 texel 계산으로 — HZB R32F는 GLES에서 필터 불가 형식).
ROCKS_SHADER_PARAMETERS(Name = "AmbientOcclusionResources")
struct alignas(16) AmbientOcclusionParameters {
    // 장면 깊이(reversed-Z)와 GBuffer A(법선)다.
    GraphTextureParameter<shader::ShaderTexture2D<float>> sceneDepth;
    GraphTextureParameter<shader::ShaderTexture2D<>> gbufferA;
    // furthest HZB(22.9.1절 — mip 전체)다.
    GraphTextureParameter<shader::ShaderTexture2D<float>> hzb;
    // step 입력 setup, upsample 법선·깊이(앞 단계 setup)와 upsample AO(앞 단계 출력)다. GTAO(30.4절
    // RS7c3)도 이 자원 묶음을 쓴다: 공간 필터·upsample 입력 AO는 downsampledAo, 출력은
    // aoTarget이다.
    GraphTextureParameter<shader::ShaderTexture2D<>> setupInput;
    GraphTextureParameter<shader::ShaderTexture2D<>> normalsInput;
    GraphTextureParameter<shader::ShaderTexture2D<>> downsampledAo;
    // 무작위 기저 텍스처(64×64 RG8 — Renderer/AmbientOcclusion.h)다.
    GraphTextureParameter<shader::ShaderTexture2D<>> randomNormals;
    // GTAO 시간 필터(30.4절 RS7c3b)의 velocity(RG16Float)와 직전 시간 필터 출력(RGBA8Unorm R —
    // 없으면 흰 1×1)이다. 다른 pass는 흰 1×1을 묶는다.
    GraphTextureParameter<shader::ShaderTexture2D<>> sceneVelocity;
    GraphTextureParameter<shader::ShaderTexture2D<>> history;
    // setup 쓰기 대상(RGBA16Float)과 AO 쓰기 대상(RGBA8Unorm — R)이다.
    GraphTextureUavParameter<
        shader::ShaderRWTexture2D<shader::ShaderFloat4, shader::ShaderImageRgba16f>>
        setupTarget;
    GraphTextureUavParameter<
        shader::ShaderRWTexture2D<shader::ShaderFloat4, shader::ShaderImageRgba8>>
        aoTarget;
};

// illuminance 노출의 축소 휘도 CS 자원이다(Renderer 51.4.6절 PP1f4 — 엔진 타입
// ExposureIlluminanceSetupCompute, UE FSetupExposureIlluminanceCS): 장면 색(Load)과 축소
// 휘도(R32Float)다.
ROCKS_SHADER_PARAMETERS(Name = "ExposureIlluminanceSetup")
struct alignas(16) ExposureIlluminanceSetupParameters {
    GraphTextureParameter<shader::ShaderTexture2D<>> illuminanceSceneColor;
    GraphTextureUavParameter<shader::ShaderRWTexture2D<float, shader::ShaderImageR32f>>
        illuminanceSetupTarget;
};

// 축소 휘도 CS의 dispatch별 상수다(64 byte — 셰이더는 ExposureIlluminanceSetupRoot.<멤버>).
ROCKS_SHADER_PARAMETERS(Name = "ExposureIlluminanceSetupRoot", RootConstants)
struct alignas(16) ExposureIlluminanceSetupConstants {
    // illuminance 사각형 min x·y와 폭·높이다.
    shader::ShaderInt4 illuminanceRect;
    // 장면 색의 view 사각형 min x·y와 폭·높이다.
    shader::ShaderInt4 illuminanceSceneRect;
    // 노출 휘도 가중 rgb와 휘도 하한(UE LuminanceMin)이다.
    shader::ShaderFloat4 illuminanceWeights;
    // 색에 곱하는 배율, 휘도에 곱하는 배율, 하한을 거는가(0·1)(나머지 0)다.
    shader::ShaderFloat4 illuminanceScales;
};

// illuminance 노출의 계산 CS 자원이다(Renderer 51.4.6절 PP1f4 — 엔진 타입
// ExposureIlluminanceCompute, UE FCalculateExposureIlluminanceCS): 장면 색·emissive 휘도(축소 CS
// 출력)·깊이·GBuffer·PreintegratedGF는 Load로, 반투명 조명 볼륨은 bilinear clamp로 읽고
// illuminance 휘도(R32Float)를 쓴다.
ROCKS_SHADER_PARAMETERS(Name = "ExposureIlluminance")
struct alignas(16) ExposureIlluminanceParameters {
    GraphTextureParameter<shader::ShaderTexture2D<>> illuminanceSceneColor;
    GraphTextureParameter<shader::ShaderTexture2D<float>> illuminanceEmissive;
    GraphTextureParameter<shader::ShaderTexture2D<float>> sceneDepth;
    GraphTextureParameter<shader::ShaderTexture2D<>> gbufferA;
    GraphTextureParameter<shader::ShaderTexture2D<>> gbufferB;
    GraphTextureParameter<shader::ShaderTexture2D<>> gbufferC;
    // D가 없는 view는 1×1 0 텍스처다(Deferred 조명과 같다).
    GraphTextureParameter<shader::ShaderTexture2DArray<>> gbufferD;
    // PreintegratedGF(128×32 RG — sky 자원)다.
    GraphTextureParameter<shader::ShaderTexture2D<>> preintegratedGf;
    // 볼륨이 없는 view는 검은 1³이다.
    TranslucencyLightingVolumeResources translucencyLightingVolume;
    GraphTextureUavParameter<shader::ShaderRWTexture2D<float, shader::ShaderImageR32f>>
        illuminanceTarget;
};

// illuminance 계산 CS의 dispatch별 상수다(80 byte — 셰이더는 ExposureIlluminanceRoot.<멤버>).
ROCKS_SHADER_PARAMETERS(Name = "ExposureIlluminanceRoot", RootConstants)
struct alignas(16) ExposureIlluminanceConstants {
    // illuminance 사각형 min x·y와 폭·높이다.
    shader::ShaderInt4 illuminanceRect;
    // 장면 색의 view 사각형 min x·y와 폭·높이다.
    shader::ShaderInt4 illuminanceSceneRect;
    // 노출 휘도 가중 rgb와 휘도 하한(UE LuminanceMin)이다.
    shader::ShaderFloat4 illuminanceWeights;
    // 볼륨 표본 위치 bias(cm), 휘도 배율, albedo 휘도 하한, 장면 색 재구성(0·1)이다.
    shader::ShaderFloat4 illuminanceMaterial;
    // preExposure, 1 ÷ preExposure(나머지 0)다.
    shader::ShaderFloat4 illuminanceScales;
};

// 후처리 histogram CS의 dispatch별 상수다(96 byte, Renderer 29.3절 RS6a — 생성 HLSL
// /Engine/Generated/RendererShaders/PostHistogramConstants.rsh, 셰이더는 PostHistogram.<멤버>로
// 읽는다). Renderer/PostChainGpu가 Renderer/PostExposure.h 파라미터로 채운다.
ROCKS_SHADER_PARAMETERS(Name = "PostHistogram", RootConstants)
struct alignas(16) PostHistogramConstants {
    // view 사각형 min x·y와 끝 x·y(끝은 제외)다.
    shader::ShaderInt4 rect;
    // histogram scale·bias, LuminanceMin, 1 ÷ preExposure다.
    shader::ShaderFloat4 histogram;
    // 휘도 가중 rgb와 흑 bucket 가중이다.
    shader::ShaderFloat4 weights;
    // 1 ÷ view 넓이(나머지 0)다.
    shader::ShaderFloat4 area;
    // x 방향 group 수(나머지 0)다.
    shader::ShaderUint4 groups;
    // 미터링 mask 켬(0·1 — 51.4.2절 PP1b3, 나머지 0)이다.
    shader::ShaderUint4 mask;
};

// 노출 CS의 dispatch별 상수다(96 byte, Renderer 29.3절 RS6a — 셰이더는 EyeAdaptation.<멤버>).
ROCKS_SHADER_PARAMETERS(Name = "EyeAdaptation", RootConstants)
struct alignas(16) EyeAdaptationConstants {
    // histogram scale·bias, 낮은·높은 백분율(비율)이다.
    shader::ShaderFloat4 histogram;
    // 최소·최대 평균 휘도, 회색 보정, 프레임 간격(초)이다.
    shader::ShaderFloat4 luminance;
    // 올림·내림 속도와 지수 배율 M 둘이다.
    shader::ShaderFloat4 speed;
    // 지수 전환 거리, 강제 목표(0·1), 수동(0·1 — histogram 없이 최소 평균), 이력 있음(0·1)이다.
    shader::ShaderFloat4 control;
    // histogram 행 수(나머지 0)다.
    shader::ShaderUint4 rows;
    // 보정 커브 LUT texel 배율·치우침(51.4.6절 PP1f2 — 쓰지 않으면 0·0과 흰 LUT), 1 ÷ LuminanceMax,
    // 0이다.
    shader::ShaderFloat4 curve;
};

// Basic 노출 CS의 dispatch별 상수다(96 byte, Renderer 51.4.2절 PP1b2 — 셰이더는
// BasicEyeAdaptation.<멤버>). 적응 칸(luminance·speed·control)은 EyeAdaptationConstants와 같다.
ROCKS_SHADER_PARAMETERS(Name = "BasicEyeAdaptation", RootConstants)
struct alignas(16) BasicEyeAdaptationConstants {
    // histogram scale·bias, 흑 bucket 가중(나머지 0)이다.
    shader::ShaderFloat4 histogram;
    // 최소·최대 평균 휘도, 회색 보정, 프레임 간격(초)이다.
    shader::ShaderFloat4 luminance;
    // 올림·내림 속도와 지수 적응 M 둘이다.
    shader::ShaderFloat4 speed;
    // 지수 전환 거리, 바로 목표(0·1), 0, 이력 있음(0·1)이다.
    shader::ShaderFloat4 control;
    // 사슬 마지막 단 사각형 폭·높이(원점 — 나머지 0)다.
    shader::ShaderUint4 rect;
    // 보정 커브 LUT texel 배율·치우침(51.4.6절 PP1f2), 1 ÷ LuminanceMax, 미터링 mask 켬(0·1
    // — 51.4.2절 PP1b3)이다.
    shader::ShaderFloat4 curve;
};

// 후처리 tone map PS의 그리기별 상수다(128 byte, Renderer 29.4절 RS6a·29.8절 RS6c·46.4절 HO1 —
// 셰이더는 PostTonemap.<멤버>).
ROCKS_SHADER_PARAMETERS(Name = "PostTonemap", RootConstants)
struct alignas(16) PostTonemapConstants {
    // SceneColor view 사각형 min x·y와 출력 사각형 min x·y다.
    shader::ShaderInt4 rect;
    // 1 ÷ 출력 폭·높이, vignette 강도, 1 ÷ preExposure다.
    shader::ShaderFloat4 outputScale;
    // 화면 좌표(y는 아래가 +) → vignette 자리(y는 위가 +) 배율 x·y(ComputeVignetteSpace — y 배율은
    // 음수), LUT 한 변 크기, 부호화 값을 그대로 씀(0·1 — 1이면
    // LDR 중간, 0이면 sRGB 표시 대상에 선형 — 29.8절)이다.
    shader::ShaderFloat4 vignette;
    // bloom 텍스처 폭·높이, bloom 있음(0·1)(나머지 0)이다(29.7절 RS6b).
    shader::ShaderFloat4 bloom;
    // sharpen ÷ 6, 양자화 dither 폭(0이면 없음 — 1/255), grain UV 오프셋 x·y다(29.8절 RS6c).
    shader::ShaderFloat4 finish;
    // 1 ÷ SceneColor 텍스처 폭·높이(grain UV), view 사각형 폭·높이(sharpen 이웃 clamp)다.
    shader::ShaderFloat4 grain;
    // 알파 전파(0·1 — 출력 a = 장면 색 a, 아니면 1), 반전(0·1 — 사슬 마지막 단일 때만 1 −
    // a)(46.4절 HO1), LUT 칸 간격(0 로그·1 PQ — 51.8.3절 PP5a), 장면 색에 BloomApply 배율을
    // 곱함(0·1 — 51.8.11절 PP5c)이다.
    shader::ShaderFloat4 alpha;
    // LUT 값이 PQ 신호(0·1), 1 ÷ 표시 색 1.0의 nit, 그 색이 Rec.2020(0·1), gamma만 tone map의
    // 지수다(51.8.15절 PP5d1).
    shader::ShaderFloat4 display;
};

// FXAA PS의 그리기별 상수다(48 byte, Renderer 29.8절 RS6c — 셰이더는 PostFxaa.<멤버>).
ROCKS_SHADER_PARAMETERS(Name = "PostFxaa", RootConstants)
struct alignas(16) PostFxaaConstants {
    // 출력 사각형 min x·y, 알파 전파(0·1 — 출력 a = 결과 표본 a, 아니면 1), 반전(0·1 — 사슬 마지막
    // 단일 때만 1 − a — 46.4절 HO1)이다. 입력은 원점 사각형이다.
    shader::ShaderInt4 area;
    // 입력 텍스처 폭·높이(= render 크기, 나머지 0)다.
    shader::ShaderFloat4 extents;
    // UE fxaaQualitySubpix·EdgeThreshold·EdgeThresholdMin, 선형으로 되돌림(0·1)이다.
    shader::ShaderFloat4 quality;
};

// SMAA PS 셋의 그리기별 상수다(48 byte, Renderer 53.8절 FU8 — 셰이더는 PostSmaa.<멤버>).
ROCKS_SHADER_PARAMETERS(Name = "PostSmaa", RootConstants)
struct alignas(16) PostSmaaConstants {
    // 가장자리 pass: 장면 색 사각형 min x·y, 휘도로 찾는가(0·1), 0이다. 섞는 pass: 출력 사각형 min
    // x·y, 가시화(SmaaVisualization 값), 선형으로 되돌림(0·1)이다.
    shader::ShaderInt4 area;
    // 알파 전파(0·1), 반전(0·1), 직선·대각선 탐색 걸음 수(대각선 0이면 찾지 않는다)다.
    shader::ShaderInt4 options;
    // 폭·높이(= render 크기), 가장자리 임계값, 모서리에서 남기는 비율(1이면 줄이지 않는다)이다.
    shader::ShaderFloat4 extents;
};

// canvas 글자 PS의 그리기별 상수다(48 byte, Renderer 51.4.5절 PP1e1 — 셰이더는
// PostCanvasText.<멤버>).
ROCKS_SHADER_PARAMETERS(Name = "PostCanvasText", RootConstants)
struct alignas(16) PostCanvasTextConstants {
    // 출력 사각형 min x·y, 줄 수, 선형으로 되돌림(0·1)이다. 입력은 원점 사각형이다.
    shader::ShaderInt4 area;
    // 입력 폭·높이, 문자 표 폭(나머지 0)이다.
    shader::ShaderInt4 sizes;
    // 알파 전파(0·1 — 출력 a = 입력 a, 아니면 1), 반전(0·1 — 사슬 마지막 단일 때만 1 − a)(나머지
    // 0)이다(46.4절 HO1).
    shader::ShaderInt4 alpha;
};

// 지역 노출 가시화 PS의 그리기별 상수다(80 byte, Renderer 51.4.5절 PP1e2 — 셰이더는
// VisualizeLocalExposure.<멤버>, UE PostProcessVisualizeLocalExposure.usf). 출력 사각형 UV가
// HDR·LDR·fusion 입력의 view UV다.
ROCKS_SHADER_PARAMETERS(Name = "VisualizeLocalExposure", RootConstants)
struct alignas(16) VisualizeLocalExposureConstants {
    // 출력 사각형 min x·y, 방식(UE DebugMode 1–9)(나머지 0)이다.
    shader::ShaderInt4 area;
    // 출력 사각형 폭·높이, 1 ÷ preExposure, 선형으로 되돌림(0·1 — sRGB 표시 대상)이다. 이름은
    // GLSL 예약어(input·output)를 피한다(GLES 상수 에뮬레이션이 멤버 경로로 찾는다).
    shader::ShaderFloat4 target;
    // HDR 장면 색 view 사각형 min x·y와 폭·높이다.
    shader::ShaderInt4 scene;
    // HDR 장면 색 텍스처 폭·높이, LDR 입력(원점 사각형) 폭·높이다.
    shader::ShaderFloat4 extents;
    // fusion 텍스처(원점 사각형) 폭·높이, 출력 a(1, 마지막 단 반전이면 0)(나머지 0)다.
    shader::ShaderFloat4 fusion;
};

// 가시화 칸 섞기 PS의 그리기별 상수다(32 byte, Renderer 51.4.5절 PP1e2 — 셰이더는
// VisualizeBuffer.<멤버>, UE PostProcessVisualizeBuffer.usf).
ROCKS_SHADER_PARAMETERS(Name = "VisualizeBuffer", RootConstants)
struct alignas(16) VisualizeBufferConstants {
    // 칸 사각형 min x·y와 폭·높이다.
    shader::ShaderInt4 area;
    // 칸 텍스처(원점 사각형) 폭·높이(나머지 0)다(GLSL 예약어 input을 피한 이름).
    shader::ShaderFloat4 source;
};

// HDR 가시화 PS의 그리기별 상수다(128 byte, Renderer 51.4.5절 PP1e3 — 셰이더는 VisualizeHdr.<멤버>,
// UE PostProcessVisualizeHDR.usf). 출력 사각형 UV가 HDR·LDR 입력의 view UV다.
ROCKS_SHADER_PARAMETERS(Name = "VisualizeHdr", RootConstants)
struct alignas(16) VisualizeHdrConstants {
    // illuminance 사각형 min x·y(51.4.6절 PP1f4 — 쓰지 않으면 0), debug type(UE
    // VisualizeDebugType), illuminance 계(0·1)다.
    shader::ShaderInt4 area;
    // 출력 사각형(원점 — LDR 입력과 같은 크기) 폭·높이, 1 ÷ preExposure, 휘도 배율(UE
    // LuminanceScale)이다.
    shader::ShaderFloat4 target;
    // HDR 장면 색 view 사각형 min x·y와 폭·높이다.
    shader::ShaderInt4 scene;
    // HDR 장면 색 텍스처 폭·높이, illuminance 사각형 폭·높이(51.4.6절 PP1f4 — 0이면 illuminance를
    // 쓰지 않는 view, 음수면 쓰지만 텍스처가 없는 view)다.
    shader::ShaderFloat4 extents;
    // histogram scale·bias, 낮은·높은 백분율(비율)이다.
    shader::ShaderFloat4 histogram;
    // LuminanceMin, LuminanceMax, 최소·최대 평균 휘도다.
    shader::ShaderFloat4 luminance;
    // film slope, toe, shoulder, blackClip이다.
    shader::ShaderFloat4 film;
    // film whiteClip, 노출 휘도 가중 rgb(UE EyeAdaptation_LuminanceWeights — 51.4.6절 PP1f2)다.
    shader::ShaderFloat4 tone;
};

// DOF 가시화 PS의 그리기별 상수다(48 byte, Renderer 51.5.11절 PP2f — 셰이더는
// VisualizeDepthOfField.<멤버>, UE PostProcessVisualizeDOF.usf).
ROCKS_SHADER_PARAMETERS(Name = "VisualizeDepthOfField", RootConstants)
struct alignas(16) VisualizeDepthOfFieldConstants {
    // 깊이 텍스처의 view 사각형 min x·y와 폭·높이다.
    shader::ShaderInt4 depthRect;
    // 출력(원점 사각형 — LDR 입력과 같은 크기) 폭·높이, 1 ÷ view 깊이 = device Z × z + w다.
    shader::ShaderFloat4 target;
    // 초점 거리, 초점 구간, 앞·뒤 전이 거리(cm)다.
    shader::ShaderFloat4 focus;
};

// 움직임 가시화 PS 둘(motion blur·재투영)의 상수 블록이다(Renderer 51.6.8절 PP3d — 셰이더는
// 멤버 이름 그대로, 원문 /Engine/Private/PostProcess/VisualizeMotion.rsh).
ROCKS_SHADER_PARAMETERS(Name = "VisualizeMotion")
struct alignas(16) VisualizeMotionConstants {
    // 깊이·velocity 텍스처의 view 사각형 min x·y와 폭·높이다.
    shader::ShaderInt4 depthRect;
    // 출력(원점 사각형 — LDR 입력과 같은 크기) 폭·높이, 이전 프레임 색 텍스처의 폭·높이다.
    shader::ShaderFloat4 target;
    // motion blur 가시화 방식(0–2), 월드 격자를 그리는가, 직교 view인가, velocity가 있는가다.
    shader::ShaderInt4 options;
    // 카메라 월드 위치를 격자 주기(4096 cm)로 나눈 나머지(w 0)다.
    shader::ShaderFloat4 worldOrigin;
    // 현재 → 이전 clip 행렬과 clip → 카메라 상대 월드 행렬(둘 다 jitter 없음)이다.
    shader::ShaderFloat4x4 clipToPrevClip;
    shader::ShaderFloat4x4 clipToTranslatedWorld;
};

// histogram 행 축소 CS의 dispatch별 상수다(16 byte, Renderer 51.4.5절 PP1e3 — 셰이더는
// PostHistogramReduce.<멤버>).
ROCKS_SHADER_PARAMETERS(Name = "PostHistogramReduce", RootConstants)
struct alignas(16) PostHistogramReduceConstants {
    // histogram 행 수(나머지 0)다.
    shader::ShaderUint4 rows;
};

// spatial upscale PS의 그리기별 상수다(64 byte, Renderer 29.8절 RS6c·46.4절 HO1 — 셰이더는
// PostUpscale.<멤버>).
ROCKS_SHADER_PARAMETERS(Name = "PostUpscale", RootConstants)
struct alignas(16) PostUpscaleConstants {
    // 출력 사각형 min x·y, 방식(UpscaleMethod 값), 선형으로 되돌림(0·1)이다.
    shader::ShaderInt4 area;
    // 입력 폭·높이(= render 크기), 출력 사각형 폭·높이다.
    shader::ShaderFloat4 sizes;
    // 알파 전파(0·1 — UE ProcessAlpha, 아니면 1), 반전(0·1)(나머지 0)이다(46.4절 HO1).
    shader::ShaderInt4 alpha;
    // Gaussian에서 빼는 Laplacian의 양, 선명화 세기(53.8절 FU8)(나머지 0)다.
    shader::ShaderFloat4 resample;
};

// TAA 뒤 AfterMotionBlur 합성 CS의 dispatch별 상수다(48 byte, Renderer 28.4.2절 RS5c3 — 셰이더는
// PostTranslucencyCompose.<멤버>, UE ComposeSeparateTranslucency.usf의
// ScreenPosToSeparateTranslucencyUV· SeparateTranslucencyUVMin·Max). 출력은 원점 사각형(장면 색
// 입력과 같은 크기)이다.
ROCKS_SHADER_PARAMETERS(Name = "PostTranslucencyCompose", RootConstants)
struct alignas(16) PostTranslucencyComposeConstants {
    // 분리 색의 render 사각형 min x·y와 크기 x·y(texel)다.
    shader::ShaderInt4 sourceRect;
    // 분리 색 텍스처 폭·높이, 출력 폭·높이다.
    shader::ShaderFloat4 extents;
    // alpha 통과(0·1 — 46.8절 HO5, primitive alpha holdout view: 출력 α = 장면 색 α, 아니면
    // S.a·a)(나머지 0)다.
    shader::ShaderInt4 alpha;
};

// TAA MainUpsampling CS의 dispatch별 상수다(128 byte, Renderer 29.9절 RS6d1 — 셰이더는
// PostTemporalAA.<멤버>). 출력은 원점 사각형 새 history(출력 크기)다.
ROCKS_SHADER_PARAMETERS(Name = "PostTemporalAA", RootConstants)
struct alignas(16) PostTemporalAAConstants {
    // 현재 jitter 없는 clip → 이전 jitter 없는 clip(행 벡터 p·M — reset이면 항등)이다.
    shader::ShaderFloat4x4 clipToPrevClip;
    // 입력 view 사각형 min x·y와 render 크기 x·y(texel)다.
    shader::ShaderInt4 inputRect;
    // 입력(장면 색·깊이·velocity) 텍스처 폭·높이, 출력 폭·높이다.
    shader::ShaderInt4 extents;
    // jitter x·y(render 픽셀), 프레임 번호 mod 8(양자화), 1 ÷ preExposure다.
    shader::ShaderFloat4 jitterExposure;
    // history 텍스처 폭·높이, preExposure 보정(이번 ÷ history), 마커 bit(1 cut, 2 노출 있음, 4
    // velocity 없음, 8 알파 전파 — 46.4절 HO1, 16 스텐실 responsive AA — 53.8절)다.
    shader::ShaderFloat4 history;
};

// bloom 축소 CS의 dispatch별 상수다(96 byte, Renderer 29.7절 RS6b — 셰이더는
// BloomDownsample.<멤버>). half-res 장면 색은 SceneColor view 사각형에서 표본 하나, 사슬 단은 앞
// 단에서 고품질 넷, bloom setup은 같은 크기 Load + threshold다(51.4.2절 PP1b1).
ROCKS_SHADER_PARAMETERS(Name = "BloomDownsample", RootConstants)
struct alignas(16) BloomDownsampleConstants {
    // 입력 사각형 min x·y와 크기 x·y(texel)다.
    shader::ShaderInt4 sourceRect;
    // 입력 텍스처 폭·높이, 출력 폭·높이다.
    shader::ShaderFloat4 extents;
    // 갈래(0 bilinear 하나, 1 넷 평균, 2 Load — BloomDownsampleMode), threshold 있음(0·1),
    // threshold, 1 ÷ preExposure다.
    shader::ShaderFloat4 control;
    // bloom 휘도 가중 rgb(나머지 0)다.
    shader::ShaderFloat4 luminance;
    // Basic 노출 log 휘도 알파(51.4.2절 PP1b2): 켬(0·1), histogram scale·bias, 휘도 하한이다.
    shader::ShaderFloat4 logLuminance;
    // 노출 휘도 가중 rgb(Basic 노출 알파 — 51.4.6절 PP1f2 UE EyeAdaptation_LuminanceWeights, 나머지
    // 0)다.
    shader::ShaderFloat4 exposureWeights;
};

// bloom blur CS의 dispatch별 상수다(80 byte, Renderer 29.7절 RS6b — 셰이더는 BloomBlur.<멤버>).
// 출력 픽셀 중심 UV + 커널 위치 × offset에서 BloomFilter를 읽고 가중 × tint로 더한다.
ROCKS_SHADER_PARAMETERS(Name = "BloomBlur", RootConstants)
struct alignas(16) BloomBlurConstants {
    // BloomFilter 텍스처 폭·높이, 출력 폭·높이다.
    shader::ShaderFloat4 sizes;
    // 커널 위치 1 texel의 UV 이동 x·y(축 ÷ 원래 단 크기), clamp 반경, 정수 반경이다.
    shader::ShaderFloat4 kernel;
    // 가중 배율 rgb(가로 pass 1, 세로 pass tint), additive 있음(0·1)이다.
    shader::ShaderFloat4 tint;
    // BloomAdditive 텍스처 폭·높이, mirror 주소(0·1 — 지역 노출 blurred 휘도, 51.4.3절
    // PP1c1)(나머지 0)다.
    shader::ShaderFloat4 additive;
};

// 지역 노출 파라미터 상수 블록이다(96 byte, Renderer 51.4.3절 PP1c — UE FLocalExposureParameters,
// 생성 HLSL /Engine/Generated/RendererShaders/LocalExposureConstants.rsh). root constant가 아니라
// 멤버가 셰이더 전역 이름이다(그래서 localExposure 접두). 노출 CS 둘(PP1c1)·tone map·bloom
// setup(PP1c2)이 pass 안에서 SetConstantData로 묶는다. Renderer/PostLocalExposure.h 파라미터로
// 채우고, 꺼져 있으면 모두 0이다.
ROCKS_SHADER_PARAMETERS(Name = "LocalExposure")
struct alignas(16) LocalExposureConstants {
    // highlight·shadow 대비(커브 곱), detail 배율, blurred 섞는 비다.
    shader::ShaderFloat4 localExposureContrast;
    // middle grey 보정, grid UV scale x·y, 방식(0 끔·1 Bilateral·2 Fusion — 51.4.4절 PP1d, UE
    // LOCAL_EXPOSURE_MODE)이다.
    shader::ShaderFloat4 localExposureMiddle;
    // highlight·shadow threshold, highlight·shadow 역 범위(max(1 − 세기, 0))다.
    shader::ShaderFloat4 localExposureThreshold;
    // grid 타일 x·y, blurred 폭·높이(blurred가 없으면 0 — 셰이더가 0을 쓴다)다.
    shader::ShaderUint4 localExposureGrid;
    // histogram scale·bias, LuminanceMin, 0이다(tone map·bloom setup이 grid 깊이와 휘도를 계산한다
    // — 51.4.3절 PP1c2 개정 530).
    shader::ShaderFloat4 localExposureHistogram;
    // 노출 휘도 가중 rgb(51.4.6절 PP1f2 — UE EyeAdaptation_LuminanceWeights, 나머지 0)다.
    shader::ShaderFloat4 localExposureWeights;
};

// 지역 노출 grid CS의 dispatch별 상수다(48 byte, Renderer 51.4.3절 PP1c1 — 셰이더는
// LocalExposureGrid.<멤버>).
ROCKS_SHADER_PARAMETERS(Name = "LocalExposureGrid", RootConstants)
struct alignas(16) LocalExposureGridConstants {
    // 입력 사각형 min x·y와 끝 x·y(끝은 제외)다.
    shader::ShaderInt4 rect;
    // histogram scale·bias, LuminanceMin, 1 ÷ preExposure다.
    shader::ShaderFloat4 histogram;
    // 노출 휘도 가중 rgb(나머지 0)다.
    shader::ShaderFloat4 weights;
};

// 지역 노출 blurred 입력 log 휘도 CS의 dispatch별 상수다(48 byte, Renderer 51.4.3절 PP1c1 —
// 셰이더는 LocalExposureLogLuminance.<멤버>).
ROCKS_SHADER_PARAMETERS(Name = "LocalExposureLogLuminance", RootConstants)
struct alignas(16) LocalExposureLogLuminanceConstants {
    // 입력·출력 폭·높이(원점 — 나머지 0)다.
    shader::ShaderUint4 size;
    // 0, 0, LuminanceMin, 1 ÷ preExposure다.
    shader::ShaderFloat4 histogram;
    // 노출 휘도 가중 rgb(나머지 0)다.
    shader::ShaderFloat4 weights;
};

// exposure fusion setup CS의 dispatch별 상수다(80 byte, Renderer 51.4.4절 PP1d — 셰이더는
// LocalExposureFusionSetup.<멤버>).
ROCKS_SHADER_PARAMETERS(Name = "LocalExposureFusionSetup", RootConstants)
struct alignas(16) LocalExposureFusionSetupConstants {
    // 장면 색 사각형 min x·y, 크기 폭·높이다(출력은 원점 사각형 같은 크기).
    shader::ShaderInt4 rect;
    // film slope, toe, shoulder, blackClip이다.
    shader::ShaderFloat4 film;
    // film whiteClip, 목표 휘도(CVar), highlight·shadow 노출 배율이다.
    shader::ShaderFloat4 fusion;
    // 0, LuminanceMin, 1 ÷ preExposure, 0이다.
    shader::ShaderFloat4 luminance;
    // 노출 휘도 가중 rgb(51.4.6절 PP1f2, 나머지 0)다.
    shader::ShaderFloat4 exposureWeights;
};

// exposure fusion 섞기 CS의 dispatch별 상수다(32 byte, Renderer 51.4.4절 PP1d — 셰이더는
// LocalExposureFusionBlend.<멤버>).
ROCKS_SHADER_PARAMETERS(Name = "LocalExposureFusionBlend", RootConstants)
struct alignas(16) LocalExposureFusionBlendConstants {
    // 단 폭·높이, 굵은 단 폭·높이(가장 굵은 단이면 0)다.
    shader::ShaderUint4 size;
    // Laplacian(0·1 — 굵은 단이 있으면 1, UE LAPLACIAN)이다(나머지 0).
    shader::ShaderUint4 control;
};

// deferred decal 그리기마다의 상수다(Renderer 30.5절 개정 136 — UE FDeferredDecalVS·PS 파라미터,
// PerDraw 상수 블록: 루트 상수 128 byte보다 커 그리기마다 SetConstantData).
// Renderer/DecalRendering.h ComputeDecalTransforms로 채운다. 셰이더는 멤버 이름 그대로 읽는다.
ROCKS_SHADER_PARAMETERS(Name = "Decal")
struct alignas(16) DecalConstants {
    // decal local(−1..1 box) → clip(UE FrustumComponentToClip — jitter 포함)이다.
    shader::ShaderFloat4x4 decalToClip;
    // (SvPosition xy, device z, 1) → decal local 동차(UE SvPositionToDecal)다.
    shader::ShaderFloat4x4 svPositionToDecal;
    // decal local → 상대 world(decalPositionHigh 기준 — UE DecalToWorld 상대 행렬)다.
    shader::ShaderFloat4x4 decalToRelative;
    // (decal 원점 world 상위 xyz, 0)이다(UE DecalPositionHigh).
    shader::ShaderFloat4 decalPositionHigh;
    // (1 ÷ 축 scale xyz, 0)이다(UE DecalToWorldInvScale).
    shader::ShaderFloat4 decalInvScale;
    // (decal X축 단위 벡터, 0)이다(UE DecalOrientation).
    shader::ShaderFloat4 decalOrientation;
    // (화면 크기 fade alpha, 수명 alpha, 데칼의 번호, 0)이다(UE DecalParams). 번호는 겹친 데칼이
    // 가상 텍스처의 피드백을 적을 칸을 고른다.
    shader::ShaderFloat4 decalParams;
    // decal 색이다(UE DecalColorParam).
    shader::ShaderFloat4 decalColor;
};

// 이종 볼륨 단일 산란 dispatch마다의 상수다(Renderer 47.5b절 HV2 — UE
// FRenderSingleScatteringWithLiveShadingCS 파라미터의 볼륨·광선 몫, PerDraw 상수 블록: dispatch마다
// SetConstantData). Renderer/HeterogeneousVolume.h ComputeHeterogeneousVolumeConstants가 채운다.
// 셰이더(/Engine/Private/HeterogeneousVolumes/HeterogeneousVolumeSingleScattering.rsf)는 멤버 이름
// 그대로 읽는다. 행렬은 행 벡터(p·M)다.
ROCKS_SHADER_PARAMETERS(Name = "HeterogeneousVolume")
struct alignas(16) HeterogeneousVolumeConstants {
    // instance(voxel 격자) → translated world(UE LocalToWorld = InstanceToLocal × LocalToWorld,
    // 카메라 기준)와 그 역행렬이다.
    shader::ShaderFloat4x4 hvLocalToTranslated;
    shader::ShaderFloat4x4 hvTranslatedToLocal;
    // instance → 상대 world(hvPositionHigh 기준 — 머티리얼 primitive 값, decal과 같은 규칙)와
    // (instance 원점 world 상위 xyz, 0)이다.
    shader::ShaderFloat4x4 hvLocalToRelative;
    shader::ShaderFloat4 hvPositionHigh;
    // (local bounds 중심 xyz, 최대 추적 거리 cm)와 (local bounds 반 크기 xyz, 최대 step 수 —
    // float)다.
    shader::ShaderFloat4 hvBoundsOrigin;
    shader::ShaderFloat4 hvBoundsExtent;
    // (voxel 해상도 xyz — float, 0)이다.
    shader::ShaderFloat4 hvResolution;
    // (step 크기 — 0 이하면 voxel에서, step 계수, 그림자 step 크기, 그림자 step 계수)다.
    shader::ShaderFloat4 hvSteps;
    // (광원 번호 목록 offset, 광원 수, Beer 카메라 텍스처 쓰기 0/1 — 47.5e절 HV6c1, 겹친 볼륨의
    // AVSM 카메라 기록 위치 + 1 — HV6c2, 0이면 행진)이다. 카메라 그림자 맵 CS(HV6c2)는 z = 장면
    // 깊이 자르기 0/1이고 hvView.x = 카메라 축소 배율이다.
    shader::ShaderUint4 hvLights;
    // 조명 캐시(47.5c절 HV3): (캐시 해상도 xyz — float, 캐시를 쓰지 않으면 0, 그림자 bias cm —
    // UE CalcShadowBias), (voxel 범위 min xyz, 캐시 방식 0–2), (voxel 범위 max xyz, 발광·투과율
    // 적용 0/1 — UE bApplyEmissionAndTransmittance)다.
    shader::ShaderFloat4 hvLightingCache;
    shader::ShaderUint4 hvCacheVoxelMin;
    shader::ShaderUint4 hvCacheVoxelMax;
    // (최대 그림자 추적 거리 cm — UE MaxShadowTraceDistance, 그림자 맵 CS의 기록 위치, AVSM 절대·
    // 상대 오차 문턱 — 47.5e절 HV6a·HV6b)이다.
    shader::ShaderFloat4 hvShadow;
    // 안개(47.5d절 HV5): (안개 배수 — 방식 0은 광원 수, 방식 1은 이 dispatch 광원이 있으면 1, 방식
    // 2는 1, 안개 방식 0–2, height fog 0/1, 볼륨 안개 0/1)다(float).
    shader::ShaderFloat4 hvFog;
    // (축소 배율, jitter 0/1, holdout 0/1 — 볼륨 holdout ∧ view primitive holdout, 오프라인 0/1)다.
    shader::ShaderUint4 hvView;
    // (velocity 쓰기 0/1, stochastic filtering 방식 0–3, 자기 그림자 맵 0/1 — AVSM 그림자 맵 CS는
    // 압축 0/1, 자기 그림자 표본 방식 1·2 — 47.5e절 HV6b)이다.
    shader::ShaderUint4 hvFeatures;
    // voxel 격자 래스터 CS(47.5f절 HV7b1 — 다른 pass는 0): (격자 min — translated xyz, 균질 문턱),
    // (2E, 0), (R_top xyz, bottom voxel 수 V), (bottom 해상도, indirection 0/1, jitter 0/1, 균질
    // 합치기 0/1), 볼륨 world box (min, 0)·(max, 0)(translated)이다.
    shader::ShaderFloat4 hvGridMin;
    shader::ShaderFloat4 hvGridSize;
    shader::ShaderUint4 hvGridTop;
    shader::ShaderUint4 hvGridControl;
    shader::ShaderFloat4 hvGridVolumeMin;
    shader::ShaderFloat4 hvGridVolumeMax;
    // 간접광(47.5h절 HV4): (배율 — 0이면 이 dispatch는 간접광을 더하지 않는다, 가림 볼륨을 읽는가
    // 0/1, 가림 광선 수 x, y)와 (가림 볼륨 해상도 xyz, 가림 광선의 길이 cm)다(float).
    shader::ShaderFloat4 hvIndirect;
    shader::ShaderFloat4 hvAmbientOcclusion;
    // 컴포넌트의 custom primitive data다(Docs/Design/Renderer 58.5절). 쓰지 않은 값은 0이다.
    shader::ShaderFloat4 hvCustomPrimitiveData[9];
};

} // namespace rocks::render
