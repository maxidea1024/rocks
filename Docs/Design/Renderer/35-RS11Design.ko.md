# 렌더러(Renderer) 설계 — 35. RS11 설계(GI·반사 방식 선택, 간접광 배율, PathTracing 골격)

[목차로](README.ko.md)

## 35. RS11 설계(2026-12-13, 개정 294)

17절 RS11 행(GI·RT 연결점: `IndirectLightingInputs`, `RayScene` 자리, `RenderMode::PathTracing` 골격 — 선행 RS10)의 구현 설계다. 12절(GI 두 축과 PathTracing 연결점)을 코드로 옮긴다. 원문은 `R/` = `Engine/Source/Runtime/Renderer/Private/`, `SH/` = `Engine/Shaders/Private/`, `EN/` = `Engine/Source/Runtime/Engine/`이다.

### 35.1 UE 경로

**방식 선택.** `CommitIndirectLightingState`(R/IndirectLightRendering.cpp:570–655)가 view마다 한 번 diffuse 간접광 방식(Lumen → SSGI(5.8 폐기 예정) → Plugin, 아니면 Disabled), AO 방식, 반사 방식(Lumen 반사 → SSR, 아니면 Disabled)을 고른다. 요청은 후처리 `DynamicGlobalIlluminationMethod`(None·Lumen·ScreenSpace·Plugin)·`ReflectionMethod`(None·Lumen·ScreenSpace)이고, Lumen을 요청했지만 쓸 수 없으면 조용히 다음 방식으로 내려간다(SSR은 `ReflectionMethod != None`이면 켤 수 있다 — 34.1절).

**간접광 배율.** View 상수(R/SceneRendering.cpp:2047–2067): `IndirectLightingColorScale` = 후처리 `IndirectLightingColor` × `IndirectLightingIntensity`(기본 흰색·1), `PrecomputedIndirectLightingColorScale`은 같은 값이지만 Lumen diffuse GI가 켜진 view는 0(라이트맵 GI 끔 — 정적 광원 직접광도 빠지는 부작용, UE 주석), `PrecomputedIndirectSpecularColorScale`도 같은 값이지만 Lumen 반사가 켜지면 0(반사 capture 끔). 소비: 정적 간접 diffuse(SH/BasePassPixelShader.usf:736–737 — 라이트맵·간접 cache·volumetric lightmap), 반사 capture 합(SH/ReflectionEnvironmentComposite.ush:213–216 — "while we have only accumulated reflection captures": capture 합과 평균 밝기에만 곱하고 sky 반사는 그 뒤에 배율 없이 더한다, SSR도 곱하지 않는다). sky light 확산은 곱하지 않는다(sky light 색이 따로 있다).

**PathTracing 리셋.** view 상태의 누적(`FSceneViewState::PathTracingInvalidate` — R/PathTracing.cpp:3960–3985: 누적 radiance·분산·albedo·법선·깊이를 버리고 표본 번호 0)을 다음이 부른다(R/SceneVisibility.cpp:5505–5535, R/PathTracing.cpp:4300–4470):
- 장면 무효화 카운터(`FScene::InvalidatePathTracedOutput` — R/RendererScene.cpp:3287–3295, 프리미티브 추가·삭제·변환·머티리얼·광원 변경 등에서 증가)가 view가 기억한 값과 다르다.
- 카메라 이동이 크다(`IsLargeCameraMovement` — 각 0.18°, 위치 0.001 cm), 투영 행렬(view → clip, AA jitter 없음)이 다르다, camera cut, 강제 리셋.
- 설정 차이(`FPathTracingConfig::IsDifferent` — 최대 표본·bounce·필터 폭·view 사각형 등, :808–848), 노출이 충분히 다름(대화형), sky light 색 변화.
- offline 렌더는 cut·강제 리셋만 본다(Rocks는 대화형만 — 오프라인 렌더는 후속).

PathTracing은 하드웨어 ray tracing(`RHI_RAYTRACING`)에서만 돈다.

### 35.2 Rocks 설계

- **요청(후처리).** `PostSettings::dynamicGlobalIlluminationMethod`(`DynamicGiMethod` — None·VoxelConeTracing·Radia·RayTraced, 계획 14.3절)·`reflectionMethod`(`ReflectionMethod` — None·ScreenSpace·Radia·RayTraced)와 `indirectLightingColor`(선형 RGB, 기본 1)·`indirectLightingIntensity`(기본 1, [0, ∞)). 기본 요청은 GI None·반사 ScreenSpace다(지금 동작 — UE 새 프로젝트 기본은 Lumen 둘이지만 Radia가 들어오기 전까지 기본 요청을 Radia로 두면 모든 view가 낮춤 경고를 낸다. Radia 단계에서 기본을 다시 정한다).
- **결정(resolve).** view마다 `ResolveIndirectLightingMethods(post, caps)`가 요청을 실제 방식으로 정한다. 구현되지 않았거나 장치가 못 하는 방식(VoxelConeTracing·Radia — 구현 전, RayTraced — `RayScene` 없음)은 profile 순서(GI: 요청 → None, 반사: 요청 → ScreenSpace)로 낮추고 낮춘 사유를 결과에 남긴다(`IndirectLightingResolution` — 요청·결정·사유). 렌더러는 (요청, 사유) 조합마다 처음 한 번 Warning을 남긴다(조용한 대체 금지 — UE는 조용히 내린다). 반사 None이면 SSR을 그리지 않는다(UE `ReflectionMethod != None`). 결정은 view 후처리에서 계산하는 순수 함수라 view·결과에 칸을 두지 않는다(첫 방식 단계에서 pass 구성이 결정을 읽는다).
- **간접광 배율(View 상수).** `indirectLightingColorScale`, `precomputedIndirectLightingColorScale`(결정 GI가 Radia이거나, VoxelConeTracing이고 적분 모드가 1 이상이면 0 — 개정 751, 30.6.5절), `precomputedIndirectSpecularColorScale`(결정 반사가 Radia면 0)이다. 정적 간접 diffuse 소비자는 아직 없다(라이트맵 bake — 계획 14.10절 전). 반사 capture 합(공용 `ReflectionCaptureComposite` — Deferred 반사 pass·Forward+·반투명이 같이 쓴다)에 sky 반사를 더하기 전에 `precomputedIndirectSpecularColorScale`을 곱한다(UE 순서 — sky 반사·SSR은 곱하지 않는다. 평균 밝기 칸은 Rocks에 없다 — 라이트맵 밝기 정규화와 같이 들어온다).
- **`IndirectLightingInputs`·제품 합성·`RayScene`.** 12.2절의 입력 묶음과 screen-space 제품 합성(F12)·world-space 표본 함수는 그것을 쓰는 첫 방식(SVOTI·Radia 단계)과 같이 넣는다 — 소비자 없는 자원·pass를 미리 두지 않는다(결정). `RayScene`은 RHI에 ray tracing API가 생길 때(계획 14.4절)까지 없음이고 RayTraced GI·반사·PathTracing은 결정에서 "RayScene 없음"이다.
- **PathTracing 모드.** `ViewDesc::renderMode`(`RenderMode` — Raster·PathTracing). PathTracing view는 path tracer(하드웨어 RT 또는 compute fallback — 계획 14.3절, 별도 스펙)가 생기기 전까지 `Unsupported`다: 렌더러는 그 view의 패스를 만들지 않고 결과에 실패를 싣고 Error를 한 번 남긴다(Raster로 몰래 바꾸지 않는다 — 12.3절). 다른 view는 그대로 그린다. 누적 상태(`PathTracingAccumulation` — 표본 번호, 기억한 장면 무효화 값·카메라 위치·회전·투영·설정)와 리셋 규칙(`PathTracingShouldReset` — 35.1절의 대화형 규칙, UE 문턱 그대로)은 지금 넣고 단위 시험한다(path tracer가 그대로 쓴다). 장면 무효화 카운터는 `Renderer::ApplyFrame`이 인스턴스·메시·머티리얼·광원·sky·안개·대기 변경이 있는 프레임마다 올린다.

### 35.3 나눔

| 단계 | 내용 |
|---|---|
| RS11a | GI·반사 방식 요청·결정·낮춤(경고 한 번), 반사 None이면 SSR 끔, View 간접광 배율 셋과 image based reflection 배율 적용 |
| RS11b | `RenderMode::PathTracing` — 누적 상태·리셋 규칙(단위 시험), 장면 무효화 카운터, 미지원 view `Unsupported`(다른 view는 그대로) |

### 35.4 완료 기준

- **RS11a**: 결정 표 단위 시험(요청 넷 × 장치 능력 — 낮춤 사유·순서), 경고는 조합마다 한 번, `indirectLightingIntensity`·색이 배율 셋을 정하고 Radia 결정이면 정적 배율이 0(단위 시험), 반사 None이면 SSR 등급 Off(단위 시험). self-test 장면 U(장면 G 큐브 + 반사 capture 하나, 간접광 프레임 — sky light): `indirectLightingIntensity` 1·0.5·0 판의 Deferred·Forward+ 장면 색이 선형(0.5 판 = 두 판 평균, half 허용 안), 0 판과 1 판이 다른 픽셀 ≥ 256(capture 몫 — 0 판도 sky 반사·확산은 남는다), GI 요청 VoxelConeTracing·Radia·RayTraced 판의 직접광·간접광 프레임이 GI None 판과 byte 같다(17절 RS11 "방식 없음 view와 방식 있는 view의 직접광 동일").
- **RS11b**: 리셋 규칙 단위 시험(무효화 값·각 0.18° 경계·위치 0.001 cm 경계·투영·cut·강제·설정 차이, 같은 입력이면 표본 번호가 오른다), `ApplyFrame` 변경 종류마다 카운터가 오르고 빈 프레임은 그대로, PathTracing view가 있는 프레임은 그 view를 그리지 않고(`Renderer::Views`에 없음, `UnsupportedViewCount`) Error 한 번이고 같은 packet의 Raster view는 그대로 만든다(단위 시험 — 렌더러가 그 view를 view 목록에서 빼므로 GPU pass는 Raster view만 받는다, self-test 대조는 path tracer 단계에서).

### 35.5 구현 기록

**RS11a(2026-12-13, 개정 295).**

- **요청·결정**: `PostSettings`에 `DynamicGiMethod`·`ReflectionMethod`(+ `Last*` 상한)와 `indirectLightingColor`·`indirectLightingIntensity`. `Renderer/IndirectLighting.h` — `ResolveIndirectLightingMethods`(GI: VoxelConeTracing·Radia 구현 전, RayTraced RayScene 없음 → None, 반사: Radia·RayTraced → ScreenSpace), `ComputeIndirectLightingScales`, `IndirectLightingLoweringText`. 결정은 view 후처리에서 그때그때 계산한다(순수 함수 — `FillViewConstants`·`BuildViews`, `RenderView`에 칸을 두지 않는다). view 검사가 모르는 방식·유한하지 않은 색·세기를 거부한다. `Renderer::BuildViews`가 (축, 요청)마다 Warning을 한 번 남긴다(`indirectLoweringReported_` bit). 반사 None이면 `SelectScreenSpaceReflectionQuality`가 Off다.
- **View 상수**: `indirectLightingColorScale`·`precomputedIndirectLightingColorScale`·`precomputedIndirectSpecularColorScale`(float4, w 0). `ReflectionCaptureComposite`가 capture 합에만 정적 반사 배율을 곱한다(sky 반사는 그대로 — UE 순서, 35.1절 바로잡음: 처음 글은 sky 반사까지 곱한다고 적었다).
- **시험**: `IndirectLightingTests` 5(결정 표·배율·반사 None SSR 끔·view 검사·상수·경고 한 번). self-test 장면 U(장면 G 큐브 + capture 하나(밝기 4 — 밝기 1이면 Deferred에서 capture 몫이 바뀐 픽셀이 50뿐이었다), 간접광 프레임): 세기 1·0.5·0 선형 대조 D3D12 Deferred 바뀜 1008·Forward+ 1502, 어긋남 0, GI 요청 판 셋(VoxelConeTracing·Radia·RayTraced)은 GI 없음 판과 직접광·그림자·간접광 프레임이 byte 같다(D3D11·Vulkan software 같은 값, OpenGL ES Deferred 바뀜 197 — GBuffer D가 없어 D 모델 큐브를 그리지 않는다, 하한 128, 모두 PASS).
- **Sandbox 스택**: 장면 U도 장면 T처럼 따로 함수(`RunIndirectLightingScenes`)와 heap readback이다.

**RS11b(2026-12-13, 개정 296).**

- **모드**: `ViewDesc::renderMode`(`RenderMode` — Raster·PathTracing, `LastRenderMode`), `PostSettings::pathTracingSamplesPerPixel`(2048)·`pathTracingMaxBounces`(32 — UE 기본). view 검사가 모르는 모드와 표본 수 0을 거부한다.
- **누적·리셋**: `Renderer/PathTracing.h` — `PathTracingSettingsOf`, `PathTracingFrame`(장면 무효화 값·카메라·회전·jitter 없는 투영·사각형·설정·cut·강제), `PathTracingAccumulation`, `PathTracingShouldReset`, `AdvancePathTracingAccumulation`(리셋이면 0, 목표 표본 수에서 멈춤). 카메라 판정은 TAA와 같은 `IsLargeCameraMovement`를 문턱 인자 판으로 넓혀 쓴다(PathTracing 0.18°·0.001 cm, TAA 75°·10000 cm 그대로).
- **렌더러**: `Renderer::PathTracingInvalidation`(장면 변경 packet마다 +1 — 인스턴스·메시·머티리얼·profile·광원·반사 capture·decal·sky·안개·대기·엔진 기본 머티리얼, 로드 대기 수만은 아님), PathTracing view는 view 목록에서 빼고 `UnsupportedViewCount`를 올리며 Error를 한 번 남긴다.
- **시험**: `PathTracingTests` 3(리셋 규칙 경계, 표본 진행·상한·리셋, 렌더러 카운터·제외·Error 한 번), `Temporal` 21 그대로. D3D12 self-test PASS(셰이더 변경 없음 — 장치 하나).
