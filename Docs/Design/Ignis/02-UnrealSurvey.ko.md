# Ignis — 2. UE 5.8 조사

[목차](README.ko.md)

## 2. UE 5.8 조사

UE 5.8.4 원본을 직접 읽어 정리했다(경로 약어 1.6절). 원본 크기는 다음과 같다. CPU `UnrealLightmass` 약 39,500줄, GPU Lightmass 플러그인 약 20,000줄(셰이더 3,200줄), 에디터 쪽 `Lightmass`·`StaticLightingSystem` 폴더 약 13,500줄, Swarm(C#) 약 14,000줄.

### 2.1 공통 흐름

- 에디터가 장면을 내보내고(`ED/Lightmass/Lightmass.cpp` — `FLightmassExporter`, 4,965줄), 굽기가 끝나면 결과를 레벨에 적용한다(`ED/StaticLightingSystem/StaticLightingSystem.cpp`). 굽기 전에 Stationary 광원 채널을 다시 배정한다(`:2476` → `EN/Private/Components/LightComponent.cpp:1781–1939`).
- 결과는 `<Map>_BuiltData` 패키지의 `UMapBuildDataRegistry`에 들어간다(`EN/Private/Level.cpp:3960–3979`, `EN/Classes/Engine/MapBuildDataRegistry.h:293–449`). 메시 키는 `MapBuildDataId = Combine(OriginalId, ActorInstanceGuid)`(`EN/Private/Components/StaticMeshComponent.cpp:3612–3631`), 광원 키는 `LightGuid`(`LightComponent.cpp:259–291`)다.
- stale 판정: 메시가 가진 라이트맵·그림자맵에 광원 GUID가 없으면 상호작용이 캐시되지 않은 것으로 세고(`EN/Private/SceneManagement.cpp:1622–1662`, `R/SceneCore.cpp:219–246`), 그 수가 있으면 화면에 "LIGHTING NEEDS TO BE REBUILT"를 띄운다(`EN/Private/UnrealEngine.cpp:13258–13288`).

### 2.2 GPU Lightmass

- **설정**(`Engine/Plugins/Experimental/GPULightmass/Source/GPULightmass/Public/GPULightmassSettings.h:33–131`): `GISamples` 512(texel당 경로 수, 32–65536), `StationaryLightShadowSamples` 128, 볼륨 라이트맵 품질 배수 4·셀 200, irradiance cache 켬(품질 128·간격 32·모서리 거부 1), 첫 반사 ray guiding 끔, denoise `OnCompletion`·OIDN, 압축 켬, tile pool 55²개. 모드 `FullBake`·`BakeWhatYouSee`.
- **대상**: `HasValidSettingsForStaticLighting`인 primitive(= Static, 유효한 라이트맵 UV·해상도)와 `HasStaticShadowing`인 광원(Static·Stationary)만 등록한다(`GL/GPULightmassSettings.cpp:262–280`). Movable primitive는 장면에 없어 빛을 막지 않는다.
- **tile**: 가상 tile 64 + 테두리 2 = 물리 68(`GL/GPULightmassCommon.h:7–10`), tile pool은 RGBA32F 층들(조도·표본 수, SH 방향, shadow mask, 표본 수, SH 보정·하늘 bent normal — `GL/LightmapRenderer.cpp:242–265`).
- **GBuffer**: 라이트맵 UV 공간에서 래스터한다(`GLS/LightmapGBuffer.usf:44–89` — Halton(2,3) jitter, filter 폭 2 texel, world 위치·faceted 법선·shading 법선). GI pass 8번마다 다시 래스터한다(`LightmapRenderer.cpp:2307–2398`).
- **경로 추적**(`GLS/LightmapPathTracing.usf`): 최대 반사 32, MIS(광원+머티리얼), 첫 hit은 texel에 맞춘 가짜 카메라 광선(`:334–376`). 한면 표면의 뒷면 hit은 무효 표본(`:154–157`). NEE는 light grid + CDF(`:514–574`). **직접광은 Static 광원만 기록**하고 Stationary 광원의 직접광은 뺀다(`:608–626`). Stationary sky light는 bent normal로 따로 기록한다(`:628–631`). 러시안 룰렛 √비(`:677–692`). NaN·음수·무한 표본은 버린다(`:941–944`).
- **누적**: 조도 RGB(+ cos / π), SH L1 휘도와 보정, 직접 조도, bent normal, 표본 수(`:973–1018`).
- **irradiance cache**: GPU hash 표, 원자 float 더하기(`GLS/IrradianceCachingCommon.ush`, `LightmapPathTracing.usf:394–503, 813–839`). 표본 순서에 따라 결과가 달라진다.
- **정적 그림자**: 별도 루프, pass마다 tile당 광원 하나, Halton(5,7) 점, 광원 모양별 가림 광선(`LightmapPathTracing.usf:1118–1192, 1396–1484`). 결과는 √(가시 비율)이고 **SDF가 아니다**(`GL/LightmapEncoding.cpp:351–359` — `PenumbraSize = 0`, `GL/Scene/Scene.cpp:233` "TODO: implement SDF").
- **볼륨 라이트맵**: 벽돌 4, 세분 3, 중요도 볼륨 / 셀 크기 격자, 기하 voxel화 뒤 세분(`GL/VolumetricLightmap.cpp:94–390`). 표본은 양 반구, SH L2 RGB(직접광 포함), 첫 Stationary directional 광원 가림 32표본(`:817–830`). 표본 수가 pass/3을 넘어야 유효(`GLS/BrickAllocationManagement.usf:466–505`).
- **denoise**: OIDN `RTLightmap` 필터, SH는 `directional` 옵션(`GL/LightmapDenoising.cpp:19–24, 152–343`), 굽기 끝에 라이트맵 전체(`Scene.cpp:2158–2179`) 또는 미리보기 중 tile마다. shadow mask는 denoise하지 않는다(`LightmapRenderer.cpp:3504–3506`).
- **대화형 미리보기**: tile 결과가 쌓이는 대로 preview 가상 텍스처로 viewport에 보이고(tile마다 진행 막대 `bShowProgressBars`), 보이는 tile을 먼저 굽는다. 굽는 중 장면을 고치면 revision을 올려 모든 tile을 다시 쌓는다(`GL/Scene/Scene.cpp:477–481` `BumpRevision`). viewport가 Realtime이면 프레임당 tile pass 1, 아니면 8이다(`TilePassesInSlowMode`·`TilePassesInFullSpeedMode`, `GPULightmassSettings.h:118–126`). `BakeWhatYouSee`는 보이는 가상 텍스처 tile만 굽고 Save 단추로 저장한다(`:44–49`).
- **RT 요구**: DXR RT pipeline(raygen·실제 머티리얼 hit 셰이더 — `R/PathTracing.cpp:2930–3148`, `SH/PathTracing/PathTracingGPULightmassMaterialHitShader.usf:243–323`). RT가 없으면 Build 단추가 꺼지고 CPU 대체는 없다(`Engine/Plugins/Experimental/GPULightmass/Source/GPULightmassEditor/Private/GPULightmassEditorModule.cpp:263–265`).

### 2.3 CPU Lightmass

- **흐름**(`LM/Lighting/LightingSystem.cpp:127–752`): 표본 준비 → photon 방출(직접·간접 photon map, irradiance photon) → 하늘·발광 다중 반사 radiosity → 표면 캐시 → mapping 작업(직접광·final gather·irradiance cache 보간·padding → 라이트맵 변환).
- **final gather**(`LM/Lighting/FinalGather.cpp:1113–1700`): 층화 반구 광선 + photon 방향 중요도 + 적응 세분(밝기 차·portal·하늘 분산). 뒷면 hit이 50% 넘으면 세분하지 않고, 양면 모두 50% 넘게 뒷면이면 texel을 비운다(`TextureMapping.cpp:2994`).
- **직접광**(`TextureMapping.cpp:783–867`): Static 광원은 area 그림자 광선(`NumShadowRays` 8·`NumPenumbraShadowRays` 8), Stationary 광원은 **signed distance field 그림자**(`:805–851`, `:1878–2400` — 저해상도 가시성 → 경계 texel 고해상도 표본(배율 3–13 홀수) → `MaxTransitionDistanceWorldSpace` 50 cm 안 거리 탐색). 설정 `Config/BaseLightmass.ini:134–151`.
- **Embree 4**(`LM/Lighting/Embree.cpp`): 장면 하나, 삼각형, 품질 MEDIUM, 단일 광선(`rtcIntersect1`·`rtcOccluded1`). 머티리얼 규칙은 filter 함수 하나(`:498–601`): CastShadow 거짓이면 모든 광선이 지나감(`:526–530`), LOD 거르기(같은 메시는 같은 LOD만, 다른 메시와 메시 밖 광선은 LOD 0만 — `:337–363`), 직접 그림자 광선은 한면·그 밖은 양면(`:243–256` — two-sided 머티리얼이나 `bCastShadowAsTwoSided`면 직접 그림자도 양면), Translucent는 투과를 곱하고 계속, Masked는 UV로 alpha test.
- **머티리얼**: 에디터가 머티리얼을 GPU로 렌더해 넘긴다(`ED/Lightmass/LightmassRender.cpp`). 크기 Emissive·Diffuse 128, Transmission·Normal 256(`Config/BaseLightmass.ini:55–61`) × `ExportResolutionScale`. diffuse는 포화한 BaseColor(`:374, 418–423`), emissive는 max(0)(`:415–417`), opacity·transmission은 blend mode 표(`:442–473`).
- **품질 등급**: Preview 1배, Production은 반구 표본 8배·그림자 광선 8배·반그림자 32배 등(`Config/BaseLightmass.ini:224–284`, `ED/Lightmass/Lightmass.cpp:2507–2586`).
- **분산(Swarm)**: 작업마다 Swarm task, 모든 agent가 장면 전체를 읽고 전처리(photon·radiosity)를 각자 다시 한 뒤 mapping 작업만 나눈다(`LM/CPUSolver.cpp:170–201`).
- **portal**: CPU만 쓰고, final gather 적응 세분에서 portal 구와 겹치는 반구 칸을 강제로 세분하는 데만 쓴다(`FinalGather.cpp:714–721, 852–856`). GPU Lightmass는 portal을 쓰지 않는다.

### 2.4 설정 기본값

| UE 설정 | 기본값 | 근거 |
| --- | --- | --- |
| `NumIndirectLightingBounces` | 3 | `EN/Classes/GameFramework/WorldSettings.h:76` |
| `NumSkyLightingBounces` | 1 | `:83` |
| `IndirectLightingQuality`·`IndirectLightingSmoothness` | 1·1 | `:92, 100` |
| `EnvironmentColor`·`EnvironmentIntensity` | 검정·1 | `:107, 111` |
| `VolumetricLightmapDetailCellSize`·최대 벽돌 메모리 | 200·30 MB | `:159, 165` |
| `bUseAmbientOcclusion` | 거짓 | `:127` |
| `PackedLightAndShadowMapTextureSize` | 1024(512–4096) | `EN/Private/WorldSettings.cpp:138, 890` |
| primitive `bUseTwoSidedLighting`·`bShadowIndirectOnly`·`bUseEmissiveForStaticLighting` | 거짓·거짓·거짓 | `EN/Classes/Engine/EngineTypes.h:2401–2459` |
| primitive `DiffuseBoost`·`EmissiveBoost`·`FullyOccludedSamplesFraction` | 1·1·1 | 같은 곳 |
| 광원 `IndirectLightingSaturation`·`ShadowExponent`·`bUseAreaShadowsForStationaryLight` | 1·2·거짓 | `:2350–2374` |
| directional `LightSourceAngle`(Lightmass) | 1.0° | `:2385–2397` |
| 메시 `bGenerateLightmapUVs`·`MinLightmapResolution`·`Src/DstLightmapIndex` | 참·64·0·1 | `EN/Classes/Engine/EngineTypes.h:3046–3051` |

### 2.5 런타임 데이터

9장이 형식을 정한다. 근거는 그 자리에 적었다: 방향성 라이트맵 계수(`EN/Public/SceneManagement.h:346–366`), 양자화(`LM/Lighting/LightmapData.cpp:98–412`), 텍스처 배치(`EN/Private/LightMap.cpp`), shadow mask 디코딩(`SH/LightmapCommon.ush:230–291`), 볼륨 라이트맵(`EN/Public/PrecomputedVolumetricLightmap.h:80–236`), 정책 선택(`R/BasePassRendering.cpp:2164–2268`), 상수(`EN/Public/LightmapUniformShaderParameters.h:16–25`).

### 2.6 라이트맵 UV(`FLayoutUV`)

`MUC/Private/LayoutUV.cpp`(1,566줄). 5장이 따른다.

- chart 찾기: 위치·UV·감김이 모두 같은 변을 공유하는 삼각형을 합집합으로 묶고(`:115–202`), chart 합치기를 한다(`:340–620`).
- 크기 찾기: 채움률 0.5에 맞춘 배율(해상도 × √(0.5 / UV 면적 합))에서 시작해 실패할 때마다 0.5배로 줄이고, 처음 성공한 배율과 바로 앞 실패 배율 사이를 이분 6번 좁힌다, 효율 이득 1% 이하에서 멈춤(`:734–866`). chart 수가 해상도² 넘으면 실패(`:688`).
- 배치: chart마다 회전·뒤집기 8방향 시도, 사각형 = ceil(크기 + 1), 2D 할당기(`:1064–1240`), 28.4 고정소수 래스터와 1 texel 보수 팽창(`:1370–1476`).
- padding: 판 `ForceLightmapPadding`(7) 이상이면 해상도 −2로 만든다(`Source/Runtime/StaticMeshDescription/Private/StaticMeshOperations.cpp:1979–2004`). 최신 판은 `ScaleByEdgesLength`(10)(`MUC/Public/MeshUtilitiesCommon.h:7–21`).

### 2.7 Rocks가 가져오는 것과 다르게 하는 것

| 항목 | 가져옴 | 다르게 함(이유) |
| --- | --- | --- |
| 계산 방식 | GPU Lightmass식 경로 추적(photon map 없음) | CPU도 같은 경로 추적(두 백엔드 같은 기댓값 — IGD1) |
| irradiance cache | — | 없음(원자 더하기 순서로 결과가 바뀌어 결정성이 깨짐 — IGD7) |
| 정적 그림자 | CPU Lightmass SDF(UE 기본 `bUseAreaShadowsForStationaryLight` 거짓) | 두 백엔드 모두 SDF. GPU Lightmass의 SDF 미구현을 따르지 않음 |
| 머티리얼 | 내보내기 크기·채널 규칙 | GPU 렌더 대신 CPU IR 평가(IGD6) |
| RT | — | RT pipeline 대신 compute ray query(IGD9) |
| 실행 위치 | CPU Lightmass처럼 자식 프로세스 | GPU도 자식 프로세스(IGD3) |
| 런타임 형식 | 전부 UE 형식 | — (IGD4) |
