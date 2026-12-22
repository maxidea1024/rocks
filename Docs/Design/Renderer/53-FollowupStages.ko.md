# 53. 후속 묶음 설계(FU1–FU12)

상태: 렌더러 개정 647(2026-12-23 — 장 신설, FU1 구현. 빌드·시험은 묶음 끝).

앞 장들이 "후속(RS-T번호)"으로 남긴 일을 기능별로 묶어 순서대로 끝낸다. 각 단계의 세부는 구현 직전에 이 장의 절로 적는다. 빌드와 시험은 묶음 끝에 한 번이다.

## 53.0 단계

| 단계 | 흡수하는 항목 | 내용 |
|---|---|---|
| FU1 | RS-T6 | 렌더 설정의 호스트 연결(시작 설정·프레임 설정), 빠진 그림자·SSR·광원 atlas CVar |
| FU2 | RS-T27·T28·T29·T30 | isSky 재질의 sky pass, capture에서 하늘 처리, AP 볼륨 지평선 확인 |
| FU3 | RS-T9(품질·그림자 view 문맥)·T10·T19 | 그림자 품질 등급, 양면·자기 그림자 전용 시전, capture 그림자 분리 |
| FU4 | RS-T1·T2·T4·T5 | 텔레포트 velocity, 텍스처 크기 공급, 광원 거리 fade, light grid 넘침 진단 |
| FU5 | RS-T11(bounds·배경) | 최대 WPO 변위 bounds, 배경 프리미티브의 occlusion 제외 |
| FU6 | RS-T13 | 대기 불투명 그림자, 픽셀 transmittance, holdout, 직교 보정 |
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
