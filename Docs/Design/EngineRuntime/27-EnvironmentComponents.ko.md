# 엔진 런타임 — 27. 환경 컴포넌트 데이터(D5)

[목차](README.ko.md)

## 27. 환경 컴포넌트 데이터(D5)

설계일 2026-11-25. [24장](24-ComponentData/README.ko.md) 데이터 먼저 묶음의 마지막 D5다. 대기·높이 안개·decal·후처리·반사 캡처의 **데이터**(UE 5.8 속성·기본값·단위·Mobility)와 렌더 없이 정해지는 계산을 넣는다. 그리기는 렌더 단계(RS6·RS9 등)다. 모듈은 World이며 에셋을 참조하지 않는다(3절): 머티리얼·cubemap·텍스처 참조 필드는 그 참조가 World 위 모듈(`WorldIntegration`)에 생길 때 넣는다(27.7절). UE 경로 약어: `C` = `Engine/Source/Runtime/Engine/Private/Components/`.

### 27.1 클래스

| Rocks(World) | UE | 부모 | Mobility 기본 |
|---|---|---|---|
| `SkyAtmosphereComponent` | `USkyAtmosphereComponent` | `SceneComponent` | Movable |
| `HeightFogComponent` | `UExponentialHeightFogComponent`(이름 — [컴포넌트 도입](../ComponentCatalog/06-Decisions.ko.md) CD6) | `SceneComponent` | Movable |
| `DecalComponent` | `UDecalComponent` | `SceneComponent` | Movable |
| `PostProcessComponent` | `UPostProcessComponent` | `SceneComponent` | Movable |
| `ReflectionCaptureComponent`(Abstract) | `UReflectionCaptureComponent` | `SceneComponent` | **Static**(UE `C/ReflectionCaptureComponent.cpp:773`) |
| `SphereReflectionCaptureComponent`·`BoxReflectionCaptureComponent`·`PlaneReflectionCaptureComponent` | UE 같은 이름 | `ReflectionCaptureComponent` | Static |
| Actor `SkyAtmosphere`·`HeightFog`·`DecalActor` | `ASkyAtmosphere`·`AExponentialHeightFog`·`ADecalActor` | `Actor` | 컴포넌트 기본 |
| Actor `ReflectionCapture`(Abstract)·`SphereReflectionCapture`·`BoxReflectionCapture`·`PlaneReflectionCapture` | UE 같은 이름 | `Actor` | Static |

- 범위는 UE의 `ClampMin`·`ClampMax`와 `PostEditChangeProperty` clamp만 따른다. `UIMin`·`UIMax`뿐인 값은 편집기 슬라이더 범위라 유한이기만 하면 받는다(UE와 같다 — 리뷰 반영 2026-11-25).
- 필드가 많은 대기·안개·후처리는 설정 구조체 하나(`SkyAtmosphereSettings`·`HeightFogSettings`·`PostProcessSettings` — 리플렉션 구조체, 공개 필드)를 영속 필드로 갖고 `Settings()`·`SetSettings()`로 바꾼다. `SetSettings`는 범위를 검증하고 하나라도 벗어나면 `InvalidArgument`로 전체를 거부한다(값 유지). Decal·반사 캡처는 필드가 적어 필드별 setter다(D1–D4와 같다).
- 값이 바뀌면 Render 시스템 상태 다시 보내기를 표시한다(24.1절).
- 파일(24.1절 파일 배치): `World/Environment/`에 클래스마다 헤더 하나(`SkyAtmosphereComponent.h`·`HeightFogComponent.h`·`DecalComponent.h`·`ReflectionCaptureComponent.h`·`Sphere`/`Box`/`PlaneReflectionCaptureComponent.h`와 Actor 7개), 설정·enum은 `SkyAtmosphereSettings.h`·`HeightFogSettings.h`·`ReflectionSourceType.h`. 후처리는 `World/PostProcess/`의 `PostProcessTypes.h`(enum)·`PostProcessSettings.h`(구조체·범위 검사)·`PostProcessBlending.h`(덮어쓰기)·`PostProcessComponent.h`다. `Private/`도 같은 폴더에 cpp를 하나씩 둔다.
- Actor는 광원 Actor와 같은 규칙으로 root를 선언 subobject `Root`(SpawnActor부터 있다 — [Prefab](../Prefab/07-Pf1ClassSubobjects.ko.md) 10.7절, PF1e 2026-11-29)로 갖는다(24.2.5절). 켜고 끄기(`SetFogEnabled`·`IsFogEnabled` — 선언 root의 visible, 선언 root가 파괴됐으면 `InvalidArgument`)는 `HeightFog`에만 있다. UE에서 replicated `bEnabled`가 있는 환경 Actor는 `AExponentialHeightFog`뿐이다(복제는 네트워크 단계). Actor 이름은 UE 접두만 뗐다(decal은 컴포넌트와 구별하려고 `DecalActor`).

### 27.2 SkyAtmosphereComponent

UE `C/SkyAtmosphereComponent.cpp:91–139`. 거리는 **km**, 산란·흡수 계수는 **1/km**다(UE 주석 `:95` — 렌더러가 cm로 바꾼다, 1 km = 1e5 cm).

`SkyAtmosphereSettings`(필드 — 기본 — 범위):
- `transformMode`(`SkyAtmosphereTransformMode { PlanetTopAtAbsoluteWorldOrigin, PlanetTopAtComponentTransform, PlanetCenterAtComponentTransform }`) — 첫 값.
- `bottomRadius` 6360 [0.1, 10000], `atmosphereHeight` 60 [0.1, ∞), `groundAlbedo` `Color(170, 170, 170)`(sRGB).
- `multiScatteringFactor` 1 [0, 100], `traceSampleCountScale` 1 [0.25, ∞).
- Rayleigh: `rayleighScatteringScale` 0.0331 [0, ∞), `rayleighScattering` (0.005802, 0.013558, 0.0331)/0.0331(LinearColor), `rayleighExponentialDistribution` 8 [0.001, ∞).
- Mie: `mieScatteringScale` 0.003996, `mieScattering` 흰색, `mieAbsorptionScale` 0.000444, `mieAbsorption` 흰색, `mieAnisotropy` 0.8 [0, 0.999], `mieExponentialDistribution` 1.2 [0.001, ∞). scale은 [0, ∞).
- 흡수(오존): `otherAbsorptionScale` 0.001881, `otherAbsorption` (0.00065, 0.001881, 0.000085)/0.001881, `otherTentDistribution`(`SkyAtmosphereTentDistribution { tipAltitude 25 km, tipValue 1 [0, ∞), width 15 km [0, ∞) }`).
- 빛: `skyLuminanceFactor`·`skyAndAerialPerspectiveLuminanceFactor` 흰색, `aerialPerspectiveViewDistanceScale` 1 [0, ∞)(UE 철자 `AerialPespective…`를 고쳤다), `heightFogContribution` 1 [0, ∞), `transmittanceMinLightElevationAngle` −90 [−90, 90](도), `aerialPerspectiveStartDepth` 0.1 [0.001, ∞).
- `holdout` 거짓, `renderInMainPass` 참.

계산: `PlanetCenterKm()`(UE `SkyAtmosphereCommonData.cpp:166`): 첫 모드 (0, 0, −bottomRadius), 둘째 (0, 0, −bottomRadius) + 컴포넌트 월드 위치 × 1e-5, 셋째 컴포넌트 월드 위치 × 1e-5.

Mobility: UE setter는 `AreDynamicDataChangesAllowed()`를 본다(`:464`) — Rocks `SetSettings`도 게임 World 초기화 뒤 Static이면 거부한다(24.2.3절 규칙).

### 27.3 HeightFogComponent

UE `C/ExponentialHeightFogComponent.cpp:72–119`. 안개 높이는 컴포넌트 월드 Z다(UE `:135`). 거리는 cm다.

`HeightFogSettings`:
- `fogDensity` 0.02 [0, 10], `fogHeightFalloff` 0.2 [0, 2](UE `PostEditChange` clamp — `:244`), `secondFogData`(`HeightFogData { fogDensity 0, fogHeightFalloff 0.2, fogHeightOffset 0 }` — 같은 범위, 생성자가 밀도를 0으로).
- `fogInscatteringLuminance` 검정(LinearColor), `skyAtmosphereAmbientContributionColorScale` 흰색, `inscatteringColorCubemapAngle` 0 [0, 360], `inscatteringTextureTint` 흰색, `skyLightCaptureAffectsHeightFogStrength` 0 [0, ∞), `skyLightCaptureAffectsHeightFogRoughness` 0.15 [0, 1].
- `fullyDirectionalInscatteringColorDistance` 100000 [0, ∞), `nonDirectionalInscatteringColorDistance` 1000 [0, fully…], `directionalInscatteringExponent` 4, `directionalInscatteringStartDistance` 10000, `directionalInscatteringLuminance` 검정.
- `fogMaxOpacity` 1 [0, 1], `startDistance` 0 [0, WORLD_MAX], `endDistance` 0(끔)·`fogCutoffDistance` 0(끔) [0, 10 × WORLD_MAX](UE `:243–252` — WORLD_MAX는 UE5 큰 월드 `UE_LARGE_WORLD_MAX` 8796093022208 cm). `fullyDirectionalInscatteringColorDistance`도 [0, WORLD_MAX]다.
- 볼륨 안개: `enableVolumetricFog` 거짓, `volumetricFogScatteringDistribution` 0.2 [−0.9, 0.9], `volumetricFogAlbedo` `Color` 흰색, `volumetricFogEmissive` 검정, `volumetricFogExtinctionScale` 1, `volumetricFogDistance` 6000, `volumetricFogStartDistance` 0, `volumetricFogNearFadeInDistance` 0, `volumetricFogStaticLightingScatteringIntensity` 1, `overrideLightColorsWithFogInscatteringColors` 거짓. 볼륨 안개 값은 UE에 `UIMin`뿐이라 유한이기만 하면 된다.
- `holdout` 거짓, `renderInMainPass`·`visibleInReflectionCaptures`·`visibleInRealTimeSkyCaptures` 참.

계산: `IsFogVisible()`(UE `:126`): (밀도 + 둘째 밀도) × 1000 > `UE_DELTA`(1e-5)이고 `fogMaxOpacity` > 1e-5(UE처럼 float 비교). `FogHeight()` = 월드 Z, `SecondFogHeight()` = Z + `secondFogData.fogHeightOffset`.

Mobility: UE 안개 setter는 보지 않는다 — Rocks도 막지 않는다.

### 27.4 DecalComponent

UE `C/DecalComponent.cpp:233–512`. 필드: `sortOrder` 0, `fadeScreenSize` 0.01, `fadeStartDelay`·`fadeDuration`·`fadeInDuration`·`fadeInStartDelay` 0(초), `destroyOwnerAfterFade` 참, `decalSize` (128, 256, 256) cm(반 크기), `decalColor` 흰색(LinearColor), `material` 비어 있음(UE `DecalMaterial` — DeferredDecal 영역 머티리얼의 에셋 참조, `VolumetricCloudComponent`와 같은 `SoftObjectRef<Object>`).

- 렌더 연결(ERD195): Render 시스템 상태가 보이는 decal을 `RenderLightScene`에 넣는다(지역 안개·이종 볼륨과 같은 길). 값이 바뀌면 Render 상태를 다시 만들고, 변환만 바뀌면 값을 다시 보낸다. 읽기와 전달은 Renderer 30.5절 "게임 lane 연결"이다. fade 시작 시각은 Render 상태를 만든 게임 시각이다(UE `InitializationWorldTimeSeconds`). `SetFadeOut`·`SetFadeIn`은 Render 상태를 다시 만들지 않고 그 방향의 시작 시각만 지금으로 바꾼다.

- bounds(`TryLocalBounds`): 지역 (0, decalSize, |decalSize|)를 월드로(UE `:472` — `TransformedSphere` 규칙).
- 수명(**끝까지 동작**): `OnStart`(UE `BeginPlay`)가 `SetLifeSpan(fadeStartDelay + fadeDuration)`을 부른다. `SetLifeSpan(seconds)`: > 0이면 그 시간 뒤 컴포넌트를 파괴하고, `destroyOwnerAfterFade`이고 fade 시간이 있으면 소유 Actor도 파괴한다(UE `LifeSpanCallback` — `:285`). 0 이하면 취소다. UE는 World 타이머를 쓴다. Rocks는 World 타이머가 없어 이 컴포넌트의 OnTick(PrePhysics)이 남은 시간을 세고, 수명이 없으면 Tick을 끈다. `SetFadeOut(start, duration, destroyOwner)`(UE `:318` — cvar `r.Decal.FadeDurationScale`은 Rocks에 없어 1)·`SetFadeIn(start, duration)`.
- 값 범위: UE decal 속성에는 범위 제한이 없어 유한이기만 하면 받는다. `SetFadeOut`은 수명(합)이 넘치면 바꾸기 전에 거부한다.
- Mobility: UE setter는 보지 않는다.

`DecalActor`: root `DecalComponent`, 상대 회전 pitch −90°(아래 — UE `DecalActor.cpp:30`), `destroyOwnerAfterFade` 참.

### 27.5 PostProcessComponent

UE `C/PostProcessComponent.cpp:16–24`. 필드: `settings`(`PostProcessSettings`), `priority` 0, `blendRadius` 100 cm [0, ∞), `blendWeight` 1(UE `UIMin`뿐 — 혼합이 [0, 1]로 다룬다), `postProcessEnabled` 참(UE `bEnabled` — Component 활성 `enabled`와 이름이 겹쳐 바꿨다), `unbound` 참(UE 컴포넌트 기본 — 볼륨 Actor는 거짓).

`PostProcessSettings`(UE `FPostProcessSettings` — `Engine/Classes/Engine/Scene.h:711`, 기본 `Scene.cpp:398`)에서 Rocks에 대응 기능이 있는 숫자·색·방식 값을 모두 갖는다(2026-12-22 Renderer 51.9.2절 PP6a1 — 넣지 않는 것과 이유도 그 절). 아래는 처음 묶음이고, 나머지(구간별 색 보정, bloom 단·convolution, 지역 노출, vignette·grain·flare 모양, AO·DOF 나머지, SSR, 간접광·반사 방식, path tracing 표본 수·bounce)의 이름·기본값·범위는 UE와 같다. 필드 목록은 `World/Private/PostProcess/PostProcessFields.h` 표 하나이고 섞기·표지 합치기·범위 검사가 이 표를 쓴다. 각 값은 `override…` 플래그(UE `bOverride_X`, 기본 거짓)와 짝이다.
- 흰색 균형: `temperatureType`(`TemperatureMethod { WhiteBalance, ColorTemperature }`), `whiteTemp` 6500, `whiteTint` 0.
- 색 보정 전역: `colorSaturation`·`colorContrast`·`colorGamma`·`colorGain` (1, 1, 1, 1), `colorOffset` 0 (Vec4d, w = 휘도).
- 톤 매핑: `tonemappingMethod`(`TonemappingMethod { Filmic, StandardAces }`), `filmSlope` 0.88, `filmToe` 0.55, `filmShoulder` 0.26, `filmBlackClip` 0, `filmWhiteClip` 0.04.
- 색 수차 `sceneFringeIntensity` 0. Bloom: `bloomMethod`(`BloomMethod { Standard, Convolution }`), `bloomIntensity` 0.675, `bloomThreshold` −1, `bloomSizeScale` 4.
- 노출: `autoExposureMethod`(`AutoExposureMethod { Histogram, Basic, Manual }`), `autoExposureBias` 1(UE cvar `r.DefaultFeature.AutoExposure.Bias` 기본), `autoExposureMinBrightness` −10·`autoExposureMaxBrightness` 20(EV100 — UE5 기본 확장 범위 `Scene.cpp:500`, UE4 범위 0.03·8은 레거시라 넣지 않는다, 둘 다 [−10, ∞)), `autoExposureSpeedUp` 3·`autoExposureSpeedDown` 1, `autoExposureLowPercent` 10·`autoExposureHighPercent` 90, `autoExposureApplyPhysicalCameraExposure` 참, `cameraShutterSpeed` 60 [0.01, 8000], `cameraIso` 100 [1, ∞).
- 렌즈 flare `lensFlareIntensity` 1, vignette `vignetteIntensity` 0.4, grain `filmGrainIntensity` 0, AO `ambientOcclusionIntensity` 0.5·`ambientOcclusionRadius` 200·`ambientOcclusionStaticFraction` 1, DOF `depthOfFieldFocalDistance` 0(끔)·`depthOfFieldFstop` 4·`depthOfFieldSensorWidth` 24.576 mm, motion blur `motionBlurAmount` 0.5·`motionBlurMax` 5·`motionBlurTargetFps` 30·`motionBlurPerObjectSize` 0.
- 범위는 UE `ClampMin`·`ClampMax`(예: AO intensity [0, 1], bloom intensity ≥ 0, exposure percent [0, 100], motion blur amount [0, 1])다. 넘으면 `SetSettings`가 거부한다. `UIMin`뿐인 색 수차·렌즈 flare·vignette·grain 세기는 유한이기만 하면 된다.

계산(**끝까지 동작**): `OverridePostProcessSettings(destination, source, weight)`(UE `FSceneView::OverridePostProcessSettings` — `SceneView.cpp:1622`): override 플래그가 켜진 값만, 연속 값은 `Lerp(dest, src, weight)`, 이산 값(enum·불·정수)은 weight > 0이면 그대로 쓴다(UE `SET_PP`). 초점 거리는 dest나 src가 0("DOF 끔")이면 보간하지 않고 src를 쓴다(UE `:1780`). weight > 1은 1로 자르고(+inf 포함 — UE `:1638`), 0 이하면 아무것도 하지 않는다. NaN은 값을 망가뜨리므로 무시한다(UE에 없는 방어). 볼륨 모으기·정렬·거리 가중(UE `World.cpp:10422–10764`)은 [28장](28-VolumeShape.ko.md)(CR17 영역 형상)이다. view 위치 공급은 RS6이다.

Mobility: UE setter는 보지 않는다.

### 27.6 반사 캡처

UE `C/ReflectionCaptureComponent.cpp:768–1401`. 기반 필드: `sourceType`(UE `ReflectionSourceType` — 형식 이름과 겹쳐 줄였다, `ReflectionSourceType { CapturedScene, SpecifiedCubemap }`), `sourceCubemapAngle` 0, `brightness` 1, `captureOffset` 0(cm, 월드), `runtimeSkylightScale` (0.1, 0.1, 0.1), `runtimeCapture` 거짓, `maxViewDistance` 0, `finiteFarPlane` 거짓, `cubemap` 빈 참조(UE `Cubemap`, `SoftObjectRef<Object>` — `SpecifiedCubemap`일 때만, TextureCube 검사는 WorldIntegration — Renderer 30.3절 RS7b5a). 필드마다 setter가 있다(UE BlueprintReadWrite인 `runtimeSkylightScale`·`finiteFarPlane` 포함). 범위는 UE에 `UIMin`뿐이라 유한이기만 하면 받는다(아래 표의 반경·거리도 같다). 생성자 Mobility Static(UE "실행 중 바꾸면 안 된다").

| 클래스 | 필드 | `InfluenceBoundingRadius()` |
|---|---|---|
| Sphere | `influenceRadius` 3000 cm | influenceRadius |
| Box | `boxTransitionDistance` 100 cm | \|월드 scale\|(상자 크기가 scale이다 — UE `:1364`) |
| Plane | `influenceRadiusScale` 2 | \|(scale.y, scale.z)\| × scale(`:1398`) |

Actor: `SphereReflectionCapture`(root Sphere), `BoxReflectionCapture`(root 상대 scale (1000, 1000, 400)), `PlaneReflectionCapture`(root 상대 scale (1, 1000, 1000)) — UE `C/ReflectionCaptureComponent.cpp:282·335·387`. Mobility Static이라 게임 World에서는 놓은 자리에서 움직이지 않는다.

값 setter는 렌더 항목을 다시 만들지 않고 값 교체를 보낸다. `RefreshCapture(immediate, smoothBlend)`는 값이 그대로여도 다시 찍게 한다. `runtimeCapture`를 켠 capture는 `runtimeSkylightScale`·`maxViewDistance`·`finiteFarPlane`을 찍을 때 쓴다. Plane은 데이터만 받고 그리지 않는다(Renderer 53.9절).

편집기에서 고른 동안 영향 범위를 선으로 그린다(`AppendEditorSelectionLines`). 모양과 색은 UE의 미리보기 컴포넌트와 같다.

| 클래스 | 바깥 | 안쪽, 색 (100, 90, 40) |
|---|---|---|
| Sphere | 영향 반지름의 구, 빨강 | 반지름 32 cm의 구 |
| Box | 영향 상자, 기본 모양 색 | `boxTransitionDistance`만큼 안쪽의 상자. 전이 거리가 더 긴 축은 0 |
| Plane | 영향 반지름의 구, 빨강 | 평면의 상자 |

UE는 Sphere의 구에 컴포넌트 scale을 곱한다. 실제 영향 반지름은 scale을 따르지 않으므로 우리는 곱하지 않는다. `captureOffset`의 자리를 보이는 작은 아이콘(UE `CaptureOffset`)은 아직 없다. 컴포넌트 하나가 아이콘을 하나만 낼 수 있다.

`PlanarReflectionComponent`는 SceneCapture 계열이라 넣지 않는다(24.1절 — SceneCapture 선행).

### 27.7 들이지 않은 UE 속성(사유)

| UE | 사유 |
|---|---|
| Fog `InscatteringColorCubemap`, 반사 `PostProcessMaterial`, 후처리 `WeightedBlendables`(후처리 텍스처·커브는 2026-12-22 `PostProcessAssets`로 들어왔다 — Renderer 51.9.3절) | 에셋 참조 — World 위 모듈(`WorldIntegration`)에서 |
| 후처리의 나머지 묶음(색 보정 Shadows·Midtones·Highlights, Local exposure, Lumen·레이 트레이싱, Path tracing, Bloom convolution 세부, 렌즈·DOF 세부, Mobile 전용 등 — UE `bOverride_*` 206개 중 위 목록 밖) | 각 렌더 기능(RS6 후처리)과 함께. 들인 묶음은 Forward+·Deferred 1차 후처리 범위다 |
| `r.DefaultFeature.*` cvar로 정하는 기준값(LensFlare 기본 0 등) | CVar 체계에 렌더 기본 기능 cvar가 생길 때(RS6) |
| `APostProcessVolume`(brush 볼륨) | 볼륨 Actor(brush) 체계 |
| Fog FSSS(실험) | UE 실험 기능 |
| SkyAtmosphere `OverrideAtmosphericLight` | 광원 연결(RS9) |
| `ASkyAtmosphere`·`AExponentialHeightFog`의 편집기 화살표·sprite, Decal Actor 화살표 | 편집기 표시 |
| 반사 캡처 `MapBuildDataId` | 굽는 데이터 |
| `UPlanarReflectionComponent`·`APlanarReflection` | SceneCapture 계열 |

### 27.8 결정·시험

| ID | 항목 | 결정 | 근거 |
|---|---|---|---|
| ERD51 | 설정 구조체 | 대기·안개·후처리는 리플렉션 구조체 하나 + `SetSettings` 전체 검증 | 필드가 많다, UE도 구조체(`FPostProcessSettings`) |
| ERD52 | decal 수명 | 컴포넌트 OnTick이 남은 시간을 센다 | World 타이머 없음, 결정적 |
| ERD195 | decal 렌더 연결 | 머티리얼은 World의 `SoftObjectRef<Object>` 속성, 장면 등록은 `RenderLightScene` | 구름·이종 볼륨과 같은 길이라 새 접점이 없다. 머티리얼 대기·제거 규칙도 그대로 쓴다 |
| ERD53 | 후처리 혼합 | 덮어쓰기 함수는 D5, 볼륨 모으기·가중은 28장(CR17 — 물리 없는 형상 거리), view 위치 공급은 RS6 | bounded 판정을 영역 형상이 물리 없이 정확히 한다 |

시험 `World/Tests/WorldEnvironmentComponentTests.cpp`(`Environment_` 접두): 기본값(UE 값) 전부, `SetSettings` 범위 거부·값 유지, 대기 Static 거부·안개 허용, 행성 중심 세 모드, 안개 보임·높이, decal bounds·수명(파괴 시점·소유 Actor 파괴·취소·fade in/out), 후처리 덮어쓰기(Lerp·SET·플래그 꺼짐·weight clamp), 반사 캡처 반경(Sphere·Box·Plane)·Static, Actor root(회전·scale)·켜고 끄기, 리플렉션·저장 왕복.

### 27.9 환경·카메라 필드 편집(CR8)

광원([24.2.9절](24-ComponentData/24.2-Lights.ko.md))과 Primitive([24.3.10절](24-ComponentData/24.3-Primitives.ko.md))의 길을 이 장의 컴포넌트, 카메라([37장](37-CameraSystem.ko.md)), 스프링 암([26장](26-MovementComponents.ko.md)), 굽기 밀도 볼륨에 연다. 필드마다 `ROCKS_SETTER`와 `Notify`를 두고, 실행 중 API도 같은 setter로 쓴다. 값을 쓰고 통지 실패를 경고하는 도우미(`ChangeField`·`ChangeFieldNow`)는 `PrimitiveComponent`에서 `Component`로 올린다.

**`Apply`가 하는 일.**

| 필드 | `Apply` |
|---|---|
| 대기, 높이 안개, decal, 반사 캡처 | Render 다시 보내기 표시 |
| 지역 안개, 구름, 이종 볼륨의 `frame` | 렌더 값만 다시 보낸다 |
| `decalSize`, 이종 볼륨의 해상도·프레임 변환·중심 | bounds 버림, Render 다시 보내기 표시 |
| 스프링 암의 모든 필드 | 팔 끝 다시 계산을 `Rebuild` 효과로 미룬다 |
| 카메라와 후처리의 모든 필드(렌더가 프레임마다 후처리 원천의 지금 값을 읽는다), 밀도 볼륨의 밉 범위, 이종 볼륨의 시작·끝 프레임, `destroyOwnerAfterFade` | 없음(쓸 때 읽는다) |

- `Rebuild`는 24.3.10절의 `Physics` 효과를 고친 이름이다. 물리 body뿐 아니라 컴포넌트가 스스로 다시 만드는 일에 쓴다.
- 스프링 암을 편집하거나 undo하면 다음 편집 프레임에 자식이 새 팔 끝으로 간다. 충돌 검사와 지연은 하지 않는다. UE는 `bTickInEditor`가 참이라 편집기에서도 Tick마다 둘 다 하므로, 벽 앞의 팔 길이가 다르게 보인다. 실행 중 API는 다음 Tick에 맡긴다.
- 이종 볼륨이 재생하며 프레임을 옮길 때는 통지하지 않는다. 매 프레임 일이고 저장할 편집이 아니다.

**시네마틱 카메라.** UE `UCineCameraComponent::PostEditChangeProperty`와 같다.

- 렌즈, 센서, 초점을 편집하면 초점 거리·조리개·수동 초점을 렌즈 범위에 맞춘다. 이 셋을 바꿀 수 있는 여섯 필드의 편집은 셋을 함께 바뀌는 필드로 알린다.
- 편집한 초점은 보간하지 않고 바로 맞춘다.
- `maxFocalLength`를 최소보다 작게 하면 최소를 내린다. `minFocalLength`를 최대보다 크게 하면 최대를 올린다.
- `fieldOfView`와 `aspectRatio`는 렌즈와 센서가 정하므로 편집할 수 없다.

**이종 볼륨.** 스파스 볼륨 텍스처가 있으면 해상도와 프레임 변환을 편집할 수 없다. 시작·끝 프레임을 편집하면 지금 프레임도 옮기고 함께 알린다. 재생하는 동안 `frame`은 편집할 수 없다.

**범위.** 실행 중 API가 거부하는 유한한 값은 가까운 끝으로 옮긴다.

| 필드 | 범위 |
|---|---|
| `fieldOfView`, `aspectRatio`, `orthoWidth` | 5–170, 0.1–100, 0.001 이상 |
| 센서 크기, 초점 거리 한계 | 0.001 이상 |
| `squeezeFactor`, `diaphragmBladeCount` | 1–2, 4–16 |
| `customNearClippingPlane` | 0.001 이상 |
| 스프링 암의 `probeSize`, 지연 속도, 최대 시간 간격, 최대 거리 | 0 이상, 0–1000, 0.005–0.5, 0 이상 |
| 안개·대기·후처리 `settings` | 각 검사 함수가 받는 범위(`Clamp*Settings`) |
| 지역 안개, 구름 | 실행 중 setter가 자르는 범위 |
| 이종 볼륨의 네 배율, `frameRate`, 해상도 | 0.01 이상, 0 이상, 1 이상 |
| 밀도 볼륨의 밉 범위 | 0–3. 편집한 쪽을 다른 쪽에 맞춘다 |
| 후처리 `assets`의 LUT 강도·머티리얼 가중치, cubemap 세기 | 0–1, 0 이상 |
| `blendRadius` | 0 이상 |

| 번호 | 결정 | 까닭 |
|---|---|---|
| ERD185 | `settings` 구조체는 필드 하나로 두고, 편집 뒤 구조체 전체를 범위에 맞춘다 | ERD51과 같은 단위다. 한 멤버의 범위가 다른 멤버에 달린 경우(안개의 두 산란 거리)도 한 번에 맞는다 |

시험:

| 시험 | 보는 것 |
|---|---|
| `CameraEdit_EveryEditFieldHasASetter`·`EnvironmentEdit_EveryEditFieldHasASetter` | 형식마다 `Edit` 필드가 모두 setter와 통지를 갖는다. 쓸 때 읽는 필드를 빼면 `Apply`도 갖는다 |
| `CameraEdit_`·`SpringArmEdit_ClampsToTheUnrealRange` | 범위 밖 값 |
| `CinematicCameraEdit_FocalLengthStaysInsideTheLens` | 렌즈 편집이 옮기는 값과 undo, 최소와 최대가 엇갈릴 때 편집한 쪽 |
| `CinematicCameraEdit_UndoRestoresDerivedFields` | 센서와 렌즈 편집의 undo가 함께 바뀐 값까지 되돌린다 |
| `CinematicCameraEdit_ClampsAndLocksDerivedFields` | 막히는 필드, 센서와 near clip의 범위 |
| `SpringArmEdit_MovesTheArmEnd` | 편집과 undo는 다음 편집 프레임에 팔 끝을 옮기고 실행 중 API는 옮기지 않는다 |
| `EnvironmentEdit_UpdatesTheRenderItem` | 값만 다시 보내는 필드와 항목을 다시 만드는 필드 |
| `EnvironmentEdit_FogAndSkyClamp`·`EnvironmentEdit_PostProcessAndDensityClamp` | 구조체 멤버와 필드의 범위 |
| `EnvironmentEdit_DecalSizeMovesTheBounds`·`EnvironmentEdit_SparseVolumeOwnsTheGrid` | bounds와 undo, 스파스 볼륨이 막는 필드와 함께 바뀌는 프레임 |
