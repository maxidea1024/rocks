# 렌더러(Renderer) 설계 — 52. 반투명 조명 볼륨 설계(TLV1–TLV7)

[목차](README.ko.md)

## 52. 반투명 조명 볼륨 설계(2026-12-21, 개정 555·558)

UE 5.8 반투명 조명 볼륨(translucency lighting volume — view를 따라가는 3D 텍스처 두 cascade에 광원·ambient 조명을 SH 두 band로 모아 두는 구조)을 Rocks에 세우는 설계다. 10장(투명·하늘·안개)이 "반투명 조명 볼륨은 후속"으로 남긴 자리이고, 51.4.6절 PP1f4(illuminance 노출)의 기반이다(PP1f4 계산 pass가 재구성 불가 픽셀의 illuminance를 이 볼륨에서 읽는다 — 기반을 먼저 만든다). 머티리얼 쪽 반투명 조명 방식(`TranslucencyLightingMode` — Volumetric NonDirectional·Directional·PerVertex 둘·Surface 둘, 기본 Volumetric NonDirectional)은 MaterialSchema에 이미 있지만 렌더러는 지금 모든 반투명을 픽셀마다 Forward 조명으로 평가한다(10.3절) — TLV6이 UE대로 방식별 평가를 들인다.

- 경로 약어: **R/** = `Engine/Source/Runtime/Renderer/Private`, **S/** = `Engine/Shaders/Private`(UE 5.8 로컬 클론).
- 순서(사용자 지시 "기반이 없으면 기반을 만든다"): TLV1–TLV7 → 51장 PP1f4 구현 → PP1f5. 각 단계의 구현 규칙은 착수 때 이 장에 더한다(스펙 먼저). 이번 개정은 범위·나눔·공통 규칙과 TLV1 구현 규칙이다.

### 52.0 진행 상태(단계가 바뀔 때마다 이 표를 고친다)

| 단계 | 상태 | commit | 남은 일 |
|---|---|---|---|
| TLV1 | 스펙(개정 555)·코드(개정 558) | 스펙 `acf514453`, 구현(개정 558 — 이 행을 고친 commit) | 빌드·단위 시험(`Renderer_TranslucencyLightingVolume`·`RendererSettings_TranslucencyLightingVolumeDefaultsAndRange`)·self-test d3d12(새 시험 반투명 조명 볼륨·장면 IM), 리뷰, 형식 넷 |
| TLV2–TLV7 | 시작 전 | — | 52.3절 차례 |

### 52.1 UE 근거와 범위

- 파일: R/`TranslucentLighting.cpp`(3400줄 — CVar `:72–250`, cascade 경계 `:271–373`, 텍스처·clear `:1243–1395`, 셰이더 파라미터 `:1397–1426`, ambient cubemap 주입 `:1428–1563`, 광원 주입 모음 `:1565–1704`, 광원 주입 `:1705–2104`, simple light `:2106–2211`, voxel 표지 `:2213–2254`·`:2894–3053`, 디버그 `:2255–2409`, 필터·temporal `:2411–2843`, 전체 `:3055–3140`, 시각화 `:3142–3279`), `TranslucentLighting.h`, `TranslucentLightingViewState.h`, R/`SceneRendering.cpp:1938–1955`·`:2417–2426`(view 상수), R/`DeferredShadingRenderer.cpp:2970–2975`·`:3448–3479`(clear·주입 자리), 셰이더 S/`TranslucencyVolumeCommon.ush`·`TranslucentLightInjectionShaders.usf`·`TranslucentLightingShaders.usf`·`TranslucencyVolumeInjectionCommon.ush`·`TranslucencyVolumeVisualize.usf`·`TranslucentShadowDepthShaders.usf`, 소비 S/`BasePassPixelShader.usf:203–399`·`:423–700`·`:1391–1450`·`:1612–1620`, S/`PostProcessEyeAdaptation.usf:398–482`.
- 데이터: cascade 둘(inner 0 — 카메라에서 `InnerDistance` 1500 cm까지, outer 1 — 1500–5000 cm), cascade마다 `Dim`³(64) RGBA16F 텍스처 둘 — ambient(SH L0 rgb + a = 방향 광원 기여 표지)·directional(SH L1 단색 벡터) — 와 Forward가 볼륨을 쓸 때(MegaLights) specular 방향 RGB10A2. 경계는 view 절두체 조각을 감싼 구(먼 꼭짓점 가중 10)를 voxel 크기 배수로 snap한 상자다.
- 프레임: 텍스처 만들기·clear(불투명 조명 앞, async compute 가능) → 광원 주입(Deferred 조명 뒤 — simple light, 그림자·light function 광원, batch 가능한 지역 광원은 light grid CS 한 번) → ambient cubemap 주입 → 필터(공간 blur 또는 temporal 누적) → 소비(반투명 base pass, illuminance 노출, 시각화).
- 범위 밖(이름 있는 의존): MegaLights 반투명 볼륨(`MegaLights::UseTranslucencyVolume` — Rocks에 MegaLights 없음; 들이는 단계가 specular 방향 텍스처·`TranslucencyLightingForwardUsingVolume`을 더한다), Lumen 반투명 GI 볼륨(Radia가 그 볼륨을 들일 때 소비자에 더한다), virtual shadow map 주입(Rocks VSM 없음), stereo view 공유(Rocks view는 텍스처를 각자 가진다 — 같은 결과).

### 52.2 Rocks 기반과 빈자리

- 있음: Deferred·Forward+ view, light grid(`LightGrid.h` — 지역 광원 목록), 그림자 atlas(CSM·spot·point — `ShadowSetup.h`), light function atlas, rect light atlas·LTC, light profile atlas, 이종 볼륨 그림자(HV6), 구름 그림자(VC4), 렌더 그래프 3D 텍스처·UAV(HV·VCT·안개가 쓴다), view state history(TAA 등).
- 없음: 3D 텍스처 slice로 그리는 layered 렌더 타깃(geometry shader·`SV_RenderTargetArrayIndex` — GLES 3.1에 없다), post 설정 ambient cubemap(UE `FPostProcessSettings::AmbientCubemap*`, Deferred `AmbientCubemap` 조명 pass), 반투명 self-shadow(Fourier opacity map — UE `TranslucentShadowDepthShaders.usf`·`bCastVolumetricTranslucentShadow`).
- 결정: 주입은 compute로 한다 — UE batch 경로(`FTranslucentLightingInjectBatchCS`)가 이미 CS이고, 광원 하나 PS 경로(slice마다 사각형 + 가산 blend)는 같은 식을 voxel마다 CS가 읽고 더해 쓰는 것으로 옮긴다(이름 있는 차이 — 결과 같음, layered 렌더 타깃이 없는 backend 때문). 같은 텍스처를 쓰는 주입 pass는 그래프 순서로 직렬이다.

### 52.3 나눔

1. **TLV1 — 볼륨 골격.** CVar 묶음(켜기·Dim·inner/outer 거리·MinFOV·FOV snap·perspective 적응·위치 고정 debug·위치 offset 반경), cascade 경계(view state), view 상수(cascade min·1 ÷ 크기·voxel 크기), 텍스처 넷 만들기·clear CS, 셰이더 파라미터 블록(끄면 검정 3D 1³ — UE `VolumetricBlack`), 표본 도우미(`TranslucencyVolumeCommon.rsh` — UV·cascade lerp·SH 재구성·NonDirectional·Directional). 소비자 없음(시험은 경계·상수·clear).
2. **TLV2 — 그림자 없는 광원 주입.** 광원 하나 주입 CS(directional·point·spot·rect — UE `TranslucentLightInjectionShaders.usf`의 감쇠·IES·rect 정확도 CVar), 광원 경계 voxel 범위, simple light, light grid batch CS(`r.TranslucencyLightingVolume.Batch`), 광원 채널·`DirectLighting` show flag.
3. **TLV3 — 그림자·light function 주입.** directional CSM 표본(`InjectDirectionalLightCSM`), 지역 광원 그림자 atlas, light function atlas, 이종 볼륨 그림자, 구름 그림자(UE 주입이 읽는 것만 — 근거 줄은 착수 때).
4. **TLV4 — ambient cubemap과 공간 필터.** post 설정 ambient cubemap(설정·Deferred ambient cubemap pass·TLV 주입 — 기반을 같이 만든다), 공간 blur(`r.TranslucencyLightingVolume.Blur`).
5. **TLV5 — temporal 누적·voxel 표지.** history(view state)·재투영(`SetReprojectionParameters`)·history 가중 둘, voxel 표지(`MarkVoxels` — 반투명 base pass가 읽는 voxel만 갱신).
6. **TLV6 — 반투명 머티리얼 소비.** Deferred view의 반투명 base pass가 `TranslucencyLightingMode`대로 평가: Volumetric NonDirectional·Directional·PerVertex 둘(정점에서 표본)·Surface TranslucencyVolume(볼륨 + 반사)·Surface ForwardShading(지금 Forward 조명), 위치 offset 반경(blue noise), self-shadow(Fourier opacity map — 기반 포함). Forward+ view는 UE forward shading처럼 지금 Forward 조명 그대로(UE `!FORWARD_SHADING` 조건).
7. **TLV7 — 시각화·debug.** voxel 구 시각화(`Visualize`·반경 배율·cascade 선택), debug 출력(`Debug`).

### 52.4 공통 규칙

- **CVar 이름.** `render.translucency_lighting_volume.*`(UE `r.TranslucencyLightingVolume.*`). UE의 clamp(`Dim` [4, 2048], 거리 ≥ 0)는 Rocks CVar 범위가 거부한다(이름 있는 규칙 — 다른 장과 같다). 렌더 lane에서 읽는다(post CVar와 같은 자리 — view 만들기에서 읽지 않는다, 51.4.6절 개정 549).
- **적용 view.** Deferred view만 볼륨을 만든다(UE `DeferredShadingRenderer`; UE forward shading 프로젝트의 반투명은 볼륨을 읽지 않는다 — Rocks Forward+ view와 같다). 볼륨을 끄거나 `DirectLighting` show flag가 꺼지거나 장치가 3D 텍스처 UAV를 못 쓰면 파라미터는 검정 텍스처다(UE `:3057`·`:1414–1422`).
- **좌표.** Rocks world 단위는 cm(UE와 같다). 셰이더 상수는 translated world(카메라 상대 — Rocks view 상수와 같은 기준)다.
- **형식.** ambient·directional RGBA16F(UE `PF_FloatRGBA`), specular 방향 RGB10A2(MegaLights 단계).

### 52.5 TLV1 구현 규칙(개정 555 — UE `TranslucentLighting.cpp:72–131`·`:197–207`·`:241–268`·`:271–373`·`:1214–1241`·`:1246–1395`·`:1397–1426`, `SceneRendering.cpp:1938–1955`·`:2417–2426`, `TranslucencyVolumeCommon.ush`, `TranslucentLightingViewState.h`).

- **CVar.** `render.translucency_lighting_volume`(0·1, 1), `.dim`(int, 64, [4, 2048]), `.inner_distance`(float, 1500, [0, max]), `.outer_distance`(float, 5000, [0, max]), `.min_fov`(float, 45 도), `.fov_snap_factor`(float, 10 도), `.adapt_to_perspective`(0·1, 0), `.debug.freeze_position`(0·1, 0), `.position_offset_radius`(float, 0, [0, max] — UE `max(0, ·)`; 소비는 TLV6). 접근자는 `RendererSettings`.
- **경계(UE `CalcTranslucencyLightingVolumeBounds`).** cascade c마다 시작·끝 거리(0·inner, inner·outer), FOV = π/4·종횡비 1(적응 켬이고 원근이면 atan(1 ÷ P[0][0])을 min FOV로 자르고 snap 단위로 올림, 종횡비 = P[1][1] ÷ P[0][0]), tan 길이 상한 √(max(1, 3 outer²)), 꼭짓점 여덟(그림자 view 원점 + 방향 × 거리 ± right × 가로 ± up × 세로 — Rocks는 view 행렬의 right·up·forward), 중심 = 가까운 넷 가중 1 ÷ (4 + 40)·먼 넷 1 ÷ (4 + 0.4), 반경 = 최대 거리. 반경² > 0이면 구를 상자로, 중심 각 축을 voxel 크기(2r ÷ Dim)의 배수로 내림(UE `x − fmod(x, s)` — 음수에서 0 쪽, 같은 식); 아니면 중심 한 점 상자. 위치 고정 debug면 view state의 직전 min·크기를 그대로 쓴다. double로 계산한다(UE `FVector` double).
- **view 상수(UE `SceneRendering.cpp:1946–1954`).** cascade마다 `translucencyLightingVolumeMin[c]` = (translated min, 1 ÷ Dim), `translucencyLightingVolumeInvSize[c]` = (1 ÷ 크기, voxel 크기 = (max.x − min.x) ÷ Dim). View 상수 블록에 float4 넷을 더한다(셰이더 구조 생성 — `RendererShaderParameters.h`). 볼륨이 꺼진 view도 경계를 계산해 채운다(UE도 늘 계산 — 텍스처만 검정).
- **view state.** `TranslucencyLightingViewState`(cascade마다 history min·크기 — UE `HistoryVolumeMin`·`HistoryVolumeSize`; history 텍스처는 TLV5)를 view state에 두고 매 프레임 끝에 갱신한다(위치 고정 debug의 근거).
- **텍스처·clear.** Deferred view마다 cascade 둘 × (ambient, directional) `Dim`³ RGBA16F(이름 `TranslucentVolumeAmbient`·`TranslucentVolumeDirectional`), clear CS(UE `FClearTranslucentLightingVolumeCS` — 4 × 4 × 4 group, UAV 넷에 0)를 불투명 조명 앞에 건다. 장치 형식 능력에 3D UAV RGBA16F가 없으면 Error 한 번 + 검정 파라미터(그 view의 볼륨 끔 — 명시 경로).
- **파라미터 블록(UE `FTranslucencyLightingVolumeParameters`).** 3D 텍스처 넷(ambient·directional × inner·outer) + 공유 bilinear clamp 샘플러 + `positionOffsetRadius`·`forwardUsingVolume`(0 — MegaLights 단계). 꺼짐이면 검정 1³ 3D(`TranslucentVolumeBlack` — 그래프 상수 텍스처).
- **표본 도우미 `Engine/Shaders/Private/Lighting/TranslucencyVolumeCommon.rsh`.** `ComputeVolumeUVs`(위치 + offset × voxel 크기 − min) × 1 ÷ 크기, lerp = Π saturate((0.5 − |uv − 0.5|) × 6)), ambient·directional 표본(lerp(outer, inner, f)), `ReconstructSHCoefficients`(정규화 ambient 색 = rgb ÷ (휘도 + 10⁻⁵) — UE `Luminance`는 Rec.709 가중), `GetVolumeLightingNonDirectional`(SH1 확산 전달), `GetVolumeLightingDirectional` 둘(SH2 확산 전달, max 0, a = 방향 기여). SH 도우미(`CalcDiffuseTransferSH`·`DotSH`·`CalcDiffuseTransferSH1`)가 Rocks에 없으면 같은 식으로 `Common/SphericalHarmonics.rsh`에 둔다(UE `SHCommon.ush`).
- **시험.** 단위: CVar 기본·범위, 경계 식(원근 FOV 적응 끔·켬, snap, 반경 0, 위치 고정), view 상수, SH 도우미 CPU 대조. GPU self-test: clear 뒤 readback 0, 파라미터 끔 = 검정 1³, 표본 도우미 CS(알려진 voxel 값 → UV·lerp·SH 결과 = CPU). 형식 넷.

- **구현 결정(개정 558 — 위 규칙을 고치는 것).**
  - **상수 자리.** view 상수는 View 블록이 아니라 새 공유 상수 slot `TranslucencyLightingVolume`(`TranslucencyLightingVolumeConstants` — min inner·outer, invSize inner·outer, parameters = (위치 offset 반경, 0, 0, 0))이다. 이름 있는 차이: Rocks View 블록이 GLES compute uniform 상한(128 vec4 — View 99)에 가깝다. slot 수 13(상한 16). 모든 view에 묶는다(볼륨 없는 view도 경계를 계산 — UE와 같다). `positionOffsetRadius`는 slot parameters.x이고 `forwardUsingVolume`은 MegaLights 단계에서 더한다.
  - **SH 도우미 자리.** `Lighting/TranslucencyVolumeCommon.rsh` 안에 UE `SHCommon.ush` 기저(0.282095, −0.488603·y, 0.488603·z, −0.488603·x — Condon–Shortley 위상)로 둔다. Rocks `Math/SphericalHarmonics.rsh`는 부호 없는 기저라 쓰지 않는다(TLV2 주입과 읽기가 같은 기저여야 한다). 휘도는 Rec.709 가중(`Color/ColorSpaces.rsh` `Luminance` — UE `LuminanceFactors` sRGB와 같다). CPU 참조는 `Renderer/TranslucencyLightingVolume.h`(`ComputeTranslucencyVolumeUvs`·`TranslucencyVolumeSHBasis`·`…LightingNonDirectional`·`…LightingDirectional` — double).
  - **CS 둘(Deferred만 — `renderPaths` Deferred, Deferred 전용 타입 37).** `Lighting/TranslucencyLightingVolumeClear.rsf`(4³ 스레드, 쓰기 텍스처 slot 0–3, `GetDimensions` 안 voxel만 — Dim이 4의 배수가 아니어도)와 `Lighting/TranslucencyLightingVolumeProbe.rsf`(표본 대조 — 64 스레드, 입력 raw 48 byte/표본, 결과 raw 96 byte/표본, root 상수 96 byte = slot 다섯 칸 + 표본 수 — slot 없이 시험이 부른다). C++는 `Renderer/TranslucencyLightingVolumeGpu.h`(`OpenTranslucencyLightingVolume`·`AddTranslucencyLightingVolumeClearPass`·`CreateTranslucencyLightingVolumeBlack`·`FillTranslucencyLightingVolumeResources`·`AddTranslucencyLightingVolumeProbePass`, 샘플러 bilinear clamp).
  - **만드는 조건.** Deferred 조명을 그리는 view(머티리얼 pass·Deferred·`lighting` — UE `bRenderDeferredLighting`) ∧ CVar 켬 ∧ 장치가 RGBA16Float storage 쓰기를 가짐 ∧ CS가 열림. CS가 없거나(Deferred를 쿠킹하지 않은 집합) 장치가 못 쓰면 렌더러마다 Error 한 번이고 볼륨이 없다. 자리는 이종 볼륨 그림자 뒤·Deferred 조명 앞이다. 출력 `RendererSceneOutput::translucencyLightingVolume`(없으면 null — 소비 pass의 검정 1³는 TLV6)과 `translucencyLightingVolumeConstants`(시험·진단).
  - **view state.** `SceneBuffers::translucencyLightingVolumeViews`(view id마다 `TranslucencyLightingVolumeHistory` — 0 초기값, 이번 프레임에 없는 view는 놓는다). 반사·sky capture view는 history가 없다(UE capture 렌더러의 view state 없음 — 위치 고정이어도 계산). history는 볼륨을 만든 view에서 `DirectLighting`이 켜졌을 때만 갱신한다(UE `RenderTranslucencyLightingVolume`이 `DirectLighting` 끔이면 돌아간다 — `:3057`).
  - **CVar 범위.** `.min_fov`·`.fov_snap_factor` [0, 180], 거리·반경 상한 10⁹ cm(범위 검사용). FOV snap 0이면 UE `FMath::Fmod`(|나눗수| ≤ 10⁻⁸ → 0)대로 FOV 그대로다. 크기 0 cascade(거리 0)의 1 ÷ 크기는 UE처럼 무한이다.
  - **시험.** 단위 `Renderer/Tests/TranslucencyLightingVolumeTests.cpp`(경계 기본·yaw 90·음수 좌표 snap, 원근 적응 45 → 50°·55 → 60°·snap 0, 반경 0·위치 고정·처음 history 0, 상수 slot, UV·lerp, SH), `RendererSettings_TranslucencyLightingVolumeDefaultsAndRange`. self-test `TranslucencyLightingVolumeSelfTest.cpp`(알려진 값 Sampled 4³ 넷 — UV·lerp = CPU 10⁻⁴, 표본 = CPU trilinear 10⁻², SH = GPU 표본의 CPU 식 10⁻⁴; clear Dim 8·5 → 0; 검정 1³ → 0)와 장면 IM(Deferred view 셋만 볼륨, Forward+ view 없음, 상수 = CPU 식 byte 일치, 첫 view 볼륨 표본 0).

### 52.6 개정

| 개정 | 날짜 | 내용 |
|---|---|---|
| 558 | 2026-12-21 | TLV1 구현 결정(52.5절 끝): 상수 slot `TranslucencyLightingVolume`(View 밖 — 이름 있는 차이), UE SH 기저 도우미, CS 둘(Deferred만 — clear·표본 대조 root 상수), 만드는 조건·Error, view state(capture 없음·DirectLighting일 때 갱신), CVar 범위, 시험. |
| 555 | 2026-12-21 | 장 신설: 범위·UE 근거, Rocks 기반·빈자리(layered 타깃·ambient cubemap·self-shadow), 주입은 compute(이름 있는 차이), 나눔 TLV1–TLV7, 공통 규칙, TLV1 구현 규칙. PP1f4(51.4.6절)의 기반. |
