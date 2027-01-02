# 렌더러(Renderer) 설계 — 40. A25 볼륨 렌더링 설계

[목차](README.ko.md)

## 40. A25 볼륨 렌더링 설계(2026-12-13, 개정 347·지역 안개 순서 서술 정정 451)

엔진 셰이더 4.24절 A25(볼륨 렌더링)를 들인다. 볼륨 안개(froxel), 지역 안개 볼륨, 광선 축, 볼륨 구름, 이종 볼륨이 대상이다. 단계마다 구현 전에 세부 절을 덧붙인다.

경로 약어: **R/** = `Engine/Source/Runtime/Renderer/Private`, **S/** = `Engine/Shaders/Private`, **E/** = `Engine/Source/Runtime/Engine`, **RC/** = `Engine/Source/Runtime/RenderCore`(UE 5.8 로컬 클론).

### 40.1 근거(UE 5.8)

#### 40.1.1 볼륨 안개

- **켜는 조건.** 안개를 그리고, `r.VolumetricFog`(1)가 켜져 있고, 장면 첫 height fog의 `bEnableVolumetricFog`가 참이며 거리 > 0이어야 한다(R/VolumetricFog.cpp:1353–1362).
- **격자.**
  - XY는 `ceil(해상도 / GridPixelSize)`다(기본 8 px — `r.VolumetricFog.GridPixelSize`). Z는 `GridSizeZ`(기본 128)다(R/Froxel/FroxelGridUtils.cpp:20–31).
  - Z 분포는 slice = log2(z·B + O)·S(S = `DepthDistributionScale` 32)다. 여기서 N = 근평면 + 9.5, O = (F − N·2^(Z/S))/(F − N), B = (1 − O)/N이다(RC/Public/RenderUtils.h:721–740, S/Common.ush:2427–2441).
  - 근평면은 max(view 근평면, 시작 거리), 원평면은 시작 + view 거리다(R/VolumetricFog.cpp:1364–1370, R/SceneCore.cpp:430).
  - scalability: 그림자 품질 2는 16/64, 3은 8/128, Cine는 4/128이다.
- **자원(모두 3D RGBA16F).**
  - VBufferA = (산란 rgb, 소멸 σt), VBufferB = 발광, LightScattering(시간 history 겸), IntegratedLightScattering = (pre-exposed 내산란, 투과율)이다.
  - 그 밖에 conservative depth(2D R16F)를 쓴다(R/VolumetricFog.cpp:1401–1408, 1633–1715).
- **pass 순서(`ComputeVolumetricFog` — R/VolumetricFog.cpp:1497–2067).**
  1. conservative depth를 만든다.
  2. directional 광원 함수를 만든다.
  3. 그림자 있는 local 광원은 따로 주입한다(광원마다 slice raster + GS, 가산). 그 광원은 light grid에서 volumetric 세기를 0으로 둔다(R/LightGridInjection.cpp:1380–1385).
  4. `MaterialSetupCS`가 height fog 매질을 froxel마다 계산한다(S/VolumetricFog.usf:153–298).
     - 밀도 = Σ 밀도ᵢ·2^(−falloffᵢ·(z − 높이ᵢ))에 0.5를 곱한다.
     - 소멸 = 밀도 × ExtinctionScale, 산란 = albedo × 소멸이다.
     - 컴포넌트 밀도·falloff는 /1000이고, 발광은 ×1e-4다(R/SceneCore.cpp:404–428).
  5. 볼륨 머티리얼(MD_Volume)을 voxel화한다(GS slice, 가산).
  6. `LightScatteringCS`(4³)가 각 froxel의 산란을 계산한다(S/VolumetricFog.usf:844–1200).
     - conservative depth 뒤 froxel은 0이다.
     - history는 이전 프레임으로 재투영하고, `HistoryWeight` 0.9, 놓치면 4번 supersample한다. jitter는 Halton(2,3,5)이다.
     - directional 광원: `색 × VolumetricScatteringIntensity × 그림자(bCastVolumetricShadow면 CSM·광원 함수·구름 그림자)`.
     - sky light: SH 확산 × `SkyLightVolumetricScatteringIntensity`.
     - 정적 GI: VLM × `StaticLightingScatteringIntensity/π`.
     - 그림자 없는 local 광원: light grid 셀을 쓰고, 역제곱 bias는 froxel 반경이다.
     - 위상 함수는 Henyey–Greenstein, g = `VolumetricFogScatteringDistribution`(±0.99 clamp)이다.
     - 출력 = (pre-exposed (산란광 × VBufferA.rgb + VBufferB.rgb), σt)이고, history와 lerp한다.
  7. `FinalIntegrationCS`(8×8, Z 순차)가 Frostbite 에너지 보존 적분으로 내산란을 누적한다: T = exp(−σt·Δs), L += fade·(S − S·T)/max(σt, 1e-5)·Tacc다. fade = saturate(누적 깊이 × 근접 fade-in 역수)다.
- **적용.**
  - 불투명: height fog 전체 화면 PS가 해석 안개(볼륨 끝 거리부터만 — `ExcludeDistance`)를 계산한 뒤 `CombineVolumetricFog`(삼선형)로 (VF.rgb + Fog.rgb·VF.a, VF.a·Fog.a)를 만든다(S/HeightFogPixelShader.usf:141–216, S/HeightFogCommon.ush:427–585).
  - 투명·forward: base pass가 픽셀마다 같은 함수를 부른다(S/BasePassPixelShader.usf:1525–1561).
- **틀 위치.** Deferred는 조명 뒤(그림자 깊이 뒤), forward는 base pass 앞에서 돈다(R/DeferredShadingRenderer.cpp:2943, 3661).

#### 40.1.2 지역 안개 볼륨

- **모양.** 단위 구(반경 = 최대 축 scale × 500 cm, 균일 scale)에 해석 밀도 둘을 얹는다(E/Classes/Components/LocalFogVolumeComponent.h:20–77, S/LocalFogVolumes/LocalFogVolumeCommon.ush:175–290).
  - 반경 밀도는 σ(1 − d²/r²)의 닫힌 적분이다.
  - 높이 밀도는 σ·exp(−falloff·(z − offset))의 닫힌 적분이다.
  - 둘은 coverage로 합친다.
- **기본값.** 반경 소멸 1, 높이 소멸 1, falloff 1000(렌더러에서 ×0.01), g 0.2, albedo 흰색, 발광 검정, 우선순위 [−127, 127]이다.
- **그리기.**
  1. CPU가 우선순위·거리로 정렬하고 가까운 32개를 남긴다.
  2. 128 px tile 컬링 CS가 tile마다 index 목록을 만든다.
  3. 픽셀마다 tile 목록을 "over"로 합성한다. 그림자는 없고 sky SH를 쓴다(R/LocalFogVolumeRendering.cpp:408–716).
- **볼륨 안개와의 관계.** 볼륨 안개가 켜져 있으면 `MaterialSetupCS`가 froxel에 voxel화한다(밀도 상한 0.01, 볼륨 안개 조명을 받는다). 그 너머는 해석으로 계산한다. height fog PS 안 합성 순서는 HeightFog → LFV → VF다.

#### 40.1.3 광선 축

directional 광원만 대상이다(R/LightShaftRendering.cpp, S/LightShaftShader.usf).

- **설정과 기본값.**
  - 가림: 끄기 기본(occlusion), 깊이 범위 100000, 어둡기 0.05다.
  - bloom: 끄기 기본, scale 0.2, threshold 0, 최대 밝기 100, tint 흰색이다.
- **과정.** 1/2 다운샘플 → (TAA) → 방사 흐림 3 pass × 12 tap이다.
- **결과 사용.** 가림 결과는 height fog 내산란에만 곱한다. bloom은 투명 뒤 장면 색에 가산한다.

#### 40.1.4 볼륨 구름·이종 볼륨(범위만)

- **구름.** 머티리얼 구동 ray march(MD_Volume, 다중 산란 octave, 이중 HG)다.
  - 추적은 1/4 해상도이고, 시간 재구성 → 1/2 → 업샘플한다.
  - 구름 그림자 맵(R11G11B10, 최대 2048)이 볼륨 안개의 directional 항에 들어간다.
- **이종 볼륨.** sparse volume texture·Niagara 유체를 다룬다. live shading·preshaded voxel·AVSM 그림자를 쓴다. 약 15,000줄이다.

### 40.2 Rocks 결정(권장안)

- **나눔.** 볼륨 안개(VF)를 먼저 들인다(height fog 데이터가 이미 있다). 그 뒤 지역 안개 볼륨(LFV), 광선 축(LS)이다. 구름(VC)과 이종 볼륨(HV)은 각자 설계 장을 따로 둔다(머티리얼 볼륨 domain·sparse volume texture가 먼저 필요하다).
- **볼륨 안개 자원.** 3D RGBA16F 넷(A·B·산란·적분)과 history 하나다. 형식 넷 모두 compute UAV로 쓴다(GLES 3.1 image rgba16f, D3D11 UAV 3D).
- **UE와 다른 점(주의만).**
  - 그림자 있는 local 광원은 따로 주입하지 않는다. UE는 광원마다 GS raster로 따로 주입한다(GLES에는 GS가 없다). Rocks는 LightScattering의 light grid 루프가 `bCastVolumetricShadow` 광원에 그림자 atlas(`ForwardLightShadow`)를 바로 적용한다. froxel마다 같은 그림자 판정이라 결과가 같다(개정 349).
  - 볼륨 머티리얼 voxel화는 머티리얼 볼륨 domain이 들어온 뒤다(VF5 — 그 전에는 height fog·LFV 매질만).
  - VLM 정적 GI 항은 Rocks에 lightmap이 없어 빠진다(Radia 후 Radia 볼륨으로 대체 — 주의).
- **CVar.** 이름은 `render.volumetric_fog`(1), `.grid_pixel_size`(8), `.grid_size_z`(128), `.depth_distribution_scale`(32), `.temporal_reprojection`(1), `.jitter`(1), `.history_weight`(0.9), `.history_miss_supersample_count`(4), `.inverse_squared_light_distance_bias_scale`(1), `.emissive`(1), `.conservative_depth`(1)이다. 값과 범위는 UE와 같다. 품질 묶음(CVarGroup)은 그림자 품질 묶음에 넣는다.
- **적용.** height fog pass(28.2절)가 해석 안개의 제외 거리와 `CombineVolumetricFog`를 갖는다. 투명·forward 머티리얼은 픽셀마다 같은 함수를 부른다. 안개가 꺼졌거나 VF가 꺼졌으면 지금 경로와 결과가 같다.

### 40.3 단계

| 단계 | 내용 | 선행 |
|---|---|---|
| VF1 | 데이터: 안개 볼륨 설정 전부(`RenderHeightFogDesc`)·광원 volumetric 세기·volumetric 그림자(광원 데이터 칸), CVar, 격자 크기·Z 분포(CPU·셰이더 함수, CPU 참조 시험) | — |
| VF2 | MaterialSetup(height fog 매질)·LightScattering(directional + CSM 그림자, 그림자 없는 local 광원 — light grid, sky light SH)·FinalIntegration, height fog pass 결합·투명 적용, 장면 시험(형식 넷) | VF1 |
| VF3 | 시간 재투영·jitter·history miss supersample·conservative depth | VF2 |
| VF4 | 광원 함수(directional — 광원 함수 atlas, local) | VF3 |
| VF2r | sky 항·덮어쓰기 색 UE 정정(skyLightColor 곱, sky 배율 조건, 덮어쓰기 sky SH 계수·대기 ambient, 덮어쓰기 directional 휘도·대상), CPU 참조 sky 입력, 장면 Y sky run 둘 | VF4·LFV1 |
| LFV1 | `LocalFogVolumeComponent`(CM11)·렌더 데이터·해석 평가(height fog pass 안 합성)·tile 컬링 | VF2 |
| LFV2 | 볼륨 안개 안 voxel화 | LFV1·VF3 |
| LS1 | 광선 축 가림(안개 내산란 곱)·bloom(가산) — LS1a 데이터·CPU 참조, LS1b GPU·장면 LS(40.5g절), LS1c TAA(40.5h절) | VF2 |
| VF5 | 볼륨 머티리얼 voxel화(머티리얼 볼륨 domain 뒤 — 40.5i절, VF5a·VF5b) | 머티리얼 볼륨 domain |
| VC·HV | 볼륨 구름·이종 볼륨(각자 설계 장) | — |

### 40.4 완료 기준

- (a) 볼륨 안개가 꺼져 있으면 기존 안개 결과와 같다(회귀 없음).
- (b) 격자·Z 분포·적분이 CPU 참조와 같다(단위 시험).
- (c) 장면에서 빛기둥 방향의 내산란이 위상 함수대로 밝고, 그림자 속 froxel은 어둡다(형식 넷 — CPU 참조 대조).
- (d) 투명 물체가 같은 볼륨 안개를 받는다.
- (e) 시간 재투영이 정지 카메라에서 수렴하고 카메라 cut에서 버려진다.

### 40.5 단계 세부

#### 40.5a VF1 세부(개정 348)

- **안개 데이터.** `RenderHeightFogDesc`에 볼륨 안개 값을 더한다(UE `FExponentialHeightFogSceneInfo` 변환 — R/SceneCore.cpp:404–430).
  - `volumetricFogScatteringDistribution`: g, [−0.99, 0.99]로 자른다.
  - `volumetricFogAlbedo`: 선형. sRGB Color를 decode한다 — UE `FLinearColor(FColor)`.
  - `volumetricFogEmissive`: 선형 × 1e-4. UE `r.SupportExpFogMatchesVolumetricFog` 0의 배율이다. 맞춤 모드는 없다(주의).
  - `volumetricFogExtinctionScale`.
  - `volumetricFogDistance`: max(시작 + view 거리, 0) — 원평면.
  - `volumetricFogStartDistance`.
  - `volumetricFogNearFadeInDistanceInv`: 근접 fade 거리 > 0이면 1/거리, 아니면 1e8.
  - `volumetricFogStaticLightingScatteringIntensity`: 데이터만 둔다. 볼륨 라이트맵을 읽는 것은 RS7e5다(30.6.1절).
  - `overrideLightColorsWithFogInscatteringColors`.
  - 읽기는 `RenderLightReader`(HeightFogSettings)다.
- **광원 데이터.**
  - `RenderLightDesc`에 `volumetricScatteringIntensity`(≥ 0, 기본 1)와 `castVolumetricShadow`를 더한다.
  - `RenderSkyLightDesc`에 `volumetricScatteringIntensity`를 더한다.
  - 값은 컴포넌트 `VolumetricScatteringIntensity`·`CastsVolumetricShadow`다(UE 기본: directional·sky는 그림자 참, local은 거짓 — 컴포넌트가 이미 그 기본값을 갖는다).
- **GPU 광원 데이터 칸 10.** `ForwardLightFloat4Count`를 10에서 11로 올린다.
  - 칸 10 = (volumetric 세기, 0, 0, 0)이다.
  - 칸 5의 표지에 bit 2 `ForwardLightFlagVolumetricShadow`를 더한다.
  - 셰이더 `DirectLighting.rsh`의 같은 상수도 11로 바꾼다. 형식 넷 회귀 확인이 필요하다.
- **CVar.** `render.volumetric_fog`, `.grid_pixel_size`, `.grid_size_z`, `.depth_distribution_scale`, `.temporal_reprojection`, `.jitter`, `.history_weight`, `.history_miss_supersample_count`, `.inverse_squared_light_distance_bias_scale`, `.emissive`, `.conservative_depth`다(40.2절 값, Renderer 설정 파일).
  - 범위: 크기 > 0, Z 1–256, 배율 > 0, 가중치 [0, 1), supersample {1, 4, 8, 16} — UE처럼 가까운 값으로 snap한다.
- **격자.** `Renderer/VolumetricFogGrid.h`를 둔다.
  - `VolumetricFogGridSize(renderSize, pixelSize, sizeZ, maxDimension)`: XY는 ceil(크기/pixel)이고, 3D 최대 크기를 넘으면 pixel 크기를 키운다(UE FroxelGridUtils).
  - `VolumetricFogGridZParams(near, far, sizeZ, scale)`: (B, O, S)이고 근평면은 near + 9.5다.
  - `ZSliceFromDepth`·`DepthFromZSlice`: CPU 식이다. 셰이더 짝은 VF2가 같은 식으로 둔다.
  - 근평면 = max(view 근평면, 시작 거리), 원평면 = `volumetricFogDistance`다.
- **경고.** 28.2절의 "볼륨 안개는 그리지 않는다" Warning은 VF2까지 둔다.
- **시험.**
  - 격자 크기: 1920×1080, 16 px → 120×68×64. 최대 크기 초과면 pixel을 키운다.
  - Z 분포: 왕복 slice↔깊이, 근평면 slice 0, 원평면 slice = Z.
  - 안개 데이터 읽기: g 자르기, albedo 선형, 발광 배율, 원평면 = 시작 + 거리, fade 역수.
  - 광원 칸 10과 표지.
  - CVar 기본값.

- **VF1 구현 기록(개정 350).**
  - CVar 값을 읽는 `VolumetricFogSettingsFromCVars`는 snapshot binding이 있어야 한다. 그래서 단위 시험은 `VolumetricFogSettings` 기본값(UE 기본)만 본다.
  - 3D 최대 크기는 상수 2048이다(UE GMaxVolumeTextureDimensions). GLES 3.1의 보장값은 256이지만 기본 격자(1920×1080 → 120×68×64)는 그 안이다. 장치 한도 조회는 VF2에서 자원을 만들 때 본다.
  - 광원 칸 11개 전환은 형식 넷 self-test PASS로 확인했다.

#### 40.5b VF2 세부(개정 349)

- **자리.** 두 경로 모두 불투명 조명 뒤, height fog pass 앞이다(그림자 atlas·light grid가 준비된 뒤 — UE Deferred 순서). Forward+ opaque는 fog pass에서 볼륨 안개를 받는다(UE forward는 base pass 안 — 결과가 같다).
  - view의 height fog가 있고, `volumetricFog`가 켜져 있고, 거리 > 0이고, `render.volumetric_fog`가 켜져 있을 때만 돈다(UE `ShouldRenderVolumetricFog`).
  - 28.2절의 "그리지 않는다" Warning을 뺀다.
- **셰이더 `Fog/VolumetricFog.rsf`(CS 셋)와 `Fog/VolumetricFogCommon.rsh`(격자·적용 함수).**
  - `VolumetricFogMaterialSetupCS`(4³)는 froxel 중심(VF2는 jitter 없음 — slice + 0.5)의 world 위치를 계산한다.
    - 밀도 = Σ 밀도ᵢ·2^(−falloffᵢ·(z − 높이ᵢ)) × 0.5다.
    - 소멸 = 밀도 × 소멸 배율, 산란 = albedo × 소멸, 발광 = 상수 발광이다(`render.volumetric_fog.emissive`가 0이면 0).
    - VBufferA(산란 rgb, 소멸)와 VBufferB(발광)에 쓴다.
  - `VolumetricFogLightScatteringCS`(4³)는 froxel마다 내산란을 계산한다.
    - 위상은 HG(g, dot(L, −V))다(V = 카메라 → froxel).
    - directional·local 광원은 light grid 셀(`ForwardLightGridCell` — froxel 화면 위치·깊이)의 광원이다. 각 광원은 색 × 감쇠(역제곱 거리 bias = max(froxel 반경 × 배율, 1)²) × 원뿔 × volumetric 배율이다.
    - `ForwardLightFlagVolumetricShadow`면 그림자 atlas(`ForwardLightShadow`, NoL 1)를 곱한다.
    - sky는 sky volumetric 배율 > 0일 때 `skyLightColor` × `SkyLightingShDiffuse(−g·V)` × 배율이다(sky 가림 없음 — DFAO 없음, 주의). 개정 402(VF2r)에서 `skyLightColor` 곱을 바로잡았다.
    - `overrideLightColorsWithFogInscatteringColors`면 주 directional은 방향성 inscattering 색 × Luminance(광원 색)이고, sky는 (1/(2√π)) × 안개 inscattering 색(대기 ambient 포함)이다. 자세한 조건은 VF2r(개정 402)이다.
    - 출력 = (preExposure × (산란광 × VBufferA.rgb + VBufferB.rgb), 소멸)이다.
  - `VolumetricFogFinalIntegrationCS`(8×8×1)는 Z 순서로 T = exp(−σt·Δs), L += fade·(S − S·T)/max(σt, 1e-5)·T누적, T누적 *= lerp(1, T, fade)를 누적한다. fade = saturate(누적 깊이 × 근접 fade 역수)다. 출력은 (내산란, 투과율)이다.
  - 자원은 모두 3D RGBA16F(A·B·LightScattering·Integrated)다. 그래프 일시 자원이고, VF3에서 history를 extract한다.
- **적용(`CombineVolumetricFog` — UE HeightFogCommon.ush:427–585).**
  - fog pass PS: 해석 안개는 원평면/cosθ보다 먼 부분만 계산한다(`ExcludeDistance` — 볼륨이 덮는 앞부분 제외). 볼륨 UV = (화면 위치/격자 크기 비율, slice/Z)이고, 시작 거리보다 가까운 픽셀은 볼륨을 쓰지 않는다. 결과 = (VF.rgb + Fog.rgb·VF.a, VF.a·Fog.a)이다.
  - 투명(`TranslucentPass`)도 같은 함수를 픽셀마다 쓴다(삼선형).
  - 볼륨이 없으면(꺼짐) 셰이더는 지금과 같은 경로다. permutation `VOLUMETRIC_FOG` Bool로 fog pass·투명 PS를 둘로 나눈다(투명 머티리얼은 머티리얼 셰이더라 쿠킹 permutation이 는다).
- **CPU 참조.** `Renderer/VolumetricFog.h`의 `EvaluateVolumetricFogColumn`은 같은 식(매질 → 산란(그림자 없는 directional·sky 없음) → 적분)으로 한 화면 열의 (내산란, 투과율)을 계산한다. 단위 시험: 균일 밀도에서 해석 해(L = S/σt·(1 − e^(−σt·d)))와 같고, fade·위상 g 부호를 확인한다.
- **시험 장면 Y(형식 넷).**
  - 장면: 균일 안개(falloff 0, 밀도 0.02·÷1000), 볼륨 안개 켬(거리 3000), directional 광원 하나, 그림자를 드리우는 큰 상자, 바닥 없음(하늘).
  - (1) 그림자 밖 하늘 픽셀이 볼륨 안개 결과와 CPU 열 참조(그림자 없음)와 같다(상대 오차 5%).
  - (2) 상자 그림자 속 열(광원과 카메라 사이 상자 뒤)이 그림자 밖보다 어둡다.
  - (3) 볼륨 안개를 끈 run은 지금 안개 결과와 같다.
  - (4) 투명 판이 볼륨 안개를 받는다(판 픽셀이 안개 없는 판 색과 다르다).

- **VF2 구현 기록(개정 351).**
  - **permutation 대신 실행 표지.** 적용 여부는 안개 상수 `volumetricFogControls.x`(`VolumetricFogApplied()`)로 가른다. 볼륨이 꺼지면 fog pass·투명 pass에 빈 3D 볼륨(`AddSkyAtmosphereEmptyVolume`)을 묶는다. 그래서 투명 머티리얼 쿠킹 permutation이 늘지 않는다. 볼륨 상수는 root 상수 128 byte 한도 때문에 공유 slot Fog(`HeightFogConstants`의 `volumetricFog*` 칸)에 둔다.
  - **광원.** 그림자 있는 local 광원도 별도 주입 없이 격자 루프 안에서 `ForwardLightShadow`로 평가한다. 셰이더는 `DIRECT_LIGHTING_VOLUMETRIC`이 켜진 `DirectLighting.rsh`의 광원 읽기를 쓴다.
  - **3D 읽기.** 3D 텍스처 읽기는 샘플러 없이 `Common/TextureLoadFilter.rsh`의 `LoadTrilinear3D`(Load 여덟)로 한다. 하늘 LUT(`SkySampleLut3D`)도 같은 함수로 옮겼다.
  - **셰이더가 없을 때.** 엔진 셰이더 라이브러리에 볼륨 안개 CS가 없으면(NotFound) `RendererGpu`는 처음 한 번 Error를 내고 그 view의 적용 표지를 0으로 내린다. 조용히 대체하지 않는다.
  - **CPU 참조.** `EvaluateVolumetricFogColumnAtDepth`를 더했다. 셰이더처럼 slice 좌표 − 0.5에서 이웃 두 slice 누적 값을 보간한다. 전체 열(`EvaluateVolumetricFogColumn`)은 원평면 너머 깊이로 읽은 값이다.
  - **CVar.** 호스트는 아직 `RendererDesc.volumetricFog`를 CVar에서 채우지 않는다(기본값). VF3과 함께 연결한다.
  - **시험 장면 Y(Sandbox `MaterialSceneVolumetricFog`).**
    - 밀도는 스펙의 2e-5 대신 2e-4(표시 0.2)를 쓴다. 2e-5면 원평면까지 광학 깊이가 0.03이라 RGBA16F에서 대조 폭이 작다. 2e-4면 0.3이다.
    - 해석 안개 inscattering 색 (0.02, 0.03, 0.04)를 두어 (3)이 0과 0의 비교가 되지 않게 했다.
    - 상자는 x 600–2400, |y| ≤ 100, z 300–500이다. 광원은 바로 위 directional(색 5, CSM 5000 cm)이다. 투명 판(M_Translucent, opacity 0.35)은 view 깊이 1200 cm다.
    - (4)는 "다르다" 대신 참조식으로 대조한다: 판 픽셀 = opacity × (C·F.a + F.rgb) + (1 − opacity) × 뒤 하늘. 켠 run의 F는 판 깊이 볼륨 열 위에 해석 안개를 얹은 값이다.
    - 형식 넷 PASS, 두 경로 같은 값(격자 16×16×64): 그림자 밖 하늘 0.1179(CPU 0.1178), 그림자 비 0.610, 끈 run 하늘 0.0200(CPU 0.0200), 판 파랑 켬 0.1212(CPU 0.1212)·끔 0.0585(CPU 0.0586).

- **VF2r 정정(개정 402).** LFV1 구현 중 UE 5.8 `VolumetricFog.usf` LightScatteringCS(:930–1040)와 다시 맞춰 보니 sky 항과 덮어쓰기 색이 다섯 군데 달랐다. 모두 UE대로 고친다.
  - **sky 배율 조건.** 셰이더에 넘기는 sky volumetric 배율(`volumetricFogControls.w`)은 sky light가 있을 때만 desc 값이고, 없으면 0이다(UE SceneRendering.cpp:2110–2118 `SkyLightVolumetricScatteringIntensity`). 지금은 sky light가 없어도 desc 기본값 1을 넘긴다.
  - **sky 적용 조건.** sky 항은 배율 > 0일 때 더한다(UE :997·:1017). 일반 경로는 sky capture가 있을 때만 값이 있다(`SkyLightingPresent()` — UE `SampleSkyLightDiffuseEnvMap`). 덮어쓰기 경로는 capture가 없어도 더한다. 지금은 두 경로 모두 capture 여부로만 가른다.
  - **일반 sky 색.** sky = `skyLightColor.rgb` × `SkyLightingShDiffuse(−g·V)`다(UE :1035 `View.SkyLightColor.rgb × GetSkySHDiffuseSimple`). 지금은 `skyLightColor`를 곱하지 않는다(real-time capture의 2⁴ 보정·색·세기가 빠진다).
  - **덮어쓰기 sky.** sky = (1/(2√π)) × 안개 inscattering 색이다(UE :1021–1030 — 상수 SH (s·c, 0, 0, 0)와 HG zonal (1, g·V)의 내적 = c/(2√π)). 안개 inscattering 색은 UE `ComputeInscatteringColor`처럼 안개 색 + 대기 하늘 ambient × 먼 하늘빛 LUT다(inscattering cubemap은 Rocks 높이 안개에 없다). 해석 안개와 같은 식이라 `Fog/HeightFogInscattering.rsh`의 `HeightFogInscatteringColor()` 하나로 모으고 `HeightFog.rsh`도 그 함수를 쓴다. LightScattering 자원에 `skyDistantLightLut`(height fog pass와 같은 LUT)를 더한다. 지금은 계수 없이 안개 색만 쓴다.
  - **덮어쓰기 directional.** 주 directional(광원 데이터의 첫 directional — UE `ForwardLightStruct.DirectionalLight`) 하나만, 안개 방향성 inscattering이 쓰일 때(`inscatteringLightDirection.w` ≥ 0 — UE `bUseDirectionalInscattering`, 해가 있음)만 바꾼다. 색 = `directionalInscatteringColor.xyz`(안개 방향성 색 × 해 휘도) × Luminance(광원 색)이다(UE :982–986 — volumetric 배율은 뒤에서 곱한다). 지금은 모든 directional을 휘도 없이 바꾼다.
  - **CPU 참조.** `VolumetricFogColumnInputs`에 `skyLighting`(Vec3d — 위 sky 항 값, 위상 없이 열 전체에 같다)을 더한다. froxel 산란광 = 광원 색 × 위상 + `skyLighting`이다. 단위 시험: 균일 밀도에서 sky만 있는 열이 해석 해(skyLighting × albedo·(1 − e^(−σt·d)))와 같다.
  - **장면 Y run 둘(형식 넷).**
    - (7) sky run: 켬 run에 sky light(CapturedScene, real-time 아님, 색 (0.8, 1.0, 1.2), volumetric 배율 1.5)를 더한다. 첫 프레임 capture 뒤 `LatestSkyLight` 조도 SH를 읽는다. 그림자 밖 하늘 픽셀 = CPU 열(skyLighting = 색 × `colorScale` × `SkyShDiffuse(SH, −g·광선)` × 1.5) + 해석 안개다(상대 5%). 시간 재투영은 끈다(capture 전 프레임의 history가 섞이지 않게).
    - (8) 덮어쓰기 run: (7)에 `overrideLightColorsWithFogInscatteringColors`와 안개 방향성 inscattering 색 (0.5, 0.4, 0.3)을 더한다. CPU는 광원 색 = 방향성 색 × 해 휘도 × Luminance(광원 색), skyLighting = (1/(2√π)) × 안개 색 × 1.5(장면 Y는 대기가 없어 ambient 0)이다.
  - 셰이더에 남은 빈 주석 한 줄(`SkyLighting.rsh`의 옛 `SkyLightingShDiffuse` 머리)도 이 단계에서 지운다.
  - **구현 기록(개정 404, push 328dec384).**
    - 안개 inscattering 색은 `Fog/HeightFogInscattering.rsh`의 `HeightFogInscatteringColor()` 하나다. 해석 안개(`HeightFog.rsh`)와 덮어쓰기 sky가 같이 쓴다. 볼륨 안개 자원 `skyDistantLightLut`는 height fog pass와 같은 LUT다(대기가 없으면 검은 LUT). 볼륨 안개 입력에 LUT가 없으면 Error와 InvalidArgument다.
    - 덮어쓰기 directional 조건의 "주 directional"은 셰이더 루프의 첫 항목(`item == 0` — 광원 데이터의 첫 directional)이다.
    - 장면 Y sky light는 아래 반구 회색 0.5를 둔다(capture SH가 0 근처가 되지 않게). capture 위치는 카메라다.
    - 형식 넷 PASS(D3D12·D3D11·GL ES·Vulkan software), 같은 값: sky run 그림자 밖 하늘 0.2070(CPU 0.2069, sky 없는 켬 run 0.1184), 덮어쓰기 run 0.2756(CPU 0.2755). 기존 장면 Y·LF 값은 그대로다.
    - 단위 시험 `VolumetricFog_SkyLightingColumnMatchesAnalytic`(sky만 있는 균일 열 = 해석 해)을 더했다.

#### 40.5c VF3 세부(개정 358)

근거(UE 5.8): S/VolumetricFog.usf:60–115(`ComputeCellTranslatedWorldPosition`·`ApplyDepthConstraintsToOffset`), :777–842(`FixupHistoryUV`), :844–1200(`LightScatteringCS` 시간 경로), S/HeightFogCommon.ush:635–648(history UV), R/VolumetricFog.cpp:270–300(Halton jitter·supersample 수), :1600–1650(history 유효·보수 깊이), :1798–1850·2038(history 등록·extract), S/GenerateConservativeDepth.usf.

- **셀 위치는 jitter 없는 행렬.** 셀 world 위치는 jitter 없는 clip → translated world 행렬로 푼다(UE `UnjitteredClipToTranslatedWorld`). TAA jitter가 froxel을 흔들지 않는다. VF2는 jitter 있는 행렬을 썼다(이 단계에서 바로잡는다).
- **jitter.** 표본 i의 셀 안 위치는 Halton((frame − i) & 1023, 2·3·5)다. frame은 view `frameIndex`다(UE `Family->FrameNumber` — Rocks는 view마다 호스트가 늘린다). jitter나 시간 재투영이 꺼지면 (0.5, 0.5, 0.5)다. 셰이더가 Halton을 계산하고 CPU 짝(`VolumetricFogJitterOffset`)이 단위 시험 기준이다. `LightScatteringSampleJitterMultiplier`는 UE 기본 0이라 두지 않는다.
- **깊이 제약(`GridCenterOffsetFromDepthBuffer` 0.5, 문턱 1).** MaterialSetup·LightScattering 표본은 그 위치의 장면 깊이 slice − 0.5보다 뒤이고 그 차가 1 slice 안이면 앞으로 당긴다(벽을 넘는 빛 새기 줄임). 장면 깊이 텍스처를 두 CS가 읽는다.
- **보수 깊이(2D R16F, 격자 XY).** `VolumetricFogConservativeDepthCompute`(8×8)가 셀마다 화면 사각형(반 셀 여유)의 가장 먼 장치 깊이(reversed-Z 최소)를 쓴다. UE는 furthest HZB로 같은 값을 근사한다. Rocks는 장면 깊이를 직접 읽는다(더 정확 — 결과가 HZB보다 덜 보수적일 수 있다, 주의). LightScattering은 셀 뒤 반 칸 위치가 그 깊이 뒤면 (0, 0, 0, 0)을 쓰고 끝낸다. `render.volumetric_fog.conservative_depth` 0이면 이 pass와 판정이 없다.
- **시간 재투영(`temporal_reprojection`).**
  - history는 view마다 지난 프레임 LightScattering(3D)과 보수 깊이(2D)다. 그래프 export로 넘기고 다음 프레임 import한다. 그 프레임의 노출 전 배율과 격자 크기·Z 분포도 함께 둔다.
  - history UV: 셀 중심(0.5) → 이전 jitter 없는 clip(= 이전 jitter 없는 translated world → clip에 카메라 이동 delta) → NDC → (uv × 화면/격자 덮음 비, slice/Z)다.
  - 쓰지 않는 조건(UE와 같다): view history reset(cut·큰 이동·크기 바뀜 — 렌더러 기존 판정), 격자 크기나 Z 분포가 바뀜, 지난 프레임에 볼륨 안개가 없었음, 설정 꺼짐. UE는 격자 크기가 바뀌어도 UV 비로 보정한다. Rocks는 버린다(동적 해상도 후속 — 주의).
  - 셀마다 거부: UV가 [0, 덮음 비) × [0, 1) 밖이거나, 보수 깊이 켬일 때 `FixupHistoryUV`(이전 보수 깊이 넷 gather — UE 그대로)가 유효 표본을 못 찾음. 그러면 가중치 0이고 supersample(설정 1·4·8·16, 격자 안 셀만)을 한다. 표본은 산술 평균이다.
  - 섞기: 결과 = lerp(이번, history × (지금 노출 전 배율 / history 노출 전 배율 — rgb만), `history_weight` 0.9)다. history 읽기는 삼선형(Load — `LoadTrilinear3D`), UV는 덮음 상한으로 자른다.
- **상수.** jitter 없는 현재 clip → translated world·이전 translated world → clip 행렬 둘, (frame, supersample 수, 표지, 0)·(history 가중치, 노출 비, 깊이 제약 offset, 문턱)을 안개 상수 칸에 더한다. 호스트 설정 연결(`VolumetricFogSettingsFromCVars` → `RendererDesc.volumetricFog`)도 이 단계다(Sandbox ScreenHost — 프레임마다 snapshot이 아닌 시작 때 한 번, 렌더러 설정과 같은 규칙).
- **시험.**
  - 단위: Halton jitter 값(frame 0·1·1024 순환, 끄면 0.5), history 사용 판정(reset·격자·Z·지난 프레임 없음·설정).
  - Sandbox 장면 Y(기본 설정 — 시간·jitter·보수 깊이 켬): 기존 대조 넷이 그대로 통과(2 프레임 — 첫 프레임 supersample, 둘째 history).
  - 장면 Y cut: 정지 카메라 3 프레임 뒤 cut 프레임(frameIndex를 새 run 첫 프레임과 같게)의 장면 색 = 새 run 첫 프레임 장면 색(byte — history를 버림).
  - 장면 Y history: 둘째 프레임 장면 색 ≠ 같은 frameIndex의 history 없는 프레임(섞임 확인), 그림자 밖 하늘 대조는 여전히 5% 안.
  - 보수 깊이: 끈 run과 켠 run의 보이는 픽셀(하늘·판·상자)이 같다(허용 1e-3 — 보이는 froxel을 잘못 버리지 않음).

- **VF3 구현 기록(개정 359).**
  - **이전 프레임 행렬.** 상수 칸에 이전 프레임 행렬을 두지 않는다. 처음 구현은 두었는데, LightScattering이 GLES uniform 벡터 상한 128을 넘었다(130). 그래서 셰이더가 View 상수의 이전 jitter 없는 행렬(`prevTranslatedWorldToClipNoJitter`)에 카메라 이동(카메라 위치 double-float 상·하위 차)을 더해 만든다. CPU `ComputeClipToPrevClip`과 같은 식이다.
  - **history 표지.** 표지는 "시간 재투영 켬"이다. history가 없으면 가중치 0이다(UE `HistoryWeight = bTemporalHistoryIsValid ? w : 0`). 그 셀은 supersample한다.
  - **장치 깊이 변환.** device Z → view 깊이 식이 셰이더 일곱 곳에 중복이라 `Common/DeviceDepth.rsh`의 `ConvertFromDeviceZ`(UE 이름) 하나로 모았다.
  - **자리 대신 묶음.** 없는 history·보수 깊이 자리에는 그래프에 이미 있는 텍스처를 묶는다(장면 깊이·VBufferA). 셰이더는 표지·가중치로 읽지 않는다.
  - **보수 깊이 대조는 첫 프레임.** 보수 깊이 대조는 history 없는 첫 프레임으로 한다(차 0). 둘째 프레임은 `FixupHistoryUV`(보수 깊이 켬에서만 history UV 보정 — UE 그대로)가 섞여 0.005까지 다르다. 이 차는 출력만 한다.
  - **호스트 연결.** 호스트 CVar 연결(`VolumetricFogSettingsFromCVars` → `RendererDesc`)은 다른 렌더러 설정과 같이 RS-T6 묶음에서 한다. 렌더러 생성 스레드에 CVar snapshot binding이 없다(Sandbox `MakeRendererDesc` 주석과 같은 사정).
  - **시험 결과(형식 넷 PASS — D3D12·D3D11·GL ES·Vulkan software).** 장면 Y 대조 넷이 그대로 PASS다(그림자 밖 하늘 0.1184, CPU 0.1178). history view 0/2, cut 0/2/2/0, cut 프레임 = 새 run 첫 프레임(byte), 보수 깊이 끔 첫 프레임 차 0이다(history 섞인 둘째 프레임 0.0053–0.0057).

#### 40.5d VF4 세부(개정 360)

근거(UE 5.8): S/VolumetricFog.usf:546–554(그림자 있는 local 주입 — 광원 함수 atlas), :737–760(`GetDirectionalLightFunction` — atlas 또는 별도 2D 광원 함수 텍스처), :978–988(directional), :1130–1139(light grid local — `GetLocalLightFunctionCommon`). IES profile은 볼륨 안개 산란에 곱하지 않는다(UE에 없음).

- **적용.** LightScattering의 광원 루프가 광원마다 `ComputeLightFunctionMultiplier(P, kind, lightFunctionRow)`(LightFunction.rsh — 표면 조명과 같은 atlas·fade)를 곱한다. directional도 atlas slot이다(Rocks atlas는 directional을 담는다 — 32.14.7절). 그래서 UE의 directional 전용 2D 광원 함수 pass(`RenderLightFunctionForVolumetricFog`)는 두지 않는다. 결과는 같은 광원 함수 값이다(UE도 atlas가 켜지면 같은 길).
- **IES.** IES는 곱하지 않는다(UE와 같다 — 주의: 표면과 볼륨의 빛 무늬가 다를 수 있다).
- **시험.** 장면 Y 광원 함수 run: directional에 상수 광원 함수(M_LightFunctionConstant 0.25 — atlas 값 round(√0.25 × 255)/255의 제곱)를 건다. 그림자 밖 하늘 = CPU 열(광원 색 × 광원 함수 값) + 해석 안개 꼬리(5%)다.
- **VF4 구현 기록(개정 362).** 셰이더는 산란 루프의 곱 하나이고, 상수·자원 추가는 없다(광원 함수 atlas는 VF2부터 묶여 있다). 형식 넷 PASS다: 광원 함수 run의 그림자 밖 하늘은 0.0404(CPU 0.0404, 광원 함수 값 0.2520, 없을 때 0.1184)다.

- **froxel 누수 주의(43.5f절 BW6 C4).** froxel 해상도(기본 16 px·128 slice)로 벽 너머의 빛이 새는 것은 UE와 같은 한계다. 깊이 제약(`render.volumetric_fog.grid_center_offset_from_depth`·`offset_threshold_to_accept_depth_offset`)은 첫 층만 당긴다.

#### 40.5e LFV1 세부(개정 400, 구현 기록 개정 401)

근거(UE 5.8): E/Classes/Components/LocalFogVolumeComponent.h:20–77(속성·기본값·범위), E/Private/LocalFogVolumeSceneProxy.cpp:13–40(우선순위 127 − p, 균일 scale = 최대 축 scale × 500), R/LocalFogVolumeRendering.cpp:13–168(CVar), :408–503(인스턴스 값·falloff max(·, 1) × 0.01·소멸 둘 다 0이면 뺌), :505–550(정렬 — 키 (우선순위, 중심 거리, 번호) 내림차순, 앞에서 넘친 것을 버림), :619–638(주 directional 광원 색·방향), S/LocalFogVolumes/LocalFogVolumeCommon.ush:168–435(해석 적분·내산란·합성), S/LocalFogVolumes/LocalFogVolumeTiledCulling.usf(tile 평면 컬링), S/HeightFogPixelShader.usf:179–181(fog pass 안 합성).

- **컴포넌트(World — `LocalFogVolumeComponent`, CM11).**
  - SceneComponent다. 속성·기본값·범위는 UE와 같다: `radialFogExtinction` 1(≥ 0), `heightFogExtinction` 1(≥ 0), `heightFogFalloff` 1000(≥ 1), `heightFogOffset` 0, `fogPhaseG` 0.2([0, 0.999]), `fogAlbedo` 흰색([0, 1]), `fogEmissive` 검정(휘도), `fogStartDistance` 0 cm(≥ 0), `fogSortPriority` 0([−127, 127]).
  - setter는 UE `Set*`와 같고 범위 밖 값은 범위로 자른다(UE ClampMin·ClampMax — 편집기 meta와 같은 값).
  - 기본 부피는 반경 500 cm 구다(`LocalFogVolumeBaseVolumeSize` 500 — UE `GetBaseVolumeSize`, 바꿀 수 없음). 비균일 scale은 최대 축 scale로 균일하게 본다(UE와 같다).
  - 배치 actor `LocalFogVolume`(UE `ALocalFogVolume` — Info actor, 루트가 이 컴포넌트)을 둔다. 배치 목록의 "LocalFogVolume" 항목이 이 actor를 만든다.
- **렌더 데이터(RenderData — `RenderLocalFogVolumeDesc.h`).**
  - `RenderLocalFogVolumeDesc`: `location`(world cm), `rotation`(쿼터니언), `radius`(= 최대 축 scale × 500 cm — 읽기 쪽이 계산), 위 속성 그대로(`heightFogFalloff`는 UI 값 — 렌더러가 max(·, 1) × 0.01), `visible`이다.
  - id는 `RenderLocalFogVolumeId`다. `SceneChangeList`에 decal 다음으로 `localFogVolumeRemoves`·`localFogVolumeAdds`·`localFogVolumeUpdates`(제거 → 추가 → 값 교체 순)를 둔다.
  - 렌더러는 `RenderLocalFogVolumeTable`(장면마다)에 둔다. 모르는 id 교체·제거, 같은 id 두 번 추가, 반경 ≤ 0·NaN 값은 계약 위반이다(Error, 그 항목 무시 — decal 표와 같은 규칙).
- **게임 lane 전달(WorldIntegration).** `RenderLightReader`가 `LocalFogVolumeComponent`를 역할 `LocalFogVolume`으로 읽는다(반사 capture와 같은 표·변경 감시). 숨김·컴포넌트 비활성은 `visible` 거짓이다. 변환·속성이 바뀌면 값 교체를 보낸다.
- **view 목록(CPU — `Renderer/LocalFogVolume.h`).**
  - `BuildLocalFogVolumeView`는 장면 표에서 보이는 항목 중 두 소멸이 모두 0인 것을 뺀다.
  - 키는 (127 − 우선순위, 중심과 카메라 사이 거리, 번호)이고 내림차순으로 정렬한다. 그러면 낮은 우선순위가 먼저 오고, 같은 우선순위 안에서는 먼 것이 먼저 온다. 목록 순서가 뒤 → 앞 합성 순서다.
  - 수가 `render.local_fog_volume.tile_max_instance_count`(32, [1, 256])를 넘으면 앞(먼·낮은 우선순위)에서 넘친 수만큼 버린다(UE `DiscardedOffset`).
  - 인스턴스 값은 fp32 float4 일곱이다: (카메라 기준 중심, 반경), (역회전 행 x, 시작 거리), (행 y, 높이 offset), (행 z, g), (반경 소멸, 높이 소멸, 안전 falloff, 0), (albedo, 0), (발광, 0).
  - UE는 반정밀도·11/11/10·8 bit로 묶는다. Rocks는 fp32 그대로 둔다(주의: UE보다 정확해서 값이 아주 조금 다를 수 있다).
- **tile 컬링(CPU).**
  - tile은 `render.local_fog_volume.tile_pixel_size`(128, [8, 512]) 화면 사각형이다. view 크기를 올림으로 나눈 수만큼 둔다.
  - tile마다 view 절두체 네 평면을 tile 경계로 보간한 평면과 근평면, 모두 다섯 평면에 대해 구(중심, 반경)가 완전히 밖인지 본다(UE와 같은 판정).
  - 남은 번호를 목록 순서대로 tile 목록(첫 칸 수, 그 뒤 번호 — tile마다 상한 + 1칸)에 쓴다.
  - UE는 GPU CS로 하고 furthest HZB 가림 컬링을 더한다(`r.LocalFogVolume.UseHZB`). Rocks는 볼륨 최대 32개 × tile 수십·수백이라 CPU에서 하고, HZB 가림 컬링은 두지 않는다(결과 화면은 같고 비용만 다르다 — 주의). 목록은 프레임 buffer로 올린다. PS 읽기는 light grid 셀 목록과 같은 자원 종류다(형식 넷).
- **평가(셰이더 `Fog/LocalFogVolumeCommon.rsh` — UE 식 그대로).**
  - 인스턴스마다 카메라 광선을 단위 구 공간(posU = R⁻¹(p − c)/반경)으로 옮기고 구와 교차한다.
  - 시작은 max(전역 시작 거리, 인스턴스 시작 거리)/반경으로 민다. 전역 시작 거리는 `render.local_fog_volume.global_start_distance`(1000 cm, 최소 10)다. 끝은 깊이 버퍼 거리로 자른다. 하늘 픽셀은 원평면 깊이다.
  - 광학 깊이 둘을 구한다.
    - 반경: σr·¾·(I(t1) − I(t0)), I(t) = −(c·t + b·t² + t³/3)다.
    - 높이: σh/(f·dz)·(e^(−F0) − e^(−(F0+F1)))다. F0 = max(−80, (z0 − offset)·f), F1 = dz·L·f이고, |dz| < 1e-4면 부호를 지킨 1e-4다.
  - 투과율 = exp(−(−ln(1 − (1 − e^(−τr))(1 − e^(−τh)))) · 반경 · 0.01)이고, coverage = 1 − 투과율이다.
  - 내산란 = (directional 색 × HG(−g, dot(광선, 광원 방향)) + sky(`SkyLightingShDiffuse(광선 × −g)` × sky 색 × sky volumetric 배율, 배율 > 0일 때)) × albedo + 발광, 그리고 × coverage다.
    - directional은 view의 주 directional 광원(forward 광원 데이터의 첫 directional — 대기 투과 반영 색)이다. 광원 volumetric 배율은 곱하지 않는다(UE와 같다). 그림자와 sky 가림은 없다.
  - tile 목록 순서대로 L = L·T + Lᵢ, T = T·Tᵢ로 합성한다.
- **적용(height fog pass).**
  - fog pass PS가 해석 안개(F)에 F = (LFV.rgb + F.rgb·LFV.a, LFV.a·F.a)로 얹는다. 자리는 아래 정정(개정 449)대로 볼륨 주입이면 볼륨 안개 결합 전, 아니면 볼륨 안개 결합·광선 축 가림 뒤 맨 위다.
  - 볼륨 안개가 없으면 UE 기본 경로(fog 뒤에 별도 splat pass를 블렌드)와 결과가 같다. 둘 다 (S·Fa + Frgb)·La + Lrgb로 같은 식이다.
  - (개정 449 전 서술) 볼륨 안개가 있으면 LFV1 순서(LFV 위에 볼륨 안개 결합)가 UE splat(볼륨 안개 위에 LFV)과 달랐다. 아래 정정으로 없어졌다.
  - **UE 순서로 정정(개정 449 — 44.5f절 VC6c1에서 찾음).** 위 차이를 없앤다. fog pass PS는 UE처럼 볼륨 주입(`bFogComposeLocalFogVolumes`)일 때만 LFV를 볼륨 안개 결합 전에 얹는다. 아니면 UE 독립 LFV pass(R/DeferredShadingRenderer.cpp:3826–3839)처럼 볼륨 안개 결합·광선 축 가림 뒤 맨 위에 얹는다(UE splat은 광선 축 가림을 쓰지 않는다). 볼륨 안개와 광선 축 가림이 둘 다 없을 때만 옛 순서와 결과가 같다(가림이 있으면 옛 순서는 LFV 내산란에도 가림을 곱했다 — 차이 Lrgb·(1 − mask), 개정 451 장면 LS 지역 안개 run이 본다). 이 차이는 height fog 주 pass 숨김(VC6c1 — UE `CombineVolumetricFog`가 fog pass 결과를 (0, 1)로 버린다)에서 드러났다: UE에서는 볼륨 주입이 꺼져 있으면 LFV가 남는다. VC6b 구름 늦은 안개(`VolumetricCloudComposeFogOver`)는 이미 이 순서다.
  - view에 height fog가 없어도 LFV가 있으면 fog pass를 돈다(해석 안개 = (0, 1)).
  - 투명 물체에는 적용하지 않는다(UE `r.LocalFogVolume.ApplyOnTranslucent` 기본 0 — 읽기 전용 project 설정, 후속).
  - 볼륨 안개 voxel화와 볼륨 구간 제외(`ExcludeDistance`)는 LFV2다. LFV1은 볼륨 안개가 켜져 있어도 해석 평가만 한다(UE `RenderIntoVolumetricFog` 0과 같다).
- **CVar.** `render.local_fog_volume`(1 — 0이면 목록이 비고 fog pass는 지금과 같다), `.global_start_distance`(1000), `.tile_pixel_size`(128), `.tile_max_instance_count`(32)다. `.render_into_volumetric_fog`(1)·`.max_density_into_volumetric_fog`(0.01)는 LFV2다. `.half_resolution`(mobile)·`.use_hzb`·`.tile_debug`는 두지 않는다(주의 — 시각화는 view mode 후속).
- **CPU 참조(`EvaluateLocalFogVolume`).** 셰이더와 같은 식(fp64)으로 한 광선의 (휘도, 투과율)을 계산한다.
- **시험.**
  - 단위(World): 컴포넌트 기본값·setter 범위가 UE와 같다. 읽기(반경 = 최대 축 × 500, 회전, 숨김 → visible 거짓)를 확인한다.
  - 단위(WorldIntegration): 추가·교체·제거 packet.
  - 단위(Renderer):
    - 표 계약 위반.
    - 정렬(우선순위·거리·번호)·넘침 버림·소멸 0 뺌.
    - 반경·높이 광학 깊이 = 수치 적분(Simpson 4096 구간, 상대 1e-6).
    - 시작 거리·깊이 자르기·구 밖 광선 → (0, 1).
    - tile 컬링: 구가 한 tile 안·경계 걸침·카메라 뒤·근평면 뒤.
  - Sandbox 장면 LF(형식 넷 — height fog 없음, directional 하나, 회색 벽 배경):
    - (1) 볼륨 A(반경 소멸만) 중심 픽셀 = CPU 참조(상대 2%).
    - (2) 볼륨 밖 tile의 픽셀이 LFV 없는 run과 byte 같다.
    - (3) A가 볼륨 B(높이 소멸·발광) 앞에 겹친 픽셀 = CPU 합성이다. 우선순위를 바꾼 run은 CPU가 예측한 다른 값이다.
    - (4) 시작 거리가 볼륨 뒤 끝보다 먼 볼륨과 숨긴 볼륨은 효과가 없다.
    - (5) height fog를 켠 run에서 LFV 위 합성 = CPU(해석 안개 식 + LFV)다.
    - (6) `render.local_fog_volume` 0 run은 (2)처럼 LFV 없는 run과 같다.
- **LFV1 구현 기록(개정 401).** LFV1a(cacef6cfe — 컴포넌트·actor·렌더 데이터·장면 표·view 목록·CPU tile 컬링·CPU 참조·CVar·게임 lane 전달)와 LFV1b(b8883b9a7 — 셰이더·fog pass 합성·장면 LF)로 나눠 넣었다.
  - **스펙 정정 — 장면 LF (1).** 볼륨 A는 "반경 소멸만"이 아니라 높이 소멸 기본값 1을 그대로 둔다. 반경·높이 coverage를 곱하므로(투과율 식의 (1 − e^(−τr))(1 − e^(−τh))) 한쪽 소멸이 0이면 볼륨이 보이지 않는다. UE도 같은 식이다.
  - **HG 위상 부호.** CPU 참조의 HG 분모를 UE 식 1 + g² + 2g·cosθ(HG(−g, ·)를 펼친 꼴)로 고쳤다. 셰이더와 볼륨 안개(VF2)는 공용 `Common/HenyeyGreenstein.rsh`의 `HenyeyGreensteinPhase`를 쓴다.
  - **sky SH 분리.** `SkyLightingShDiffuse`를 `Lighting/SkyLightingSh.rsh`로 옮겼다. fog pass는 sky cube·GF 없이 조도 SH 텍스처만 묶는다(`localFogVolumeSkyIrradiance`). `SkyLighting.rsh`는 이 파일을 include한다.
  - **프레임 데이터.** 인스턴스 값과 머리는 float4 buffer 하나다. 머리 네 칸은 (tile 픽셀 크기, 가로 tile 수, tile 칸 수, 인스턴스 수), (directional 색, 전역 시작 거리), (광원 쪽 방향, 0), (sky 색, 0)이다. tile 목록은 R32Uint buffer다. 둘 다 프레임마다 `UploadFloat4Buffer`·`UploadUintBuffer`로 그래프 buffer에 올린다. 볼륨이 없으면 머리만 올리고 셰이더는 인스턴스 수 0으로 건너뛴다.
  - **sky 색은 CPU에서 곱한다.** sky 색 = sky light 색 × sky 색 배율 × sky volumetric 배율이다(sky light가 없거나 배율이 0이면 0). UE는 셰이더에서 `View.SkyLightColor`와 배율을 곱한다. 값은 같다.
  - **buffer view 이름표.** fog pass PS가 buffer view를 처음 읽게 되어 전체 화면 PS 도우미(`FullscreenPixelType`·`OpenFullscreenPixelShader`)에 buffer view 이름표 인자를 더했다. height fog는 자원 지도와 파이프라인 `state.bindings`에 같은 표(`localFogVolumeData`·`localFogVolumeTiles`)를 쓴다. 이름표가 비어 있으면 자원 지도 만들기가 실패한다(조용히 넘어가지 않는다).
  - **조명 없는 보기 모드.** view에 조명이 없으면(`view.lighting` 거짓 — Unlit·Wireframe 등) LFV 목록을 비운다(UE Fog show flag와 같은 조건).
  - **UE와 다른 점(주의).** tile 컬링은 CPU이고 HZB 가림 컬링이 없다(결과 같음, 비용만 다름). 인스턴스 값은 fp32다(UE 반정밀도·묶음 — 값이 아주 조금 다를 수 있다). `heightFogOffset`은 UE처럼 범위가 없어 음수도 받는다.
  - **시험 장면 LF(Sandbox `MaterialSceneLocalFogVolume`).**
    - tile 크기는 32 px로 둔다(작은 self-test 창에서 볼륨 밖 tile을 여럿 만들려고). 볼륨 넷: A (4100, −1800, 0) 반경 1000, B (6100, −400, 0) 반경 1500·높이 소멸 2·falloff 500·발광·albedo, C 숨김, D 시작 거리 10000 cm(볼륨 뒤 끝보다 멀다).
    - run 넷: 기본, `render.local_fog_volume` 0, 우선순위 바꿈, height fog 켬.
    - 형식 넷 PASS(D3D12·D3D11·GL ES·Vulkan software), 같은 값: 볼륨 A 0.2139, A·B 겹침 파랑 0.2200(CPU 0.2200), 우선순위 바꿈 0.2927(CPU 0.2929), 볼륨 밖 tile 37개(LFV 없는 run과 byte 같음), height fog 켬 0.2139.
  - **D3D11 첫 컴파일 시간(주의).** 쿠킹 캐시를 비운 뒤 D3D11 self-test는 런타임 셰이더 컴파일(FXC)이 25분 제한을 두 번 넘겼다. 원인은 교착이 아니다. `DeferredLightingPixel` 같은 큰 job이 worker 하나에 몰려 차례로 돌았다(단독 FXC /O3 44초, 나머지 worker 9개는 대기). 캐시가 찬 뒤 실행은 255초에 PASS했다. 작업 분배는 셰이더 컴파일 시간 단축 과제로 넘긴다.

#### 40.5f LFV2 세부(개정 406, 구현 기록 개정 407)

근거(UE 5.8): S/VolumetricFog.usf:184–283(`MaterialSetupCS`의 `USE_LOCAL_FOG_VOLUMES` 구간), S/LocalFogVolumes/LocalFogVolumeCommon.ush:355–383(`GetLFVInstanceContribution` 볼륨 구간 제외), R/LocalFogVolumeRendering.cpp:30–40·94–97·134–141(CVar·조건), R/DeferredShadingRenderer.cpp:2276–2282·3823–3833(fog pass 합성 조건), R/VolumetricFog.cpp:1462(`VolumetricFogMaxDistance`), R/SceneCore.cpp:430(시작 + 거리).

- **켜는 조건.** view에 지역 안개 볼륨이 하나 이상 있고, 그 view에서 볼륨 안개를 그리고, `render.local_fog_volume.render_into_volumetric_fog`(1)가 켜져 있어야 한다(UE `ShouldRenderLocalFogVolumeInVolumetricFog`). 이 조건을 "LFV 볼륨 주입"이라 부른다.
- **fog pass 합성 순서(LFV1 주의 정정).** UE도 볼륨 주입이면 지역 안개를 height fog pass 안에서 합성한다(`bFogComposeLocalFogVolumes` = 볼륨 주입 && 볼륨 안개, 또는 fog pass 합성 CVar). 순서는 HeightFog → LFV → VF로 Rocks LFV1과 같다. 그래서 LFV1 절의 "UE splat은 볼륨 안개 위에 LFV를 얹는다"는 볼륨 주입이 꺼진 경우에만 맞다. 볼륨 주입이 켜지면 Rocks와 UE의 합성 순서가 같다.
- **CVar.**
  - `render.local_fog_volume.render_into_volumetric_fog`(1, 0/1 — UE `r.LocalFogVolume.RenderIntoVolumetricFog`).
  - `render.local_fog_volume.max_density_into_volumetric_fog`(0.01, ≥ 0 — UE `r.LocalFogVolume.MaxDensityIntoVolumetricFog`, 음수는 0으로 자른다).
- **프레임 데이터.** 머리를 float4 다섯으로 늘린다(`LocalFogVolumeHeaderFloat4Count` 5). 다섯째는 (볼륨 주입 1/0, 최대 밀도, 세로 tile 수, 0)이다. MaterialSetup이 tile 좌표를 [0, tile 수 − 1]로 자르려면 세로 수가 필요하다. 볼륨 값·tile 목록 upload는 볼륨 안개 pass 앞으로 옮긴다. 같은 그래프 buffer를 MaterialSetup CS와 fog pass PS가 읽는다(view마다 한 번). 볼륨 안개는 켜져 있고 height fog가 없는 view도 볼륨 주입이 있으면 upload한다.
- **MaterialSetup voxel화(UE 식 그대로).** 볼륨 주입이면 froxel마다 height fog 매질에 지역 안개 매질을 더한다.
  - 위치: 깊이 제약을 적용한 셀 offset(jitter 없음 — 지금 MaterialSetup과 같다)의 translated world 위치 P를 쓴다. 앞·뒤 거리는 같은 xy offset에서 z offset 0·1인 위치까지의 카메라 거리다.
  - 뒤 거리 ≤ 전역 시작 거리면 건너뛴다. tile은 P를 view 사각형 픽셀로 투영해 `tile 픽셀 크기`로 나누고 [0, tile 수 − 1]로 자른다.
  - tile 목록의 볼륨마다:
    - 시작 = max(전역 시작 거리, 볼륨 시작 거리). 뒤 거리 < 시작이면 건너뛴다.
    - 앞 거리 < 시작 < 뒤 거리면 부드러운 배율 s = (뒤 − 시작)/max(1e-4, 뒤 − 앞), 아니면 1이다.
    - 단위 구 위치 u = R⁻¹(P − c)/반경, fade = saturate(1 − |u|)다.
    - 높이 소멸 = fade ≤ 0이면 0, 아니면 σh·exp(−falloff·(u.z − offset))다. 반경 소멸 = fade ≤ 0이면 0, 아니면 σr·fade^0.82다(UE 보정 지수 — 상수 `LocalFogVolumeFroxelRadialExponent`).
    - 합친 소멸 = max(0, −ln(A − A·B + B)), A = exp(−높이), B = exp(−반경)이다. × 0.01(1/m → 1/cm)이다. min(최대 밀도, ·) × s다.
    - 산란 += 소멸 × albedo, 소멸 += 소멸이다. 발광은 `render.volumetric_fog.emissive`가 켜져 있을 때만 += 소멸 × 볼륨 발광이다(UE `USE_EMISSIVE`).
  - UE는 쓰지 않는 `FogInstanceSoftDensityScale`도 계산한다. Rocks는 두지 않는다(결과 같음).
- **해석 평가의 볼륨 구간 제외.** fog pass의 `LocalFogVolumeContribution`이 제외 거리를 인자로 받는다. 볼륨 주입이면 그 값은 볼륨 안개 제외 거리(`VolumetricFogExcludeDistance` — 볼륨 원평면 거리 ÷ cos)다. 아니면 0이다.
  - 구간은 시작·깊이로 자른 뒤 max(구간, 제외 거리/반경)로 민다(UE와 같은 순서 — 깊이가 제외 거리보다 가까우면 길이 0).
  - UE는 cos ≤ 1e-4면 제외 거리를 0으로 둔다. Rocks 볼륨 안개 제외 함수는 cos ≤ 0이면 0이다. 해석 height fog와 같은 함수를 쓰려고 그대로 둔다(주의 — 화면 가장자리 90°에 가까운 광선만 다르다).
  - 투명 물체에는 여전히 해석 LFV를 적용하지 않는다(LFV1과 같다). 투명 물체가 받는 볼륨 안개에는 지역 안개가 들어간다(UE와 같다).
- **CPU 참조.**
  - `EvaluateLocalFogVolume`(·`EvaluateLocalFogVolumes`)에 제외 거리 인자를 더한다.
  - `LocalFogVolumeFroxelMedium(view, P, 앞 거리, 뒤 거리, 최대 밀도, 발광 켬)`이 froxel 하나의 (산란, 소멸, 발광) 합을 셰이더와 같은 식(fp64)으로 계산한다. tile은 쓰지 않고 목록 전체를 본다(셰이더는 tile 목록이 컬링한 결과라 같은 값이다).
  - `VolumetricFogColumnInputs`에 `const LocalFogVolumeView* localFogVolumes`(없으면 null)와 최대 밀도를 더한다. `EvaluateVolumetricFogColumn`이 slice마다 height fog 매질에 위 매질을 더한다.
- **시험.**
  - 단위(Renderer):
    - 머리 다섯째 칸(볼륨 주입·최대 밀도·세로 tile 수).
    - froxel 매질: 구 중심(fade 1)은 해석 값, 구 밖은 0, 최대 밀도로 잘림, 뒤 거리 < 시작이면 0, 앞 < 시작 < 뒤면 부드러운 배율, 발광 끔이면 발광 0.
    - 제외 거리: 볼륨 전체가 제외 구간 안이면 (0, 1), 일부면 남은 구간의 해석 값과 같다.
    - 볼륨 안개 열: 지역 안개만 있는 균일 열이 slice 적분 손계산과 같다.
  - Sandbox 장면 LF에 볼륨 안개 run 셋을 더한다(형식 넷). 볼륨 안개 거리는 볼륨 A·B가 볼륨 원평면 안에 들어오게 둔다.
    - (7) 볼륨 안개 켬, 지역 안개 없음: 기준이다.
    - (8) 볼륨 안개 켬, 볼륨 주입 켬: 볼륨 A 중심 픽셀이 CPU 열 참조(지역 안개 매질 포함)와 같다(장면 Y와 같은 허용치). 볼륨 밖 tile 픽셀은 (7)과 같다(±1 — 볼륨 바깥 froxel은 매질이 같다).
    - (9) `max_density_into_volumetric_fog` 0: 볼륨 A가 볼륨 구간 안이라 해석 평가도 빠진다. 화면이 (7)과 같다(±1).
    - (10) `render_into_volumetric_fog` 0: 볼륨 A 중심 픽셀이 CPU(해석 LFV를 볼륨 안개 위에 합성 — 개정 449, 그 전에는 아래)와 같고 (8)과 다르다.
- **UE와 다른 점(주의).** 제외 거리 cos 문턱(위)만 다르다. 인스턴스 값 fp32는 LFV1과 같다.
- **구현 기록(개정 407, push cc0028802).**
  - 셰이더: `Fog/LocalFogVolumeCommon.rsh`에 `LocalFogVolumeInVolumetricFog`·`LocalFogVolumeFroxelMedium`을 더했다. `LocalFogVolumeContribution`이 볼륨 안개 제외 거리를 인자로 받는다(머리 4.x가 0이면 쓰지 않는다). `VolumetricFog.rsf` MaterialSetup이 주입이면 매질을 더한다. 볼륨 안개 파라미터 구조체에 `localFogVolumeData`·`localFogVolumeTiles`를 더했고 MaterialSetup만 묶는다.
  - CPU: `EvaluateLocalFogVolumeFroxelMedium`, `EvaluateLocalFogVolume(s)`의 제외 거리 인자(기본 0), `VolumetricFogColumnInputs::localFogVolumes`다. 주입 여부·최대 밀도·볼륨 안개 발광 켬은 렌더러가 view 판정 뒤 `LocalFogVolumeView`에 채운다.
  - 단위 시험: `Renderer_LocalFogVolumeExcludesVolumetricFogRange`, `Renderer_LocalFogVolumeFroxelMedium`, `VolumetricFog_LocalFogVolumeColumnMatchesAnalytic`, 머리 다섯째 칸(`Renderer_LocalFogVolumePacksData`). 높이 소멸이 0이면 froxel 매질도 0이다(coverage 곱 — 해석 평가와 같다).
  - **스펙 정정 — 장면 LF (10).** 주입 경로와 해석 경로는 같은 매질을 다르게 적분해 값이 가깝다(A 픽셀 차이 약 1.3%). 그래서 "(8)과 다르다"를 허용 오차로 판정할 수 없다. 두 경로 차이가 CPU가 예측한 차이와 부호가 같고 크기가 그 반 안인지 본다(우선순위 run과 같은 방식). 주입 run이 지역 안개 없는 run (7)보다 밝은지도 본다.
  - 장면 LF 볼륨 안개 run은 시간 재투영을 끈 한 프레임이다. A 표본 픽셀은 froxel 중심 바로 옆(55, 135)이고, CPU는 적용 셰이더 xy 삼선형처럼 이웃 froxel 넷의 중심 광선 열을 섞는다(허용 오차 5% — 장면 Y와 같다). 볼륨에서 먼 픽셀은 tile과 이웃 tile 여덟이 모두 비어 있는 것만 본다.
  - 형식 넷 PASS(D3D12·D3D11·GL ES·Vulkan software): 볼륨 주입 A 픽셀 0.2068(CPU 0.2071), 주입 끔 0.2094(CPU 0.2098), 지역 안개 없는 run 0.0954, 볼륨에서 먼 픽셀 15360개가 지역 안개 없는 run과 같음. 기존 장면 LF 값은 그대로다.

#### 40.5g LS1 세부(개정 408, 구현 기록 개정 409)

근거(UE 5.8): R/LightShaftRendering.cpp:18–75(CVar), :77–123(화면 위치·켜는 조건), :143–188(`GetLightShaftParameters`), :300–412(다운샘플·TAA·방사 흐림·설정 pass), :414–506(가림), :508–660(bloom), S/LightShaftShader.usf(전체), S/HeightFogPixelShader.usf:186–189(가림 적용), R/DeferredShadingRenderer.cpp:3722–3731·4092–4096(프레임 위치), E/Classes/Components/DirectionalLightComponent.h:28–49·E/Private/Components/DirectionalLightComponent.cpp:431–442·1033–1034(가림 속성·광원 위치), E/Classes/Components/LightComponent.h:245–265·E/Private/Components/LightComponent.cpp:492–495(bloom 속성).

- **광원 속성(World — CM).**
  - `DirectionalLightComponent`: `enableLightShaftOcclusion`(거짓), `occlusionMaskDarkness`(0.05, [0, 1]), `occlusionDepthRange`(100000 cm, ≥ 0 — UE UI 0–500000), `lightShaftOverrideDirection`(0 벡터 — 0이면 광원 방향을 쓴다)다.
  - `LightComponent`(UE와 같은 자리 — 지금은 directional만 읽는다): `enableLightShaftBloom`(거짓), `bloomScale`(0.2, ≥ 0 — UI 0–10), `bloomThreshold`(0, ≥ 0 — UI 0–4), `bloomMaxBrightness`(100, ≥ 0 — UI 0–100), `bloomTint`(흰색, sRGB 8 bit — 렌더 데이터는 선형으로 바꾼다, UE `FLinearColor(FColor)`)다.
  - setter는 UE `Set*`와 같다. 새 반사 필드는 stable ID를 등록한다.
- **렌더 데이터.** `RenderLightDesc`에 같은 값을 둔다(directional만 의미가 있다): 가림 켬·어둡기·깊이 범위, 광원 축 방향(world 단위 벡터 — 덮어쓰기가 없으면 광원 쪽 방향), bloom 켬·배율·문턱·최대 밝기·tint(선형)다. 게임 lane의 광원 읽기가 채운다.
- **CVar(UE 기본값).** `render.light_shaft.quality`(1, 0/1 — UE `r.LightShaftQuality`), `.allow_taa`(1 — `r.LightShaftAllowTAA`, LS1c), `.downsample_factor`(2, [1, 8]), `.blur_passes`(3, [0, 16] — UE는 상한 없음, 주의), `.first_pass_distance`(0.1, [0, 1])다. 흐림 표본 수 12는 셰이더 상수다(UE `r.LightShaftNumSamples`는 읽기 전용 — 셰이더 define). `r.LightShaftRenderToSeparateTranslucency`(0)는 두지 않는다(주의 — 장면 색에 더한다).
- **켜는 조건.** 설정이 켜져 있고 view에 조명이 있으며(Unlit·Wireframe 등은 끈다 — UE Lighting show flag), directional 광원이고, 광원 화면 위치의 w > 0이다(광원이 카메라 앞).
  - 광원 위치는 카메라 + 광원 축 방향 × 2097152 cm(UE `WORLD_MAX`)이다. 화면 위치는 view의 world → clip 행렬로 구한다. 광선 축 TAA(LS1c)를 쓰는 view는 jitter 없는 행렬, 아니면 jitter 포함 행렬(UE `View.WorldToScreen`)이다.
  - UE는 늘 jitter 포함이다. 광선 축 TAA의 결과는 jitter가 빠진 자리에 있으므로 원점만 jitter를 따라가면 둘이 최대 반 픽셀 어긋난다. 방사 흐림은 그 어긋남을 (빛무리 반지름 ÷ 해 원반 반지름)배로 키워, 해 둘레 빛무리가 프레임마다 몇 픽셀씩 튄다(개정 642, 2026-12-23 — SkyCarrier 데모 1280 × 720에서 이웃 프레임 사이 최대 7 픽셀을 쟀다).
- **자원.** 다운샘플 크기 = ceil(view 크기 / downsample_factor)다. 형식은 RG11B10Ufloat다(UE `PF_FloatRGB`). 가림 결과 없음은 1×1 흰색이다(UE `GetWhiteDummy`).
- **셰이더(UE 식 — `Lighting/LightShaft.rsf`, 다운샘플 표본만 다르다).**
  - 다운샘플 표본은 출력 texel 중심(장면 좌표 uv × 장면 크기)을 둘러싼 장면 texel 넷이고 bilinear 가중으로 섞는다(개정 642). 배율 2·짝수 크기면 넷의 평균이고, 다른 배율·홀수 크기에서도 무게중심이 texel 중심이다. 가림 mask·bloom(거리 mask 포함)을 표본마다 구해 섞고, edge·원점 mask는 texel 중심에서 한 번 곱한다. UE는 점 표본 하나다. 배율이 짝수면 texel 중심이 장면 texel 경계라 표본 하나는 늘 한쪽으로 장면 반 픽셀 치우치고, 방사 흐림이 그것을 키워 빛무리가 해에서 약 10 픽셀 어긋난다(2026-12-23 모의 계산 — 넷이면 약 1.5 픽셀).
  - 매개변수: 흐림 원점(텍스처 공간 — UE `TextureSpaceBlurOrigin`), 종횡비와 역수, UV 최소·최대(bilinear 안전 — UE `UVViewportBilinearMin·Max`), (1/깊이 범위, bloom 배율, 1, 가림 어둡기), (tint, 문턱), 최대 밝기, 흐림 (표본 수, 첫 pass 거리, pass 번호)다.
  - 다운샘플(가림): 장면 view 깊이 d로 mask = saturate(d / 깊이 범위)다. edge = (1 − 8·u(1 − u)·v(1 − v))⁴(정규화 view UV)이고, 출력 x = max(mask, edge)다.
  - 다운샘플(bloom): 휘도 L = max(dot(C, (0.3, 0.59, 0.11)), 6.10352e-5), 조정 = clamp(L − 문턱, 0, 최대 밝기), bloom = 배율 × C / L × 조정 × 2다. 거리 mask = saturate((d − 0.5·범위) / 범위), 원점 mask = 1 − saturate(2·|원점 − uv·역종횡비|)다. 출력 rgb = bloom × tint × 거리 mask × (1 − edge) × 원점 mask²다. C는 pre-exposure가 곱해진 장면 색이다(UE와 같다).
  - 미리 흐림(bloom만, 개정 642 — UE에는 없다): 다운샘플 결과를 가로·세로 한 번씩 표준 편차 2 texel, 반지름 6 texel Gaussian(합 1, bilinear 짝 셋)으로 편다. 자리는 다운샘플 뒤, 광선 축 TAA 앞이다. 이유는 아래 "해 둘레 격자"다.
  - 방사 흐림(pass i): 배율 = (0.4 × 12)^i, 벡터 = (원점 − uv·역종횡비) × min(첫 pass 거리 × 배율, 1)이다. 12 표본(k/12 간격, UV 최소·최대로 자름)의 평균이다.
  - 가림 마무리: o = lerp(어둡기, 1, x²)를 lerp(o, 1, saturate(0.2·|원점 − uv·역종횡비|))로 원점에서 멀수록 1로 보낸다.
  - bloom 적용: 흐린 결과를 view 사각형에 그려 장면 색 rgb에 더한다(혼합 One·One, 알파 쓰지 않음 — UE `CW_RGB`).
- **해 둘레 격자(개정 642, 2026-12-23 — SkyCarrier 데모에서 원인을 확정함).**
  - 증상: 해 둘레 빛무리가 네모 격자(render 픽셀 24개 간격)로 보이고, 카메라가 돌면 그 격자가 해의 반대쪽으로 해보다 약 11배 빨리 미끄러져 해가 울렁거린다. 격자 간격은 화면 비율(screen percentage)에 따라 render 픽셀 기준으로 그대로다.
  - 원인: 해 원반은 절반 해상도 다운샘플에서 3 texel쯤이다. 방사 흐림 세 pass(거리 0.1·0.48·1)는 원점 쪽으로 12 표본씩 모아 원점 근처 영상을 약 12배로 키운다. 그래서 다운샘플 texel 하나(2 픽셀)가 24 픽셀 네모가 된다. 해가 texel 안에서 조금만 움직여도 그 네모들의 밝기가 바뀐다. UE도 식이 같아 작고 밝은 광원에서 같은 결함이 있다.
  - 고침: 위 미리 흐림이다. texel보다 넓게 펴면 키워도 격자가 남지 않는다. 모의 계산으로 해가 texel 안에서 움직일 때 같은 거리의 빛무리 밝기 편차는 최대 57% → 1.6%다. 대신 빛무리 봉우리가 낮아지고 조금 넓어진다.
  - 잰 값(데모 투어 72초부터, 1280×720, 2프레임 간격 표본 11개 창의 이차 추세를 뺀 빛무리 가장자리 표준 편차 — 밝기 180 오른쪽·왼쪽, 140 오른쪽·왼쪽): 고치기 전 0.71·1.21·1.88·2.46 픽셀(159 표본) → 고친 뒤 0.25·0.32·0.38·0.72 픽셀(290 표본). bloom fast blur 제거와 TAA 하늘 가중만으로는 0.62·0.83·1.59·3.01로 거의 줄지 않았다. `--fixed-frame-delta`로 재면 컴퓨터가 바빠도 값이 같다. 표본 창보다 긴 추세를 한꺼번에 빼면 카메라가 돌며 빛무리가 커지는 변화와 가림이 섞여 틀린 값이 나온다.
  - 단위 시험 `Renderer_LightShaftHaloIsSteady`가 미리 흐림이 없을 때 20% 넘게, 있을 때 5% 미만으로 흔들리는지 본다.
  - 찾는 법: 중간 pass를 의심할 때는 최종 화면을 모형으로 맞추지 말고, 셰이더에서 화면 띠마다 pass 하나씩을 0에 가깝게 곱해(1e-12 — 0이면 자원 slot이 사라져 pass가 깨진다) 띠에서 무엇이 사라지는지 본다. 셰이더만 바꾸므로 쿠킹 한 번이면 된다.
- **설정 전달(개정 642).** `LightShaftSettingsFromCVars()`는 시험 밖에서 부르는 곳이 없어 `render.light_shaft.*`를 바꿔도 화면이 그대로였다(그래서 "광선 축을 껐는데도 격자가 남는다"는 틀린 판정이 나왔다). 단위 시험 `Renderer_LightShaftSettingsReachViews`가 설정이 view 결과까지 가는지 본다. 설정은 그 밖의 실행 중 설정과 함께 온다(`RendererSystemSettings::lightShaft` — 53.1절 FU1).
- **프레임 위치(두 경로 같음).**
  - 가림은 조명 뒤, 안개 pass 앞이다(UE `RenderLightShaftOcclusion`). 장면의 directional 중 가림 켬인 광원마다 view에 그린다. 여럿이면 광원 순서상 마지막이 남는다(UE와 같다 — 출력 하나를 덮어쓴다).
  - 안개 pass가 가림 텍스처를 view UV(UV 최소·최대로 자름)로 bilinear 표본해 안개 내산란 rgb에 곱한다. 볼륨 안개 결합(주입한 지역 안개 포함) 뒤, 주입하지 않는 지역 안개 앞, 노출 전이다(UE HeightFogPixelShader 순서 — 독립 LFV pass는 가림을 쓰지 않는다, 40.5e절 개정 449).
  - bloom은 투명 합성 뒤, 후처리 앞에 광원마다 더한다(UE `RenderLightShaftBloom`).
  - 가림은 MSAA면 resolve된 깊이를, bloom은 resolve된 장면 색을 읽는다.
- **CPU 참조(`Renderer/LightShaft.h`).** 매개변수 계산(`ComputeLightShaftParameters` — 흐림 원점·종횡비·UV 범위·광원 화면 위치 w)과 pass 다섯(다운샘플 둘·미리 흐림·방사 흐림·가림 마무리)을 작은 영상에 셰이더와 같은 식(fp64, bilinear 표본 포함)으로 돌린다.
- **나눔.**
  - LS1a: 광원 속성·렌더 데이터·광원 읽기·CVar·CPU 참조·단위 시험이다.
  - LS1b: 셰이더·pass·안개 적용·bloom 가산·장면 LS(형식 넷)다.
  - LS1c: 광선 축 TAA(UE `ETAAPassConfig::LightShaft` — 가림은 view 하나, bloom은 광원마다 history)다. 그 전에는 TAA view에서도 흐림만 한다(주의 — 깜빡임이 UE보다 많을 수 있다).
- **시험.**
  - 단위(World·WorldIntegration): 속성 기본값·setter 범위, 광원 읽기(tint 선형 변환, 덮어쓰기 방향 0이면 광원 방향).
  - 단위(Renderer): 화면 위치(광원이 화면 가운데·뒤쪽이면 w ≤ 0), 다운샘플 식(edge·거리·원점 mask 한 점씩), 방사 흐림(원점 쪽 상수 영상은 그대로, 한 점 영상의 흐림 꼬리 방향), 가림 마무리(원점 근처 x 0 → 어둡기, 원점에서 멀면 1).
  - Sandbox 장면 LS(형식 넷): 카메라 앞쪽 위에 낮은 해(directional, 광원 축이 화면 안), 상자 하나가 해를 가린다, 균일 height fog, 회색 하늘 대신 장면 색 0.
    - (1) 가림·bloom 끔 run은 LS1 이전과 byte 같다.
    - (2) 가림 켬: 가림 텍스처 readback이 CPU 참조(같은 깊이 readback으로 pass 넷)와 같다(허용 오차 — RG11B10). 상자 뒤 안개 픽셀 = 가림 끔 run 안개 × 가림 값이다.
    - (3) bloom 켬: 더해진 색(bloom run − 끔 run)이 CPU 참조(끔 run 장면 색 readback으로 다운샘플·미리 흐림·방사 흐림)와 같다. 이 run의 bloom 배율은 4다(개정 642). 기본 0.2면 bloom 전체(0.0147)가 절대 허용 오차(0.003)의 몇 배뿐이라 GPU가 미리 흐림을 빼먹어도 통과한다. 미리 흐림이 없는 CPU 참조와는 불일치가 한도를 넘는지도 본다.
    - (4) 광원이 카메라 뒤인 run과 `render.light_shaft.quality` 0 run은 (1)과 같다.
    - (5) Unlit 보기 모드 run은 가림·bloom이 없다.
- **구현 기록(개정 409 — LS1a push 4f53a9f83, LS1b push e4863f756).**
  - LS1a: 광원 속성(LightComponent bloom 다섯·DirectionalLightComponent 가림 넷 — stable ID 등록), `RenderLightDesc`, 광원 읽기, CVar 다섯, CPU 참조(`Renderer/LightShaft.h`)와 단위 시험이다.
  - **렌더 데이터 정정.** `RenderLightDesc`에는 덮어쓰기 방향만 둔다(`lightShaftOverrideToLight` — 0 벡터면 없음). 광원 회전은 `RenderLightTransform`이 direction만 바꾸므로, 광원 방향을 복사해 두면 회전 뒤 값이 낡는다. 렌더러가 `LightShaftToLight`로 매번 고른다.
  - **setter.** Rocks 규칙대로 범위 밖 값은 거부한다(UE `Set*`는 편집 범위만 둔다). 가림 깊이 범위는 0 이하도 거부한다(셰이더가 역수를 쓴다).
  - **형식 정정.** 결과 텍스처는 RG11B10Ufloat 대신 RGBA16Float다. GL ES는 RG11B10 렌더 타깃을 보장하지 않는다(형식 넷이 같은 형식을 쓴다).
  - **표본.** 다운샘플 pass는 장면 깊이·색을 Load(점 표본)로 읽는다(UE 점 샘플러와 같다). 흐림·마무리·적용은 bilinear clamp다. 안개 pass는 가림 텍스처 크기를 `GetDimensions`로 읽어 view UV를 반 texel 안쪽으로 자른다(상수를 더 두지 않는다).
  - 셰이더는 `Lighting/LightShaft.rsf`의 PS 다섯이다(엔진 타입 LightShaftDownsampleOcclusion·DownsampleBloom·Blur·FinishOcclusion·ApplyPixel, draw 상수 `LightShaftConstants` 112 byte). 그래프 쪽은 `Renderer/LightShaftGpu.h`다. capture view(sky·반사)는 가림·bloom을 그리지 않는다. bloom은 MSAA 색 resolve 뒤 1표본 장면 색에 더한다.
  - 장면 LS(`MaterialSceneLightShaft`)는 run 여섯이다: 끔, 가림, bloom, 덮어쓰기 카메라 뒤, 설정 끔, Unlit. CPU 참조는 상자 해석 깊이(하늘은 무한)와 끔 run 장면 색으로 pass를 돌리고, 하늘 픽셀 전체(가림)·모든 픽셀(bloom)을 대조한다(허용 불일치 1%).
  - 형식 넷 PASS(D3D12·D3D11·GL ES·Vulkan software): 장면 LS 하늘 픽셀 63220개 — 가림 불일치 0(가장 어두운 가림 0.0737), bloom 불일치 0(최대 가산 0.0147), 덮어쓰기 카메라 뒤·설정 끔 run은 끔 run과 byte 같음.

#### 40.5h LS1c 세부(개정 410, 구현 기록 개정 411)

근거(UE 5.8): S/TemporalAA.usf:129–135(`TAA_PASS_CONFIG` 4 — LightShaft), :286–349(기본값: `AA_DYNAMIC` 0, `AA_SAMPLES` 5), :2249–2290(섞기 — `AA_LERP`면 1/64 고정, cut이면 1), :2360–2364(`AA_LOWER_RESOLUTION`), R/LightShaftRendering.cpp:323–339(`AddTemporalAAPass` 조건), :470–476(가림 history — view마다 하나), :585–600(bloom history — 광원 component id마다), :662–683(`TrimHistoryRenderTargets` — 장면에 없는 광원의 history를 버림).

- **조건.** view 안티에일리어싱이 TAA이고(UE `IsTemporalAccumulationBasedMethod`), `render.light_shaft.allow_taa`가 켜져 있으며, capture view가 아니어야 한다. 그 밖의 view는 LS1b와 같다(흐림만).
- **자리.** 다운샘플 pass 뒤, 방사 흐림 앞이다(UE `AddLightShaftSetupPass` 순서). bloom은 다운샘플과 TAA 사이에 미리 흐림이 있다(40.5g절, 개정 642).
- **셰이더.** `PostProcess/PostTemporalAA.rsf`에 진입점 `PostTemporalAALightShaftCompute`(엔진 타입 같은 이름)를 더한다. UE config 4와 같다:
  - 출력 = 입력 = 다운샘플 텍스처 크기다(`AA_LOWER_RESOLUTION` — 출력 UV는 다운샘플 view UV, 최대 UV로 자른다).
  - 현재 값은 + 모양 다섯 표본의 Gaussian 필터(`AA_FILTERED`, `AA_SAMPLES` 5)이고, history는 YCoCg 이웃 최소·최대로 자른다(`AA_YCOCG`).
  - velocity 텍스처는 읽지 않는다(`AA_DYNAMIC` 0 — 셰이더 `TemporalFlagNoVelocity` 경로). history UV는 장면 깊이(view UV로 읽음)와 clip → 이전 clip 행렬로 구한다.
  - 섞기는 1/64 고정이다(`AA_LERP` 64). history가 없거나 cut이면 1(현재 값)이다. history 노출 비 보정(`TemporalFlagExposure`)은 쓰지 않는다(Rocks 결정 — 광선 축 값은 장면 색의 pre-exposure를 그대로 따른다, 노출이 바뀌는 프레임은 1/64 섞기로 늦게 따라간다, 주의).
  - history 형식은 결과와 같은 RGBA16Float다(UE `HISTORY_PAYLOAD_RGB_OPACITY` — 알파는 쓰지 않는다).
- **history.** 가림은 view마다 하나, bloom은 (view, 광원 id)마다 하나다. TAA 결과를 그래프에서 export해 다음 프레임 같은 view(와 광원)가 import한다(볼륨 안개 history와 같은 틀). 다음이면 쓰지 않는다(섞기 1): view history reset(cut·큰 카메라 이동), 다운샘플 크기가 바뀜, 그 광원의 history가 없음. 장면에서 빠진 광원·그리지 않은 view의 history는 다음 프레임에 놓는다(UE `TrimHistoryRenderTargets`).
- **CPU 참조.** `LightShaftTemporalBlend(현재 필터 값, history, 이웃 최소·최대(YCoCg), cut)`이 셰이더와 같은 식을 한 texel에 계산한다(단위 시험 기준).
- **시험.**
  - 단위(Renderer): 섞기 1/64·cut 1·클램프(이웃 밖 history는 경계로), YCoCg 왕복.
  - Sandbox 장면 LS에 TAA run 셋을 더한다(형식 넷, 정지 카메라, 프레임 셋):
    - (6) TAA·가림·bloom 켬: 첫 프레임은 history가 없어 쓴 history 수 0, 둘째·셋째 프레임은 2(가림 하나, bloom 하나)다. 셋째 프레임 하늘 픽셀이 LS1b CPU 참조(TAA 없음)와 넓은 허용 오차(상대 5%) 안이다(정지 장면이라 필터 값이 수렴한다).
    - (7) `allow_taa` 0: 쓴 history 수 0이고, 셋째 프레임이 TAA 없는 경로와 같다(LS1b 판정 그대로).
    - (8) 둘째 프레임을 cut으로 그린다: 그 프레임은 쓴 history 수 0이다.
- **구현 기록(개정 411, push 667364368).**
  - 셰이더는 `PostTemporalAA.rsf`의 `TemporalAALightShaftPixel`(진입점 `PostTemporalAALightShaftCompute`)이다. 기존 Main 경로와 함수를 나눴다(config 4는 HDR 가중·bicubic history·depth cross·antighost·양자화가 없다). 후처리 사슬이 파이프라인을 연다(`PostChainShaders::temporalLightShaft` — velocity·노출 slot은 묶지 않는다).
  - **사슬을 먼저 연다.** 후처리 사슬은 첫 후처리에서 늦게 열리므로, 광선 축 TAA가 필요한 view는 그 자리에서 사슬을 연다. 첫 구현은 첫 프레임에 TAA를 건너뛰어 둘째 프레임 history가 없었다(장면 LS 0/0/2로 드러남).
  - **history 열쇠.** (view, 광원 id, bloom 여부)다. 같은 광원이 가림과 bloom을 다 켜면 history가 둘이다. 광원 id는 `LightShaftParameters::light`에 둔다.
  - jitter는 view jitter × (다운샘플 크기 ÷ render 크기)다(다운샘플 texel 단위). history 노출 비 보정은 하지 않는다(스펙대로).
  - **시험 정정 — 장면 LS TAA run.** 스펙의 (6)–(8)을 run 넷으로 나눴다: 가림·bloom(history 0/2/2), 가림만(0/1/1 — CPU 참조 대조), `allow_taa` 0(가림만, 0/0/0 — CPU 대조), 둘째 프레임 cut(가림·bloom, 0/0/2). 가림·bloom을 같이 켠 run은 bloom 입력이 가려진 장면 색이라 CPU 대조를 가림만 run에서 한다(허용 상대 5%, 불일치 2%).
  - 형식 넷 PASS(D3D12·D3D11·GL ES·Vulkan software): TAA run history 0/2/2·cut 0/0/2, TAA 가림 run 불일치 0, allow_taa 끔 run 102–103(허용 1264), LS1b 값 그대로.
#### 40.5i VF5 세부(개정 412, 구현 기록 개정 413)

근거(UE 5.8): R/VolumetricFogVoxelization.cpp:30–45(GS·VS layer 지원, pass당 slice 수), :640–687(`VoxelizeVolumePrimitive` — MD_Volume만, 사각형 메시로 덮어씀, 경계 구로 near·far slice), :700–790(`VoxelizeFogVolumePrimitives` — 볼륨 안개 view의 MD_Volume 메시), S/VolumetricFogVoxelization.usf:29–63(extinction·emissive·albedo 표본, 0–65000 자름), :102–200(slice마다 카메라를 향한 사각형 — `FrameJitterOffset0.z` slice 깊이), :260–290(`ComputeVolumeShapeMasking` — 구·물체 상자), :295–345(`VoxelizePS` — VBufferA (산란, 소멸)·VBufferB 발광 가산), MaterialSystem 10절 `SurfaceVolumetricFogCloud`(Volume 영역 출력 albedo·extinction·emissive·AO).

- **대상.** 볼륨 안개를 그리는 view에서, 보이는 인스턴스 중 섹션 머티리얼 영역이 Volume인 것이다(UE MD_Volume). 메시 정점은 쓰지 않는다. UE `bOverrideWithQuadMesh`처럼 카메라를 향한 사각형으로 그리고, 물체 상자 모드(UE `OBJECT_BOX_MODE`)로 로컬 경계 상자 밖을 가린다. 파티클 구 모드는 파티클이 들어올 때 덧붙인다(주의).
- **slice 범위.** 인스턴스 경계 구(world 경계의 중심·반경)의 view 깊이 ± 반경을 Z slice로 바꿔 [0, 격자 z − 1]로 자른다(UE와 같다 — 보수적).
- **그리기(Rocks — GS·VS layer 없이).** GLES에 geometry shader가 없고 VS layer 출력도 형식 넷 공통이 아니다. 그래서 slice를 2D atlas의 tile로 펼친다:
  - atlas는 RGBA16Float 두 장(A: (산란, 소멸), B: 발광)이다. tile 하나 = 격자 x × y이고, tile은 slice 번호 순으로 가로로 놓는다(가로 tile 수 = floor(atlas 최대 폭 ÷ 격자 x)). atlas 크기는 격자 z개가 들어가는 최소 행 수다.
  - 인스턴스 하나 = instanced draw 하나다(instance i = near slice + i). 엔진 VS `VolumetricFogVoxelizeVertex`가 정점 번호로 사각형 꼭짓점을 만든다. 사각형은 물체 상자 여덟 꼭짓점을 그 slice 깊이 평면에 투영한 화면 사각형(격자 셀 단위로 넓힘)이고, tile 안 위치로 옮긴 뒤 tile 경계로 자른다(사각형이라 자르기가 정확하다).
  - PS는 머티리얼 타입 `VolumetricFogVoxelizePixel`이다(Volume 영역 전용, 정점 입력 축 없음 — 광원 함수 atlas PS와 같은 틀). atlas 픽셀에서 slice·셀을 되돌려 셀 위치(jitter 없는 행렬, 셀 중심 — MaterialSetup과 같다)를 만들고, 그 위치로 머티리얼을 평가한다. 출력은 UE와 같다: 산란 = albedo × 소멸, (산란, 소멸) × 상자 mask, 발광 × mask다. 소멸·발광은 [0, 65000]으로 자른다. 혼합은 One·One 가산이다.
  - 해소 CS `VolumetricFogVoxelResolveCompute`가 atlas 두 장을 VBufferA·B에 더한다(MaterialSetup 뒤, LightScattering 앞 — UE 순서). 볼륨 머티리얼 인스턴스가 없으면 atlas·해소를 만들지 않는다.
- **머티리얼 쪽.** 머티리얼 컴파일러는 Volume 영역에 `VolumetricFogVoxelizePixel` 타입을 낸다(MaterialSystem 쪽 요청 — 이미 있는 Volume 출력 albedo·extinction·emissive를 쓴다). 쿠킹이 없으면 그 머티리얼은 voxel화하지 않고 Warning 한 번이다.
- **CVar.** 없다(UE `r.VolumetricFog.VoxelizationSlicesPerGSPass`는 GS용이라 두지 않는다).
- **시험.**
  - 단위(Renderer): slice 범위(경계 구 → near·far, 자르기), atlas 배치(tile 좌표 ↔ slice·셀 왕복), 화면 사각형(상자 투영 → 셀 단위 넓힘).
  - Sandbox 장면 VV(형식 넷): height fog 볼륨 안개 위에 상수 Volume 머티리얼(albedo·extinction·emissive 상수) 상자 하나. (1) 상자 안 열의 적분이 CPU 열 참조(slice마다 상자 안이면 상수 매질 더함)와 장면 Y 허용 오차 안이다. (2) 상자 밖 열은 볼륨 머티리얼 없는 run과 같다(±1). (3) 숨긴 상자는 효과가 없다.
- **나눔.** VF5a: 머티리얼 타입·CPU 몫(slice 범위·atlas 배치·사각형)과 단위 시험. VF5b: 셰이더·pass·장면 VV.
- **구현 기록(개정 413 — VF5a1 80a5a4685, VF5b push 63b329674).**
  - **스펙 정정 — 해소 CS 없음.** MaterialSetup이 atlas 둘을 Load해 매질에 더한다(RGBA16F 3D 볼륨 읽고 쓰기는 D3D11에서 선택 기능이라 피한다). voxel화는 MaterialSetup 앞이고, atlas가 없으면 1×1 검정을 묶어 셰이더가 크기로 건너뛴다.
  - **스펙 정정 — slice.** 인스턴스마다 instance 수 = 격자 z(모든 slice)로 그리고, VS가 경계 구 near·far slice 밖은 퇴화 사각형으로 낸다(instance = 묶음 인스턴스 번호 × 격자 z + slice). 상자 mask가 있어 UE(범위만 그림)와 결과가 같다. 화면 사각형은 slice마다가 아니라 인스턴스 상자 여덟 꼭짓점 투영 하나다(보수적 — mask가 자른다). slice 깊이는 셀 중심이다(UE는 jitter z — MaterialSetup과 맞춤, 주의).
  - atlas 배치는 격자만으로 정한다(최대 폭 4096 — `Shared/VolumetricFogVoxelizeLayout.h`, C++와 static_assert). 셀 위치 함수는 `Fog/VolumetricFogCell.rsh`로 옮겨 볼륨 안개 CS와 같이 쓴다.
  - **Volume 머티리얼을 그리게 한 곳 넷.** 메시 pass 항목 `MeshPass::VolumetricFogVoxelize`(RenderScene — 대체 없이 Own일 때만), 지원 판정(`RendererSupportsMaterial`), 묶음 완전 판정(`MaterialBundlePasses` — voxel화 PS), section 머티리얼 선택(`ChooseSectionMaterial` — Volume은 대체하지 않음). 넷 중 하나라도 빠지면 엔진 기본 머티리얼로 바뀌어 조용히 사라진다(장치 시험에서 차례로 드러남).
  - voxel화 pass는 GPU Scene buffer 넷(인스턴스 데이터·번호·skin·morph)을 pass 접근에 선언한다(VS·PS가 인스턴스를 읽는다 — 빠지면 자원 지도가 묶기를 거부한다). 묶기 실패 Error는 실패한 단계(공유 상수·장면 자원·머티리얼·draw 상수)를 남긴다.
  - **입자(개정 664).** Volume 머티리얼을 쓰는 sprite 입자는 입자마다 구 하나를 채우고, ribbon·mesh 입자는 물체 상자를 채운다([53.13d절](53-FollowupStages/53.13d-FU13d-VolumeMaterials.ko.md)). 같은 개정에서 PS의 화면 위치 값을 셀 중심의 화면 픽셀로 고치고 대기 광원 값을 공급했다(그 전에는 ViewportUV·PixelPosition이 atlas 좌표였다).
  - CPU 참조는 `VolumetricFogColumnInputs::volumeBoxes`(축 정렬 상수 상자)다. 시험 머티리얼 `M_VolumeConstant`(albedo (0.8, 0.6, 0.4), 소멸 0.002/cm, 발광 (0.002, 0, 0))를 TestContent에 더했다.
  - 형식 넷 PASS(D3D12·D3D11·GL ES·Vulkan software): 장면 VV 상자 열 0.7441(CPU 0.7436, 상자 없음 0.0898), 먼 픽셀 53215개 같음, 숨긴 상자 같음.
(그 뒤 단계는 구현 전에 덧붙인다.)
