# 렌더러(Renderer) 설계 — 35. RS11 설계(GI·반사 방식 선택, 간접광 배율, PathTracing 골격)

[목차로](README.ko.md)

## 35. RS11 설계(2026-12-13, 개정 294)

17절 RS11 행(GI·RT 연결점: `IndirectLightingInputs`, `RayScene` 자리, `RenderMode::PathTracing` 골격 — 선행 RS10)의 구현 설계다. 12절(GI 두 축과 PathTracing 연결점)을 코드로 옮긴다. 원문은 `R/` = `Engine/Source/Runtime/Renderer/Private/`, `SH/` = `Engine/Shaders/Private/`, `EN/` = `Engine/Source/Runtime/Engine/`이다.

### 35.1 UE 경로

**방식 선택.** `CommitIndirectLightingState`(R/IndirectLightRendering.cpp:570–655)가 view마다 한 번 diffuse 간접광 방식(Lumen → SSGI(5.8 폐기 예정) → Plugin, 아니면 Disabled), AO 방식, 반사 방식(Lumen 반사 → SSR, 아니면 Disabled)을 고른다. 요청은 후처리 `DynamicGlobalIlluminationMethod`(None·Lumen·ScreenSpace·Plugin)·`ReflectionMethod`(None·Lumen·ScreenSpace)이고, Lumen을 요청했지만 쓸 수 없으면 조용히 다음 방식으로 내려간다(SSR은 `ReflectionMethod != None`이면 켤 수 있다 — 34.1절).

**간접광 배율.** View 상수(R/SceneRendering.cpp:2047–2067): `IndirectLightingColorScale` = 후처리 `IndirectLightingColor` × `IndirectLightingIntensity`(기본 흰색·1), `PrecomputedIndirectLightingColorScale`은 같은 값이지만 Lumen diffuse GI가 켜진 view는 0(라이트맵 GI 끔 — 정적 광원 직접광도 빠지는 부작용, UE 주석), `PrecomputedIndirectSpecularColorScale`도 같은 값이지만 Lumen 반사가 켜지면 0(반사 capture 끔). 소비: 정적 간접 diffuse(SH/BasePassPixelShader.usf:736–737 — 라이트맵·간접 cache·volumetric lightmap), image based reflection(반사 capture + sky 반사, SH/ReflectionEnvironmentComposite.ush:215–216 — SSR은 곱하지 않는다). sky light 확산은 곱하지 않는다(sky light 색이 따로 있다).

**PathTracing 리셋.** view 상태의 누적(`FSceneViewState::PathTracingInvalidate` — R/PathTracing.cpp:3960–3985: 누적 radiance·분산·albedo·법선·깊이를 버리고 표본 번호 0)을 다음이 부른다(R/SceneVisibility.cpp:5505–5535, R/PathTracing.cpp:4300–4470):
- 장면 무효화 카운터(`FScene::InvalidatePathTracedOutput` — R/RendererScene.cpp:3287–3295, 프리미티브 추가·삭제·변환·머티리얼·광원 변경 등에서 증가)가 view가 기억한 값과 다르다.
- 카메라 이동이 크다(`IsLargeCameraMovement` — 각 0.18°, 위치 0.001 cm), 투영 행렬(view → clip, AA jitter 없음)이 다르다, camera cut, 강제 리셋.
- 설정 차이(`FPathTracingConfig::IsDifferent` — 최대 표본·bounce·필터 폭·view 사각형 등, :808–848), 노출이 충분히 다름(대화형), sky light 색 변화.
- offline 렌더는 cut·강제 리셋만 본다(Rocks는 대화형만 — 오프라인 렌더는 후속).

PathTracing은 하드웨어 ray tracing(`RHI_RAYTRACING`)에서만 돈다.

### 35.2 Rocks 설계

- **요청(후처리).** `PostSettings::dynamicGlobalIlluminationMethod`(`DynamicGiMethod` — None·VoxelConeTracing·Radia·RayTraced, 계획 14.3절)·`reflectionMethod`(`ReflectionMethod` — None·ScreenSpace·Radia·RayTraced)와 `indirectLightingColor`(선형 RGB, 기본 1)·`indirectLightingIntensity`(기본 1, [0, ∞)). 기본 요청은 GI None·반사 ScreenSpace다(지금 동작 — UE 새 프로젝트 기본은 Lumen 둘이지만 Radia가 들어오기 전까지 기본 요청을 Radia로 두면 모든 view가 낮춤 경고를 낸다. Radia 단계에서 기본을 다시 정한다).
- **결정(resolve).** view마다 `ResolveIndirectLightingMethods(post, caps)`가 요청을 실제 방식으로 정한다. 구현되지 않았거나 장치가 못 하는 방식(VoxelConeTracing·Radia — 구현 전, RayTraced — `RayScene` 없음)은 profile 순서(GI: 요청 → None, 반사: 요청 → ScreenSpace → None)로 낮추고 낮춘 사유를 결과에 남긴다(`IndirectLightingResolution` — 요청·결정·사유). 렌더러는 (요청, 사유) 조합마다 처음 한 번 Warning을 남긴다(조용한 대체 금지 — UE는 조용히 내린다). 반사 None이면 SSR을 그리지 않는다(UE `ReflectionMethod != None`). `RenderViewResult`에 결정을 싣는다.
- **간접광 배율(View 상수).** `indirectLightingColorScale`, `precomputedIndirectLightingColorScale`(결정 GI가 Radia면 0), `precomputedIndirectSpecularColorScale`(결정 반사가 Radia면 0)이다. 정적 간접 diffuse 소비자는 아직 없다(라이트맵 bake — 계획 14.10절 전). 반사 capture·sky 반사(image based reflection — Deferred 반사 pass `ReflectionEnvironmentPixel`, Forward+ `ForwardSkyLightingSurface`)는 SSR을 더하기 전에 `precomputedIndirectSpecularColorScale`을 곱한다(UE 순서 — SSR은 곱하지 않는다, 반사 capture 표지 알파도 휘도로 곱한다).
- **`IndirectLightingInputs`·제품 합성·`RayScene`.** 12.2절의 입력 묶음과 screen-space 제품 합성(F12)·world-space 표본 함수는 그것을 쓰는 첫 방식(SVOTI·Radia 단계)과 같이 넣는다 — 소비자 없는 자원·pass를 미리 두지 않는다(결정). `RayScene`은 RHI에 ray tracing API가 생길 때(계획 14.4절)까지 없음이고 RayTraced GI·반사·PathTracing은 결정에서 "RayScene 없음"이다.
- **PathTracing 모드.** `ViewDesc::renderMode`(`RenderMode` — Raster·PathTracing). PathTracing view는 path tracer(하드웨어 RT 또는 compute fallback — 계획 14.3절, 별도 스펙)가 생기기 전까지 `Unsupported`다: 렌더러는 그 view의 패스를 만들지 않고 결과에 실패를 싣고 Error를 한 번 남긴다(Raster로 몰래 바꾸지 않는다 — 12.3절). 다른 view는 그대로 그린다. 누적 상태(`PathTracingAccumulation` — 표본 번호, 기억한 장면 무효화 값·카메라 위치·회전·투영·설정)와 리셋 규칙(`PathTracingShouldReset` — 35.1절의 대화형 규칙, UE 문턱 그대로)은 지금 넣고 단위 시험한다(path tracer가 그대로 쓴다). 장면 무효화 카운터는 `Renderer::ApplyFrame`이 인스턴스·메시·머티리얼·광원·sky·안개·대기 변경이 있는 프레임마다 올린다.

### 35.3 나눔

| 단계 | 내용 |
|---|---|
| RS11a | GI·반사 방식 요청·결정·낮춤(경고 한 번), 반사 None이면 SSR 끔, View 간접광 배율 셋과 image based reflection 배율 적용 |
| RS11b | `RenderMode::PathTracing` — 누적 상태·리셋 규칙(단위 시험), 장면 무효화 카운터, 미지원 view `Unsupported`(다른 view는 그대로) |

### 35.4 완료 기준

- **RS11a**: 결정 표 단위 시험(요청 넷 × 장치 능력 — 낮춤 사유·순서), 경고는 조합마다 한 번, `indirectLightingIntensity`·색이 배율 셋을 정하고 Radia 결정이면 정적 배율이 0(단위 시험). self-test: 장면 R(반사 capture·sky·SSR) Deferred·Forward+에서 `indirectLightingIntensity` 0.5 판의 장면 색 = 기준 판 − 0.5 × image based reflection 몫(SSR·sky 확산·직접광은 그대로 — CPU 합성 대조, 경계 제외 어긋남 0), 반사 None 판은 SSR 텍스처가 없고 SSR 끈 판과 byte 같다, GI 요청 VoxelConeTracing·Radia·RayTraced 판은 직접광이 GI None 판과 byte 같다(17절 RS11 "방식 없음 view와 방식 있는 view의 직접광 동일").
- **RS11b**: 리셋 규칙 단위 시험(무효화 값·각 0.18° 경계·위치 0.001 cm 경계·투영·cut·강제·설정 차이, 같은 입력이면 표본 번호가 오른다), `ApplyFrame` 변경 종류마다 카운터가 오르고 빈 프레임은 그대로, PathTracing view가 있는 프레임은 그 view 결과가 `Unsupported`·Error 한 번이고 같은 프레임의 Raster view는 전과 byte 같다(self-test).

### 35.5 구현 기록
