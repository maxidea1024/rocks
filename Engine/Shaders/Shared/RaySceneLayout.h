// 광선 추적 장면의 배치다(Docs/Design/RayScene 1.4·4.2절 — UE RayTracingDefinitions.h,
// RayTracingHitGroupCommon.ush). 채우는 쪽은 Renderer/RaySceneInstances와
// RayTracing/RayTriangleBuild.rsf, 읽는 쪽은 RayTracing/RaySceneCommon.rsh다.
#pragma once

#include "ShaderStaticAssert.h"

#if defined(ROCKS_SHADER_MODEL_MAJOR)
#define ROCKS_RAY_SCENE_CONSTANT static const uint
#define ROCKS_RAY_SCENE_FLOAT static const float
#else
#include <Base/Types.h>
namespace rocks::render {
#define ROCKS_RAY_SCENE_CONSTANT inline constexpr rocks::uint32
#define ROCKS_RAY_SCENE_FLOAT inline constexpr float
#endif

// ---- 인스턴스 마스크: 광선이 볼 것을 고른다 ----
// 불투명·마스크 머티리얼(GI)과 반투명 머티리얼이다.
ROCKS_RAY_SCENE_CONSTANT RayMaskOpaque = 1u;
ROCKS_RAY_SCENE_CONSTANT RayMaskTranslucent = 2u;
// 그림자를 드리우는 불투명·마스크와 반투명이다.
ROCKS_RAY_SCENE_CONSTANT RayMaskOpaqueShadow = 4u;
ROCKS_RAY_SCENE_CONSTANT RayMaskTranslucentShadow = 8u;
// 반사가 보는 불투명·마스크다.
ROCKS_RAY_SCENE_CONSTANT RayMaskOpaqueReflection = 16u;
// 경로 추적의 카메라 광선과 튕긴 광선이 보는 것이다(10.2절). 반투명도 본다(10.13.1절).
ROCKS_RAY_SCENE_CONSTANT RayMaskCamera = 32u;
ROCKS_RAY_SCENE_CONSTANT RayMaskPathIndirect = 64u;

// ---- 구획 테이블: (인스턴스, 삼각형이 있는 구획)마다 uint4 하나 ----
// x = 삼각형 테이블의 첫 삼각형, y = 아래 flag | (히트를 평가할 묶음의 번호 + 1) <<
// RayGeometryBinShift(8.3.1절, 0은 묶음 없음), z = 메시의 구획 번호, w = 불투명도 테이블의
// 자리다(8.2.1절).
ROCKS_RAY_SCENE_CONSTANT RayGeometryUint4Count = 1u;
ROCKS_RAY_SCENE_CONSTANT RayGeometryMasked = 1u;
ROCKS_RAY_SCENE_CONSTANT RayGeometryTwoSided = 2u;
ROCKS_RAY_SCENE_CONSTANT RayGeometryCastShadow = 4u;
ROCKS_RAY_SCENE_CONSTANT RayGeometryTranslucent = 8u;
// 장면에 없는 구획이다(기다리는 머티리얼, 하늘, 경로 추적하지 않는 장면의 물). 셰이더가 후보를 받지
// 않는다.
ROCKS_RAY_SCENE_CONSTANT RayGeometryHidden = 16u;
// 물이다. 경로 추적의 카메라 광선과 튕긴 광선만 본다(10.14.6절).
ROCKS_RAY_SCENE_CONSTANT RayGeometryWater = 32u;
// 데칼을 받지 않는 인스턴스의 구획이다(10.15.1절).
ROCKS_RAY_SCENE_CONSTANT RayGeometryNoDecals = 64u;
// 표면 아래로 걷는 머티리얼의 구획이다(12.5절). 경로 추적하는 장면에만 있다.
ROCKS_RAY_SCENE_CONSTANT RayGeometrySubsurface = 128u;
// holdout인 인스턴스의 구획이다(13.12절).
ROCKS_RAY_SCENE_CONSTANT RayGeometryHoldout = 256u;
ROCKS_RAY_SCENE_CONSTANT RayGeometryFlagMask = 511u;
ROCKS_RAY_SCENE_CONSTANT RayGeometryBinShift = 9u;

// ---- 삼각형 테이블: 삼각형마다 4 byte(local 면 법선의 8면체 16 + 16 bit) ----
ROCKS_RAY_SCENE_CONSTANT RayTriangleBytes = 4u;

// ---- 불투명도 테이블(8.2절): 삼각형 테이블의 버퍼 안, 작은 삼각형마다 1 bit(1 = 막힘) ----
// 삼각형의 한 변을 2^level로 나눈다. 구획 테이블의 w = 첫 word / RayOpacityWordStep | level <<
// RayOpacityLevelShift이고 0이면 테이블이 없다. 삼각형 하나는 2^(2 * level - 5) word다.
ROCKS_RAY_SCENE_CONSTANT RayOpacityMinLevel = 3u;
ROCKS_RAY_SCENE_CONSTANT RayOpacityMaxLevel = 9u;
ROCKS_RAY_SCENE_CONSTANT RayOpacityLevelShift = 28u;
ROCKS_RAY_SCENE_CONSTANT RayOpacityPlaceMask = 268435455u;
ROCKS_RAY_SCENE_CONSTANT RayOpacityWordStep = 2u;
// ---- 투과 테이블(10.13.4절): 같은 버퍼, 반투명 구획의 작은 삼각형마다 word
// 둘(RayTracing/RayTransmissionTable.rsh) ---- 구획 테이블의 w에 적는 level은 한 변을 나눈 지수 +
// 1이다. 그래서 0은 테이블이 없는 구획이다.
ROCKS_RAY_SCENE_CONSTANT RayTransmissionMinLevel = 1u;
ROCKS_RAY_SCENE_CONSTANT RayTransmissionMaxLevel = 9u;
ROCKS_RAY_SCENE_CONSTANT RayTransmissionWords = 2u;
// 둘째 word의 자리다(10.14.5절): 거칠기, √F0, 굴절률(0 = 없음, 1–63 = 1–3), 곧게 지나는 몫, 유리를
// 지나는 몫이 6 bit씩, 그 위 2 bit가 표면의 종류(RaySurfaceKind*)다.
ROCKS_RAY_SCENE_CONSTANT RayTransmissionFieldBits = 6u;
ROCKS_RAY_SCENE_CONSTANT RayTransmissionKindShift = 30u;
// 평가 레코드(CPU → RayOpacity.rsf): dispatch마다 uint4 여덟이다.
// 0 = (GPU Scene 행, 첫 index의 byte, index 하나의 byte, 쓰는 첫 byte), 1 = (삼각형 수, 한 변을
// 나눈 지수, 0, 0), 그 뒤 여섯은 움직이는 표면의 레코드와 같은 stream 칸이다.
ROCKS_RAY_SCENE_CONSTANT RayOpacityRecordUint4Count = 8u;
ROCKS_RAY_SCENE_CONSTANT RayOpacityStreamsUint4 = 2u;
ROCKS_RAY_SCENE_CONSTANT RayOpacityGroupSize = 64u;

// ---- 히트의 표면(8.3절): 광선 번호마다 히트 기록 하나와 표면 하나 ----
// 히트 기록(RayTracing/RayHitRecord.rsh): 구획 테이블의 자리 | 앞면(맞지 않았으면 RayHitNone), GPU
// Scene 행, 삼각형, 무게 둘, 방향, 거리, 광선의 폭이다.
ROCKS_RAY_SCENE_CONSTANT RayHitRecordBytes = 32u;
ROCKS_RAY_SCENE_CONSTANT RayHitNone = ~0u;
// 표면이 아니라 매질에서 산란했다(10.14.4절). 이 값부터는 맞은 삼각형이 없다.
ROCKS_RAY_SCENE_CONSTANT RayHitMedium = 4294967294u;
// RayHitMedium인 기록의 GPU Scene 행이 이것이면 매질이 아니라 행성의 땅이다(13.4절).
ROCKS_RAY_SCENE_CONSTANT RayHitGroundRow = 1u;
// 이것이면 국소 광원의 빛을 광선 위에서 이미 더한 볼륨의 자리다(13.10절).
ROCKS_RAY_SCENE_CONSTANT RayHitSegmentRow = 2u;
ROCKS_RAY_SCENE_CONSTANT RayHitFrontFace = 2147483648u;
// 표면(RayTracing/RaySurface.rsh)의 첫 word는 거칠기(16 bit) | 셰이딩 모델 | 있음이다.
ROCKS_RAY_SCENE_CONSTANT RaySurfaceBytes = 32u;
ROCKS_RAY_SCENE_CONSTANT RaySurfaceFound = 2147483648u;
ROCKS_RAY_SCENE_CONSTANT RaySurfaceModelShift = 16u;
ROCKS_RAY_SCENE_CONSTANT RaySurfaceModelMask = 15u;
// 경로 추적이 받는 표면에서만 쓰는 모델이다: 볼륨 조명을 받는 반투명(13.11절). 셰이딩 모델의 번호와
// 겹치지 않는다.
ROCKS_RAY_SCENE_CONSTANT RaySurfaceModelVolumetric = 15u;
// 첫 word의 flag다: 블렌드가 AlphaHoldout인 표면(13.12절).
ROCKS_RAY_SCENE_CONSTANT RaySurfaceHoldout = 1048576u;
// 경로 추적이 모든 표면의 뒤에 광선마다 붙여 받는 것이다:
// 투과(RayTracing/RaySurfaceTransparency.rsh, 10.13.2절)와 그 뒤의 모델의
// 세부(RayTracing/RaySurfaceDetail.rsh, 12.2절).
ROCKS_RAY_SCENE_CONSTANT RaySurfaceTransparencyBytes = 16u;
ROCKS_RAY_SCENE_CONSTANT RaySurfaceDetailBytes = 64u;
ROCKS_RAY_SCENE_CONSTANT RaySurfacePathBytes = 80u;
// 표면이 빛을 지나게 하는 방식이다(10.14.1절): 곧은 투과, 속이 찬 유리, 얇은 유리, 물.
ROCKS_RAY_SCENE_CONSTANT RaySurfaceKindStraight = 0u;
ROCKS_RAY_SCENE_CONSTANT RaySurfaceKindSolid = 1u;
ROCKS_RAY_SCENE_CONSTANT RaySurfaceKindThin = 2u;
ROCKS_RAY_SCENE_CONSTANT RaySurfaceKindWater = 3u;
ROCKS_RAY_SCENE_CONSTANT RaySurfaceKindShift = 30u;
// 맞은 자리(RayTracing/RayHitPlace.rsh, 8.4.2절): 카메라에 상대적인 위치와, 면 법선(14 + 14 bit) |
// 아래 flag다. 빛은 노출을 곱한 rgb와 "비췄음"의 half 넷이다.
ROCKS_RAY_SCENE_CONSTANT RayHitPlaceBytes = 16u;
ROCKS_RAY_SCENE_CONSTANT RayHitLightBytes = 8u;
ROCKS_RAY_SCENE_CONSTANT RayHitPlaceNormalBits = 14u;
// 빛을 내는 면이다(한 면만 있는 구획의 뒷면이 아니다).
ROCKS_RAY_SCENE_CONSTANT RayHitPlaceLit = 268435456u;
// surface cache의 빛을 읽어도 된다.
ROCKS_RAY_SCENE_CONSTANT RayHitPlaceReadsCache = 536870912u;
// 광선을 쏜 표면에서 볼 때 움직인다.
ROCKS_RAY_SCENE_CONSTANT RayHitPlaceMoving = 1073741824u;
// 카메라에서 곧게 온 광선이 만난 holdout인 물체나 땅이다(13.12절).
ROCKS_RAY_SCENE_CONSTANT RayHitPlaceHoldout = 2147483648u;
// 튕긴 광선의 경로(RayTracing/RayPath.rsh, 8.4.7절): 시작, 방향, 무게와 거칠기, 광선의 폭, 아래
// flag다.
ROCKS_RAY_SCENE_CONSTANT RayPathBytes = 32u;
ROCKS_RAY_SCENE_CONSTANT RayPathAlive = 1u;
// 경로 추적만 쓴다(10.13.2·10.14.2·11.1.2절): 카메라에서 꺾이지 않고 온 광선이다, 그렇게 배경에
// 닿아 끝났다(무게가 배경의 투과. RayPathAlive와 함께 있으면 끝난 것이 아니라 표면 아래를 걷는다
// — 12.5.2절), 처음 산란한 lobe의 종류(RayPathScatter*, 굴절은 산란이 아니다)의 자리, 튕긴 횟수의
// 자리, 빗나갔을 때 하늘빛에 곱하는 무게(0–1을 65535단계)의 자리.
ROCKS_RAY_SCENE_CONSTANT RayPathStraight = 2u;
ROCKS_RAY_SCENE_CONSTANT RayPathBackground = 4u;
ROCKS_RAY_SCENE_CONSTANT RayPathScatterShift = 3u;
ROCKS_RAY_SCENE_CONSTANT RayPathScatterMask = 3u;
ROCKS_RAY_SCENE_CONSTANT RayPathBounceShift = 5u;
ROCKS_RAY_SCENE_CONSTANT RayPathBounceMask = 2047u;
ROCKS_RAY_SCENE_CONSTANT RayPathSkyWeightShift = 16u;
ROCKS_RAY_SCENE_CONSTANT RayPathScatterNone = 0u;
ROCKS_RAY_SCENE_CONSTANT RayPathScatterDiffuse = 1u;
ROCKS_RAY_SCENE_CONSTANT RayPathScatterSpecular = 2u;
ROCKS_RAY_SCENE_CONSTANT RayPathScatterVolume = 3u;
// 히트를 비추는 CS가 경로를 다루는 flag다: 첫 히트이다, 더 튕길 수 있다.
ROCKS_RAY_SCENE_CONSTANT RayPathFirst = 1u;
ROCKS_RAY_SCENE_CONSTANT RayPathContinues = 2u;
// 히트가 surface cache의 간접광 대신 가리지 않은 하늘빛을 받는다(9.2.3절). 위의 둘과 함께 쓴다.
ROCKS_RAY_SCENE_CONSTANT RayHitSkyLit = 4u;
// 확산 간접광의 경로다(9.3.2절): 다음 광선을 코사인 분포로 고르고 다른 간접광을 더하지 않는다,
// 화면의 표면에서 떠나는 광선이다, 하늘이 보이는지만 보는 마지막 광선이다.
ROCKS_RAY_SCENE_CONSTANT RayPathDiffuse = 8u;
ROCKS_RAY_SCENE_CONSTANT RayPathPrimary = 16u;
ROCKS_RAY_SCENE_CONSTANT RayPathSkyOnly = 32u;
// 히트의 그림자 방식이다(RadiaRayTracingSettings::hitShadows와 같은 값).
ROCKS_RAY_SCENE_CONSTANT RayHitShadowsNone = 0u;
ROCKS_RAY_SCENE_CONSTANT RayHitShadowsCenter = 1u;
ROCKS_RAY_SCENE_CONSTANT RayHitShadowsArea = 2u;
// 묶음 목록의 칸(수, 시작)과 간접 dispatch 인자의 byte다. 묶음들의 칸 뒤에
// RayHitListHeaderCells칸이 있고 그 뒤가 목록이다. 그 칸들은 (목록에서 쓴 자리의 수, 표면의 투과와
// 세부를 적을 첫 byte), (데칼 기록의 첫 byte, closure 하나를 고르는 난수의 씨)다. 첫 byte가 0이면
// 그것이 없고, 씨가 0이면 closure를 고르지 않고 모두 섞는다(12.4절).
ROCKS_RAY_SCENE_CONSTANT RayHitBinBytes = 8u;
ROCKS_RAY_SCENE_CONSTANT RayHitListHeaderCells = 2u;
ROCKS_RAY_SCENE_CONSTANT RayHitArgumentBytes = 12u;
ROCKS_RAY_SCENE_CONSTANT RayHitGroupSize = 64u;
// 광선마다 데칼을 쌓은 기록(RayTracing/RayDecals.rsh, 10.15.3절)과, 데칼 상자 하나의 칸이다. 상자의
// 칸은 카메라에 상대적인 world를 데칼의 좌표로 바꾸는 행렬의 열이다. 상자 안은 세 축이 모두
// -1..1이다.
ROCKS_RAY_SCENE_CONSTANT RayDecalRecordBytes = 48u;
ROCKS_RAY_SCENE_CONSTANT RayDecalBoxFloat4Count = 3u;
// 평가 레코드(CPU → RayHitSurface.rsf): 묶음마다 uint4 일곱이다.
// 0 = (구획의 첫 index의 byte, index 하나의 byte, 묶음 번호, 묶음 수), 그 뒤 여섯은 움직이는 표면의
// 레코드와 같은 stream 칸이다.
ROCKS_RAY_SCENE_CONSTANT RayHitSurfaceRecordUint4Count = 7u;
ROCKS_RAY_SCENE_CONSTANT RayHitSurfaceStreamsUint4 = 1u;

// ---- 인스턴스 서술자(CPU → RayInstanceFill.rsf): 인스턴스마다 uint4 하나 ----
// RayInstance의 뒤 네 word와 같다: 행 | 마스크 << 24, 첫 구획 | flag << 24, BLAS 주소의 아래·위 32
// bit.
ROCKS_RAY_SCENE_CONSTANT RayInstanceRowMask = 16777215u;
// 채운 인스턴스 하나의 byte다.
ROCKS_RAY_SCENE_CONSTANT RayInstanceBytes = 64u;

// ---- 움직이는 표면의 정점 레코드(CPU → RayVertexDeform.rsf, 4.7절): dispatch마다 uint4 일곱 ----
// 0 = (GPU Scene 행, 첫 정점, 정점 수, 첫 정점을 쓰는 byte), 그 뒤 여섯은 정점 입력 location 둘씩
// (첫 byte, stride | 형식 << 16)이다. 형식 0은 stream이 없는 location이다.
ROCKS_RAY_SCENE_CONSTANT RayDeformRecordUint4Count = 7u;
ROCKS_RAY_SCENE_CONSTANT RayDeformStreamsUint4 = 1u;
// 지형은 정점 버퍼가 없고, 첫 stream 칸이 (subsection 한 변의 정점 수, 한 변의 subsection 수, LOD
// bias, 0)이다(4.8절).
ROCKS_RAY_SCENE_CONSTANT RayDeformLocationCount = 12u;
ROCKS_RAY_SCENE_CONSTANT RayDeformStrideMask = 65535u;
// 쓴 정점 하나의 byte다(local 위치 float3).
ROCKS_RAY_SCENE_CONSTANT RayDeformPositionBytes = 12u;
// 셰이더가 푸는 정점 형식이다. 값은 GraphicsTypes VertexFormat과 같다.
ROCKS_RAY_SCENE_CONSTANT RayDeformFormatFloat2 = 2u;
ROCKS_RAY_SCENE_CONSTANT RayDeformFormatFloat3 = 3u;
ROCKS_RAY_SCENE_CONSTANT RayDeformFormatFloat4 = 4u;
ROCKS_RAY_SCENE_CONSTANT RayDeformFormatByte4Snorm = 5u;
ROCKS_RAY_SCENE_CONSTANT RayDeformFormatUByte4 = 6u;
ROCKS_RAY_SCENE_CONSTANT RayDeformFormatUByte4Unorm = 7u;
ROCKS_RAY_SCENE_CONSTANT RayDeformFormatBgra8Unorm = 8u;
ROCKS_RAY_SCENE_CONSTANT RayDeformFormatShort4Snorm = 12u;
ROCKS_RAY_SCENE_CONSTANT RayDeformFormatHalf2 = 13u;
ROCKS_RAY_SCENE_CONSTANT RayDeformFormatHalf4 = 14u;
ROCKS_RAY_SCENE_CONSTANT RayDeformFormatUShort4 = 16u;
ROCKS_RAY_SCENE_CONSTANT RayDeformFormatUShort4Unorm = 18u;

// ---- 시각화의 종류(RenderData RaySceneVisualization과 같은 값) ----
ROCKS_RAY_SCENE_CONSTANT RaySceneVisualizeNormals = 1u;
ROCKS_RAY_SCENE_CONSTANT RaySceneVisualizeInstances = 2u;
ROCKS_RAY_SCENE_CONSTANT RaySceneVisualizeTriangles = 3u;
ROCKS_RAY_SCENE_CONSTANT RaySceneVisualizeDistance = 4u;
ROCKS_RAY_SCENE_CONSTANT RaySceneVisualizeMasks = 5u;
// 히트에서 머티리얼을 평가한 표면이다(8.3.5절).
ROCKS_RAY_SCENE_CONSTANT RaySceneVisualizeSurfaceDiffuse = 6u;
ROCKS_RAY_SCENE_CONSTANT RaySceneVisualizeSurfaceSpecular = 7u;
ROCKS_RAY_SCENE_CONSTANT RaySceneVisualizeSurfaceRoughness = 8u;
ROCKS_RAY_SCENE_CONSTANT RaySceneVisualizeSurfaceNormal = 9u;
ROCKS_RAY_SCENE_CONSTANT RaySceneVisualizeSurfaceEmissive = 10u;

// ---- 광선 추적 그림자의 flag(RayShadowTrace.rsf의 rayShadowControl.w) ----
// 광원이 투과를 켰다.
ROCKS_RAY_SCENE_CONSTANT RayShadowTransmission = 1u;
// 뒷면도 빛을 막는다.
ROCKS_RAY_SCENE_CONSTANT RayShadowTwoSided = 2u;
// 처음 맞은 면에서 멈춘다.
ROCKS_RAY_SCENE_CONSTANT RayShadowAcceptFirstHit = 4u;

// ---- 그림자의 잡음 제거(7.5절) ----
// 맞은 거리(cm)의 특별한 값이다. half에 정확히 담긴다. 맞은 거리는 RayShadowMaxDistance에서 자른다.
ROCKS_RAY_SCENE_FLOAT RayShadowMissDistance = 65504.0f;
ROCKS_RAY_SCENE_FLOAT RayShadowMaxDistance = 65472.0f;
ROCKS_RAY_SCENE_FLOAT RayShadowNoDistance = -1.0f;
// 값이 없는 픽셀의 흐림 반경이다.
ROCKS_RAY_SCENE_FLOAT RayShadowNoBlurRadius = -1.0f;
// 이력이 세는 표본 수의 상한이다.
ROCKS_RAY_SCENE_FLOAT RayShadowTargetSamples = 1024.0f;
// 표면 텍스처의 법선 한 축의 단계 수다.
ROCKS_RAY_SCENE_CONSTANT RayShadowNormalLevels = 2048u;
// RayShadowFilter.rsf의 flag다: 원 위의 표본(미리 흐리기), 이력 흐리기.
ROCKS_RAY_SCENE_CONSTANT RayShadowFilterCircle = 1u;
ROCKS_RAY_SCENE_CONSTANT RayShadowFilterHistory = 2u;
// RayShadowTemporal.rsf의 flag다: 이력이 있음, velocity가 있음. 지난 이력의 층은 그 위의 bit다.
ROCKS_RAY_SCENE_CONSTANT RayShadowTemporalHistory = 1u;
ROCKS_RAY_SCENE_CONSTANT RayShadowTemporalVelocity = 2u;
ROCKS_RAY_SCENE_CONSTANT RayShadowPreviousLayerShift = 8u;
// RayShadowResolve.rsf의 flag다: 신호를 옮김, 투과도 신호에서.
ROCKS_RAY_SCENE_CONSTANT RayShadowResolveSignal = 1u;
ROCKS_RAY_SCENE_CONSTANT RayShadowResolveTransmission = 2u;

// ---- 광선 추적 GI의 표본(9.3.3절, RayTracing/RayTracedGiReservoir.rsh) ----
// 빗나간 광선의 거리(cm)다. half에 정확히 담긴다. 맞은 거리는 RayTracedGiMaxDistance에서 자른다.
ROCKS_RAY_SCENE_FLOAT RayTracedGiMissDistance = 65504.0f;
ROCKS_RAY_SCENE_FLOAT RayTracedGiMaxDistance = 65472.0f;
// RadiaProbeRoot.probeTrace.x의 flag다: 지난 프레임의 표본이 있음, 고른 표본의 가림을 광선으로
// 확인함, 짧은 거리 AO의 칸을 옮김.
ROCKS_RAY_SCENE_CONSTANT RayTracedGiHistory = 1u;
ROCKS_RAY_SCENE_CONSTANT RayTracedGiVisibility = 2u;
ROCKS_RAY_SCENE_CONSTANT RayTracedGiOcclusionRow = 4u;

// ---- 경로 추적(10장, PathTracing/PathTracingCommon.rsh) ----
// 광선마다의 빛이다: 노출을 곱하지 않은 radiance와 곧게 온 광선이 처음 맞은 불투명한 면의 장치
// 깊이(0 = 없음)의 float 넷.
ROCKS_RAY_SCENE_CONSTANT PathTracingLightBytes = 16u;
// 잡음 제거의 안내다(PathTracing/PathTracingGuides.rsh, 11.5절): 색 rgb와 0, world 법선과 0이다.
// 모든 빛 뒤에 놓는다.
ROCKS_RAY_SCENE_CONSTANT PathTracingGuideBytes = 32u;
// 광선이 지나는 매질(PathTracing/PathTracingMedium.rsh, 10.14.4절)이다: 소멸 계수 rgb와 위상 g,
// 산란 계수 rgb의 half다. 광선의 것은 모든 RayPath의 뒤에 온다.
ROCKS_RAY_SCENE_CONSTANT PathTracingMediumBytes = 16u;
// 표면 아래로 들어간 경로의 매질(PathTracing/PathTracingWalkEntry.rsh, 12.5.1절)이다: 색, 평균 자유
// 경로 rgb와 위상 g, 들어간 면이 앞면인가. 모든 매질의 뒤에 온다.
ROCKS_RAY_SCENE_CONSTANT PathTracingWalkBytes = 16u;
// 카메라의 매질을 구하는 광선의 기록이다: 매질, 다음 광선의 시작 거리(음수 = 끝남)다.
ROCKS_RAY_SCENE_CONSTANT PathTracingStartMediumBytes = 32u;
// PathTracingRoot.pathTracingState.z의 flag다: 표본의 첫 추적, 마지막 추적(자체발광만 더함), 경로의
// 거칠기로 표면을 거칠게 함, 읽을 이력이 있음.
ROCKS_RAY_SCENE_CONSTANT PathTracingPrimary = 1u;
ROCKS_RAY_SCENE_CONSTANT PathTracingLast = 2u;
ROCKS_RAY_SCENE_CONSTANT PathTracingRoughens = 4u;
ROCKS_RAY_SCENE_CONSTANT PathTracingBlendsHistory = 8u;
// 더할 빛의 몫이다(11.2절). 앞의 넷은 산란하기 전의 히트의 것이고, Indirect 셋은 처음 산란한 lobe가
// 그것인 경로이며, 마지막은 튕긴 광선이 만난 자체발광이다. PathTracingScatteringParts는 산란하는 몫
// 여섯이다.
ROCKS_RAY_SCENE_CONSTANT PathTracingPartEmissive = 16u;
ROCKS_RAY_SCENE_CONSTANT PathTracingPartDiffuse = 32u;
ROCKS_RAY_SCENE_CONSTANT PathTracingPartSpecular = 64u;
ROCKS_RAY_SCENE_CONSTANT PathTracingPartVolume = 128u;
ROCKS_RAY_SCENE_CONSTANT PathTracingPartIndirectDiffuse = 256u;
ROCKS_RAY_SCENE_CONSTANT PathTracingPartIndirectSpecular = 512u;
ROCKS_RAY_SCENE_CONSTANT PathTracingPartIndirectVolume = 1024u;
ROCKS_RAY_SCENE_CONSTANT PathTracingPartBouncedEmissive = 2048u;
ROCKS_RAY_SCENE_CONSTANT PathTracingScatteringParts = 2016u;
// 픽셀마다 표본 수가 다르고, 다 모인 픽셀은 쉰다(11.4절). 표본이 PathTracingAdaptiveSamples보다
// 적은 픽셀은 쉬지 않는다.
ROCKS_RAY_SCENE_CONSTANT PathTracingAdaptive = 4096u;
ROCKS_RAY_SCENE_CONSTANT PathTracingAdaptiveSamples = 8u;
// 잡음 제거의 안내 그림도 쌓는다(11.5절).
ROCKS_RAY_SCENE_CONSTANT PathTracingGuides = 8192u;
// 거친 반사와 유리가 잃는 빛을 돌려준다(12.6절).
ROCKS_RAY_SCENE_CONSTANT PathTracingConservesEnergy = 16384u;
// 경로 안에서 적분하는 볼륨이다(13장): 안개, 대기, 이질 볼륨의 격자. 투과율은 식으로 구하고(아니면
// 걸으며 어림한다), 행성의 땅은 카메라에서도 보인다. 구름은 대기와 함께만 있고 머티리얼
// CS(PathTracing/PathTracingCloud.rsf)가 걷는다. PathTracingVolumeMask는 볼륨 모두다.
ROCKS_RAY_SCENE_CONSTANT PathTracingFog = 32768u;
ROCKS_RAY_SCENE_CONSTANT PathTracingAtmosphere = 65536u;
ROCKS_RAY_SCENE_CONSTANT PathTracingHeterogeneous = 524288u;
ROCKS_RAY_SCENE_CONSTANT PathTracingClouds = 1048576u;
ROCKS_RAY_SCENE_CONSTANT PathTracingVolumeMask = 1671168u;
ROCKS_RAY_SCENE_CONSTANT PathTracingAnalyticTransmittance = 131072u;
ROCKS_RAY_SCENE_CONSTANT PathTracingShowsGround = 262144u;
// 볼륨을 지나는 광선마다 국소 광원 하나를 골라 광선 위에서 빛을 더한다(13.10절).
ROCKS_RAY_SCENE_CONSTANT PathTracingSegments = 2097152u;
// 가린 비율을 모은다(13.12절): view가 알파를 전파한다. 뒤의 넷은 holdout인 볼륨이다.
ROCKS_RAY_SCENE_CONSTANT PathTracingHoldout = 4194304u;
ROCKS_RAY_SCENE_CONSTANT PathTracingHoldsFog = 8388608u;
ROCKS_RAY_SCENE_CONSTANT PathTracingHoldsAtmosphere = 16777216u;
ROCKS_RAY_SCENE_CONSTANT PathTracingHoldsHeterogeneous = 33554432u;
ROCKS_RAY_SCENE_CONSTANT PathTracingHoldsClouds = 67108864u;
ROCKS_RAY_SCENE_CONSTANT PathTracingHeldVolumeMask = 125829120u;
// 볼륨 자료의 줄(float4)이다: 안개, 대기, 대기 광원 둘의 원반(PathTracing/PathTracingFog.rsh,
// PathTracingAtmosphere.rsh), 이질 볼륨의 격자(PathTracingVoxelGrid.rsh),
// 구름(PathTracingCloudMap.rsh).
ROCKS_RAY_SCENE_CONSTANT PathVolumeFogRow = 0u;
ROCKS_RAY_SCENE_CONSTANT PathVolumeAtmosphereRow = 4u;
ROCKS_RAY_SCENE_CONSTANT PathVolumeDiscRow = 12u;
ROCKS_RAY_SCENE_CONSTANT PathVolumeDiscs = 2u;
ROCKS_RAY_SCENE_CONSTANT PathVolumeGridRow = 16u;
ROCKS_RAY_SCENE_CONSTANT PathVolumeCloudRow = 19u;
ROCKS_RAY_SCENE_CONSTANT PathVolumeRows = 24u;
// 구름 맵의 칸 하나다: 가장 큰 소멸(1/cm)과, 구름이 있는 높이(km, 카메라에서 위쪽으로 잰다)의
// 시작과 끝이다.
ROCKS_RAY_SCENE_CONSTANT PathCloudMapBytes = 12u;
// 구름에 가릴 수 있는 빛의 기록이다(PathTracing/PathTracingCloudRay.rsh, 13.9절): 방향, 거리, 빛
// rgb, 소멸 배수. 광선마다 둘이고 모든 빛과 안내의 뒤에 온다.
ROCKS_RAY_SCENE_CONSTANT PathCloudRayBytes = 24u;
ROCKS_RAY_SCENE_CONSTANT PathCloudRays = 2u;
// 국소 광원을 고를 광선의 구간이다(PathTracing/PathTracingSegment.rsh, 13.10절): 볼륨을 지나기 전의
// 무게 rgb와 끝의 거리. PathTracingSegments가 있을 때만, 모든 구름의 기록 뒤에 온다.
ROCKS_RAY_SCENE_CONSTANT PathSegmentBytes = 16u;
// holdout이 가린 비율(float 하나)이다(PathTracing/PathTracingHoldout.rsh, 13.12절).
// PathTracingHoldout이 있을 때만, 모든 구간의 뒤에 온다.
ROCKS_RAY_SCENE_CONSTANT PathHoldoutBytes = 4u;
// 광선의 매질 칸이 볼륨에서 산란한 위상 함수를 담았다는 표시다(13.2절). 매질의 넷째 word에서 쓰지
// 않는 bit다.
ROCKS_RAY_SCENE_CONSTANT PathMediumHoldsPhase = 2147483648u;
// 거친 유리의 알베도 테이블이다(12.6절, PathTracing/PathTracingEnergy.rsh). 축마다 이만큼이고,
// 굴절률의 층들 뒤에 반사만의 층이 하나 있다. 굴절률의 축은 1부터 PathGlassEnergyMaxIor까지다.
ROCKS_RAY_SCENE_CONSTANT PathGlassEnergySide = 16u;
ROCKS_RAY_SCENE_CONSTANT PathGlassEnergyCells = 4352u;
ROCKS_RAY_SCENE_FLOAT PathGlassEnergyMaxIor = 3.0f;
// 하늘의 테이블을 만드는 CS가 할 일이다(11.1.1절): 잎을 잰다, 자식 넷을 더한다, 잎에서 평균을 뺀다.
ROCKS_RAY_SCENE_CONSTANT PathTracingSkyMeasure = 0u;
ROCKS_RAY_SCENE_CONSTANT PathTracingSkyGather = 1u;
ROCKS_RAY_SCENE_CONSTANT PathTracingSkyTrim = 2u;

// ---- 한 그룹의 스레드 수 ----
ROCKS_RAY_SCENE_CONSTANT RayTriangleGroupSize = 64u;
ROCKS_RAY_SCENE_CONSTANT RayInstanceGroupSize = 64u;
ROCKS_RAY_SCENE_CONSTANT RayDeformGroupSize = 64u;
ROCKS_RAY_SCENE_CONSTANT PathTracingSkyGroupSize = 64u;
// 한 변이다(8 × 8).
ROCKS_RAY_SCENE_CONSTANT PathTracingStatsGroupSide = 8u;

ROCKS_SHADER_STATIC_ASSERT(RayInstanceRowMask == (1u << 24u) - 1u, "the instance id has 24 bits");
ROCKS_SHADER_STATIC_ASSERT(RaySurfacePathBytes ==
                               RaySurfaceTransparencyBytes + RaySurfaceDetailBytes,
                           "a path traced surface holds its transparency and then its detail");
ROCKS_SHADER_STATIC_ASSERT(RayHitPlaceLit == 1u << (2u * RayHitPlaceNormalBits),
                           "the flags of a hit place fill the bits above its normal");
ROCKS_SHADER_STATIC_ASSERT((RayPathScatterMask << RayPathScatterShift) < (1u << RayPathBounceShift),
                           "the scatter kind of a path ends below its bounces");
ROCKS_SHADER_STATIC_ASSERT(
    PathTracingVolumeMask ==
        (PathTracingFog | PathTracingAtmosphere | PathTracingHeterogeneous | PathTracingClouds),
    "the volumes of a path are the fog, the atmosphere, the voxel grid and the clouds");
ROCKS_SHADER_STATIC_ASSERT(PathTracingHeldVolumeMask ==
                               (PathTracingHoldsFog | PathTracingHoldsAtmosphere |
                                PathTracingHoldsHeterogeneous | PathTracingHoldsClouds),
                           "every volume of a path can be held out");
ROCKS_SHADER_STATIC_ASSERT(((RaySurfaceModelMask << RaySurfaceModelShift) & RaySurfaceHoldout) ==
                               0u,
                           "the holdout flag of a surface is above its shading model");
ROCKS_SHADER_STATIC_ASSERT(
    PathGlassEnergyCells == PathGlassEnergySide * PathGlassEnergySide * (PathGlassEnergySide + 1u),
    "the glass energy table has one layer per ior and one for reflection alone");
ROCKS_SHADER_STATIC_ASSERT(PathTracingScatteringParts ==
                               (PathTracingPartDiffuse | PathTracingPartSpecular |
                                PathTracingPartVolume | PathTracingPartIndirectDiffuse |
                                PathTracingPartIndirectSpecular | PathTracingPartIndirectVolume),
                           "the scattering parts are the six lobe parts");
ROCKS_SHADER_STATIC_ASSERT(((RayPathBounceMask << RayPathBounceShift) >> RayPathSkyWeightShift) ==
                               0u,
                           "the bounces of a path end below its sky weight");
ROCKS_SHADER_STATIC_ASSERT(RayOpacityPlaceMask == (1u << RayOpacityLevelShift) - 1u,
                           "the opacity table place fills the bits below the level");
ROCKS_SHADER_STATIC_ASSERT(RayOpacityRecordUint4Count ==
                               RayOpacityStreamsUint4 + RayDeformLocationCount / 2u,
                           "an opacity record holds two locations per uint4");
ROCKS_SHADER_STATIC_ASSERT(RayGeometryFlagMask == (1u << RayGeometryBinShift) - 1u,
                           "the bin of a section fills the bits above its flags");
ROCKS_SHADER_STATIC_ASSERT(RayHitSurfaceRecordUint4Count ==
                               RayHitSurfaceStreamsUint4 + RayDeformLocationCount / 2u,
                           "a hit surface record holds two locations per uint4");
ROCKS_SHADER_STATIC_ASSERT(RayDeformRecordUint4Count ==
                               RayDeformStreamsUint4 + RayDeformLocationCount / 2u,
                           "a deform record holds two locations per uint4");

#undef ROCKS_RAY_SCENE_CONSTANT
#undef ROCKS_RAY_SCENE_FLOAT
#if !defined(ROCKS_SHADER_MODEL_MAJOR)
} // namespace rocks::render
#endif
