#pragma once

#include <Core/Containers/Array.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Rotator.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <RenderData/RenderLightDesc.h>
#include <RenderData/RenderLocalFogVolumeDesc.h>
#include <Renderer/HeightFog.h>
#include <Renderer/LocalFogVolume.h>
#include <Renderer/RenderView.h>
#include <Renderer/SkyAtmosphere.h>
#include <Renderer/VolumetricCloudShadow.h>
#include <Renderer/VolumetricFog.h>

// 장면 CL(볼륨 구름 — Docs/Design/Renderer 44.5b절 VC2·개정 421)이다. 카메라(지면 원점)가 위를
// 보고, 해가 바로 위(대기 광원 0, 대기·sky light 없음)이며, 바닥 1 km·두께 1 km 구름 층(Volume 상수
// 머티리얼 M_VolumeConstantRayMarch — 고급 출력 노드로 광원 그림자를 ray march, 44.5d절 VC4b)을
// 그린다. 화면 가운데에 Unlit 상수 상자 하나(높이 500 m)가 구름을 가린다. 하늘은 장면 색 0이다.
// 기운 run은 카메라를 pitch 60°·yaw 30°로, 해를 비스듬히 둔다. 세 run은 볼륨 렌더 타깃 Mode 1(1/2
// 추적)이고, 시간 run(44.5c절 VC3)은 Mode 0으로 정지 카메라 프레임 다섯을 그린다.
namespace sandbox {

inline constexpr rocks::uint32 VolumetricCloudSceneRunCount = 7;
// CloudTemporalGone run이 마지막 프레임에 구름 층을 옮기는 고도(km)다: 추적 시작 최대 거리(350 km)
// 너머라 추적한 텍셀에 구름이 없다.
inline constexpr float VolumetricCloudSceneGoneBottomKm = 2000.0f;
// 시간 run의 프레임 수(첫 프레임은 cut — 2 × 2 오프셋 넷을 한 바퀴 돌고 하나 더)다.
inline constexpr rocks::uint32 VolumetricCloudSceneTemporalFrames = 5;
// 끄는 거리 0인 시간 run에서 마지막 프레임 앞의 해 밝기(마지막 프레임 대비)다. 구름이 함께 밝아져야
// 재구성이 history를 옮기는 것이 허용 오차보다 크게 드러난다(44.5g절 VC8c 15). 밝기가 그대로면 옮길
// 것은 추적 잡음뿐이고, 고른 층에서는 0.001도 되지 않는다.
inline constexpr double VolumetricCloudSceneDimLight = 0.5;

// run 종류다: 구름 없음(기준), 구름(위를 봄), 구름(기운 카메라·비스듬한 해), 구름(Mode 0 시간
// 재구성).
enum class VolumetricCloudSceneMode : rocks::uint8 {
    NoCloud,
    Cloud,
    CloudTilted,
    CloudTemporal,
    // 시간 run에 disocclusion을 끄는 거리 0이다(44.5g절 VC8c 10 — 가까운 구름의 history를 자르지
    // 않아 재구성 텍셀이 추적 값 그대로다).
    CloudTemporalNoDisable,
    // 시간 run의 마지막 프레임에 구름을 없앤다(44.5g절 VC8c 12 — 가까운 구름이 지나간 하늘에
    // history가 남지 않는다).
    CloudTemporalGone,
    // 끄는 거리 0인 시간 run을 가까운 칸을 나눠 읽는 기본 간격으로 그린다(44.5g절 VC8c 21). 다른
    // 시간 run은 표본마다 한 자리만 읽는다(VolumetricCloudSceneNearSampleSpacing).
    CloudTemporalNearSamples,
    // 장면 CS(구름 그림자 맵 — 44.5d절 VC4a): 위를 보는 카메라에 해가 그림자 맵을 만든다. 기운 해
    // (전체 해상도 추적), 바로 위 해(1/2 추적 — 시간 필터 가중 0.5, 프레임 넷), 기운 해와 반공간
    // 머티리얼(M_VolumeHalfSpace — world X ≥ 0만 매질), 그리고 맵을 만들지 않는 두 run(바로 위 해가
    // castCloudShadows를 켜지만 강도 0, 또는 CVar shadow_map 0 — 장면 CL 구름 run과 byte 같다)이다.
    CloudShadow,
    CloudShadowHalf,
    CloudShadowBoundary,
    CloudShadowNoStrength,
    CloudShadowDisabled,
    // 장면 CS 적용(44.5d절 VC4b): 기운 해가 강도 0.5 맵을 만들고 노드 없는 M_VolumeConstant 구름
    // 추적이 그림자 맵 경로로 읽는 run과, 같은 머티리얼·기운 해에 맵이 없는(castCloudShadows 끔 —
    // 광원 투과율 1) run이다.
    CloudShadowApplied,
    CloudShadowNone,
    // 장면 CS 불투명 그림자(44.5d절 VC4b2): 기운 해가 CSM 그림자(castShadows·castShadowsOnClouds,
    // 거리 3 km·단 둘)를 만들고 층 위의 그림자 상자가 구름에 그림자를 드리우는 run과, 같은 장면에
    // CVar sample_atmospheric_light_shadowmap 0인 run이다(ray march 머티리얼, 구름 그림자 맵 없음).
    CloudOpaqueShadow,
    CloudOpaqueShadowDisabled,
    // 장면 CS 표면(44.5d절 VC4b3): 곧장 아래를 보는 카메라 아래 DefaultLit 바닥(M_LitOccluded —
    // 발광 0.01)에 기운 해가 반공간 구름(M_VolumeHalfSpace)의 그림자 맵을 드리운다. Deferred view
    // 표면 강도 1·0.5·0, 해를 끈(조도 0 — 바닥 발광만) Deferred run, Forward+ view 표면 강도
    // 1·0이다.
    CloudSurface,
    CloudSurfaceHalf,
    CloudSurfaceNone,
    CloudSurfaceDark,
    CloudSurfaceForward,
    CloudSurfaceForwardNone,
    // 장면 CS 정점(44.5d절 VC4b3b): 표면 run의 카메라·해·구름 아래 바닥 대신 판(상자 윗면 — 꼭짓점
    // 넷, 배경 검정)을 Forward+ view로 그린다. 반투명 DefaultLit 판(M_TranslucentContactOff —
    // Additive)과 물 판(M_Water)마다 그 pass 마커 켬, 끔(다른 pass 마커 켬), 마커 켬·표면 강도
    // 0이다.
    CloudTranslucent,
    CloudTranslucentOff,
    CloudTranslucentNone,
    CloudWater,
    CloudWaterOff,
    CloudWaterNone,
    // 장면 CS 대기(44.5d절 VC4b5): 장면 E 대기(지면 world z −1 km)에 반공간 구름(M_VolumeHalfSpace,
    // renderInMainPass 거짓 — 맵만)과 기운 해, 물체 없음(모든 픽셀 하늘)이다. 대기 안 카메라(지면
    // 위 0.5 km, pitch 20°·yaw 90°)에 해가 대기 광원 0·대기 강도 1, 같은 카메라에 해가 대기 광원
    // 1(광원 0 없음)·대기 강도 0.5, 대기 밖 카메라(지면 위 70 km, 곧장 아래 — 하늘 PS 직접 ray
    // march)에 해가 대기 광원 0이다. 대기 광원 0 run은 sky light 실시간 capture(44.5d절 VC4b5b)도
    // 둔다 — 구름은 둘째 프레임에 넣는다(첫 프레임 capture가 구름 없는 기준).
    CloudSky,
    CloudSkyLight1,
    CloudSkySpace,
    // 장면 CS sky AO(44.5e절 VC5b): 대기 안 run의 카메라·대기·반공간 구름에 sky light가 구름 sky
    // AO를 켠다(해는 구름 그림자 맵을 만들지 않는다 — castCloudShadows 끔, sky light 실시간
    // capture를 두고 구름은 둘째 프레임에 넣는다). 세기 1, 세기 0(맵은 있고 값이 0), 컴포넌트 끔,
    // CVar render.volumetric_cloud.sky_ao 끔(마지막 셋은 결과가 byte 같다)이다.
    CloudSkyAo,
    CloudSkyAoNoStrength,
    CloudSkyAoOff,
    CloudSkyAoDisabled,
    // 장면 CS sky AO 대기 밖(44.5e절 VC5b 리뷰): 대기 밖 run(CloudSkySpace)의 카메라에 해가 구름
    // 그림자 맵을 만들고(castCloudShadows) sky light가 구름 sky AO를 켠다 — 하늘 PS 직접 ray
    // march가 공유 slot CloudShadowSampling·CloudSkyAoSampling을 함께 읽고, sky light capture CS가
    // float4 buffer 0–15칸을 함께 읽는다. 세기 1과 컴포넌트 끔(구름 그림자만)이다.
    CloudSkyAoSpace,
    CloudSkyAoSpaceOff,
    // 장면 CL 공중 원근(44.5f절 VC6a): 장면 E 대기(지면 world z −1 km)에 장면 CL 구름(ray march
    // 머티리얼, 주 pass)을 지면 위 0.5 km 카메라가 낮게(pitch 8°·yaw 30°) 본다 — 지평 가까운 텍셀의
    // tAP가 20 km를 넘는다. 기운 해가 대기 광원 0이다. AP 켬, CVar
    // render.volumetric_cloud.enable_aerial_perspective_sampling 끔, 대기 AP 시작 거리 3
    // km(켬)이고, 마지막은 대기 없는 기운 run(CloudTilted)에 CVar 끔이다(추적 결과가 CloudTilted와
    // byte 같다).
    CloudAerial,
    CloudAerialOff,
    CloudAerialStart,
    CloudTiltedAerialOff,
    // 장면 CL 공중 원근 분리(44.5f절 VC6a2): CloudAerial에 구름 렌더 값 공중 원근 Mie 시작 5 km·
    // fade 3 km, Rayleigh 시작 1 km·fade 1 km(ApplyVolumetricCloudAerialSeparated) — AP CS가
    // Mie·Rayleigh 분리 볼륨을 쓰고 구름 추적이 둘을 각자 시작·fade로 읽는다. 해의 대기 구름 그림자
    // 강도는 0이다(분리 볼륨 CPU 대조가 그림자 표본기 없이 맞게).
    CloudAerialSeparated,
    // 장면 CL 공중 원근 숨김(44.5f절 — UE SkyAtmosphereCommon.ush:54): CloudAerial에 대기
    // renderInMainPass 끔 — 구름 추적이 AP를 적용하지 않아 CloudAerialOff와 byte 같다.
    CloudAerialHidden,
    // 장면 CL 안개(44.5f절 VC6b — 안개는 VolumetricCloudSceneFogDesc): 기운 run에 안개(Mode 1이라
    // 추적 안 적용), 그것에 모든 추적 픽셀 CVar, 시간 run(Mode 0)에 안개(늦게 — 합성 적용), 그것에
    // 늦게 끔(추적 안 적용), 구름 없는 run에 안개(늦은 합성 대조의 장면 색)다.
    CloudFogTrace,
    CloudFogAllPixel,
    CloudFogLate,
    CloudFogInTrace,
    NoCloudFog,
    // 안개에 볼륨 안개를 켠 run이다: 기운 추적 안, 그것에 지역 안개 볼륨(추적은 읽지 않아 byte 같다
    // — VC8 CS 몫), 늦게, 늦게에 지역 안개 볼륨(볼륨 안개 주입·비주입), 늦은 셋의 구름 없는
    // 배경이다.
    CloudVolumetricFogTrace,
    CloudLocalFogTrace,
    CloudVolumetricFogLate,
    CloudLocalFogInto,
    CloudLocalFogNotInto,
    NoCloudVolumetricFog,
    NoCloudLocalFogInto,
    NoCloudLocalFogNotInto,
    // 늦게 run에 disocclusion을 끄는 거리 0이다(44.5g절 VC8c 9 — 합성의 가까운 물체 갈래가 없어 UE
    // 경계 갈래를 대조한다).
    CloudFogLateNoDisable,
    // 늦게 run의 가림 상자를 다른 면으로 바꾼 Deferred run과 그 구름 없는 배경이다(44.5g절 VC8c 16,
    // 개정 928 — 가까운 구름 뒤에 먼 면이 있을 때의 늦은 안개 깊이). 물 run은 구름 층 위 5 km에 물
    // 판을 두고 끄는 거리를 물보다 멀게 둔다(물 픽셀이 이웃 거리와 상관없이 bilinear인가). 판 run은
    // 구름 층 안에 불투명 판의 비스듬한 끝을 두고 끄는 거리를 0으로 둔다(경계 갈래의 두 쪽 — 하늘
    // 쪽은 앞 깊이가 고른 깊이보다 가깝고, 판 쪽 closest는 앞 깊이가 더 멀다).
    CloudFogLateWater,
    NoCloudFogWater,
    CloudFogLatePlate,
    NoCloudFogPlate,
    // 장면 CL capture(44.5f절 VC6c2): 장면 CL 구름 run(위를 보는 카메라)에 반사 capture를 원점에
    // 둔다(위를 보는 face가 구름 층을 본다). capture, 구름 renderInMainPass 끔, height fog
    // renderInMainPass 끔(안개 있음), 해가 구름 그림자 맵을 만들고 주 카메라를 옆으로 30 km 옮긴
    // run(capture 맵 공간 대조), 그리고 비실시간 sky light capture(원점)가 장면을 찍는 run과 그
    // 구름 없는 run이다.
    CloudCapture,
    CloudCaptureHidden,
    CloudCaptureFogHidden,
    CloudCaptureShadowSpace,
    CloudSkyLightCapture,
    NoCloudSkyLightCapture,
    // 장면 CL 실시간 sky light capture(44.5f절 VC6d1): 장면 CL 구름 run(위를 보는 카메라, 대기·안개
    // 없음)에 원점 실시간 capture sky light(128 cube, 색 0)를 둔다 — capture가 저해상도 face
    // view(64)로 구름을 추적해 합성한다. 먼 sky light 표본은 끈다(CVar
    // render.volumetric_cloud.enable_distant_sky_light_sampling — 직전 SH가 프레임마다 바뀌지
    // 않게). 구름(시간 분할 끔), 구름 visibleInRealTimeSkyCaptures 끔, 구름 없음, 아래 반구 단색,
    // 시간 분할 켬(한 바퀴)이다.
    CloudSkyRealTime,
    CloudSkyRealTimeHidden,
    NoCloudSkyRealTime,
    CloudSkyRealTimeLowerHemisphere,
    CloudSkyRealTimeSliced,
    // 장면 CS capture 표면(개정 453이 미룬 시험 — 44.5f절 VC6d1): 표면 run(CloudSurface — 바닥·기운
    // 해·반공간 구름, 해가 구름 그림자 맵을 만든다)에 반사 capture를 표면 카메라 위치에 둔다. 아래
    // face가 바닥을 보고 capture job 맵으로 표면 구름 그림자를 받는다. 표면 강도 1과 0이다.
    CloudCaptureSurface,
    CloudCaptureSurfaceNone,
    // 장면 CL 실시간 capture 대기(44.5f절 VC6d2): 실시간 capture run(CloudSkyRealTime)에 장면 E
    // 대기를 두어 capture 구름 face가 capture 위치 360 AP 볼륨을 읽는다. 공중 원근 켬과 끔(CVar
    // render.volumetric_cloud.enable_aerial_perspective_sampling)이다.
    CloudSkyRealTimeAtmosphere,
    CloudSkyRealTimeAtmosphereAerialOff,
    // 장면 CS 실시간 capture 불투명 그림자(44.5f절 VC6d3): 불투명 그림자 run(CloudOpaqueShadow —
    // 기운 해의 CSM, 층 위 그림자 상자)에 원점 실시간 capture sky light를 둔다. CVar
    // render.sky_light.real_time_capture.shadow_from_opaque 켬과 끔이다.
    CloudOpaqueShadowRealTime,
    CloudOpaqueShadowRealTimeOff,
    // 장면 CS 반투명 안개(44.5f절 VC6c1 리뷰 반영 — 개정 451): 정점 반투명 run(CloudTranslucent)에
    // 장면 CL height fog를 둔 run과 그 안개의 renderInMainPass를 끈 run이다. 숨김 run은 안개 없는
    // run과 byte 같다(반투명 forward 안개 적분을 건너뛴다).
    CloudTranslucentFog,
    CloudTranslucentFogHidden,
    // 장면 CL 직교(44.5f절 VC6e): 층 꼭대기 높이(2 km) 카메라가 30° 아래를 보는 1 km 폭 직교
    // view다. 근평면 위쪽 픽셀은 광선 원점이 꼭대기 구 밖(구름 있음), 아래쪽은 안(UE 이른 끝 — 구름
    // 없음)이다.
    CloudOrtho,
    // 장면 CL 지면 기여(44.5f절 VC6f): 장면 CL 구름 run(위를 보는 카메라, 바로 위 해)의 구름이 지면
    // 기여 머티리얼(M_VolumeGroundContribution)이다.
    CloudGround,
    // 장면 CL 표본마다 대기 투과율(44.5f절 VC6f): 공중 원근 끔 run(CloudAerialOff — 대기, 기운 해·
    // 카메라)에 구름 usePerSampleAtmosphericLightTransmittance 켬, 먼 sky light 표본 끔(CVar
    // render.volumetric_cloud.enable_distant_sky_light_sampling)이다.
    CloudPerSample,
    // 장면 CL MSAA(44.5f절 VC6g): 구름 run(Cloud)과 직교 run(CloudOrtho)을 MSAA 4×(Forward+)로
    // 그린다.
    CloudMsaa,
    CloudOrthoMsaa,
    // 장면 CL 고품질 공중 원근(44.5f절 VC6h1): 공중 원근 run(CloudAerial — 대기, 낮게 보는 카메라,
    // 기운 해)에 CVar render.volumetric_cloud.high_quality_aerial_perspective를 켠 run과, 그것에
    // 장면 CL height fog를 둔 run이다(구름 위 안개 pass).
    CloudHighQualityAerial,
    CloudHighQualityFog,
    // 장면 CL 반투명 위 구름(44.5f절 VC6h2): 구름 run(Cloud — 위를 봄, Mode 1)에 가림 상자 대신
    // 구름 층 위 5 km에 Unlit 반투명 판(M_TranslucentCloudFogging — applyCloudFogging)을 둔다. soft
    // blending 기본(0.5 km)과 CVar render.volumetric_cloud.soft_blending_distance_on_translucent
    // 1e5 km(섞음이 1e-4 아래 — 거의 덮지 않는다)다.
    CloudOnTranslucent,
    CloudOnTranslucentSoft,
    // 장면 CL 늦은 안개의 반투명 위 구름(44.5f절 VC6h3): 안개 늦게 run(CloudFogLate — Mode 0,
    // height fog)에 CVar render.volumetric_cloud.apply_fog_late.cloud_on_translucent를 켠
    // run이다(재구성 안개 판).
    CloudOnTranslucentFogLate,
    // 장면 CL 구름 holdout(44.5f절 VC6i): 구름 run(Cloud — 위를 봄, 대기 없음)에 출력 알파 전파를
    // 켠 run, 그것에 렌더러 primitive alpha holdout 지원과 구름 holdout을 켠 run, 전파 없이
    // 지원·구름 holdout만 켠 run이다.
    CloudPropagate,
    CloudPropagateHoldout,
    CloudHoldoutNoPropagate,
    // 장면 CL 물 위 구름(44.5f절 VC6j): 구름 run과 구름 없음 run의 가림 상자를 물 상자(M_Water —
    // 굴절 없음)로 바꾼 run이다.
    CloudAboveWater,
    NoCloudAboveWater,
    // 장면 CL 추적 CS(44.5g절 VC8a): 구름 run에 CVar render.volumetric_cloud.disable_compute를 켠
    // run이다(PS 추적 — 구름 run은 형식이 지원하면 CS다).
    CloudPixelShader,
    // 장면 CL 직접 배치 CS(44.5g절 VC8b): 직교 run(CloudOrtho — 형식이 지원하면 장면 색에 섞는
    // CS)에 CVar render.volumetric_cloud.disable_compute를 켠 run이다(PS 고정 섞기).
    CloudOrthoPixelShader,
    // 장면 CL 볼륨 렌더 타깃 Mode 3·2(44.5g절 VC8e1): 구름 run(Cloud)을 Mode 3(view 크기 추적 —
    // 재구성 없음, 한 표본 합성)으로 그린 run과, 시간 run(CloudTemporal)과 같은 장면을 기본 표본
    // 간격과 Mode 2(view 크기 재구성 — 1/4 추적, 4 × 4 순환)로 순환 한 번 넘게 그린 run이다.
    CloudFullTrace,
    CloudTemporalFull,
    // 장면 CL Mode 3 holdout 덮개(44.5g절 VC8e2): Mode 3 run(CloudFullTrace)에 출력 알파 전파,
    // 렌더러 primitive alpha holdout 지원과 구름 holdout을 켠 run이다(CS 추적이면 덮개 누적).
    CloudFullTraceHoldout,
    // 장면 CL 빈 공간 건너뛰기(44.5h절 VC7a): 구름 run(Cloud)에 CVar
    // render.volumetric_cloud.empty_space_skipping을 켜고 구름을 빈 공간 출력 노드 머티리얼(모든
    // slice에 매질 — M_VolumeEmptySpaceFull, 매질 없음 — M_VolumeEmptySpaceNone)로 바꾼 run이다.
    CloudEmptySpaceFull,
    CloudEmptySpaceNone,
    // 장면 CL local 광원(44.5h절 VC7b): 구름 run(Cloud)에 층 바닥 50 m 아래 point light를 두고 CVar
    // render.volumetric_cloud.enable_local_lights_sampling을 켠 run과 끈 run이다.
    CloudLocalLight,
    CloudLocalLightOff
};

// 장면 CL MSAA run의 요청 표본 수다(44.5f절 VC6g).
inline constexpr rocks::uint32 VolumetricCloudSceneMsaaSamples = 4;

// 장면 CS run 수와 1/2 추적 run 프레임 수(오프셋 넷을 한 바퀴 돈다)다.
inline constexpr rocks::uint32 VolumetricCloudShadowSceneRunCount = 9;
inline constexpr rocks::uint32 VolumetricCloudShadowSceneHalfFrames = 4;
// 장면 CS 표면 run 수다(44.5d절 VC4b3).
inline constexpr rocks::uint32 VolumetricCloudSurfaceSceneRunCount = 6;
// 장면 CS 정점 run 수다(44.5d절 VC4b3b).
inline constexpr rocks::uint32 VolumetricCloudVertexSceneRunCount = 6;
// 장면 CS 반투명 안개 run 수다(44.5f절 VC6c1 리뷰 반영 — 안개 없음·있음·숨김).
inline constexpr rocks::uint32 VolumetricCloudTranslucentFogSceneRunCount = 3;
// 장면 CS 대기 run 수다(44.5d절 VC4b5).
inline constexpr rocks::uint32 VolumetricCloudSkySceneRunCount = 3;
// 장면 CS sky AO run 수다(44.5e절 VC5b).
inline constexpr rocks::uint32 VolumetricCloudSkyAoSceneRunCount = 6;
// 장면 CL 공중 원근 run 수(44.5f절 VC6a — 켬·끔·시작 거리·대기 없는 끔)와 시작 거리 run의 대기
// AP 시작 거리(km)다.
inline constexpr rocks::uint32 VolumetricCloudAerialSceneRunCount = 6;
// 장면 CL 고품질 공중 원근 run 수다(44.5f절 VC6h1).
inline constexpr rocks::uint32 VolumetricCloudHighQualitySceneRunCount = 2;
// 장면 CL 물 위 구름 run 수와, 가림 상자가 물 상자인 run인가다(44.5f절 VC6j).
inline constexpr rocks::uint32 VolumetricCloudWaterSceneRunCount = 2;

constexpr bool VolumetricCloudSceneWater(VolumetricCloudSceneMode mode) noexcept {
    return mode == VolumetricCloudSceneMode::CloudAboveWater ||
           mode == VolumetricCloudSceneMode::NoCloudAboveWater;
}

// 늦은 안개 깊이 run(44.5g절 VC8c 16)의 물 판·불투명 판 run인가다.
constexpr bool VolumetricCloudSceneFogWater(VolumetricCloudSceneMode mode) noexcept {
    return mode == VolumetricCloudSceneMode::CloudFogLateWater ||
           mode == VolumetricCloudSceneMode::NoCloudFogWater;
}

constexpr bool VolumetricCloudSceneFogPlate(VolumetricCloudSceneMode mode) noexcept {
    return mode == VolumetricCloudSceneMode::CloudFogLatePlate ||
           mode == VolumetricCloudSceneMode::NoCloudFogPlate;
}

// 장면 CL 추적 CS run 수다(44.5g절 VC8a — PS 강제 run 하나).
inline constexpr rocks::uint32 VolumetricCloudComputeSceneRunCount = 1;

// 장면 CL 볼륨 렌더 타깃 run 수(44.5g절 VC8e1 — Mode 3·Mode 2, VC8e2 — Mode 3 holdout)와 Mode 2
// run 프레임 수(4 × 4 순환 한 번 + 1 — 마지막 프레임 번호가 다시 1이다)다.
inline constexpr rocks::uint32 VolumetricCloudRenderTargetSceneRunCount = 3;
inline constexpr rocks::uint32 VolumetricCloudSceneFullTemporalFrames = 17;

// 장면 CL 빈 공간 건너뛰기 run 수와, CVar를 켜는 run인가다(44.5h절 VC7a).
inline constexpr rocks::uint32 VolumetricCloudEmptySpaceSceneRunCount = 2;

constexpr bool VolumetricCloudSceneEmptySpace(VolumetricCloudSceneMode mode) noexcept {
    return mode == VolumetricCloudSceneMode::CloudEmptySpaceFull ||
           mode == VolumetricCloudSceneMode::CloudEmptySpaceNone;
}

// 장면 CL local 광원 run 수, 광원을 두는 run인가, 그 광원(cm·선형 색·반경 — 바닥 1 km 층 아래 50 m,
// 산란 배율 1, 그림자 없음 — 색은 개정 515에서 10⁹, 10⁸은 밝아진 텍셀이 7%였다)이다(44.5h절 VC7b).
inline constexpr rocks::uint32 VolumetricCloudLocalLightSceneRunCount = 2;
inline const rocks::Vec3d VolumetricCloudLocalLightPosition(0.0, 0.0, 95000.0);
inline constexpr double VolumetricCloudLocalLightLevel = 1.0e9;
inline constexpr double VolumetricCloudLocalLightRadius = 200000.0;

constexpr bool VolumetricCloudSceneLocalLight(VolumetricCloudSceneMode mode) noexcept {
    return mode == VolumetricCloudSceneMode::CloudLocalLight ||
           mode == VolumetricCloudSceneMode::CloudLocalLightOff;
}

// 장면 CL 구름 holdout run 수다(44.5f절 VC6i).
inline constexpr rocks::uint32 VolumetricCloudHoldoutSceneRunCount = 3;

// 구름 holdout run의 view가 출력 알파를 전파하는가, 렌더러가 primitive alpha holdout을 지원하고
// 구름이 holdout인가다(44.5f절 VC6i).
constexpr bool VolumetricCloudScenePropagate(VolumetricCloudSceneMode mode) noexcept {
    return mode == VolumetricCloudSceneMode::CloudPropagate ||
           mode == VolumetricCloudSceneMode::CloudPropagateHoldout ||
           mode == VolumetricCloudSceneMode::CloudFullTraceHoldout;
}

constexpr bool VolumetricCloudSceneHoldout(VolumetricCloudSceneMode mode) noexcept {
    return mode == VolumetricCloudSceneMode::CloudPropagateHoldout ||
           mode == VolumetricCloudSceneMode::CloudHoldoutNoPropagate ||
           mode == VolumetricCloudSceneMode::CloudFullTraceHoldout;
}

// 장면 CL 반투명 위 구름 run 수와 soft run의 soft blending 거리(km)다(44.5f절 VC6h2).
inline constexpr rocks::uint32 VolumetricCloudOnTranslucentSceneRunCount = 2;
inline constexpr float VolumetricCloudOnTranslucentSoftKm = 100000.0f;
// 반투명 위 구름 run의 판(cm — 중심 높이 5 km, 한 변 40 km라 화면을 다 덮는다, 아랫면이 카메라
// 쪽)과 판 머티리얼(M_TranslucentCloudFogging 원본)의 발광·opacity다.
inline const rocks::Vec3d VolumetricCloudSceneCloudPlateCenter(0.0, 0.0, 500000.0);
inline const rocks::Vec3d VolumetricCloudSceneCloudPlateHalf(2000000.0, 2000000.0, 1000.0);
// 판 바로 뒤(중심 높이 5.2 km) 화면 반쪽(+X)을 막는 불투명 상자다: 상자 앞 판은 soft 거리와
// 상관없이 상자와 같은 양의 구름을 받는다.
inline const rocks::Vec3d VolumetricCloudSceneCloudBackingCenter(2000000.0, 0.0, 520000.0);
inline const rocks::Vec3d VolumetricCloudSceneCloudBackingHalf(2000000.0, 2000000.0, 5000.0);
inline const rocks::Vec3d VolumetricCloudOnTranslucentEmissive(0.2, 0.3, 0.4);
inline constexpr double VolumetricCloudOnTranslucentOpacity = 0.5;
// 늦은 안개 깊이 run(44.5g절 VC8c 16)의 판이다: 물 판은 반투명 위 구름 판과 같은 자리이고, 끄는
// 거리(km)는 물보다 멀다. 불투명 판은 아랫면 높이(cm — 층 안, 하늘 쪽 앞 깊이 평균 1.34 km보다
// 가깝다), 반 크기(cm), 판이 놓인 쪽을 가리키는 수평 축(화면 격자와 비스듬해 1/2 텍셀이 판과 하늘을
// 섞는다)과 그 축 위 끝의 자리(cm — 카메라가 판 아래라 옆면이 보이지 않는다)다.
inline constexpr float VolumetricCloudFogWaterDisableKm = 20.0f;
inline constexpr double VolumetricCloudFogPlateBottom = 120000.0;
inline const rocks::Vec3d VolumetricCloudFogPlateHalf(2000000.0, 2000000.0, 5000.0);
inline const rocks::Vec3d VolumetricCloudFogPlateAxis =
    rocks::Vec3d(0.94, 0.34, 0.0).TryNormalize().Value();
inline constexpr double VolumetricCloudFogPlateEdge = -3000.0;
// 장면 CL 안개 run 수다(44.5f절 VC6b, 44.5g절 VC8c 16).
inline constexpr rocks::uint32 VolumetricCloudFogSceneRunCount = 18;
inline constexpr float VolumetricCloudAerialStartKm = 3.0f;
// 분리 run의 구름 공중 원근 Mie 시작 거리(km)다.
inline constexpr float VolumetricCloudAerialMieStartKm = 5.0f;
// 장면 CL capture run 수(44.5f절 VC6c2), 반사 capture cube 크기·face 수와 위를 보는 face(+Z)
// 번호다.
inline constexpr rocks::uint32 VolumetricCloudCaptureSceneRunCount = 6;
inline constexpr rocks::uint32 VolumetricCloudCaptureResolution = 128;
inline constexpr rocks::uint32 VolumetricCloudCaptureFaceCount = 6;
inline constexpr rocks::uint32 VolumetricCloudCaptureUpFace = 4;
// 아래를 보는 face(−Z) 번호다.
inline constexpr rocks::uint32 VolumetricCloudCaptureDownFace = 5;
// 장면 CL 실시간 capture run 수(44.5f절 VC6d1), 시간 분할 run 프레임 수(첫 프레임 전부 + 한 바퀴
// 16 — 마지막이 irradiance 상태라 capture cube mip 0은 첫 바퀴 값이다)와 아래 반구 단색·덮는
// 비율이다.
inline constexpr rocks::uint32 VolumetricCloudRealTimeCaptureSceneRunCount = 7;
inline constexpr rocks::uint32 VolumetricCloudRealTimeSlicedFrames = 17;
inline const rocks::Vec3d VolumetricCloudRealTimeLowerHemisphere(8.0, 4.0, 2.0);
inline constexpr double VolumetricCloudRealTimeLowerHemisphereCoverage = 0.75;
// 반사 capture 영향 반경(cm)과 맵 공간 run의 주 카메라(cm — capture(원점)에서 옆으로 30 km)다.
inline constexpr double VolumetricCloudCaptureInfluenceRadius = 100000.0;
inline const rocks::Vec3d VolumetricCloudCaptureShadowCamera(3000000.0, 0.0, 0.0);

// 직교 run(44.5f절 VC6e)의 카메라(cm — 층 꼭대기 높이), pitch(도), 보이는 폭(cm)이다.
inline const rocks::Vec3d VolumetricCloudOrthoCamera(0.0, 0.0, 200000.0);
inline constexpr double VolumetricCloudOrthoPitch = -30.0;
inline constexpr double VolumetricCloudOrthoWidth = 100000.0;

// 가림 상자 중심(cm)과 반 크기(cm)다.
inline const rocks::Vec3d VolumetricCloudSceneBoxCenter(0.0, 0.0, 50000.0);
inline constexpr double VolumetricCloudSceneBoxHalf = 5000.0;

// 카메라(원점)에서 나간 광선이 가림 상자에 닿는가다(slab 시험).
bool VolumetricCloudSceneRayHitsBox(const rocks::Vec3d& direction) noexcept;
// 불투명 그림자 run의 그림자 상자 중심(cm — 층 꼭대기 위 400 m, 해 쪽으로 옮겨 그림자 기둥이 층
// 가운데를 지난다)과 반 크기(cm — 한 변 400 m)다(44.5d절 VC4b2). 그리고 그림자를 드리운다.
inline const rocks::Vec3d VolumetricCloudSceneCasterCenter(89200.0, -44600.0, 260000.0);
inline constexpr double VolumetricCloudSceneCasterHalf = 20000.0;
// 표면 run(44.5d절 VC4b3)의 카메라(cm — 바닥 위 500 m, 반공간 그림자의 부분 구간과 전체 구간이
// 화면에 같이 들어오게 world X −1 km)와 바닥 상자(중심·반 크기 cm — 윗면이 world z 0, 한 변 6
// km)다.
inline const rocks::Vec3d VolumetricCloudSceneSurfaceCamera(-100000.0, 0.0, 50000.0);
inline const rocks::Vec3d VolumetricCloudSceneFloorCenter(-100000.0, 0.0, -1000.0);
inline const rocks::Vec3d VolumetricCloudSceneFloorHalf(300000.0, 300000.0, 1000.0);
// 정점 run(44.5d절 VC4b3b)의 판 반 크기(cm — 중심은 바닥과 같아 윗면이 world z 0, 한 변 600 m라
// 꼭짓점 넷이 화면 안이고 그림자 경계가 판을 가로지른다)다.
inline const rocks::Vec3d VolumetricCloudScenePlateHalf(30000.0, 30000.0, 1000.0);
// run이 표면 run인가, Deferred view인가, 카메라 위치(cm)다.
bool VolumetricCloudSceneSurface(VolumetricCloudSceneMode mode) noexcept;
// run이 정점 run(표면 run의 일부 — 44.5d절 VC4b3b)인가, 물 판인가, 반투명·물 정점 마커(설정
// cloudShadowOnForwardLitTranslucent·cloudShadowOnSingleLayerWater)를 켜는가다.
bool VolumetricCloudSceneVertex(VolumetricCloudSceneMode mode) noexcept;
bool VolumetricCloudSceneVertexWater(VolumetricCloudSceneMode mode) noexcept;
bool VolumetricCloudSceneTranslucentFlag(VolumetricCloudSceneMode mode) noexcept;
bool VolumetricCloudSceneWaterFlag(VolumetricCloudSceneMode mode) noexcept;
bool VolumetricCloudSceneDeferred(VolumetricCloudSceneMode mode) noexcept;
rocks::Vec3d VolumetricCloudSceneCamera(VolumetricCloudSceneMode mode) noexcept;
// 직교 run(44.5f절 VC6e — MSAA 판 VC6g 포함)인가와 run의 렌더러 MSAA 표본 수(1 또는
// VolumetricCloudSceneMsaaSamples)다.
bool VolumetricCloudSceneOrtho(VolumetricCloudSceneMode mode) noexcept;
rocks::uint32 VolumetricCloudSceneSampleCount(VolumetricCloudSceneMode mode) noexcept;
// run에 그림자 상자가 있는가다(불투명 그림자 run 둘).
bool VolumetricCloudSceneOpaqueCaster(VolumetricCloudSceneMode mode) noexcept;
// run이 대기 run인가(44.5d절 VC4b5 — 장면 E 대기, 물체 없음)와 해의 대기 광원 번호(구름 그림자 맵을
// 읽는 번호 — 대기 광원 1 run만 1)다.
bool VolumetricCloudSceneSky(VolumetricCloudSceneMode mode) noexcept;
// sky light 실시간 capture를 두는 run인가와 그 sky light다(44.5d절 VC4b5b — capture 위치 = 카메라,
// cube 32, 아래 반구를 덮지 않음). sky AO run(44.5e절 VC5b)은 구름 sky AO를 켠다(맵 해상도 배율
// 0.25 — 128, 세기 0 run은 세기 0, 컴포넌트 끔 run은 끔).
bool VolumetricCloudSceneSkyCapture(VolumetricCloudSceneMode mode) noexcept;
bool VolumetricCloudSceneSkyAo(VolumetricCloudSceneMode mode) noexcept;
// sky AO 대기 밖 run(CloudSkyAoSpace·CloudSkyAoSpaceOff — 해가 구름 그림자 맵도 만든다)인가다.
bool VolumetricCloudSceneSkyAoSpace(VolumetricCloudSceneMode mode) noexcept;
// 공중 원근 run(대기가 있는 셋 — 44.5f절 VC6a)인가와, 공중 원근 CVar를 끄는 run(CloudAerialOff·
// CloudTiltedAerialOff)인가다.
bool VolumetricCloudSceneAerial(VolumetricCloudSceneMode mode) noexcept;
bool VolumetricCloudSceneAerialDisabled(VolumetricCloudSceneMode mode) noexcept;
// 고품질 공중 원근 CVar를 켜는 run(44.5f절 VC6h1)인가다.
bool VolumetricCloudSceneHighQuality(VolumetricCloudSceneMode mode) noexcept;
// 반투명 위 구름 run(44.5f절 VC6h2 — 판을 두는 run)인가다.
bool VolumetricCloudSceneOnTranslucent(VolumetricCloudSceneMode mode) noexcept;
rocks::render::RenderSkyLightDesc
VolumetricCloudSceneSkyLight(VolumetricCloudSceneMode mode) noexcept;
rocks::uint32 VolumetricCloudSceneSunIndex(VolumetricCloudSceneMode mode) noexcept;
// run의 해와 카메라 회전이다.
rocks::render::RenderLightDesc VolumetricCloudSceneSun(VolumetricCloudSceneMode mode) noexcept;
rocks::Rotator<double> VolumetricCloudSceneRotation(VolumetricCloudSceneMode mode) noexcept;
// run의 볼륨 렌더 타깃 방식(시간 run 0, 그 밖 1)과 프레임 수다.
rocks::uint32 VolumetricCloudSceneRenderTargetMode(VolumetricCloudSceneMode mode) noexcept;
rocks::uint32 VolumetricCloudSceneFrames(VolumetricCloudSceneMode mode) noexcept;
// 장면 구름 값이다(머티리얼은 호출자가 넣는다).
rocks::render::RenderVolumetricCloudDesc VolumetricCloudSceneCloud() noexcept;
// 안개 run인가(44.5f절 VC6b), 구름 없는 배경 run인가와 그 height fog(한 층 — 구름 층 높이까지
// 이어지는 km 규모 밀도·감쇠, 방향성 없음, 볼륨 안개 run은 볼륨 안개 켬)다.
bool VolumetricCloudSceneFog(VolumetricCloudSceneMode mode) noexcept;
bool VolumetricCloudSceneWithoutCloud(VolumetricCloudSceneMode mode) noexcept;
rocks::render::RenderHeightFogDesc
VolumetricCloudSceneFogDesc(VolumetricCloudSceneMode mode) noexcept;
// 지역 안개 볼륨을 두는 run인가, 그 볼륨(구름 층 앞의 발광하는 구 하나), 볼륨 안개에 넣는 run인가와
// 볼륨 안개에 넣는 최대 밀도(1/cm)다.
bool VolumetricCloudSceneLocalFog(VolumetricCloudSceneMode mode) noexcept;
rocks::render::RenderLocalFogVolumeDesc VolumetricCloudSceneLocalFogDesc() noexcept;
bool VolumetricCloudSceneLocalFogInto(VolumetricCloudSceneMode mode) noexcept;
inline constexpr float VolumetricCloudSceneLocalFogMaxDensity = 1.0e-5f;
// 공중 원근 분리 run(44.5f절 VC6a2)의 구름 공중 원근 Mie·Rayleigh 시작·fade 거리를 넣는다.
void ApplyVolumetricCloudAerialSeparated(rocks::render::RenderVolumetricCloudDesc& cloud) noexcept;
// 장면 구름 층(균일 M_VolumeConstant)을 다 지나는 해 광선의 평면 해석 광학 깊이다:
// cloudShadowStrength × σ × 두께 ÷ cosθ × (표본 수 ÷ N)(44.5d절 VC4a 맵 시험의 식 — 행렬 코드와
// 따로). space는 그 해의 맵 공간이다.
double VolumetricCloudSceneUniformOpticalDepth(
    const rocks::render::RenderLightDesc& sun,
    const rocks::render::VolumetricCloudShadowMap& space) noexcept;
// 위 광학 깊이의 투과율이다. 맵 공간은 장면 구름 층·기본 설정·카메라 원점으로 따로 구한다(볼륨 안개
// 구름 그림자 run — 44.5d절 VC4b4).
double VolumetricCloudSceneUniformTransmittance(const rocks::render::RenderLightDesc& sun) noexcept;
// run의 그림자 맵 시간 필터 새 프레임 가중이다(1/2 추적 run 0.5, 그 밖 1 — 끔).
float VolumetricCloudSceneShadowWeight(VolumetricCloudSceneMode mode) noexcept;
// run 구름 머티리얼이 고급 출력 노드로 광원 그림자를 ray march하는가다(44.5d절 VC4b — 장면 CL run과
// 맵 없는 CS 두 run(강도 0·CVar 끔)은 M_VolumeConstantRayMarch, 맵을 만들거나 읽는 CS run은 노드
// 없는 M_VolumeConstant·M_VolumeHalfSpace).
bool VolumetricCloudSceneRayMarchShadow(VolumetricCloudSceneMode mode) noexcept;
// 반사 capture(원점)를 두는 run인가와 비실시간 sky light capture(원점 — 첫 프레임에 구름과 함께
// 넣어 그때 찍는다)를 두는 run인가다(44.5f절 VC6c2).
bool VolumetricCloudSceneCapture(VolumetricCloudSceneMode mode) noexcept;
bool VolumetricCloudSceneCapturedSky(VolumetricCloudSceneMode mode) noexcept;
// capture face 광선의 CPU 층 참조다(44.5f절 VC6c2 — 반사 표본 수, 하늘 깊이, 광원 ray march).
// cameraCm은 face 카메라, jitter는 첫 표본 비율(capture는 0.5)이다.
rocks::render::VolumetricCloudLayerReferenceResult
VolumetricCloudSceneCaptureReference(VolumetricCloudSceneMode mode, const rocks::Vec3d& cameraCm,
                                     const rocks::Vec3d& direction, double jitter) noexcept;
// 직교 광선의 CPU 층 참조다(44.5f절 VC6e — 주 표본 수, 하늘 깊이, 광원 ray march). originCm은 픽셀
// 근평면 점(world cm), orthoFarPlaneCm은 view 먼 평면이다.
rocks::render::VolumetricCloudLayerReferenceResult
VolumetricCloudSceneOrthoReference(VolumetricCloudSceneMode mode, const rocks::Vec3d& originCm,
                                   const rocks::Vec3d& direction, double jitter,
                                   double orthoFarPlaneCm) noexcept;
// 위 참조에서 층 경계에 걸린 표본을 가르려고 jitter를 옮기는 폭이다(가까운 칸을 나눠 읽는 수를
// 곱한다). 인자는 VolumetricCloudSceneOrthoReference와 같다.
double VolumetricCloudSceneOrthoEdgeJitter(VolumetricCloudSceneMode mode,
                                           const rocks::Vec3d& originCm,
                                           const rocks::Vec3d& direction, double jitter,
                                           double orthoFarPlaneCm) noexcept;
// run이 가까운 구름의 매질을 읽는 간격(m — VolumetricCloudSettings::nearSampleSpacing)이다.
// 시간 재구성 run은 0(표본마다 한 자리)이다. 여러 자리에서 읽으면 상수 매질의 추적 값이 프레임마다
// 거의 같아 이웃 폭 밖의 history가 없고, 자르기를 확인할 텍셀이 남지 않는다. 안개를 나중에 입히는
// run들은 시간 run과 byte까지 견주므로 함께 0이다. CloudTemporalNearSamples와 그 밖의 run은
// 기본값이다.
float VolumetricCloudSceneNearSampleSpacing(VolumetricCloudSceneMode mode) noexcept;

// run readback이다(마지막 프레임): 장면 색(RGBA16Float), 추적 결과 둘(RGBA16Float·RG16Float — 구름
// run만), 재구성 결과 둘(시간 run만 — 1/2 크기)과 그 프레임 번호, 첫 렌더러 프레임 번호, view다.
struct VolumetricCloudSceneReadback {
    explicit VolumetricCloudSceneReadback(rocks::Allocator& allocator) noexcept
        : color(allocator), cloudColor(allocator), cloudDepth(allocator),
          cloudDepthMinMax(allocator), reconstructColor(allocator), reconstructDepth(allocator),
          reconstructSecondary(allocator), reconstructDepthMinMax(allocator),
          cloudOnTranslucentColor(allocator), shadowTraced(allocator), shadowMap(allocator),
          skyViewLut(allocator), skyAerialPerspective(allocator), skyCaptureClear(allocator),
          skyCaptureClouded(allocator), skyAoTraced(allocator), skyAoMap(allocator),
          skyAerialPerspectiveSeparated(allocator), localFogVolumes(allocator),
          captureFaces(allocator), captureViews(allocator), captureAerialPerspective(allocator),
          captureCloudColor(allocator), captureCloudDepth(allocator) {
    }

    bool present = false;
    VolumetricCloudSceneMode mode = VolumetricCloudSceneMode::NoCloud;
    rocks::IntVec2 size;
    rocks::IntVec2 traceSize;
    rocks::IntVec2 reconstructSize;
    rocks::uint64 firstFrame = 0;
    rocks::uint32 reconstructFrameId = 0;
    // 장면 출력의 표본 수(44.5f절 VC6g — MSAA run은 4)다.
    rocks::uint32 sampleCount = 1;
    rocks::Array<rocks::uint8> color;
    rocks::Array<rocks::uint8> cloudColor;
    rocks::Array<rocks::uint8> cloudDepth;
    // 추적 깊이 넷 그대로다(min/max 갈래만 — 순서는 reconstructDepthMinMax와 같다).
    rocks::Array<rocks::uint8> cloudDepthMinMax;
    rocks::Array<rocks::uint8> reconstructColor;
    rocks::Array<rocks::uint8> reconstructDepth;
    // min/max 갈래(44.5g절 VC8c)인가(렌더러 history 표지)와 기대하는가(재구성 run ∧ OpenGL 아닌
    // backend — CS 추적), 재구성 closest 색(RGBA16Float)과 재구성 깊이 넷(RGBA16Float (앞, 장면,
    // closest, furthest) km)이다. min/max면 cloudDepth·reconstructDepth는 깊이 넷의 (x, y)를
    // RG16Float로 다시 묶은 것이라 다른 대조가 그대로 읽는다.
    bool minMax = false;
    bool minMaxExpected = false;
    // 마지막 프레임에 해가 밝아졌는가다(VolumetricCloudSceneDimLight).
    bool brightens = false;
    // 주 view 추적을 CS로 기대하는가다(44.5g절 VC8a·VC8d — OpenGL 아닌 backend ∧ CS를 끄지 않음;
    // 추적 텍스처 갈래만 뜻이 있다). CS면 추적 안 안개가 지역 안개 볼륨을 덮는다.
    bool traceComputeExpected = false;
    rocks::Array<rocks::uint8> reconstructSecondary;
    rocks::Array<rocks::uint8> reconstructDepthMinMax;
    // 반투명 위 구름이 묶은 안개 든 재구성 색(44.5f절 VC6h3 — CloudOnTranslucentFogLate run만,
    // RGBA16Float 재구성 크기)이다.
    rocks::Array<rocks::uint8> cloudOnTranslucentColor;
    rocks::render::RenderView view;
    // 대기 광원 0의 구름 그림자 맵(44.5d절 VC4a — 렌더러 export, RGBA16Float)이다: 있는가, 추적
    // 결과·최종 맵과 그 크기, 렌더러가 쓴 맵 공간, 마지막 렌더러 frame 번호다.
    bool shadowPresent = false;
    rocks::IntVec2 shadowTracedSize;
    rocks::IntVec2 shadowMapSize;
    rocks::Array<rocks::uint8> shadowTraced;
    rocks::Array<rocks::uint8> shadowMap;
    rocks::render::VolumetricCloudShadowMap shadowSpace;
    rocks::uint64 lastFrame = 0;
    // 그 맵의 대기 광원 번호(VolumetricCloudSceneSunIndex)다.
    rocks::uint32 shadowLight = 0;
    // 대기 run(44.5d절 VC4b5)의 GPU sky view LUT·AP 볼륨(RGBA16Float — 렌더러 출력)과 읽었는가,
    // 장면 대기 값, 렌더러 view의 대기 값이다.
    bool skyPresent = false;
    rocks::Array<rocks::uint8> skyViewLut;
    rocks::Array<rocks::uint8> skyAerialPerspective;
    rocks::render::RenderSkyAtmosphereDesc skyAtmosphere;
    rocks::render::SkyAtmosphereViewData skyView;
    // sky light capture run(44.5d절 VC4b5b)의 convolved cube mip 0(RGBA16Float 6면 — 구름 없는 첫
    // 프레임, 구름을 넣은 마지막 프레임)과 cube 크기다.
    rocks::Array<rocks::uint8> skyCaptureClear;
    rocks::Array<rocks::uint8> skyCaptureClouded;
    rocks::uint32 skyCaptureSize = 0;
    // sky AO run(44.5e절 VC5b)의 구름 sky AO 맵(렌더러 export — 칸 VolumetricCloudSkyAoSlot)이다:
    // 있는가, 추적 결과·최종 맵과 그 크기, 렌더러가 쓴 맵 공간이다.
    bool skyAoPresent = false;
    rocks::IntVec2 skyAoTracedSize;
    rocks::IntVec2 skyAoMapSize;
    rocks::Array<rocks::uint8> skyAoTraced;
    rocks::Array<rocks::uint8> skyAoMap;
    rocks::render::VolumetricCloudShadowMap skyAoSpace;
    // 렌더러 view의 구름 설정(마지막 프레임 — 맵 공간 대조가 run의 실제 설정을 쓴다)이다.
    rocks::render::VolumetricCloudSettings cloudSettings;
    // 공중 원근 분리 run(44.5f절 VC6a2)의 Mie·Rayleigh 분리 AP 볼륨(RGBA16Float — Mie slice 0–15,
    // Rayleigh 16–31)이다.
    rocks::Array<rocks::uint8> skyAerialPerspectiveSeparated;
    // 안개 run(44.5f절 VC6b)의 렌더러 view 볼륨 안개 격자, 지역 안개 볼륨 목록(tile 목록은
    // 비운다)과 그 조명이다.
    rocks::render::VolumetricFogView volumetricFog;
    // 렌더러 view의 height fog 상수(44.5f절 VC6h1 — 구름 위 안개 CPU 대조, 안개 없으면
    // NoHeightFogConstants)다.
    rocks::render::HeightFogConstants fogConstants = rocks::render::NoHeightFogConstants();
    rocks::render::LocalFogVolumeView localFogVolumes;
    rocks::render::LocalFogVolumeLighting localFogVolumeLighting;
    // capture run(44.5f절 VC6c2)이다: face 여섯 장(RGBA16Float, face 우선 — 렌더러가 시험
    // readback으로 export한 필터 전 face 장면 색, 반사 capture와 비실시간 sky light capture 모두 —
    // 개정 453)과 그 크기, capture face view(face 번호 순서 — run 배열이 여러 stack frame에 함께
    // 있으므로 heap에 둔다), 첫 face view의 capture 구름 그림자 맵(대기 광원 0)이 있는가와 그 맵
    // 공간·최종 맵 크기, 자기 맵을 가진 둘째 face 뒤 view 수(0이어야 한다 — job마다 맵 하나)와 첫
    // face view의 구름 설정이다.
    rocks::Array<rocks::uint8> captureFaces;
    rocks::uint32 captureSize = 0;
    rocks::Array<rocks::render::RenderView> captureViews;
    bool captureShadowPresent = false;
    rocks::render::VolumetricCloudShadowMap captureShadowSpace;
    rocks::IntVec2 captureShadowMapSize;
    rocks::uint32 captureShadowOtherFaces = 0;
    rocks::render::VolumetricCloudSettings captureCloudSettings;
    // 실시간 capture run(44.5f절 VC6d1)의 capture 노출이다(captureViews는 저해상도 구름 face
    // view, captureFaces는 필터 전 capture cube mip 0).
    float captureExposure = 0.0f;
    // 실시간 capture 대기 run(44.5f절 VC6d2)의 capture 위치 360 AP 볼륨(RGBA16Float), export face
    // (SkyCloudCaptureExportFace)의 구름 추적 결과(휘도·투과율 RGBA16Float, 앞 깊이·추적 깊이
    // RG16Float — face 크기)와 capture 위치 대기 view 값이다.
    rocks::Array<rocks::uint8> captureAerialPerspective;
    rocks::Array<rocks::uint8> captureCloudColor;
    rocks::Array<rocks::uint8> captureCloudDepth;
    rocks::render::SkyAtmosphereViewData captureSkyView;
    // 1/2 추적 run의 프레임별 렌더러 오프셋과 그 프레임의 최종 맵이 추적 맵의 CPU 복제·2×2
    // 축소와 같았는가다.
    rocks::uint32 shadowFrameCount = 0;
    rocks::IntVec2 shadowFrameOffsets[VolumetricCloudShadowSceneHalfFrames];
    bool shadowFrameFiltered[VolumetricCloudShadowSceneHalfFrames] = {};
};

using VolumetricCloudSceneCheck = void (*)(bool, const char*) noexcept;

// 격자 추적 텍셀 대조 결과다(44.5b절 (6) — 상자에 닿는 텍셀은 뺀다): 모두 맞음(층 경계 제외), 대조
// 수, 층 경계 수, 대조한 휘도 범위다.
struct VolumetricCloudSceneGridResult {
    bool matches = true;
    rocks::uint32 compared = 0;
    rocks::uint32 boundary = 0;
    double lowest = 1.0e30;
    double highest = 0.0;
    // 구름 텍셀(투과 a < 0.9, 기대 R·B > 0) 수와 B/R 비 상대 오차 합이다(44.5f절 개정 516 —
    // 해 조도 색 판별).
    rocks::uint32 cloudy = 0;
    double blueRatioError = 0.0;
    // 구름이 있는(투과 a < 0.9) 첫 대조 텍셀과 그 실제·기대 값이다(실패 문구용).
    bool sampled = false;
    rocks::IntVec2 sample;
    rocks::Vec4d sampleActual;
    rocks::Vec4d sampleExpected;
};

// 재구성 없는 run(Mode 1·3 — 추적 배율은 장면 크기 ÷ 추적 크기, 44.5g절 VC8e1)의 격자 추적
// 텍셀(시작 8·간격 16)을 회전 기저 광선의 CPU 층 참조와 대조한다.
// transmittance가 ShadowMap이면 opticalDepth·context가 맵 표본이다(44.5d절 VC4b). label은 첫 틀림
// 출력의 헤더다. 추적 결과를 읽지 못했으면 matches 거짓·대조 0이다.
VolumetricCloudSceneGridResult CompareVolumetricCloudSceneGrid(
    const VolumetricCloudSceneReadback& run,
    rocks::render::VolumetricCloudLightTransmittance transmittance,
    rocks::render::VolumetricCloudShadowOpticalDepthFunction opticalDepth, const void* context,
    const char* label) noexcept;
// 픽셀 위치(픽셀 중심이면 x + 0.5)의 광선 방향이다(회전 기저·FOV — clip 행렬과 독립).
rocks::Vec3d VolumetricCloudScenePixelRay(const VolumetricCloudSceneReadback& run, double pixelX,
                                          double pixelY) noexcept;
// 격자 대조가 통과인가다(대조 20 이상·모두 맞음·층 경계는 max(1, 대조 수의 2%) 이하).
bool VolumetricCloudSceneGridPasses(const VolumetricCloudSceneGridResult& result) noexcept;

// 불투명 그림자 격자 대조 결과다(44.5d절 VC4b2): 모두 맞음(층 경계 제외), 대조 수, 층 경계 수,
// 그림자가 분명한 텍셀 수(상자를 줄인 참조가 그림자 없는 참조보다 초록 채널로 5% 넘게 어둡다 —
// 시험 머티리얼의 방출은 빨강뿐이다), 가장 어두운 초록 비율(진단용)이다.
struct VolumetricCloudSceneOpaqueResult {
    bool matches = true;
    rocks::uint32 compared = 0;
    rocks::uint32 boundary = 0;
    rocks::uint32 shadowed = 0;
    double darkestRatio = 1.0;
};

// 불투명 그림자 run의 격자 추적 텍셀(시작 4·간격 8 — 두 상자에 닿는 텍셀 제외)을 대조한다.
// shadowed면 그림자 상자를 25 m 줄인 해석 가시도 참조와 25 m 늘인 참조 사이(투과율·앞 깊이는
// 같음)이고, 아니면 그림자 없는 참조와 같다. label은 첫 틀림 출력의 헤더다. 추적 결과를 읽지
// 못했으면 matches 거짓·대조 0이다.
VolumetricCloudSceneOpaqueResult
CompareVolumetricCloudSceneOpaqueGrid(const VolumetricCloudSceneReadback& run, bool shadowed,
                                      const char* label) noexcept;

// run을 CPU 참조와 대조한다(44.5b절 장면 CL): (1) 구름 run의 추적 텍스처 표본 텍셀이 CPU 층
// 참조(EvaluateVolumetricCloudLayerReference)와 같다, (2) 하늘 픽셀의 합성 결과가 추적 휘도와
// 같다(배경 0), (3) 상자 픽셀은 구름 없는 run과 같다(깊이 시험), (4) 구름 없는 run의 하늘은 0이다,
// (5) 상자 경계 띠에서 상자 픽셀은 그대로이고 하늘 픽셀은 이웃 하늘 텍셀 휘도다(깊이 가중 업샘플),
// (6) 기운 run의 격자 텍셀이 회전 기저·FOV로 따로 만든 광선의 CPU 참조와 같다, (7) 끄는 거리 0인
// 시간 run의 마지막 재구성 텍셀이 그 자리를 마지막으로 추적한 프레임의 광선·파란 잡음 jitter로
// 계산한 CPU 참조와 같다(min/max 갈래는 그 뒤 프레임이 history를 옮긴 양을 CPU 재구성으로 더한다),
// 기본 간격으로 가까운 칸을 나눠 읽는 run도 같다, (8) 기본 시간 run은 이웃 추적 텍셀의 평균 ±
// 표준편차(CPU 복제) 안이고(이번에 추적한 자리는 거기에 추적 값을 섞은 값) 합성 하늘이 재구성
// 휘도다. 모든 추적 대조는 셰이더와 같은 파란 잡음 jitter(CPU 테이블)를 쓴다.
void CheckVolumetricCloudScene(
    const VolumetricCloudSceneReadback (&runs)[VolumetricCloudSceneRunCount],
    rocks::Allocator& allocator, VolumetricCloudSceneCheck check) noexcept;

// 최종 맵(mapSize)이 추적 맵(tracedSize)에 CPU 복제(1/2 추적이면)·2×2 축소 한 번을 한 값과 같은가다
// (두 맵은 RGBA16Float 행 우선 byte). 크기가 맵 공간과 맞지 않으면 거짓이다.
bool VolumetricCloudShadowSceneFilteredMatches(
    const rocks::Array<rocks::uint8>& traced, const rocks::IntVec2& tracedSize,
    const rocks::Array<rocks::uint8>& map, const rocks::IntVec2& mapSize,
    const rocks::render::VolumetricCloudShadowMap& space) noexcept;

// 장면 CS를 대조한다(44.5d절 VC4a): (1) 장면 CL run에는 그림자 맵이 없다(광원 castCloudShadows
// 끔), (2) 추적 맵 texel이 CPU 참조(EvaluateVolumetricCloudShadowTexel — 렌더러와 따로 계산한 맵
// 공간)와 같다(스침 texel 제외 2% 이하), (3) 맵 가운데 texel의 최대 광학 깊이가 평면 해석 해 σ ×
// 두께 ÷ cosθ × 표본 수 비율과 같다, (4) 최종 맵이 GPU 추적 맵에 CPU 복제·2×2 축소를 한 값과 같다,
// (5) 1/2 추적 run의 오프셋이 프레임마다 그 frame mod 4의 값으로 넷을 다 돌고 프레임마다 (4)가
// 맞다, (6) 반공간 run에서 대조 행마다 매질 그림자 texel 수(경계 열)가 CPU 예측과 같고 경계가 맵
// 안에 있다, (7) 강도 0·CVar 끔 run은 맵이 없고 장면 색·추적 결과가 장면 CL 구름 run과 byte 같다,
// (8) 적용 run(44.5d절 VC4b)의 구름 추적 격자 텍셀이 readback한 최종 맵을 표본으로 쓰는 CPU
// ShadowMap 참조와 같다, (9) 맵 없음 run은 맵이 없고 격자 텍셀이 CPU None 참조와 같으며 상자 밖
// 대표 텍셀은 적용 run보다 밝다, (10) 불투명 그림자 run(44.5d절 VC4b2)은 맵이 없고 격자 텍셀이
// 그림자 상자를 줄인·늘인 두 해석 참조 사이이며 그림자가 분명한 텍셀이 있다, (11) CVar
// sample_atmospheric_light_shadowmap 0인 run은 그림자 없는 참조와 같다. allocator는 (8)의 맵 texel
// 변환에 쓴다.
void CheckVolumetricCloudShadowScene(
    const VolumetricCloudSceneReadback (&cloudRuns)[VolumetricCloudSceneRunCount],
    const VolumetricCloudSceneReadback (&shadowRuns)[VolumetricCloudShadowSceneRunCount],
    rocks::Allocator& allocator, VolumetricCloudSceneCheck check) noexcept;

// 장면 CS 표면 run을 대조한다(44.5d절 VC4b3): (1) Deferred 강도 1 run이 그림자 맵을 만든다,
// (2) 격자 픽셀(시작 4·간격 8)마다 바닥 직접광(초록 — 해를 끈 run의 발광을 뺀 값)의 강도 0 run
// 대비 비율이 CPU 예측 lerp(1, T, s)와 맞다(s 1·0.5, T = readback 최종 맵에
// SampleVolumetricCloudShadow — 위치는 픽셀 광선과 바닥 윗면의 교점), (3) 반공간 매질을 다 지나는
// 픽셀의 T가 분석 해 exp(−σ × 층 두께 ÷ cosθ × 표본 수 비율)와 맞다, (4) 그림자가 분명한 픽셀(T <
// 0.9)이 일정 수 이상이다, (5) Forward+ view 강도 1 run은 강도 0 run과 byte 같다. allocator는 맵
// texel 변환에 쓴다.
void CheckVolumetricCloudSurfaceScene(
    const VolumetricCloudSceneReadback (&runs)[VolumetricCloudSurfaceSceneRunCount],
    rocks::Allocator& allocator, VolumetricCloudSceneCheck check) noexcept;

// 장면 CS 정점 run을 대조한다(44.5d절 VC4b3b): (1) 마커 끔 run과 마커 켬·표면 강도 0 run은 byte
// 같다(반투명·물 각각), (2) 반투명 마커 켬 run이 그림자 맵을 만든다, (3) 격자 픽셀(시작 4·간격
// 8)마다 반투명 판 직접광(초록)의 끔 run 대비 비율이 판 윗면 삼각형 꼭짓점의 T(readback 최종 맵에
// SampleVolumetricCloudShadow)를 무게중심 좌표로 보간한 값과 맞다, (4) 그 값이 픽셀 위치의 T와
// 분명히 다른 픽셀이 있다(정점 보간), (5) 그림자가 분명한 픽셀이 있다, (6) 물 마커 켬 run은 그림자
// 속 물 픽셀이 끔 run보다 어둡고 더 밝은 픽셀이 없다. allocator는 맵 texel 변환에 쓴다.
void CheckVolumetricCloudVertexScene(
    const VolumetricCloudSceneReadback (&runs)[VolumetricCloudVertexSceneRunCount],
    rocks::Allocator& allocator, VolumetricCloudSceneCheck check) noexcept;

// 장면 CS 반투명 안개 run을 대조한다(44.5f절 VC6c1 리뷰 반영): (1) 안개 숨김 run은 안개 없는 run과
// byte 같다, (2) 안개 run은 판 격자 픽셀 절반 이상이 안개 없는 run과 분명히 다르다.
void CheckVolumetricCloudTranslucentFogScene(
    const VolumetricCloudSceneReadback (&runs)[VolumetricCloudTranslucentFogSceneRunCount],
    VolumetricCloudSceneCheck check) noexcept;

// run의 최종 맵(RGBA16Float readback)을 CPU texel로 바꾼다(행 우선 shadowMapSize). 맵이 없거나
// 크기가 틀리거나 할당에 실패하면 거짓이다.
bool VolumetricCloudSceneMapTexels(
    const VolumetricCloudSceneReadback& run,
    rocks::Array<rocks::render::VolumetricCloudShadowTexel>& texels) noexcept;

// RGBA16Float 행 우선 맵 byte(size)를 CPU texel로 바꾼다(sky AO 맵 등). 크기가 틀리거나 할당에
// 실패하면 거짓이다.
bool VolumetricCloudSceneTexels(
    const rocks::Array<rocks::uint8>& bytes, const rocks::IntVec2& size,
    rocks::Array<rocks::render::VolumetricCloudShadowTexel>& texels) noexcept;

// 추적 맵(RGBA16Float 행 우선 byte, tracedSize)의 texel(4 간격)을 CPU 참조
// (EvaluateVolumetricCloudShadowTexel — 대기 atmosphere 아래 장면 구름 층, halfSpace면
// M_VolumeHalfSpace 매질, 아니면 고른 매질)와 견준다. 층 반지름·반공간 경계를 ±1 m 흔든 참조가
// 서로 다른 texel(스침)은 빼고, 스침이 2%를 넘거나 비교한 texel이 없거나 크기가 틀리면 거짓이다.
// label은 출력 헤더다. 예: VolumetricCloudSceneTracedMatches("scene CS sky AO", run.skyAoTraced,
// run.skyAoTracedSize, run.skyAtmosphere, space, true).
bool VolumetricCloudSceneTracedMatches(const char* label, const rocks::Array<rocks::uint8>& traced,
                                       const rocks::IntVec2& tracedSize,
                                       const rocks::render::RenderSkyAtmosphereDesc& atmosphere,
                                       const rocks::render::VolumetricCloudShadowMap& space,
                                       bool halfSpace) noexcept;

// 장면 CS 대기 run을 대조한다(44.5d절 VC4b5): (1) 각 run이 해의 대기 광원 번호로 구름 그림자 맵을
// 만들고 대기 LUT를 읽어 온다, (2) 대기 안 run 둘의 GPU sky view LUT·AP 볼륨이 readback 맵을
// 표본하는 CPU 구름 그림자 콜백(saturate(lerp(1, T, 대기 강도)))으로 만든 CPU LUT와 같다(장면 E
// 허용), (3) 모든 픽셀이 같은 콜백의 CPU 하늘 값 × preExposure와 같다(안개 허용 — 대기 밖 run은
// 하늘 PS 직접 ray march), (4) 비공허: 콜백 없는 CPU 값과 허용보다 다른 채널이 있다(대기 안 run은
// sky view LUT, 대기 밖 run은 픽셀). allocator는 CPU LUT·맵 texel에 쓴다.
void CheckVolumetricCloudSkyScene(
    const VolumetricCloudSceneReadback (&runs)[VolumetricCloudSkySceneRunCount],
    rocks::Allocator& allocator, VolumetricCloudSceneCheck check) noexcept;

// 장면 CS sky AO run을 대조한다(44.5e절 VC5b — runs는 VolumetricCloudSceneMode의 CloudSkyAo…
// 순서): (1) 세기 1·0 run은 sky AO 맵을 만들고 구름 그림자 맵은 없으며, 컴포넌트 끔·CVar 끔 run은
// 맵이 없다, (2) 맵 공간이 렌더러와 따로 구한 VolumetricCloudSkyAoMapOf와 같다, (3) 추적 맵
// texel이 CPU 참조(EvaluateVolumetricCloudShadowTexel — 반공간 매질)와 같다(스침 texel 제외, 2%
// 이하), (4) 최종 맵이 readback 추적 맵의 CPU 원뿔 필터(FilterVolumetricCloudSkyAoTexel)와 같다,
// (5) GPU sky view LUT·AP 볼륨이 readback 최종 맵을 표본하는 CPU sky AO 콜백으로 만든 CPU LUT와
// 같고 sky AO 끔 run보다 어두운 채널이 있다(더 밝은 채널은 없다), (6) sky light capture가 CPU
// ray march(같은 콜백) 비율만큼 어두워진다, (7) 세기 0 run의 맵 광학 깊이는 모두 0이고 세기 0·CVar
// 끔 run의 장면 색·LUT 둘·capture가 컴포넌트 끔 run과 byte 같다. allocator는 CPU LUT·맵 texel에
// 쓴다.
// 장면 CL 공중 원근 run을 대조한다(44.5f절 VC6a·VC6a2 — runs는 CloudAerial·CloudAerialOff·
// CloudAerialStart·CloudTiltedAerialOff·CloudAerialSeparated·CloudAerialHidden 순서, tilted는 장면
// CL 기운 run). 분리 run은 readback 분리 볼륨 두 반의 합친 볼륨 대비 몫이 CPU 몫과 맞고(투과율은
// CPU 분리 볼륨과), GPU 두 반 휘도 합이 합친 볼륨과 fp16 안에서 같으며, 추적 텍셀 몫은 두 반을 각자
// 시작·fade로 표본해 더한(투과율은 곱한) AP로 본다. 숨김 run(대기 renderInMainPass 끔)은 추적
// 결과가 끔 run과 byte 같다: (1) 대기 없는 CVar 끔 run의 추적 결과가 기운 run과 byte 같다, (2)
// 켬·시작 거리 run의 추적 텍셀이 끔 run에서 바뀐 몫(켬 − 끔)이 readback AP 볼륨을 tAP 점에서 CPU로
// 표본해 덮은 몫(L = AP × (1 − T) + AP.a × L_끔)과 몫의 상대 10% + fp16 반올림 안에서 같고
// 투과율·앞 깊이는 같으며, tAP ≥ 20 km 텍셀이 8개 이상이고 AP가 휘도를 5% 넘게 바꾸는 텍셀이 있다.
// 장면 CL 안개 run을 대조한다(44.5f절 VC6b — runs는 VolumetricCloudSceneMode의 CloudFogTrace부터
// NoCloudFogPlate까지 순서, tilted·temporal은 장면 CL 기운·시간 run): (1) 기운 안개 run의
// 추적 텍셀이 기운 run에서 바뀐 몫이 tAP 점 CPU height fog를 덮은 몫(L = fog × 노출 × (1 − T) +
// fog.a × L)과 맞고 투과율·앞 깊이는 같다, (2) 모든 픽셀 run은 (1)과 byte 같다(덮개 0인 텍셀은 안개
// 몫 0), (3) 늦게 끔 run의 재구성 텍셀이 시간 run 재구성 텍셀에 같은 식으로 맞는다, (4) 늦게 run의
// 추적·재구성 결과는 시간 run과 byte 같고(추적에 안개 없음) 하늘 합성 픽셀 = 안개 장면 색(구름 없는
// run) × T + (rgb × fog.a + (1 − T) × fog × 노출)이다(재구성 텍셀·앞 깊이와 그 픽셀 방향의 CPU 안개
// — 합성 허용), (5) 볼륨 안개 추적 안 run은 (1)의 안개에 CPU 볼륨 안개 열을 얹은 값이고 지역 안개
// 볼륨을 더한 run은 그것과 byte 같다, (6) 볼륨 안개·지역 안개 주입·비주입 늦은 run은 (4)와 같은
// 식이고, 지역 안개 두 run은 순서를 바꾼 기대값과 허용 밖으로 갈리는 픽셀이 있다, (7) 물 판·불투명
// 판 run(Deferred)도 (4)와 같은 식이고, 불투명 판 run은 앞 깊이가 고른 깊이보다 가까운 경계 픽셀과
// 먼 경계 픽셀을 모두 대조한다.
void CheckVolumetricCloudFogScene(
    const VolumetricCloudSceneReadback (&runs)[VolumetricCloudFogSceneRunCount],
    const VolumetricCloudSceneReadback& tilted, const VolumetricCloudSceneReadback& temporal,
    VolumetricCloudSceneCheck check) noexcept;
void CheckVolumetricCloudAerialScene(
    const VolumetricCloudSceneReadback (&runs)[VolumetricCloudAerialSceneRunCount],
    const VolumetricCloudSceneReadback& tilted, rocks::Allocator& allocator,
    VolumetricCloudSceneCheck check) noexcept;

void CheckVolumetricCloudSkyAoScene(
    const VolumetricCloudSceneReadback (&runs)[VolumetricCloudSkyAoSceneRunCount],
    rocks::Allocator& allocator, VolumetricCloudSceneCheck check) noexcept;

// 장면 CL capture run을 대조한다(44.5f절 VC6c2 — runs는 CloudCapture부터 NoCloudSkyLightCapture까지
// 순서, cloud·noCloud는 장면 CL 구름·구름 없는 run): (1) capture run의 위 face 격자 텍셀(상자 둘레
// 제외)이 face view 광선의 CPU 층 참조(jitter 0.5·반사 표본 수·하늘 깊이)와 장면 CL Mode 1 허용으로
// 맞고, 주 view는 구름 run과 byte 같으며 capture 그림자 맵이 없다, (2) 구름 renderInMainPass 끔
// run의 주 view는 구름 없는 run과, face는 (1)과 byte 같다, (3) height fog renderInMainPass 끔 run의
// 주 view는 (1)과 byte 같고 face 텍셀은 추적 안 안개(앞 깊이 점 CPU 안개 F: F × (1 − T) + F.a ×
// L)와 fog pass 하늘 안개(× T)를 얹은 CPU 값과 맞으며 안개가 분명히 바꾼 텍셀이 있다, (4) 맵 공간
// run의 capture 맵 기준점이 capture 위치·frame 0으로 따로 구한 CPU 맵 공간과 같고 주 view 맵
// 기준점과 10 km 넘게 다르다 — 1/2 추적이면 오프셋 (0, 0)이고 최종 맵이 1/2 크기 그대로이며(UE
// ViewState 없는 갈래 — 개정 453), 둘째 face 뒤 view는 자기 맵이 없다(job마다 맵 하나), (5)
// 비실시간 sky light capture의 필터 전 위 face가 (1)처럼 CPU 층 참조와 맞고 구름 없는 run의 위
// face는 0이다(개정 453).
void CheckVolumetricCloudCaptureScene(
    const VolumetricCloudSceneReadback (&runs)[VolumetricCloudCaptureSceneRunCount],
    const VolumetricCloudSceneReadback& cloud, const VolumetricCloudSceneReadback& noCloud,
    VolumetricCloudSceneCheck check) noexcept;

// 실시간 sky light capture run인가다(44.5f절 VC6d1).
bool VolumetricCloudSceneRealTimeCapture(VolumetricCloudSceneMode mode) noexcept;

// 추적 픽셀 (x, y)의 파란 잡음 jitter다(셰이더 BlueNoiseScalar 복제 — 첫 프레임).
double VolumetricCloudSceneBlueNoiseJitter(const VolumetricCloudSceneReadback& run, rocks::int32 x,
                                           rocks::int32 y) noexcept;

// 장면 CL 직교 run(44.5f절 VC6e)을 대조한다: 장면 색 격자 텍셀 가운데 광선 원점(픽셀 근평면 점)이
// 층 꼭대기 구 밖인 것은 그 원점·view forward 광선의 CPU 층 참조(주 표본 수, 파란 잡음 jitter,
// 직교, 노출 — 배경 0 위)와 맞고, 안인 것은 배경(구름 없음 — UE 이른 끝)이다. 꼭대기에서 5 m 안인
// 원점은 뺀다.
void CheckVolumetricCloudOrthoScene(const VolumetricCloudSceneReadback& run,
                                    VolumetricCloudSceneCheck check) noexcept;

// 장면 CL MSAA run(44.5f절 VC6g)을 같은 설정 1표본 run(single)과 대조한다: 출력 표본 수가 4이고,
// resolve된 장면 색 rgb가 1표본 run과 상대 1%·절대 1e-3 × 노출 안인 픽셀이 98% 이상(나머지는 물체
// 가장자리), 그 가운데 구름이 있는 것이 100 이상이다. edges면 1표본 run과 다른 픽셀(상자
// 가장자리)이 하나 이상이다.
void CheckVolumetricCloudMsaaScene(const VolumetricCloudSceneReadback& msaa,
                                   const VolumetricCloudSceneReadback& single, bool edges,
                                   VolumetricCloudSceneCheck check) noexcept;

// 장면 CL 고품질 공중 원근 run 둘(44.5f절 VC6h1 — CloudHighQualityAerial·CloudHighQualityFog)을
// 대조한다: 격자 추적 텍셀의 투과율·앞 깊이가 공중 원근 끔 run(off — CloudAerialOff)과 byte 같고,
// 휘도가 끔 run 텍셀에 CPU 대기 ray march(앞 깊이까지 — EvaluateSkyAtmosphereRayMarch 선택 인자)를
// 덮은 값(안개 run은 그 위에 CPU height fog)과 상대 2%·절대 2e-3 × 노출 안이다. 구름 없는 텍셀은
// (0, 0, 0, 1)이다.
void CheckVolumetricCloudHighQualityScene(
    const VolumetricCloudSceneReadback (&runs)[VolumetricCloudHighQualitySceneRunCount],
    const VolumetricCloudSceneReadback& off, rocks::Allocator& allocator,
    VolumetricCloudSceneCheck check) noexcept;

// 장면 CL 반투명 위 구름 run 둘(44.5f절 VC6h2 — CloudOnTranslucent·CloudOnTranslucentSoft)을
// 대조한다: 두 run의 추적 결과가 byte 같고, 장면 픽셀마다 두 run 색의 차가 α × (발광 × 노출 ×
// (위A.a − 위B.a) + 위A.rgb − 위B.rgb)다(위는 CPU 덮기 식 — 판까지 거리 = 판 아랫면 높이 ÷ 광선 z,
// 추적 텍셀 넷과 bilinear 가중, run마다 soft). 구름이 분명히 덮은 픽셀이 충분하다. 판 뒤 상자가
// 막은 텍셀도 있어 덮는 거리가 추적 깊이에서 끊기는 것까지 본다.
void CheckVolumetricCloudOnTranslucentScene(
    const VolumetricCloudSceneReadback (&runs)[VolumetricCloudOnTranslucentSceneRunCount],
    VolumetricCloudSceneCheck check) noexcept;

// 장면 CL 구름 holdout run 셋(44.5f절 VC6i — CloudPropagate·CloudPropagateHoldout·
// CloudHoldoutNoPropagate)을 구름 없음·구름 run(cloudRuns 0·1)과 대조한다. 상자 픽셀은 구름 없음
// run의 색이 있는 픽셀이다. 전파 run은 RGB가 구름 run과 같고 상자 알파가 0, 하늘의 알파 < 0.98
// 픽셀은 구름이 있다. holdout run은 알파가 전파 run과 같고 하늘 RGB가 0, 상자 RGB가 구름 run과
// 같다. 전파 끔 holdout run은 구름 run과 장면 색이 byte 같다.
void CheckVolumetricCloudHoldoutScene(
    const VolumetricCloudSceneReadback (&runs)[VolumetricCloudHoldoutSceneRunCount],
    const VolumetricCloudSceneReadback (&cloudRuns)[VolumetricCloudSceneRunCount],
    VolumetricCloudSceneCheck check) noexcept;

// 장면 CL 물 위 구름 run 둘(44.5f절 VC6j — CloudAboveWater·NoCloudAboveWater)을 구름 없음·구름
// run(cloudRuns 0·1)과 대조한다. 물 픽셀은 구름 없음 run의 색이 있는 픽셀이다. 물 픽셀 색은 두
// run이 같고(구름이 물 위·물 없는 장면에 들지 않는다), 하늘 픽셀 색은 구름 run과 같으며, 물 픽셀
// 위 추적 텍셀에 구름이 있다(1/2 깊이가 물을 뺀다).
void CheckVolumetricCloudWaterScene(
    const VolumetricCloudSceneReadback (&runs)[VolumetricCloudWaterSceneRunCount],
    const VolumetricCloudSceneReadback (&cloudRuns)[VolumetricCloudSceneRunCount],
    VolumetricCloudSceneCheck check) noexcept;

// 장면 CL PS 강제 run(44.5g절 VC8a — CloudPixelShader)을 구름 run(cloudRuns 1 — 형식이 지원하면
// CS)과 대조한다. 두 run의 설정 표지가 맞고, 추적 텍스처(휘도·투과율)와 장면 색이 같다(같은 본문을
// 두 단계로 컴파일 — 텍셀마다 상대 1%·절대 1e-3 × 노출, 어긋남 1% 이하).
void CheckVolumetricCloudComputeScene(
    const VolumetricCloudSceneReadback& pixelRun,
    const VolumetricCloudSceneReadback (&cloudRuns)[VolumetricCloudSceneRunCount],
    VolumetricCloudSceneCheck check) noexcept;

// 장면 CL 빈 공간 건너뛰기 run 둘(44.5h절 VC7a — CloudEmptySpaceFull·None)을 기본 묶음(cloudRuns
// 0 구름 없음·1 구름)과 대조한다. 두 run의 CVar 표지가 켜져 있다. Full은 추적 텍스처가 구름 run과
// 같다(모든 slice에 매질 — 앞 깊이 0). None은 CS 추적이면 추적 텍셀마다 휘도 0·투과율 1이고 장면
// 색이 구름 없음 run과 같다(앞 깊이 40 km가 층 구간보다 멀다), PS 추적(OpenGL)이면 구름 run과
// 같다. 허용은 VC8a 대조와 같다(텍셀마다 상대 1%·절대 1e-3 × 노출, 어긋남 1% 이하).
void CheckVolumetricCloudEmptySpaceScene(
    const VolumetricCloudSceneReadback (&runs)[VolumetricCloudEmptySpaceSceneRunCount],
    const VolumetricCloudSceneReadback (&cloudRuns)[VolumetricCloudSceneRunCount],
    VolumetricCloudSceneCheck check) noexcept;

// 장면 CL local 광원 run 둘(44.5h절 VC7b — CloudLocalLight·Off)을 구름 run(cloudRuns 1)과 대조한다.
// 켬 run만 CVar 표지가 켜져 있다. 끔 run은 추적 텍스처가 구름 run과 같다(광원은 Unlit 상자·빈
// 하늘에 닿지 않는다). 켬 run은 CS 추적이면 투과율이 구름 run과 같고(1e-3), G 휘도가 구름 run보다
// 어두운 텍셀이 없으며(1e-3 × 노출), 텍셀 10% 이상이 1e-3 × 노출보다 밝다(구름 run의 바닥 표본은
// 해가 닿지 않아 발광 R뿐이다). PS 추적(OpenGL)이면 구름 run과 같다. 어긋남 허용은 VC8a 대조와
// 같다(1%).
void CheckVolumetricCloudLocalLightScene(
    const VolumetricCloudSceneReadback (&runs)[VolumetricCloudLocalLightSceneRunCount],
    const VolumetricCloudSceneReadback (&cloudRuns)[VolumetricCloudSceneRunCount],
    VolumetricCloudSceneCheck check) noexcept;

// 장면 CL 직교 PS 강제 run(44.5g절 VC8b — CloudOrthoPixelShader)을 직교 run(CS 직접 배치)과
// 대조한다. 장면 색 rgb가 같다(텍셀마다 상대 1%·절대 1e-3 × 노출, 어긋남 1% 이하). 알파는 UE처럼
// 갈래마다 다르다(CS는 그대로, PS는 × 투과율)라 보지 않는다.
void CheckVolumetricCloudOrthoComputeScene(const VolumetricCloudSceneReadback& pixelRun,
                                           const VolumetricCloudSceneReadback& ortho,
                                           VolumetricCloudSceneCheck check) noexcept;

// 장면 CL 볼륨 렌더 타깃 run 둘(44.5g절 VC8e1)을 대조한다. Mode 3 run(runs 0)은 추적이 view
// 크기이고 격자 CPU 참조(추적 배율 1)와 맞으며, 합성의 하늘 픽셀은 제 추적 텍셀, 상자 픽셀은 구름
// 없음 run(cloudRuns 0)과 같다. Mode 2 run(runs 1)은 재구성이 view 크기·추적이 1/4이고 마지막
// 프레임 번호가 1이며, 그 오프셋 (0, 2) 자리의 재구성 텍셀이 추적 텍셀과 byte 같고, 합성의 하늘
// 픽셀은 제 재구성 텍셀이다. Mode 3 holdout run(runs 2 — 44.5g절 VC8e2)은 추적 투과율 T가
// 0 < T < 0.98인 하늘 픽셀의 장면 알파가 CS 추적이면 1(배경 1 × T + 덮개 1 − T), PS 추적이면 T이고,
// 하늘 RGB는 0, 상자 픽셀 알파는 0이다.
void CheckVolumetricCloudRenderTargetScene(
    const VolumetricCloudSceneReadback (&runs)[VolumetricCloudRenderTargetSceneRunCount],
    const VolumetricCloudSceneReadback (&cloudRuns)[VolumetricCloudSceneRunCount],
    VolumetricCloudSceneCheck check) noexcept;

// 장면 CL 늦은 안개의 반투명 위 구름 run(44.5f절 VC6h3 — CloudOnTranslucentFogLate)을 안개 늦게
// run(late — CloudFogLate)과 대조한다: 추적·재구성·장면 색이 byte 같고, 반투명이 묶은 색이 재구성
// 텍셀마다 rgb × fog.a + (1 − T) × fog.rgb × 노출(fog는 텍셀 중심의 전체 해상도 픽셀 방향·앞 깊이
// CPU 안개 — 합성 대조와 같은 식), 투과율은 재구성과 같다. 구름 텍셀이 충분하고 안개가 분명히 바꾼
// 텍셀이 있다.
void CheckVolumetricCloudOnTranslucentFogScene(const VolumetricCloudSceneReadback& fogged,
                                               const VolumetricCloudSceneReadback& late,
                                               VolumetricCloudSceneCheck check) noexcept;

// 장면 CL 지면 기여 run(44.5f절 VC6f)을 대조한다: 격자 추적 텍셀이 지면 기여 CPU 층 참조(구름 지면
// albedo, 해 raw 조도)와 맞고, 장면 CL 대조 텍셀이 구름 run(cloud)보다 2% 넘게 밝다.
void CheckVolumetricCloudGroundScene(const VolumetricCloudSceneReadback& ground,
                                     const VolumetricCloudSceneReadback& cloud,
                                     VolumetricCloudSceneCheck check) noexcept;
// 장면 CL 표본마다 대기 투과율 run(44.5f절 VC6f)을 대조한다: 격자 추적 텍셀이 대기 밖 조도 × CPU
// 투과율 LUT(run 대기로 만든다) 참조와 맞고, 지면 조도 참조(표본마다 끔)와는 맞지 않는 텍셀이
// 있다(시험이 두 방식을 가른다).
void CheckVolumetricCloudPerSampleScene(const VolumetricCloudSceneReadback& run,
                                        rocks::Allocator& allocator,
                                        VolumetricCloudSceneCheck check) noexcept;

// 실시간 sky light capture 대기 run인가다(44.5f절 VC6d2).
bool VolumetricCloudSceneRealTimeAtmosphere(VolumetricCloudSceneMode mode) noexcept;

// 장면 CL 실시간 capture 대기 run 둘(공중 원근 켬 on·끔 off — 44.5f절 VC6d2)을 대조한다: (1)
// readback 360 AP 볼륨이 CPU 360 볼륨(BuildSkyAerialPerspectiveVolume360 — capture 위치 대기 view
// 값, 구름 그림자 없는 해)과 맞는다(지평선 아래 voxel 경계 몇 texel 제외), (2) export face 구름
// 추적 텍셀의 켬 값이 끔 run의 (L, T)와 앞 깊이 tAP에서 readback 360 볼륨을 방향으로 표본한 AP로
// 예측한 값(AP.rgb × 노출 × (1 − T) + AP.a × L)과 맞고, 먼 텍셀에서 AP가 휘도를 분명히 바꾼다.
// 장면 CS 실시간 capture 불투명 그림자 run 둘(CVar 켬 on·끔 off — 44.5f절 VC6d3)을 대조한다:
// capture cube 위 face에서 켬 run이 끔 run보다 분명히 어두운 텍셀(그림자 상자 그림자)이 있고 밝은
// 텍셀은 없다(불투명 그림자는 광원 0 산란만 줄인다).
void CheckVolumetricCloudRealTimeOpaqueScene(const VolumetricCloudSceneReadback& on,
                                             const VolumetricCloudSceneReadback& off,
                                             VolumetricCloudSceneCheck check) noexcept;

void CheckVolumetricCloudRealTimeAerialScene(const VolumetricCloudSceneReadback& on,
                                             const VolumetricCloudSceneReadback& off,
                                             rocks::Allocator& allocator,
                                             VolumetricCloudSceneCheck check) noexcept;

// 장면 CL 실시간 capture run을 대조한다(44.5f절 VC6d1 — runs는 CloudSkyRealTime부터
// CloudSkyRealTimeSliced까지 순서): (1) 필터 전 위 face 격자 텍셀이 저해상도 face view 광선 넷의
// CPU 층 참조(jitter 0.5·반사 표본 수)를 bilinear로 섞고 capture 노출을 곱한 값과 맞는다, (2)
// 구름 표시 끔 run의 capture cube는 구름 없는 run과 byte 같고 구름 run과 다르다, (3) 아래 반구
// run의 아래 face는 모두 단색 × 노출 × 비율(구름 없는 하늘 0 위 — UE ApplyLowerHemisphereColor)이고
// 위 face는 (1)과 byte 같다, (4) 시간 분할 run의 첫 바퀴 뒤 capture cube는 (1)과 byte 같다, (5)
// capture 표면 run의 아래 face(바닥) 평균이 표면 강도 0 run보다 어둡다(capture view가 capture job
// 구름 그림자 맵을 표면에 적용 — 개정 453이 미룬 시험).
void CheckVolumetricCloudRealTimeCaptureScene(
    const VolumetricCloudSceneReadback (&runs)[VolumetricCloudRealTimeCaptureSceneRunCount],
    VolumetricCloudSceneCheck check) noexcept;

} // namespace sandbox
