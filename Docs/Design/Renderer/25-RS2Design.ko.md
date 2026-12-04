# 렌더러(Renderer) 설계 — 25. RS2 설계(Deferred)

[목차](README.ko.md)

## 25. RS2 설계 — Deferred

17절 RS2 행(GBuffer 기본 layout, `DeferredLightingPass`)의 구현 설계다. 7절(Deferred)의 결정(GBuffer 배치 7.1, base pass 7.2, 전체 화면 조명 pass 하나 7.3, SRV 예산 7.4)을 구현 단위로 내린다. UE 근거는 5.8 로컬 클론이다(경로 약어 `S/` = Engine/Source, `Sh/` = Engine/Shaders).

### 25.1 나눔

| 단계 | 내용 | 완료 기준 |
|---|---|---|
| RS2a | 쿠킹 렌더 경로 집합(25.2절 — 셰이더 타입 desc 조건), PDO 셰이딩 위치(25.3절), 머티리얼 pass 타입 `GBufferVertex`·`GBufferPixel`, GBuffer 인코딩·해독 HLSL(`/Engine/Private/Deferred/GBufferEncoding.rsh`)과 같은 식의 C++(`Renderer/GBufferEncoding.h`), 직접광 함수를 표면 값 입력으로 나눔(Forward+·Deferred 공용) | 인코딩 왕복 CPU 시험(법선 10 bit·base color sRGB 8 bit·shading model 4 bit), 타입 등록·거르기 시험, 경로 집합별 조합 열거·묶음 판정, 쿠킹 설정·라이브러리 머리 왕복 |
| RS2b | 경로 선택 `ViewDesc::renderPath`(25.2절 — 그래프와 함께 넣어 반쯤 된 경로 값을 두지 않는다), 경로별 머티리얼 GPU 자원, Deferred 그래프: GBuffer base pass(MRT 4 — SceneColor·A·B·C, 깊이 prepass 켬이면 Equal 읽기 전용), `DeferredLightingPass`(전체 화면 PS, SceneColor 가산), view별 경로 분기 | 단위 시험(묶음·그래프 선언), renderer self-test 통과 유지 |
| RS2c | self-test: 장면 E를 Forward+·Deferred 두 경로로 그려 영상 대조(계획 API02 — 채널 ±8·2%, 14.7절 MRD10), Deferred 깊이 = Forward+ 깊이, GBufferA 법선 = CPU 참조 법선(10 bit 양자화 안) | 장치 8개(GLES는 쿠킹 형식이 없어 NOT RUN — 25.6절) |

### 25.2 경로 선택

- `ViewDesc::renderPath`(`RenderPath::ForwardPlus` 기본·`RenderPath::Deferred`)다. 결정(1절 표 "렌더 경로")대로 view마다 고르고 같은 장면의 두 view가 다른 경로여도 된다. 기본을 Forward+로 둔 것은 기존 호스트·기준 영상을 바꾸지 않기 위해서다 — UE desktop 기본은 Deferred(`r.ForwardShading` 0)라 Sandbox 호스트 선택은 RS6(후처리 기준 영상 갱신)과 함께 정한다.
- **쿠킹 렌더 경로 집합**(교차 검증 반영): UE는 플랫폼의 `r.ForwardShading`(`IsForwardShadingEnabled`)으로 base pass 타입을 forward·deferred 중 한쪽만 컴파일한다. Rocks도 프로젝트 쿠킹 설정 `renderPaths`(`ForwardPlus`·`Deferred` 집합, 기본 `ForwardPlus`)를 두고, 쿠커가 그 집합을 형식 사실(`ShaderFormatFacts::renderPaths`)에 실어 렌더러 거르기(`ForwardOpaque*`는 ForwardPlus, `GBuffer*`는 Deferred가 있을 때만)가 본다 — 늘 두 경로를 컴파일하면 base pass job·라이브러리·쿠킹 시간이 두 배다(셰이더 컴파일 시간 우선 방침). TestContent는 두 경로를 다 쓴다(RS2c 대조). 경로 조건은 거르기 함수가 아니라 셰이더 타입 desc의 `renderPaths`(ShaderSystem 12.2절 SSD5·SSD25 개정 75 — `ForwardOpaque*` ForwardPlus, `GBuffer*` Deferred, depth pass·엔진 타입 0)에 둔다. 판정 `ShaderTypeAvailableInFormat` 하나를 쿠커 열거·엔진 기본 머티리얼 완결 검사(EC3)·런타임 완결성 검사·머티리얼 묶음 완결 판정(`MaterialBundlePasses` — 라이브러리 머리의 경로)이 함께 써서 집합 안의 경로 타입만 요구한다(거르기 함수에 넣으면 EC3가 경로 밖 타입을 빠진 것으로 본다). 프로젝트 쿠킹은 Engine·Project 라이브러리 둘 다 같은 집합이다(RS2b의 `DeferredLightingPass`도 Deferred가 있을 때만 — 엔진 전용 쿠킹은 설정 기본값 ForwardPlus). 집합 값은 cookKey에 든다(형식 정의 SHA가 아니다). view가 쿠킹하지 않은 경로를 고르면 그 view의 머티리얼 판정은 Skip이고 기본 머티리얼도 없으면 그 view는 그리지 않고 렌더러마다 Error 한 번이다(조용히 다른 경로로 바꾸지 않는다). 쿠커·형식 사실 쪽 변경은 머티리얼·셰이더 시스템 세션에 알리고 함께 바꾼다.
- 경로마다 다른 것은 base pass(`ForwardOpaque` vs `GBuffer`)와 조명 pass(base pass 안 vs `DeferredLightingPass`)뿐이다. depth prepass·velocity·HZB·light grid는 두 경로가 같다(light grid는 Deferred 조명 pass도 읽는다 — 7.3절).

### 25.3 GBuffer(RS2a)

- **배치**(7.1절 기본 profile, UE `r.GBufferFormat` 1 — `S/Runtime/RenderCore/Private/GBufferInfo.cpp:344–367`): MRT0 SceneColor `RGBA16Float`, MRT1 GBufferA `RGB10A2Unorm`, MRT2 GBufferB `RGBA8Unorm`, MRT3 GBufferC `RGBA8UnormSrgb`. D·E는 RS9·RS7이다. 깊이는 기존 `RendererSceneDepthFormat`.
- **인코딩**(UE `EncodeGBuffer` — `Sh/Private/DeferredShadingCommon.ush:968–1030`, 데스크톱 경로):
  - A.rgb = `N·0.5 + 0.5`(world 법선 — UE `EncodeNormal` :137–141), A.a = 프리미티브 GBuffer 값 0(UE `PerObjectGBufferData` — 간접 그림자 표지, RS7).
  - B = (metallic, specular, roughness, `(shadingModel & 0xF | 선택 출력 0) / 255`)(UE `EncodeShadingModelIdAndSelectiveOutputMask` :295–299).
  - C.rgb = base color(sRGB 형식이 인코딩 — UE `EncodeBaseColor`는 desktop에서 항등), C.a = 머티리얼 AO(UE `GBufferAO` — 정적 조명 없는 경우 :1019–1021).
  - Unlit은 A = 0, B.a = Unlit 번호, C = 0(UE `SetGBufferForUnlit`)이고 조명 pass가 건너뛴다.
- **해독**(UE `DecodeGBufferData` :1076–): 법선 `normalize(A·2 − 1)`, shading model `round(B.a·255) & 0xF`, 나머지 그대로. C++ `EncodeGBuffer`·`DecodeGBuffer`가 같은 식으로 양자화(10 bit·8 bit·sRGB 8 bit)까지 흉내 낸다 — 시험과 self-test CPU 참조가 쓴다.
- **머티리얼 pass 타입**(14.3절 표의 `GBuffer` — VS·PS, Opaque·Masked, 정점·표면·PDO): `GBufferVertex`(ForwardOpaqueVertex와 같은 정점 경로 — 위치 불변), `GBufferPixel`(`EvaluateMaterialSurface` → 인코딩, emissive는 MRT0). 원문 `/Engine/Private/BasePass/GBufferPass.rsf`, `RENDER_PATH_DEFERRED 1`. 거르기는 ForwardOpaque와 같다(지원 머티리얼 전부 — 모든 shading model은 두 경로를 가진다, 14.2절). GBuffer profile 퍼뮤테이션(14.3절 {기본, +D, +E, +D+E})은 D·E가 생길 때 더한다 — RS2는 기본 하나다.
- **shading model 번호**: Rocks `ShadingModel` 번호가 UE와 같다(Unlit 0, DefaultLit 1 — 14.2절)는 것을 static_assert로 고정한다. 지운 GBufferB(0)가 Unlit으로 읽혀 조명 pass가 건너뛴다(깊이 원평면 판정과 이중 방어).
- **법선**은 정규화하지 않은 머티리얼 출력도 그대로 인코딩하고 해독에서 정규화한다(UE와 같다).
- **PDO 셰이딩 위치**(교차 검증 반영): UE `ApplyPixelDepthOffsetToMaterialParameters`(`Sh/Private/MaterialTemplate.ush:4839–4910`)는 절대 world 위치(`AbsoluteWorldPosition`)만 카메라 반대쪽으로 옮기고 forward 조명이 쓰는 카메라 상대 위치(`WorldPosition_CamRelative`)는 옮기지 않는다 — UE forward와 deferred(깊이에서 복원)는 PDO 픽셀에서 조명 위치가 다르고, 원근 모드의 이동 거리(PDO·cos)도 깊이 변화(view 깊이 + PDO·cos)와 어긋난다. Rocks는 `MeshPassApplyPixelDepthOffset(inout inputs)`(깊이를 내는 같은 함수 — prepass·base pass Equal)가 셰이딩 위치를 **기록한 깊이가 나타내는 화소 광선 위 점**(원근: 위치 × (w + max(offset, 0)) / w — 카메라가 translated world 원점, 직교: view 전방 × max(offset, 0))으로 옮겨 두 경로가 같은 위치로 조명한다(Deferred는 깊이에서 복원하므로 저절로 맞는다). 머티리얼 평가 뒤에 부르므로 표면 값은 UE처럼 바뀌지 않는다. 두 경로 대조에 PDO DefaultLit을 넣는다.
- **직접광 공용화**: 광원 읽기·BxDF·light grid 셀 순회를 `/Engine/Private/Lighting/DirectLighting.rsh`로 옮기고 표면 값 입력 `EvaluateDirectLighting(DirectLightingSurface)`(위치·법선·V·svPosition·ShadingParameters — view 깊이는 위치에서 구한다)로 나눈다. 광원 데이터·grid 버퍼 이름은 include하는 쪽이 매크로(`DIRECT_LIGHTING_LIGHT_DATA`·`DIRECT_LIGHTING_LIGHT_GRID`)로 준다 — Forward+는 base pass 파라미터(`forwardLight_*`), `DeferredLightingPass`는 자기 파라미터. `ForwardLighting.rsh`는 머티리얼 문맥을 표면 값으로 바꾸는 `ForwardDirectLighting(inputs, surface)`만 남는다(7.3절 — 계획 API02의 장치). 광원 데이터 이름(`ForwardLight*`)은 UE처럼 두 경로가 같이 쓴다.

### 25.4 Deferred 그래프(RS2b)

- **GBuffer base pass**: Draw section 전부를 `GBufferVertex`·`GBufferPixel` 파이프라인으로 그린다. MRT0은 지우고(0) emissive를 쓰고, A·B·C는 지운다(0 — 하늘·빈 픽셀은 A = 0이라 조명 pass가 깊이로 건너뛴다). 깊이 규칙은 Forward+ base pass와 하나다(23.5절 — prepass 켬이면 읽기 전용 GreaterEqual, prepass에서 마스크한 머티리얼은 Equal, 끔이면 지우고 쓴다). UE 전체 prepass의 `Equal`(`DSR:2105–2114`)과 결과가 같다 — 같은 위치 불변 VS가 prepass와 같은 깊이를 낸다.
- **`DeferredLightingPass`**(엔진 전역 PS, 원문 `/Engine/Private/Deferred/DeferredLighting.rsf`, 전체 화면 삼각형 VS 재사용): 렌더 타깃 SceneColor 하나·가산 블렌드(One, One), 깊이 attachment 없음(7.3절 — GLES feedback loop 회피). 픽셀마다 깊이 SRV가 원평면(0)이면 종료, GBuffer 해독, Unlit이면 종료, `EvaluateDirectLighting`(directional 전부 + light grid 셀)이다. 위치는 픽셀 중심을 view 사각형 원점·크기로 ndc로 바꾼 뒤 깊이와 `clipToTranslatedWorld`로 되돌린다(UE `SvPositionToTranslatedWorld` — `ScreenPositionScaleBias`·view rect, 분할 화면 offset 포함), V는 카메라 쪽 단위 벡터(직교면 −view 전방). light grid 셀 계산은 Forward+와 같은 공용 함수(near 앞 slice 0 처리 포함 — 24.5절)다.
  - **GLES 가산 블렌드**: ES 3.2 core는 `RGBA16F` 색 버퍼 렌더·블렌드를 지원한다(`EXT_float_blend`는 32F 블렌드 확장이라 필요 없다) — 장치 형식 능력(`PixelFormatCaps::Blendable`)으로 확인하고 없으면 Deferred 경로를 그 장치에서 `Unsupported`로 알린다.
  - 자원(7.4절 예산 안): 깊이·GBufferA·B·C 텍스처 넷(SRV), 광원 데이터·grid(버퍼 view 이름 slot 둘). View 상수(광원 칸 포함 — 24.5절).
- **pass 순서**(교차 검증 반영 — 23.5절 Forward+와 같은 두 갈래): depth prepass 켬이면 prepass → velocity → GBuffer base(Equal 읽기 전용) → DeferredLighting → HZB, 끔이면 GBuffer base(깊이 지우고 씀) → velocity → DeferredLighting → HZB다. 그래프 선언 시험이 두 순서를 본다. 출력 `RendererSceneOutput::sceneColor`는 같은 SceneColor다. GBuffer A·B·C는 `RendererSceneOutput::gbufferA·B·C`(그래프 텍스처)로 내보낸다(self-test·RS7 decal·RS10 SSR).
- **구현 세부(RS2b)**:
  - `ViewDesc::renderPath`(`RenderPath::ForwardPlus` 0 기본·`Deferred` 1), 모르는 값은 view 검사가 거부한다.
  - 머티리얼 GPU 자원은 경로마다 pass 셰이더를 둔다: `base`(ForwardOpaque — Project 라이브러리 경로에 ForwardPlus가 있을 때), `gbuffer`(GBuffer — Deferred가 있을 때). 묶음 판정(RS2a)이 집합 안 경로 타입을 모두 요구하므로 Complete 머티리얼은 두 쪽을 다 연다. RS2a의 `RendererGpu::Open` ForwardPlus 거부는 지운다.
  - view 경로가 쓰이지 않으면(Project 라이브러리 경로에 없음, Deferred인데 엔진 집합에 `DeferredLightingPixel`이 없음) 그 view의 머티리얼 pass(base·GBuffer·조명)를 넣지 않고 `sceneColor`가 비며(Project 집합이 없을 때와 같다) 렌더러마다 경로별 Error 한 번이다. depth prepass·velocity·HZB·light grid는 그대로다.
  - 파라미터 `DeferredLightingParameters`(이름 `DeferredLighting`): `sceneDepth`(그래프 텍스처 SRV `Texture2D<float>`), `gbufferA`·`gbufferB`·`gbufferC`(그래프 텍스처 SRV), `forwardLight`(`ForwardLightResources` — HLSL 이름이 Forward+와 같아 직접광 매크로도 같다). 엔진 타입 `DeferredLightingPixel`(`renderPaths` Deferred, 레이아웃 View·DeferredLighting), VS는 엔진 `FullscreenTriangleVertex`, 파이프라인은 `FullscreenPipelineRequest`(SceneColor `RGBA16Float`) + `AdditiveBlend`, viewport·scissor는 view 사각형이다. 텍스처는 `Load`로 읽는다(표본기 없음).
  - 그래프 코드는 `Renderer/DeferredLightingGpu.h`(`OpenDeferredLighting`·`AddDeferredLightingPass` — light grid처럼 RendererGpu 밖 파일)다. GBuffer base pass는 Forward+ base pass와 같은 기록 경로(머티리얼 묶음·정점 배치)에 색 타깃 넷만 다르다.
  - 장치가 SceneColor 형식을 블렌드하지 못하면(`PixelFormatCaps::Blendable` 없음) Deferred view는 머티리얼 pass 없이 렌더러마다 Error 한 번이다(장면의 다른 view는 그대로 — 리뷰 반영). `OpenDeferredLighting`이 NotFound 밖의 이유(공유 상수·자원 지도)로 실패하면 `RendererGpu::Open`이 실패한다 — 쿠킹 셰이더와 렌더러 계약이 어긋난 것이라 크게 알린다.
  - 위치 복원은 `clipToTranslatedWorld`(= jitter 포함 `translatedWorldToClip`의 역)를 쓴다. RS6에서 jitter를 넣을 때 두 행렬을 함께 jitter해야 한다(UE `SvPositionToTranslatedWorld`도 jitter 포함 역행렬).
  - 시험: view 검사(경로 기본·모르는 값), 엔진 타입 등록(Deferred 조건)·형식별 컴파일(RendererShaders 컴파일 시험이 모든 타입을 컴파일), pass 순서·조명 결과는 RS2c self-test(prepass 켬·끔 두 실행, 같은 그래프의 Forward+·Deferred view)가 본다. 기록 장치 그래프 선언 단위 시험은 RS-T7이다(25.1절 표의 "그래프 선언"은 self-test로 대신했다).
- **Unlit 머티리얼**도 GBuffer pass로 그린다(UE도 Unlit을 GBuffer에 Unlit 번호로 쓴다) — 조명 pass가 건너뛰어 emissive만 남는다.

### 25.5 시험(RS2c)

- 단위: GBuffer 인코딩 왕복(축·대각 법선의 10 bit 오차 상한, base color sRGB 왕복, shading model 0–15, Unlit 인코딩), 타입 등록·거르기(GBuffer 둘), `RenderPath` 기본·검사, 그래프에 Deferred view가 GBuffer·조명 pass를 넣는지(기록 장치).
- self-test(material scene 장면 E): 같은 packet을 Forward+ view와 Deferred view로 그려
  - 장면 색: 두 경로 차이 채널 ±8/255·2% 안(계획 API02, MRD10 — 차이 원인은 GBuffer 양자화: 법선 10 bit·base color sRGB 8 bit·metallic·roughness 8 bit). 이 허용 오차는 **중간 roughness 장면**(장면 E 0.45) 조건이다 — roughness 하한 근처에서는 법선 10 bit(약 0.06°)가 하이라이트를 크게 바꾸므로 그런 픽셀은 아래 양자화 표면 CPU 참조로 대조한다(교차 검증 반영).
  - 깊이: 두 경로 bit 일치(같은 prepass).
  - GBufferA 법선: CPU 참조 법선과 10 bit 양자화 안.
  - Deferred 장면 색도 CPU 조명 참조(양자화한 표면 값 — C++ `DecodeGBuffer(EncodeGBuffer(…))`)와 24.5절 허용 오차 안. GPU의 sRGB 인코딩은 근사가 허용되고 float→UNORM 동률 처리도 구현마다 달라 GBuffer readback을 CPU 인코딩과 byte로 대조할 때는 ±1 LSB를 허용한다(RS2a 리뷰 반영).
- 장면 D(Unlit 머티리얼 전부)를 Deferred로도 그려 Forward+와 같은 색인지(Unlit은 emissive만 — 조명 pass가 B = Unlit·깊이 0 픽셀을 각각 건너뛴다).
- 교차 검증 반영 빈틈: depth prepass 끔 Deferred의 순서와 결과, 한 프레임에 Forward+ view와 Deferred view가 같이 있는 경우(view별 light grid·파라미터 사본), 직교·view 사각형 offset Deferred view, 마스크(Equal + clip)·양면 뒷면 법선 GBuffer, PDO DefaultLit 두 경로, 쿠킹하지 않은 경로를 고른 view의 판정.

- **RS2c 구현**: Sandbox material scene self-test가 장면 D·E packet에 같은 카메라의 Deferred view(view id 1)를 더해 같은 그래프에서 두 경로를 그린다. 대조: 장면 E Deferred 색 대 양자화 표면 CPU 참조(채널 2/255 + 2%), Deferred 대 Forward+(채널 8/255 + 2% — 비교는 면 경계를 뺀 픽셀), GBufferA 법선 대 CPU 법선(각 0.002 rad), 장면 E 두 경로 깊이 bit 일치, 장면 D(Unlit 전부 — 마스크·양면·WPO·PDO) 두 경로 색 bit 일치. prepass 켬·끔 두 실행 모두다. 8장치 PASS(GLES는 쿠킹 형식 없음 NOT RUN).
- **RS-T7(후속 시험 빈틈)**: 직교·view 사각형 offset Deferred view, 양면 DefaultLit 뒷면 법선 GBuffer, PDO DefaultLit 두 경로(시험 머티리얼 추가 필요), 쿠킹하지 않은 경로를 고른 view의 판정(Error 한 번·sceneColor 없음)의 self-test, Forward+ view와 Deferred view가 다른 장면에 섞인 경우. 지금은 같은 packet의 두 경로 view만 본다. 기록 장치 그래프 선언 단위 시험(두 prepass 순서, 경로 미쿠킹 view의 prepass 강제·Error 한 번), 블렌드 못 하는 장치의 Deferred view(Unsupported 한 번) 시험도 여기다.

### 25.6 남는 것

- 렌더 경로 집합을 바꾸면(타입 추가 포함) 엔진·TestContent 쿠킹을 다시 해야 한다(묶음 완결 판정이 새 타입을 요구한다).
- RS2a 렌더러는 Forward+만 그린다 — Project 집합에 ForwardPlus가 없으면 `RendererGpu::Open`이 Error 한 번과 `Unsupported`로 거부한다(Deferred만 쿠킹한 설정에서 묶음 판정은 Complete인데 base pass가 없는 어긋남을 막는다). RS2b는 묶음 판정을 (머티리얼, 경로) 단위로 넓혀 view 경로의 base pass가 있을 때 Complete가 되게 하고 이 거부를 지운다.
- GLES 4 MRT 영상(17절 RS2 (c))은 Windows 쿠킹에 GLES 형식이 없어 renderer self-test가 NOT RUN이다(RS0b부터 같은 상태) — Android 형식 쿠킹(SH6)과 함께 확인한다.
- GBuffer D·E·F, 메모리 없는 attachment(RQ24)·subpass(모바일 deferred 단일 pass)는 RS9·RS7·RS8이다.
- 광원 함수가 있는 광원은 atlas(RS9) 전까지 7.3절대로 `Unsupported`다(RS1 광원 데이터에 광원 함수가 아직 없다).
