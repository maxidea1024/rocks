# 53. 후속 묶음 설계(FU1–FU12)

상태: 렌더러 개정 650(2026-12-23 — FU1–FU3 구현. 빌드·시험은 묶음 끝).

앞 장들이 "후속(RS-T번호)"으로 남긴 일을 기능별로 묶어 순서대로 끝낸다. 각 단계의 세부는 구현 직전에 이 장의 절로 적는다. 빌드와 시험은 묶음 끝에 한 번이다.

## 53.0 단계

| 단계 | 흡수하는 항목 | 내용 |
|---|---|---|
| FU1 | RS-T6 | 렌더 설정의 호스트 연결(시작 설정·프레임 설정), 빠진 그림자·SSR·광원 atlas CVar |
| FU2 | RS-T27·T28·T29·T30 | isSky 재질의 sky pass, capture에서 하늘 처리, AP 볼륨 지평선 확인 |
| FU3 | RS-T9(품질·그림자 view 문맥)·T10·T19 | 그림자 품질 등급, 양면·자기 그림자 전용 시전, capture 그림자 분리 |
| FU4 | RS-T1·T2·T4·T5 | 텔레포트 velocity, 텍스처 크기 공급, 광원 거리 fade, light grid 넘침 진단 |
| FU5 | RS-T11(bounds·배경) | 최대 WPO 변위 bounds, 배경 프리미티브의 occlusion 제외 |
| FU6 | RS-T13 | 대기 불투명 그림자, 픽셀 transmittance, holdout, 직교 보정, sky 재질의 대기 노드 값 공급(런타임 pass는 0이라 돔이 검다), 구름 pass의 fade 노드 값(UE 1, Rocks 0) — 뒤 둘은 Ignis 대조에서 찾음 |
| FU7 | RS-T23·T24 | decal의 SceneTexture 공급, OpenGL 계열 깊이 사본, 굴절 누적 대조 |
| FU8 | RS-T15·T16·T17(TSR 제외) | 나머지 upscale 필터, SMAA, responsive AA, 색 있는 AA 대조 |
| FU9 | RS-T18 | plane reflection capture, 실행 중 capture 갱신과 fade-in |
| FU10 | RS-T12 | 거친 굴절(rough refraction)과 coverage 합성 |
| FU11 | RS7e | 구운 조명 소비(라이트맵·볼륨 라이트맵 — Ignis 계약) |
| FU12 | RS-T7·T20·T25·T26 | 남은 GPU 시험 |

- **이미 끝난 항목.** RS-T14는 51.4.1절(PP1a), RS-T21은 30.3절(RenderBase 개정 78)에서 끝났다. RS-T3은 문서에 정의가 남아 있지 않아 비운다.
- **최적화 단계로 보내는 항목.** RS-T8(공간 색인 컬링), RS-T9의 directional VS 깊이, RS-T11의 그림자 GPU culling·multi-draw·인스턴스 query, RS-T22(pass 단위 GPU 시간)다. 결과 화면을 바꾸지 않는다.
- **TSR**은 그 뒤 TS1–TS5다.

## 53.1 FU1 — 렌더 설정의 호스트 연결

**지금.** `render.*` CVar 대부분은 등록과 `…FromCVars()`까지만 있다. Sandbox `ScreenRenderer`와 에디터 `EditorLaneProcessor`는 `RendererDesc`·`RendererGpuDesc`를 기본값으로 만든다. 그래서 콘솔이나 설정 파일로 값을 바꿔도 화면이 바뀌지 않는다. 그림자·SSR·광원 atlas는 CVar 자체가 없다.

**설정을 둘로 나눈다.** 기준은 CVar의 성격이다. `BootCVar`는 시작 설정, `CVar`는 프레임 설정이다.

- **시작 설정 `RendererStartupSettings`**: GPU Scene 용량, light grid 배치(pixel size·Z 수·셀 광원 수·컬링 거리), primitive alpha holdout, depth prepass, DBuffer, 다층 표면 저장, toon 셋, MSAA 표본 수, 반사 capture 해상도·상한이다.
  - 호스트가 설정 스냅샷이 묶인 스레드에서 `RendererStartupSettingsFromCVars()`로 만들어 처리기 생성자에 넘긴다. 처리기는 `ApplyRendererStartupSettings(settings, desc, gpuDesc)`로 옮긴다.
  - 처리기 생성자는 값을 필수로 받는다. 설정이 없는 화면 시험은 기본값 `RendererStartupSettings{}`를 명시해서 넘긴다(조용한 대체 없음).
- **프레임 설정 `RendererSystemSettings`**: 그림자, HZB occlusion, 볼륨 안개, 지역 안개 볼륨, 광선 축, 이종 볼륨, 반투명 조명 볼륨, 셰이더 print, contact shadow, sky light 시간 분할, VoxelConeTracing, 프레임당 반사 capture 수, SSR 품질·시간 필터·Forward+ 세기, 광원 atlas다.
  - 게임 lane이 `RendererSystemSettingsFromCVars()`로 만들어 `SceneFrameSettings::system`(에디터)과 화면 packet(Sandbox)에 싣는다. 렌더 lane은 `RendererLaneScenes::SetSystemSettings`로 `Renderer`와 `RendererGpu`에 준다. 다음 `Record`부터 쓴다.
  - 주지 않으면 desc 값 그대로다(시험 호스트).
  - 볼륨 구름은 개정 642(sky-carrier 세션)가 같은 길로 따로 싣는다. 여기 넣지 않는다.
- **범위 검사.** `Renderer` 생성자와 `SetSystemSettings`가 같은 함수로 자른다(셰이더 print·반투명 조명 볼륨 — 기존 규칙). 자르면 Warning은 렌더러마다 한 번이다. 그림자 atlas 상한은 장치 한도와의 min을 유지한다.
- **배치가 바뀌는 값.** 격자·atlas 해상도는 프레임마다 다시 계산하는 graph 텍스처이거나(볼륨 안개·반투명 조명 볼륨·그림자 atlas), 배치 비교로 다시 만든다(VoxelConeTracing `SameVoxelClipmapLayout`). history는 크기가 다르면 버린다. 새 규칙은 없다.

**새 CVar**(기본값은 UE와 같다).

| CVar | UE | 기본 |
|---|---|---|
| `render.occlusion` | `r.HZBOcclusion` | 1 |
| `render.shadow.csm.max_cascades` | `r.Shadow.CSM.MaxCascades` | 최대 단 수 |
| `render.shadow.csm.max_resolution` · `max_resolution` · `min_resolution` · `fade_resolution` | `r.Shadow.MaxCSMResolution` · `MaxResolution` · `MinResolution` · `FadeResolution` | 2048 · 2048 · 32 · 64 |
| `render.shadow.fade_exponent` · `distance_scale` · `csm.transition_scale` | `r.Shadow.FadeExponent` · `DistanceScale` · `CSM.TransitionScale` | 0.25 · 1 · 1 |
| `render.shadow.texels_per_pixel` · `.point` · `.spot` | `r.Shadow.TexelsPerPixel` · `Pointlight` · `Spotlight` | 1.27324 · 1.27324 · 2.54648 |
| `render.shadow.csm.depth_bias` · `slope_scale_depth_bias` · `receiver_bias` | `r.Shadow.CSMDepthBias` · `CSMSlopeScaleDepthBias` · `CSMReceiverBias` | 10 · 3 · 0.9 |
| `render.shadow.spot.depth_bias` · `slope_scale_depth_bias` · `receiver_bias` · `transition_scale` | `r.Shadow.SpotLight…` | 3 · 3 · 0.5 · 60 |
| `render.shadow.point.depth_bias` · `slope_scale_depth_bias` | `r.Shadow.PointLight…` | 0.02 · 3 |
| `render.shadow.max_slope_scale_depth_bias` | `r.Shadow.ShadowMaxSlopeScaleDepthBias` | 1 |
| `render.shadow.max_local_lights` · `atlas_max_size` | 없음(Rocks 광원 목록·atlas 상한) | 64 · 8192 |
| `render.reflection_capture.resolution`(시작) · `max_count`(시작) · `captures_per_frame` | `r.ReflectionCaptureResolution` · 없음 · 없음 | 기존 상수 |
| `render.ssr.quality` · `render.ssr.temporal` · `render.ssr.forward_intensity` | `r.SSR.Quality` · `r.SSR.Temporal` · `r.Mobile.ScreenSpaceReflections.Intensity` | 3 · 0 · −1 |
| `render.rect_light_atlas.max_resolution` | `r.RectLightAtlas.MaxResolution` | 4096 |
| `render.ies_atlas.resolution` · `max_profile_count` | `r.IESAtlas.Resolution` · `MaxProfileCount` | 256 · 32 |
| `render.light_function_atlas` · `max_light_count` | `r.LightFunctionAtlas` · `MaxLightCount` | 1 · −1 |

- `transitionScale`은 Rocks에서 local 그림자(spot·point)에 하나다. UE도 point가 이 값을 쓰지 않으므로 이름은 spot이다.
- **UE와 다른 점(FUD1).** 광원 함수 atlas의 slot 해상도(128)와 slot 수(16)는 셰이더 상수라 CVar로 두지 않는다. UE 두 값은 Experimental이다. rect 광원 atlas의 최대 종횡비 2도 배치 식의 상수로 둔다.
- `render.light_function_atlas`가 0이면 slot을 배정하지 않는다. 광원 함수가 걸린 광원은 UE처럼 광원 함수 없이 그린다.
- `max_light_count`가 0 이상이면 atlas를 표본하는 광원을 그 수로 자른다. 순서는 slot 배정 순서와 같다.

**프로젝트 셰이더 설정.** ClearCoat 아래 법선·Eye 홍채 법선·Forward+ SSR 비트는 프로젝트 쿠킹 매니페스트 헤더에 있다. `ProjectShaderSettingsFrom`(RenderBase)이 그 비트를 풀고, Sandbox와 에디터가 `RendererStartupSettings::project`에 넣어 처리기에 넘긴다. 그 전에는 두 호스트가 늘 거짓이라, 그 설정으로 쿠킹한 프로젝트의 ClearCoat·Eye 머티리얼이 그려지지 않았다.

**시험.** 단위: 시작·프레임 설정 묶음의 기본값이 desc 기본값과 같다, CVar를 바꾸면 묶음 값이 바뀐다, `SetSystemSettings`가 다음 `ApplyFrame`의 그림자 해상도·SSR 품질·occlusion에 닿는다, 장치 atlas 한도가 유지된다, 범위 밖 값은 잘리고 Warning 한 번이다, 광원 함수 atlas 끔·광원 상한. 화면: Sandbox를 `--set render.shadow.csm.max_resolution=256`으로 띄워 그림자가 거칠어지는지 캡처로 본다.

## 53.2 FU2 — 하늘 메시와 하늘 capture(개정 649)

**목표.** `traits.isSky` 재질을 UE처럼 하늘로 다룬다. 지금은 보통 불투명으로 그려 깊이를 쓰므로, 안개와 공중 원근이 돔 표면까지의 거리로 걸리고 구름이 돔에 가려진다.

**재질 규칙.** isSky 재질은 Unlit이고 Opaque나 Masked여야 한다. 아니면 번역 오류 `ShadingModelRule`이다(UE `MaterialShared.cpp:6427`).

**sky pass(RS-T28).** 새 `MeshPass::Sky`다.

- isSky section의 항목은 Sky, custom depth(켠 행), Wireframe, hit proxy다. depth prepass, velocity, base pass, 그림자 항목은 없다(UE `ShouldIncludeMaterialInDefaultOpaquePass`).
- base pass의 마지막에 이어 그린다. 셰이더와 색 타깃은 base pass의 것이다. 깊이는 시험만 하고 쓰지 않는다(GreaterEqual). Masked도 같다(prepass에 없으므로 셰이더가 자른다). decal 수신 스텐실은 쓰지 않는다.
- 묶음은 base pass와 같은 간추리기 묶음(F)이다. 카메라를 감싸는 돔은 늘 보인다.
- 지형과 볼륨 재질은 isSky를 쓸 수 없다. 지형은 물·반투명과 같은 이유로 거부한다.
- **UE와 다른 점(FUD2).** UE는 base pass 뒤의 별도 pass이고 SceneColor만 쓴다. Rocks는 같은 pass 안의 마지막 그리기라 GBuffer에도 Unlit 값을 쓴다. 깊이가 0인 화소라 그 값을 읽는 pass가 없다.

**대기 pass.** view에 보이는 sky 묶음이 있으면(`RenderViewResult::hasSkyMaterial` — UE `bSceneHasSkyMaterial`) 하늘 화소를 그리지 않는다. 표지는 `SkyAtmosphereFlagSkipSkyPixels`(8)다. 건너뛴 화소는 대상 값을 그대로 둔다. 알파 전파 view도 알파를 바꾸지 않는다(sky 메시가 1을 썼다).

**capture view(RS-T28·RS-T29).**

- 반사·sky light capture view의 `MaterialPassReflectionCapturePass`는 참이다. View 상수의 capture 표지를 읽는다. 실시간 sky capture의 구름 face view도 표지를 켠다.
- capture view는 대기의 `renderInMainPass`를 보지 않는다(UE `SkyAtmosphere.usf:1005`).
- 그림자 pass의 `MaterialPassShadowPass`도 늘 거짓이었다. 그림자 깊이 셰이더 타입에서 참으로 고친다(UE `ShadowReplace`, `ShadowDepthVertexShader.usf` `SHADOW_DEPTH_SHADER`).

**실시간 sky light capture(RS-T27).** 장면에 sky 메시가 있으면 대기 CS 대신 sky 메시를 찍는다(UE `ReflectionEnvironmentRealTimeCapture.cpp:743`).

- 장면 capture와 같은 face view 여섯으로 찍는다(30.3절 RS7b5c2의 길). 이 view는 Sky 묶음만 그린다. 깊이 쓰기가 없으므로 안개는 무한히 먼 값으로 걸리고 구름은 가려지지 않는다.
- 노출은 실시간 capture와 같은 2⁻⁴이고, near는 capture 근평면이다. 안개와 구름은 실시간 capture 표시(`visibleInRealTimeSkyCaptures`)를 따른다.
- 시간 분할을 켰으면 12프레임마다, 껐으면 매 프레임 다시 찍는다. 처음과 크기가 바뀐 때는 바로 찍는다. 장면 적재를 기다리지 않는다.
- **UE와 다른 점(FUD3).** UE는 프레임마다 면 일부를 찍는다. Rocks는 12프레임에 한 번 여섯 면을 모두 찍는다. 갱신 간격은 같다. UE는 주 view에 보이는 sky 메시만 찍고, Rocks는 장면의 sky 메시를 모두 찍는다. UE는 capture 깊이 버퍼를 쓰고, Rocks는 겹친 sky 메시를 주 view처럼 그리는 순서로 쌓는다.

**프리미티브 표시 셋.** 컴포넌트에 있으나 렌더러에 오지 않던 값이다.

| 컴포넌트 | 플래그 | 뜻 |
|---|---|---|
| `renderInMainPass` 거짓 | `RenderInstanceNoMainPass` | depth·velocity·base·sky·물·반투명·Wireframe 묶음에서 빠진다. 그림자와 custom depth는 남는다 |
| `visibleInReflectionCaptures` 거짓 | `RenderInstanceNoReflectionCapture` | 반사 capture와 장면 sky light capture view에서 뺀다 |
| `visibleInRealTimeSkyCaptures` 거짓 | `RenderInstanceNoRealTimeSkyCapture` | 실시간 sky light capture view에서 뺀다 |

**공중 원근 지평선(RS-T30).** UE와 같은 식이라 그대로 둔다. `SkyAerialPerspectiveVolumeCompute`를 UE `RenderCameraAerialPerspectiveVolumeCS`(`SkyAtmosphere.usf:1535`)와 줄마다 대조했다. 지면 아래·지평선 너머 판정, 카메라 0.02 km 올리기, 지평선 맞은편 점, 지면에 붙이기가 모두 같다. 칸 사이 값이 튀는 폭은 재지 않았다.

**시험.** 단위: sky section의 항목 목록, 세 플래그의 묶음·가시 행, `hasSkyMaterial`과 대기 표지, capture view의 `renderInMainPass` 무시, 실시간 capture 주기, isSky 재질 규칙 오류 셋(Lit, 반투명, 둘 다). 화면: 장면 SK(sky 돔 + 불투명 판 + 안개)를 Forward+와 Deferred로 그린다. 돔 화소는 emissive × 안개(무한 거리)이고 대기의 하늘색이 섞이지 않는다. 판은 돔 앞에 있다. 돔이 카메라에서 가까워도(100 m) 결과가 같다. 실시간 capture의 cube가 돔 색이다.

## 53.3 FU3 — 그림자 품질·물체별 그림자·capture 분리(개정 650)

**품질 등급(RS-T9).** `render.shadow.quality`(0–5, 기본 5 — UE `r.ShadowQuality`)가 프레임의 필터를 정한다. 식은 UE `ShadowFilteringCommon.ush`의 `ManualPCF`다.

| 값 | 필터 | Gather 수 |
|---|---|---|
| 0 | 동적 그림자를 만들지 않는다(물체별 반투명 그림자 포함) | 0 |
| 1 | 가까운 texel 하나 | 1 |
| 2 | 1×1 bilinear | 1 |
| 3 | 3×3 | 4 |
| 4·5 | 5×5 | 9 |

- 셰이더는 반복문 하나다. 한 축의 Gather 수 g(1·2·3)에서 texel 위치는 2i − (g − 1)이고, 축 가중치는 (1 − f, 1, …, 1, f)이며 (2g − 1)²로 나눈다. 값 1은 f를 0이나 1로 반올림한다. 5×5의 결과는 앞의 `ShadowManual5x5Pcf`와 같다.
- 필터는 그림자 view 데이터 칸 6.x에 싣는다. d = 3 − 필터 번호(0–3)로 두고, directional은 1 + d, local은 −d다. 기본(5×5)은 전처럼 1과 0이다.
- 물체별 그림자는 해상도가 512보다 작으면 한 배마다 한 등급 내린다(하한 3). 값이 2 이하면 내리지 않는다(UE `BindShaderShaders`).
- **UE와 다른 점(FUD4).** UE point 광원은 cube 면 둘레의 원판 표본(1·5·12·29개)을 쓴다. Rocks는 point 면도 atlas 타일이라 같은 PCF를 쓴다.

**그림자 view의 머티리얼 문맥(RS-T9).** 머티리얼을 평가하는 그림자 pass(ShadowMaterial·지형)는 그림자 view마다 자기 View 상수를 받는다(UE `ModifyViewForShadow`). view 0의 값을 쓰던 카메라 거리·화면 노드가 바로잡힌다.

- 바탕은 cascade면 그 view, 나머지는 그 그림자 묶음의 첫 view다. 카메라 위치는 그대로다(거리 기반 WPO가 화면과 같게 움직인다).
- view 회전은 광원 기저로 바꾼다. 투영 행렬은 바탕 view의 것에서 jitter만 뺀다. 화면 사각형은 타일 전체다. 텍스처 LOD bias는 없다.
- 카메라 정면 스프라이트가 읽는 카메라 행렬은 바탕 view의 값이다.

- 캐시 텍스처에 그리는 정적 몫도 atlas 타일 자리의 화면 사각형을 받는다. 화면 좌표를 읽는 정적 마스크의 무늬가 타일 자리만큼 밀릴 수 있다.

**양면 시전(RS-T10).** `castShadowAsTwoSided`는 `RenderInstanceCastShadowTwoSided`다. 그림자 묶음의 cull을 끈다. 지형 컴포넌트도 같다.

**물체별 그림자(RS-T10).** `castInsetShadow`와 `selfShadowOnly`다.

| 컴포넌트 | 플래그 | cascade | local·VoxelSun | 물체별 |
|---|---|---|---|---|
| `castInsetShadow` | `RenderInstanceCastInsetShadow` | 빠진다 | 남는다 | 만든다 |
| `selfShadowOnly` | `RenderInstanceSelfShadowOnly` | 빠진다 | 빠진다 | 만든다(자기만 받는다) |

- 그림자 directional 광원 하나에만 만든다(UE도 inset은 directional만이다). view 종류는 `ShadowViewKind::Object`이고, bounds 구를 덮는 직교 투영이다.
- 해상도는 화면 반지름 × `texels_per_pixel`에서 광원 배율·상한·하한을 거쳐 2의 거듭제곱으로 내린 값이다. fade alpha는 local과 같은 식이다. 여러 view의 최댓값을 쓴다.
- depth bias는 10 ÷ (2R) × R ÷ 해상도 × 0.5(상한 0.1), slope는 3 × 광원 slope bias, 전이 크기는 1/60 × 2 × 광원 bias다. CVar는 `render.shadow.object.*`다.
- 받는 거리는 max(8R, 32768 cm)이고 끝의 min(2R, 거리 − 2R) 구간에서 사라진다.
- 배치는 cascade 뒤, local 앞이다. 캐시하지 않는다. 물체 수 상한은 `render.shadow.object.max_count`(64)이고 화면에서 큰 것부터다. 넘치면 cascade에도 넣지 않고 Warning을 남긴다.
- directional 광원 데이터 칸 6.y는 cascade 수, 칸 8.x는 물체 수다. 물체 데이터 칸 7은 (fade 시작, 1 ÷ fade 길이, 자기 전용, fade alpha)다.
- 합성은 UE와 같다. 물체끼리는 최솟값이고, 표면 가림 = cascade × 물체, 투과 = min(cascade, 물체) × 물체다.
- 받는 쪽은 불투명 경로다(Deferred·Layered·Forward+ 불투명·물). 반투명·볼륨 안개·이종 볼륨은 받지 않는다(UE와 같다).
- 자기 전용 판정은 화소 표지와 그림자 상자를 함께 본다. 표지는 GBuffer A.a의 둘째 bit(UE capsule 자리)와 Layered 머리의 한 bit이고, Forward+는 그리기 표지를 바로 읽는다.
- **UE와 다른 점(FUD5).** (1) UE는 상자에 맞춘 투영(`GetBestShadowTransform`)이고 Rocks는 정사각 구 맞춤이다. (2) UE 자기 전용은 스텐실로 그 물체의 화소만 고른다. Rocks는 표지와 상자라, 자기 전용 물체 둘이 겹쳐 서면 서로 받는다. (3) UE `bLightAttachmentsAsGroup`(붙은 물체를 한 그림자로)는 Rocks에 없어 컴포넌트마다 만든다. (4) 물체 수 상한은 Rocks 값이다.

**capture 그림자 분리(RS-T19).** 장면을 찍는 capture face view마다 그림자 묶음과 atlas를 따로 둔다(UE는 face마다 별도 장면 렌더다). 찍는 프레임에도 화면 그림자가 강등되지 않는다.

- 묶음 0은 packet view가 함께 쓴다. capture view는 하나씩 자기 묶음을 갖는다. local 후보·상한·물체 그림자·atlas 배치를 묶음마다 계산한다.
- capture 묶음은 그림자 캐시를 쓰지 않는다. atlas는 그 view의 그리기 앞에서 만들고 view가 끝나면 놓는다. 그래프 일시 자원이라 메모리를 다시 쓴다.
- 통계와 Warning은 묶음 0의 값이다. capture 묶음의 강등은 따로 한 번 알린다.

**시험.** 단위: 필터 부호화·등급 내림, 물체 투영·bias·받는 거리, 양면·inset·자기 전용의 묶음 규칙, 칸 6.y·8.x, capture 묶음이 화면 atlas를 바꾸지 않음, 그림자 view의 View 상수. 화면: 기존 그림자 장면의 CPU 대조가 그대로 통과한다. 장면 OS(`MaterialSceneShadowQuality`)가 벽에 진 그림자의 폭과 가장자리를 품질 1·2·3·5, inset, 자기 전용마다 품질 0 프레임과 대조한다(Deferred·Forward+).
