# 53. 후속 묶음 설계(FU1–FU12)

상태: 렌더러 개정 656(2026-12-23 — FU1–FU9 구현. 빌드·시험은 묶음 끝).

앞 장들이 "후속(RS-T번호)"으로 남긴 일을 기능별로 묶어 순서대로 끝낸다. 각 단계의 세부는 구현 직전에 이 장의 절로 적는다. 빌드와 시험은 묶음 끝에 한 번이다.

## 53.0 단계

| 단계 | 흡수하는 항목 | 내용 |
|---|---|---|
| FU1 | RS-T6 | 렌더 설정의 호스트 연결(시작 설정·프레임 설정), 빠진 그림자·SSR·광원 atlas CVar |
| FU2 | RS-T27·T28·T29·T30 | isSky 재질의 sky pass, capture에서 하늘 처리, AP 볼륨 지평선 확인 |
| FU3 | RS-T9(품질·그림자 view 문맥)·T10·T19 | 그림자 품질 등급, 양면·자기 그림자 전용 시전, capture 그림자 분리 |
| FU4 | RS-T1·T2·T4·T5 | 텔레포트 velocity, 텍스처 크기 공급, 광원 거리 fade, light grid 넘침 진단 |
| FU5 | RS-T11(bounds) | 최대 WPO 변위와 bounds, WPO 끄기 거리, 머티리얼 velocity, 메시 그리기 거리 |
| FU6 | RS-T13 | 대기 불투명 그림자, 화소별 투과율, 직교 보정, 재질의 대기 노드 값 공급, 인스턴스 fade 노드의 기본값. holdout은 46.6절에서 끝났다 |
| FU7 | RS-T23·T24 | decal의 SceneTexture 공급, OpenGL 계열 깊이 사본, 굴절 누적 대조 |
| FU8 | RS-T15·T16·T17(TSR 제외) | 나머지 upscale 필터, SMAA, responsive AA, 색 있는 AA 대조 |
| FU9 | RS-T18 | 실행 중 반사 capture 갱신, fade-in, 부드러운 교체. plane reflection capture는 두지 않는다 |
| FU10 | RS-T12 | 거친 굴절(rough refraction)과 coverage 합성 |
| FU11 | RS7e | 구운 조명 소비(라이트맵·볼륨 라이트맵 — Ignis 계약) |
| FU12 | RS-T7·T20·T25·T26 | 남은 GPU 시험 |

- **이미 끝난 항목.** RS-T14는 51.4.1절(PP1a), RS-T21은 30.3절(RenderBase 개정 78)에서 끝났다. RS-T3은 문서에 정의가 남아 있지 않아 비운다.
- **최적화 단계로 보내는 항목.** RS-T8(공간 색인 컬링), RS-T9의 directional VS 깊이, RS-T11의 그림자 GPU culling·multi-draw·인스턴스 query, RS-T22(pass 단위 GPU 시간), 반사 capture의 face 나눠 찍기와 활성 capture 수 제한(53.9절)이다. 결과 화면을 바꾸지 않는다.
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

## 53.4 FU4 — 텔레포트 velocity·텍스처 크기·광원 거리 fade·light grid 진단(개정 651)

**텔레포트 velocity(RS-T1).** 순간 이동한 메시가 motion blur와 시간 누적에 긴 잔상을 남기지 않게 한다. UE는 텔레포트 이동과 렌더 velocity를 묶지 않는다. 게임 코드가 `UPrimitiveComponent::ResetSceneVelocity`를 부른다. Rocks도 같다.

- `MeshComponent::ResetSceneVelocity()`를 이동 뒤에 부른다. 변환 표지와 velocity 표지를 함께 세우고, 그 프레임의 `RenderInstanceTransform::teleport`가 참이 된다. 렌더러는 이전 변환을 현재 변환으로 둔다.
- 표지는 렌더러가 packet을 받아들일 때 지운다. 거부되면 다음 packet에 다시 싣는다.

**텍스처 크기 공급(RS-T2).** 머티리얼 상수의 텍스처 크기(TextureSize·TexelSize 노드)는 렌더 lane hook이 줬다. hook을 설치한 호스트가 시험뿐이라 실제 화면에서는 0이었다. 크기를 머티리얼과 함께 보낸다.

- `RenderMaterialDesc`와 `RenderMaterialUpdate`에 `textureExtents`가 있다. `textures`와 같은 순서·같은 수다. 수가 다르면 계약 위반이라 그 명령을 버리고 Error를 남긴다.
- 값은 쿠킹 mip 0의 크기다(UE `UTexture2D::GetSizeX`처럼 스트리밍 상태와 무관하다). z는 배열이면 층 수, 볼륨이면 깊이, 나머지는 1이다. 없는 텍스처는 (0, 0, 0)이다.
- 게임 쪽은 `MaterialRenderCache`가 `TextureRenderInfo`에서 채운다. 크기만 바뀌어도 상수를 다시 평가한다.
- `RendererMaterialContext`와 `RendererGpuMaterialHooks`의 텍스처 크기 hook은 없앤다. UI 머티리얼(`UiMaterialTable`)은 자기 텍스처 표에서 이미 크기를 얻는다.

**광원 거리 fade(RS-T4).** 식은 UE `GetLightFadeFactor`와 `SceneVisibility.cpp`의 광원 판정이다. D는 카메라에서 광원 경계 구 중심까지, R은 그 구의 반지름이다. spot의 구는 원뿔을 감싼 구다.

- 크기 항 s = (min(0.0002, `min_screen_radius` ÷ R) × LOD 거리 배율)² × D². 크기 fade = clamp(6 − 6s, 0, 1).
- 거리 fade: 최대 거리 M > 0이면 clamp((M × 배율 − D) ÷ max(0.001, fade 구간 × 배율), 0, 1), 아니면 1.
- 두 값의 곱을 local 광원 색에 곱한다. view 광원 데이터에 싣는 값이라 불투명·반투명·볼륨 안개·이종 볼륨·반투명 조명 볼륨이 모두 같은 값을 쓴다.
- 원근 view는 s ≥ 1이거나 D ≥ M × 배율(M > 0)인 광원을 가시 목록에서 뺀다. 그림자 후보에서도 빠진다. 직교 view는 거리로 빼지 않는다.
- `ViewDesc::lodDistanceFactor`(기본 1)는 게임 카메라의 현재 화각 ÷ 카메라 기본 화각이다(UE `LocalPlayerCachedLODDistanceFactor`). `CameraDirector::LodDistanceFactor()`가 준다. 에디터 view와 capture view는 1이다.
- VoxelConeTracing 주입은 view와 무관한 장면 광원이라 fade를 쓰지 않는다.

| CVar | UE | 기본 |
|---|---|---|
| `render.light.min_screen_radius` | `r.MinScreenRadiusForLights` | 0.03 |
| `render.light.max_draw_distance_scale` | `r.LightMaxDrawDistanceScale` | 1 |

**light grid 넘침 진단(RS-T5).** 목록이 차면 셀은 넘침 bit를 켜고, 셰이더는 그 셀에서 view의 모든 local 광원을 돈다. 그림은 맞지만 느려진다. 이를 실행 중에 알린다(UE `LightGridFeedbackStatus`).

- 셀의 목록 시작은 단조 증가라 마지막 가상 셀의 (시작 + 개수)가 전체 요구량이다. `LightGridFeedbackCompute`가 그 값과 용량을 rgba8 텍스처 한 장(2×1)에 4 byte씩 나눠 쓴다. 프레임마다 view 하나만 돌아가며 본다.
- 노출 readback과 같은 고리(`ReadbackRing`)로 비동기로 읽는다. local 광원과 반사 capture가 없는 view는 고르지 않는다. 회수 함수는 `RendererGpu::CollectSceneReadbacks`다(노출과 함께).
- 요구량이 용량을 넘고 그 용량이 이미 알린 용량보다 크면 Warning 한 번이다. 문구는 `render.light_grid.max_lights_per_cell`을 키우라고 권한다. `RendererGpu::LightGridFeedbackOf`가 마지막 값을 준다.
- **UE와 다른 점(FUD6).** UE는 GPU 메시지 버퍼를 읽고, 넘치면 용량도 자동으로 키운다(`r.Forward.LightGridAllocator…`). Rocks는 알리기만 한다. 용량은 시작 설정이다.

**시험.** 단위: velocity 표지의 수명(받아들임·거부), 텍스처 크기 표의 수 검사와 상수 재평가, fade 식의 경계값과 가시 목록, 직교 view, 배율 CVar, 넘침 값 부호화와 Warning 조건. 화면: 텍스처 크기 노드 장면이 hook 없이 같은 결과를 낸다. 광원 거리 fade는 값이 광원 색에만 곱해지므로 light grid 단위 시험이 색 배율까지 본다.

## 53.5 FU5 — WPO bounds·머티리얼 velocity·그리기 거리(개정 652)

**목표.** 정점을 움직이는(WPO) 메시를 UE와 같은 규칙으로 다룬다. 지금은 넷이 빠져 있다.

- 최대 변위 값이 렌더러에 오지 않아, WPO 메시는 화면 밖 판정이 틀릴 수 있고 HZB occlusion에서는 늘 빠진다.
- 컴포넌트의 "WPO 평가"와 "WPO 끄기 거리"가 렌더러에 오지 않는다.
- 마스크·WPO·PDO section은 velocity를 쓰지 않는다(결정 RB7). 흔들리는 풀잎에 motion blur가 없고 시간 누적에 잔상이 남는다.
- 메시 컴포넌트의 그리기 거리가 렌더러에 오지 않는다.

**최대 변위.** 머티리얼 traits의 `maxWorldPositionOffset`(인스턴스 override 포함)을 `RenderMaterialDesc`·`RenderMaterialUpdate`로 보낸다. 값은 cm이고 0이면 제한이 없다.

- 정점 셰이더가 현재와 이전 오프셋을 성분마다 [−최대, 최대]로 자른다(UE `ClampWorldPositionOffset`). 자르는 값은 인스턴스가 가진 모든 section의 최댓값이다(UE `MaxWPOExtent`).
- 켜진 WPO가 있으면 world bounds를 그 값만큼 늘린다. 상자는 +E, 구 반지름은 +E√3이다(UE `PadBounds`). 가시 판정·그림자·HZB가 늘린 bounds를 쓴다.
- HZB occlusion에서 빼는 인스턴스는 둘이다. 켜진 WPO가 있는데 E가 0인 것과, custom depth를 그리는 것이다(UE `CanBeOccluded`).

**WPO 끄기.** `RenderInstanceDesc`에 `evaluateWorldPositionOffset`과 `worldPositionOffsetDisableDistance`(cm, 0이면 없음)를 둔다.

- 평가를 끄면 오프셋이 0이다. 카메라에서 bounds 중심까지의 거리가 끄기 거리 × `render.view_distance_scale` 이상이어도 0이다.
- 머티리얼의 `alwaysEvaluateWorldPositionOffset`이 켜져 있으면 두 조건을 무시한다. 이 값은 셰이더 정의(`MATERIAL_ALWAYS_EVALUATE_WPO`)라 부모 머티리얼에서만 정한다(UE와 같다).
- 이전 오프셋도 같은 판정을 쓴다. UE도 판정은 현재 프레임 값 하나다.

**GPU Scene.** 인스턴스 항목에 float4 하나를 더한다. x는 E, y는 (끄기 거리 × 배율)², 나머지는 0이다. 평가 끔은 인스턴스 표지 한 bit다. 지형처럼 이 값을 채우지 않는 행은 0이라 "평가함, 제한 없음"이다. HZB culling 셰이더는 local 상자를 E ÷ 축 배율만큼 늘린다. 배율이 바뀌면 끄기 거리가 있는 행을 다시 올린다.

**머티리얼 velocity.** pass `MaterialVelocity`와 셰이더 `VelocityMaterialVertex`·`VelocityMaterialPixel`을 더한다.

- 대상은 마스크·WPO·PDO section이다. 나머지는 위치 전용 velocity 그대로다.
- 그리는 조건은 UE와 같다. 움직인 인스턴스이거나 켜진 WPO가 있는 인스턴스다. WPO는 물체가 서 있어도 쓴다. 정적 메시의 `worldPositionOffsetWritesVelocity`를 끄면 움직인 프레임에만 쓴다(`RenderInstanceDesc::worldPositionOffsetWritesVelocity`).
- 마스크는 색 pass와 같은 규칙으로 버린다. PDO는 기록한 깊이에서 되구한 view 깊이 이동을 현재와 이전 clip의 w에 같이 더한다. 직교 투영은 화면 위치가 깊이와 무관해 바꾸지 않는다.
- 이전 프레임 위치는 빈 보간 자리로 보낸다. WPO가 없으면 5, 있으면 15다(머티리얼 보간은 넷까지라 15는 늘 비어 있다).
- 깊이는 읽기만 한다. 셰이더 묶음이 없으면 엔진 기본 머티리얼로 대체하는 기존 규칙을 따른다.
- 하늘과 물은 지금처럼 쓰지 않는다. 반투명 velocity(`outputTranslucentVelocity`)는 TSR 단계(TS)에서 한다. 지형의 WPO bounds와 velocity는 지형 세션 몫이다.

**그리기 거리.** `RenderInstanceDesc`에 `minDrawDistance`를 더하고, 컴포넌트의 `EffectiveMaxDrawDistance`·`MinDrawDistance`를 채운다. 거리는 카메라에서 bounds 중심까지다. D > 최대 × 배율이거나 D < 최소 × 배율이면 그리지 않는다. 배율은 `render.view_distance_scale`이다. 원근 그림자도 같다. cascade는 자기 view로, local 그림자는 그 묶음의 모든 view에서 빠질 때만 뺀다.

| CVar | UE | 기본 |
|---|---|---|
| `render.view_distance_scale` | `r.ViewDistanceScale` | 1 |

- **UE와 다른 점(FUD7).** (1) UE는 배경 프리미티브(`bTreatAsBackgroundForOcclusion`)를 base pass 끝으로 미룬다. 그리는 순서만 바뀌고 그림은 같아서 최적화 단계로 보낸다. `bUseAsOccluder`도 depth prepass가 모든 불투명을 그리므로 영향이 없다. (2) UE는 화각에 따라 그리기 거리를 바꾸는 배율이 있다. 기본값에서 효과가 없어 두지 않는다.

**시험.** 단위: 최대 변위의 부모·override 해석, bounds 늘림과 occlusion 제외 규칙, GPU Scene 항목 값, velocity 항목과 묶음(서 있는 WPO, 움직인 마스크), 그리기 거리의 경계값과 배율, 그림자 후보, 컴포넌트에서 desc까지. 화면: 장면 WV(`MaterialSceneVelocity`)가 움직인 마스크·WPO 메시의 velocity를 CPU 값과 대조하고, 변위 제한과 평가 끔을 확인한다(Deferred·Forward+).

## 53.6 FU6 — 대기 보정과 재질의 하늘 값(개정 653)

**목표.** 하늘 대기에서 UE와 다르게 남은 다섯 가지를 맞춘다.

- 재질의 대기 노드(하늘 휘도, 원반, 투과율, 해 방향 등)가 어느 pass에서도 값을 받지 못해 0이다. 하늘 돔 재질이 검다.
- 산이나 건물이 대기 산란에 그림자를 드리우지 않는다.
- 해의 색이 지면 투과율 하나로 정해져, 높은 산이나 비행기에서 본 해 질 녘 빛이 지면과 같다.
- 직교 view의 하늘과 공중 원근이 원근 식이다.
- 인스턴스 fade 노드의 기본값이 0이다. UE는 1이다. 구름처럼 인스턴스 값을 공급하지 않는 pass에서 재질이 사라진다.

**재질의 하늘 값.** 메시 재질 pass가 문맥 기능 SKY와 LIGHT를 공급한다. 값은 두 부류다.

- *상수 값.* 대기 광원 0·1의 방향, 지면 조도, 우주 조도와 주 방향 광원의 조도·방향이다. 장면마다 하나라 `Scene` 상수에 둔다. 모든 메시 재질 pass가 읽으므로 정점 변위에 써도 depth와 base pass가 같은 위치를 낸다.
- *텍스처 값.* 원반 휘도, 하늘 휘도, 한 점의 광원 조도, 공중 원근, 먼 하늘빛, sky light 표본이다. 색을 내는 pass(GBuffer, 층 GBuffer, Forward+ 불투명, 반투명, 물)만 읽는다. 다른 pass에서는 0이고 공중 원근은 (0, 0, 0, 1)이다.

| 노드 | 값 |
|---|---|
| `AtmosphericLightVector`, `SkyAtmosphereLightDirection` | 대기 광원의 방향. 대기와 해가 모두 없으면 광원 0은 (0, 0, 1) |
| `AtmosphericLightColor`, `SkyAtmosphereLightIlluminanceOnGround` | 색 × 지면 투과율. 대기가 없으면 해의 색 |
| `SkyAtmosphereLightIlluminance` | 우주 조도 × 그 점에서 광원 쪽 투과율. 행성에 가리면 0 |
| `SkyAtmosphereLightDiskLuminance` | 하늘 pass와 같은 원반 식. 반각을 바꿀 수 있고(0 이상일 때) 반사 capture view는 0 |
| `SkyAtmosphereViewLuminance` | sky view LUT × 하늘 휘도 배율. 대기를 주 pass에 그리지 않는 view는 0(capture 제외), 대기 holdout이면 0 |
| `SkyAtmosphereAerialPerspective` | 화면 위치는 그 화소의 것, 거리는 입력 위치의 것. 대기 holdout이면 산란만 0 |
| `SkyAtmosphereDistantLightScatteredLuminance` | 먼 하늘빛 LUT |
| `SkyLightEnvironmentSample` | sky light cubemap × 색. sky light가 없으면 0 |
| `MainDirectionalLightIlluminance`·`Direction` | 우선순위가 가장 높은 방향 광원의 지면 뒤 색과 방향. 없으면 0과 (0, 0, 1) |

- 장면 상수는 `ComputeSceneConstants`가 광원 테이블에서 만든다.
- LUT를 읽는 노드는 텍스처 자리를 최대 넷 쓴다. 텍스처 상한이 16인 형식(D3D11, GLES)에서 조명을 받는 재질이 이 노드를 많이 쓰면 상한을 넘어 그 형식의 쿠킹 오류가 난다(7.4절 규칙). 하늘 돔처럼 Unlit인 재질은 넘지 않는다.
- LUT는 base pass보다 먼저 만든다. 구름 그림자와 불투명 그림자는 그 앞에 끝나 있다.
- 하늘 재질(isSky)은 직교 view에서 먼 평면보다 멀면 clip z를 먼 깊이로 막는다(UE와 같다).

**대기의 불투명 그림자.** 방향 광원에 `castShadowsOnAtmosphere`(기본 끔)를 둔다. 켜진 대기 광원의 배치된 가장 먼 cascade 하나를 읽는다. 구름이 읽는 단과 같고, 그 단의 구는 가까운 평면부터 잡는다.

- 곱하는 곳은 sky view LUT, 공중 원근 볼륨, 대기 밖 카메라의 직접 적분, 구름 위 공중 원근이다. 단일 산란의 행성 그림자 항에만 곱하고 다중 산란은 그대로다.
- 실시간 sky light capture의 LUT는 곱하지 않는다(UE와 같다).
- `render.sky_atmosphere.sample_light_shadowmap`을 끄면 모두 끈다.
- 그림자 식은 구름이 쓰던 함수를 공용 헤더로 옮겨 같이 쓴다. 광원마다 (그림자 데이터 위치, fade 배율, fade offset, 켬)을 `CloudShadowSampling` 상수와 그 buffer 끝에 둔다. GLES의 compute uniform 상한 때문에 LUT CS는 buffer를 읽는다.

**화소별 투과율.** 방향 광원에 `perPixelAtmosphereTransmittance`(기본 끔)를 둔다. 켜진 대기 광원은 표면마다 색 = 우주 색 × T(표면 위치)를 쓴다.

- 쓰는 곳은 Deferred 조명, 반투명 조명 볼륨 주입, Forward+ 불투명이다. 반투명 표면, 볼륨 안개, 구름은 지면 투과율 색을 그대로 쓴다.
- 값은 view의 광원 데이터에 붙인 기록(우주 색, 행성 중심, 매질 상수 — float4 여섯)에서 셰이더가 적분한다. 광원 칸 8.y가 기록 위치이고 0이면 없다.
- 지면보다 낮은 표면은 지면 바로 위로 올려 계산한다.

**직교 view.** 광선의 시작은 화소마다 가까운 평면 위의 점이고 방향은 모두 같다.

- 하늘의 원반과 대기 밖 직접 적분, 공중 원근 볼륨은 그 점에서 시작한다. 지면보다 낮은 시작점은 지면 5 m 위로 올린다. sky view LUT는 카메라 높이 하나로 만든다.
- 공중 원근의 거리는 가까운 평면에서 광선 방향으로 잰 길이다. 시작 거리에 가까운 평면을 더하지 않는다.
- 구름 위 공중 원근은 실제 위치를 넘긴다.
- "직교 view를 보정하지 않는다"는 Warning을 없앤다.

- **UE와 다른 점(FUD8).** UE는 이 노드들을 base pass 밖에서도 셰이더에 넣지만, 깊이·그림자 pass의 view 상수에는 LUT가 없거나 이전 프레임 것이다. Rocks는 텍스처 값을 색 pass로 한정하고 나머지는 0으로 정한다. 주 방향 광원 값은 UE가 forward 광원 구조체가 있는 pass에서만 주지만 Rocks는 모든 메시 pass에서 준다.
- **UE와 다른 점(FUD9).** 화소별 투과율을 UE는 투과율 LUT로 읽는다. Rocks의 Deferred 조명은 D3D11 텍스처 자리 16을 다 써서, 같은 표본 수(10)의 적분을 셰이더에서 한다. Forward+ 불투명도 UE는 화소 안개를 켠 재질만 화소별이지만 Rocks는 두 경로가 같은 빛을 내도록 늘 적용한다. UE는 가상 지면 아래 표면을 완전히 검게 하지만 Rocks는 지면 값을 쓴다.
- **UE와 다른 점(FUD10).** UE의 직교 보정은 km 위치에 cm 위치를 더하고, 공중 원근에서 상대 위치를 두 번 더한다. Rocks는 위의 식을 쓴다.

**시험.** 단위: 장면 상수의 대기 광원 값(대기 있음·없음, 광원 없음), 새 광원 속성의 전달과 검사, cascade 구의 near 확장, view별 불투명 그림자 칸, 화소별 투과율 기록과 CPU 적분이 LUT와 맞는지, 직교 광선 시작점과 공중 원근의 거리. 화면: 장면 SV(`MaterialSceneSkyValues`)가 노드 값을 CPU 참조와 대조하고, 벽 그림자가 대기 산란을 줄이는지, 화소별 투과율이 높은 곳에 있는 판의 색을 참조 비율만큼 바꾸는지, 직교 view의 하늘이 CPU 참조와 맞는지 확인한다(Deferred·Forward+).

## 53.7 FU7 — decal의 장면 텍스처와 깊이 사본(개정 654)

**목표.** 세 가지를 마친다.

- decal 재질이 장면 깊이, custom depth·stencil, world 법선을 읽지 못해 0이다. UE decal은 이 넷을 읽는다.
- OpenGL 계열에서 깊이를 attachment로 묶은 채 같은 텍스처를 읽는다. 결과가 정의되지 않는다.
- 굴절 누적 pass가 읽는 장면 값(깊이, GBuffer, AO decal 뒤의 AO)을 GPU에서 대조한 적이 없다.

**decal이 읽는 값.** decal pass가 문맥 기능 SCENE을 공급한다. 읽을 수 있는 id는 번역기가 이미 UE처럼 넷으로 제한한다.

| id | 값 |
|---|---|
| SceneDepth | 장면 깊이. MSAA view는 resolve된 깊이 |
| CustomDepth, CustomStencil | custom depth pass의 값. 아직 그리지 않았으면 먼 깊이와 0 |
| WorldNormal | GBuffer 법선. 읽을 GBuffer 법선이 없는 단계에서는 깊이로 되살린 면 법선 |

- 면 법선은 그 화소와 좌우·상하 이웃의 깊이로 구한다. 이웃 둘 가운데 깊이 차가 작은 쪽을 쓰고, view 사각형 밖 이웃은 쓰지 않는다.
- 면 법선을 쓰는 단계는 셋이다. base pass 앞의 DBuffer 단계, Forward+의 Emissive 단계, 그리고 법선을 쓰는 GBuffer decal(GBuffer A가 렌더 타깃이다)이다. 렌더러가 이때 1×1 검정을 묶고, 셰이더는 저장된 법선이 비어 있으면 깊이로 되살린다.
- custom depth는 `render.custom_depth.order`에 따라 DBuffer decal보다 늦을 수 있다(값 1). 그때 DBuffer decal이 custom depth를 읽으면 Warning을 한 번 낸다.

**깊이 사본.** OpenGL 계열에서는 attachment로 묶은 깊이와 읽는 깊이가 같은 텍스처일 때만 R32Float 사본을 만들어 읽는다. 해당하는 pass는 decal과 장면을 읽는 반투명이다(굴절 누적은 깊이를 묶지 않고 셰이더에서 비교하므로 사본이 필요 없다). view마다 한 번 만들어 같이 쓰고, base pass나 물 pass가 깊이를 바꾸면 다시 만든다. 정의되지 않은 동작이라는 Warning은 없앤다.

- **UE와 다른 점(FUD11).** UE는 법선을 쓰는 decal이 WorldNormal을 읽으면 DBuffer를 켠 프로젝트가 아닌 한 컴파일 오류를 낸다. Rocks는 한 재질을 Deferred와 Forward+ 양쪽으로 쿠킹하므로, 두 경로 모두 UE의 DBuffer decal과 같은 면 법선을 준다.
- **UE와 다른 점(FUD12).** UE의 `r.Decal.NormalReprojectionEnabled`(기본 끔)는 이전 프레임 GBuffer 법선을 재투영해 면 법선을 다듬는다. DBuffer decal을 쓰는 Rocks의 Forward+에는 GBuffer 법선이 없어 두지 않는다.

**시험.** 단위: 깊이로 되살린 법선(기운 평면, 깊이 경계, view 가장자리), 깊이 사본이 필요한 조건. 화면: 장면 DS(`MaterialSceneDecalSupply`)를 Deferred와 Forward+로 그린다. decal 둘이 읽은 깊이·custom depth·stencil·법선을 CPU 값과 대조하고, AO decal을 건 뒤 굴절 판의 누적 offset이 깊이·AO·법선에서 계산한 값과 같은지 본다.

## 53.8 FU8 — upscale 필터·SMAA·responsive AA(개정 655)

**목표.** 네 가지를 마친다.

- 내장 upscale에 UE의 남은 필터 셋과 선명화를 더한다.
- SMAA를 더한다. FXAA보다 가장자리를 덜 흐리고, 이력이 없어 잔상이 없다.
- 반투명 재질의 `responsiveAntialiasing`은 값만 있고 렌더러가 읽지 않는다. 켜면 TAA가 그 화소의 이력을 덜 쓰게 한다.
- 색 있는 가장자리로 AA와 선명화의 채널 가중을 대조한다. 지금 시험 장면은 회색이라 가중이 틀려도 통과한다.

**upscale 필터.** `UpscaleMethod`의 번호를 UE `r.Upscale.Quality`와 같게 맞춘다. 렌즈 왜곡의 재표본도 같은 필터를 쓴다.

| 값 | 필터 | 표본(bilinear) |
|---|---|---|
| 0 Nearest | 가장 가까운 texel | 1 |
| 1 Bilinear | bilinear | 1 |
| 2 Directional | 네 모서리 평균으로 가장자리 방향을 구해 그 방향으로 흐리고 선명화 | 6 |
| 3 CatmullRom(기본) | 모서리를 뺀 Catmull-Rom | 5 |
| 4 Lanczos | Lanczos 3, 모서리 셋씩을 뺀다 | 13 |
| 5 Gaussian | 반지름 3 Gaussian에서 Laplacian을 뺀다 | 32 |

- Gaussian이 빼는 양은 softness × (1 − 입력 넓이 ÷ 출력 넓이)다. `render.upscale.softness`(기본 1, [0, 1])가 정한다. 렌즈 왜곡은 크기가 같으므로 빼지 않는다.
- `render.upscale.sharpening`(기본 0, [0, 1])은 필터를 거친 출력에 건다. 휘도 Y = R + 2G + B에 (4Y − 이웃 넷의 합) × 세기를 더하고 색차는 그대로 둔다. 크기를 바꾸는 upscale에서만 건다.
- UE의 `SmoothStep`은 보조 upscale 전용이고 `Area`는 모바일 축소 전용이라 두지 않는다.

**SMAA.** `AntiAliasingMethod::Smaa`(UE 번호 5)다. Jimenez 등의 SMAA 1x를 그대로 옮긴다(MIT — 옮긴 셰이더와 테이블 코드에 저작권 문구를 남긴다). 자리는 FXAA와 같고 셋으로 나눈다.

| pass | 입력 | 출력 |
|---|---|---|
| 가장자리 | tone map 전 장면 색(pre-exposure를 곱한 값) | RG8 — 왼쪽·위 가장자리 |
| 가중 | 가장자리, 넓이 테이블 | RGBA8 — 이웃과 섞는 비율 |
| 섞기 | tone map 결과, 가중 | tone map과 같은 형식 |

- 품질은 `render.smaa.quality`(기본 2)다. 값은 셰이더 상수로 준다.

| 품질 | 임계값 | 직선 탐색 | 대각선 탐색 | 모서리 둥글림 |
|---|---|---|---|---|
| 0 | 0.15 | 4 | 없음 | 없음 |
| 1 | 0.1 | 8 | 없음 | 없음 |
| 2 | 0.1 | 16 | 8 | 25 |
| 3 | 0.05 | 32 | 16 | 25 |

- `render.smaa.edge_mode`는 가장자리를 색(0, 기본)이나 휘도(1)로 찾는다.
- `render.smaa.visualization`은 가장자리(1), 가중(2), 가중이 있는 화소를 빨강으로 칠한 화면(3)을 보인다.
- 넓이 테이블(160×80, RG8)은 첫 사용 때 CPU가 계산해 텍스처 하나로 두고 다시 쓴다. 원본 테이블과 byte까지 같다. 탐색 길이 테이블은 두지 않고 셰이더가 같은 값을 계산한다.
- 알파는 1이다. 알파를 전파하는 view는 색과 같은 비율로 섞는다.

**responsive AA.** 재질의 `responsiveAntialiasing`을 켠 반투명은 장면 깊이의 stencil에 bit 하나(1 << 3)를 쓴다. TAA는 화소에 가장 가까운 입력 texel의 bit가 켜져 있으면 이번 프레임의 비율을 1/4로 올린다(보통 0.04).

- 대상은 TAA를 쓰는 1표본 view의 Standard와 AfterDOF 반투명이다. AfterMotionBlur, 곱하기, holdout pass는 TAA 뒤에 합치거나 색을 새로 그리지 않으므로 쓰지 않는다.
- 해당하는 재질이 없으면 pass와 셰이더 입력이 지금과 같다.

**CVar.** `render.anti_aliasing.method`(0 없음, 1 FXAA, 2 TAA — 기본, 5 SMAA), `render.upscale.quality`와 위 값들이다. 호스트가 `FillPostAntiAliasingSettings`로 view의 후처리 설정에 채운다. view 출력 사각형이 표시 대상을 벗어나면 렌더러는 대상 형식이 다를 때와 같이 Error를 남기고 그 프레임을 그리지 않는다.

- **UE와 다른 점(FUD13).** UE의 선명화는 compute 그룹 16×16 안의 이웃만 정확하고 경계는 `r.Upscale.SharpeningQuality`로 근사한다. Rocks는 pixel shader에서 이웃 넷을 모두 같은 필터로 구한다. 경계가 없으므로 품질 값도 두지 않는다.
- **UE와 다른 점(FUD14).** UE의 SMAA는 stencil로 가장자리 화소만 골라 가중을 계산한다. Rocks는 stencil 없이 가장자리가 0인 화소에서 바로 0을 쓴다. 결과는 같다.
- **UE와 다른 점(FUD15).** UE의 반투명 pass는 깊이는 읽기 전용, stencil은 쓰기로 묶는다. Rocks의 깊이 attachment는 둘을 나누지 않으므로 bit를 쓰는 pass는 깊이를 쓰기로 묶고(깊이 쓰기는 끈다), 그 pass가 장면 깊이를 읽으면 53.7절의 깊이 사본을 읽는다.
- **UE와 다른 점(FUD16).** UE의 Lanczos는 첫 가중만 다른 다섯의 절반 배율이라 좌우가 다르고, 출력 화소가 입력 texel 중심에 오면 0으로 나눈다. Rocks는 여섯 가중에 같은 식을 쓴다.

**시험.** 단위: 넓이 테이블의 byte 합과 표본, 필터 가중(합 1, 손 계산), 설정의 CVar 전달과 범위 거부, 출력 사각형 검사, responsive bit를 쓰는 조건. 화면: 마무리 프레임 시험에 색 있는 가장자리 장면을 더해 여섯 필터, 선명화, FXAA, SMAA(품질 넷, 색·휘도)를 CPU 참조와 대조한다. TAA 시험은 bit가 켜진 영역의 비율이 CPU 참조와 같은지 본다. 장면 RA는 두 렌더 경로에서 반투명 판 넷(DOF 앞·뒤 × 켬·끔)을 그려, TAA view의 stencil bit가 켠 판이 보이는 화소에만 있고 AA가 없는 view에는 없는지 본다.

## 53.9 FU9 — 실행 중 반사 capture 갱신(개정 656)

**지금.** 반사 capture는 장면에 들어오거나 값이 바뀔 때만 찍는다(30.3절). 다시 찍으라고 요청할 수 없고, 나중에 찍힌 capture와 다시 찍은 capture가 한 프레임 만에 바뀐다. 컴포넌트의 실행 중 capture 값(`runtimeCapture`, `runtimeSkylightScale`, `maxViewDistance`, `finiteFarPlane`)은 렌더러에 가지 않는다.

**다시 찍는 조건.** 찍는 위치, 소스(장면 또는 지정 cube), 지정 cube와 각도, 실행 중 capture 값이 바뀌면 다시 찍는다. 밝기, 영향 반경, 상자 크기만 바뀌면 셰이딩 값만 바꾼다. 컴포넌트의 값 setter는 항목을 지우고 다시 만들지 않고 값 교체를 보낸다.

**다시 찍기 요청.** 게임은 `ReflectionCaptureComponent::RefreshCapture(immediate, smoothBlend)`를 부른다. 장면 전체는 `RenderSceneSubsystem::RefreshReflectionCaptures()`다(에디터 명령용 — UE `Build Reflection Captures`). 요청은 장면 변경 목록의 `reflectionCaptureRefreshes`로 간다.

- `immediate`는 프레임 예산과 상관없이 다음 준비된 프레임에 찍고 fade-in을 하지 않는다.
- `smoothBlend`는 옛 내용에서 새 내용으로 `render.reflection_capture.smooth_blend_time`(기본 0.5초, 0이면 바로 바꿈) 동안 섞는다.

**찍는 순서.** 첫 적재분은 지금처럼 한 프레임에 모두 찍는다. 그 뒤 대기는 immediate, 다시 찍기 요청, 첫 view에 가까운 것, 먼저 바뀐 것 순이다. 프레임마다 `render.reflection_capture.captures_per_frame`개를 찍고 immediate는 이 수에 넣지 않는다.

**계속 찍기.** `render.reflection_capture.runtime_mode`가 0이면 대기가 없는 프레임에 `runtimeCapture`를 켠 capture를 가장 오래된 것부터 다시 찍는다. 1(기본)이면 바뀌거나 요청할 때만 찍는다. 실시간 갱신이 꺼진 view만 있는 프레임(`ViewDesc::realtimeUpdate`)에는 계속 찍지 않는다.

**fade-in.** 첫 적재가 끝난 뒤 처음 셰이딩에 드는 capture는 `render.reflection_capture.fade_in_time`(기본 0.5초, 0이면 바로) 동안 0에서 1로 올라온다. 합성의 거리 알파에 곱하므로 모자란 몫은 아래 capture나 sky light가 채운다.

**부드러운 교체.** 새 내용은 새 slot에 찍고 옛 slot은 섞기가 끝날 때 놓는다. 셰이더는 두 slot을 읽어 선형으로 섞는다. 빈 slot이 한도 안에 없으면 그 자리에 바로 찍는다. 섞는 중인 capture에 다시 온 부드러운 요청은 섞기가 끝날 때까지 기다린다. 새 내용을 찍다가 준비 안 된 메시를 건너뛰었으면 옛 slot으로 되돌리고 다음 프레임에 다시 찍는다.

- 시간은 packet의 첫 실시간 view의 `realDeltaTime`(초)을 더한다. 게임 시간 배율과 멈춤의 영향을 받지 않는다. 실시간 view가 없으면 진행 중인 fade와 섞기를 바로 끝낸다. 갱신하지 않는 화면에 중간 상태가 남지 않는다.

| 셰이딩 데이터 칸(30.3절) | 전 | 뒤 |
|---|---|---|
| 1.w | 1 | fade [0, 1] |
| 6.w | 0 | 0 = 섞지 않음, 아니면 (옛 slot + 1) + 새 내용 비율 [0, 1) |

**실행 중 capture 값.** `runtimeCapture`를 켠 capture에만 쓴다(UE의 구운 capture에는 없는 값이다).

- `runtimeSkylightScale`(기본 0.1)은 capture view의 sky light 색에 곱한다. 실내에 하늘빛이 새는 양이다.
- `maxViewDistance`가 0보다 크면 capture view의 frustum에 그 거리의 먼 평면을 더한다. 넘은 물체를 고르지 않는다.
- `finiteFarPlane`까지 켜면 투영의 먼 평면도 그 거리다. 걸친 물체의 먼 화소가 잘리고 그 자리는 하늘로 남는다.

| CVar | 기본 | UE |
|---|---|---|
| `render.reflection_capture.runtime_mode` | 1 | `r.ReflectionCapture.Runtime.Mode`(0 계속, 1 한 번) |
| `render.reflection_capture.fade_in_time` | 0.5 | `r.ReflectionCapture.Runtime.FadeInTime` |
| `render.reflection_capture.smooth_blend_time` | 0.5 | `r.ReflectionCapture.Runtime.SmoothBlendTime` |

- **plane 모양은 두지 않는다(FUD17).** UE 5.8의 plane reflection capture는 셰이더에 식이 없다. 상자 갈래로 떨어지고 상자 크기가 0이라 올바른 반사가 나오지 않으며, 실행 중 capture 대상에서도 빠진다. Rocks는 컴포넌트를 데이터로만 받고 Warning으로 box나 sphere capture를 쓰라고 알린다. 거울 반사는 장면 capture(CR15)의 PlanarReflection이 맡는다.
- **UE와 다른 점(FUD18).** UE의 `RefreshCapture`는 `bRuntimeCapture`인 것만 다시 찍는다. Rocks는 구운 capture가 없고 모두 실행 중에 찍으므로 모두 다시 찍는다.
- **UE와 다른 점(FUD19).** UE의 계속 찍기는 언제나 가까운 것을 먼저 골라 먼 것이 갱신되지 않을 수 있다. Rocks는 가장 오래된 것부터 돈다.
- **UE와 다른 점(FUD20).** UE는 섞기용 slot 수를 `SmoothBlendSlots`로 미리 잡고 옛 내용을 복사한다. Rocks는 새 slot에 찍으므로 복사도 미리 잡는 slot도 없다.
- **UE와 다른 점(FUD21).** UE 5.8의 실행 중 capture는 재질 하나(`PostProcessMaterial`)를 cube에 입힐 수 있다. Rocks 컴포넌트에는 이 속성이 없고, 쓰는 곳이 생기면 더한다.
- face를 여러 프레임에 나눠 찍는 것과 활성 capture 수 제한은 최적화 단계에서 한다.

**시험.** 단위: 요청 순서와 예산, fade와 섞기의 시간 진행, slot 수명(섞기·제거·한도·되돌리기), 계속 찍기의 순환, 셰이딩만 바뀌는 값, 먼 평면(유한·무한 투영의 frustum과 깊이 복원), 셰이딩 데이터 칸, CPU 합성의 fade와 섞기, 설정 전달, 컴포넌트에서 변경 목록까지. 화면: 장면 RC(벽이 카메라 뒤의 발광판을 capture로만 비춘다)를 Forward+와 Deferred로 그린다.

- 섞기 0.25와 fade 0.5 프레임의 색은 양 끝 프레임의 색을 그 비율로 섞은 색과 같다(합성은 둘에 선형이다).
- 유한한 먼 평면이 자른 발광판의 반사는 그 거리에서 끝나는 발광판의 반사와 같다.
- sky light 배율 2가 더한 색은 배율 1이 더한 색의 두 배다.
