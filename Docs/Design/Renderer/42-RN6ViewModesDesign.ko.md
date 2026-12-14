# 렌더러(Renderer) 설계 — 42. RN6 설계(편집 보기 모드)

[목차](README.ko.md)

## 42. RN6 설계(2026-12-14, 개정 361)

Rocks Strata 요청 SP-RN6(ST9b3 뒤 View Modes 메뉴)이다. 에디터 viewport가 UE 보기 모드(EViewModeIndex)처럼 장면을 그리게 한다. 1차 범위는 Lit·Unlit·Wireframe·Detail Lighting·Lighting Only·Reflections다. 단계마다 구현 전에 세부 절을 덧붙인다.

경로 약어: **UE/** = `Engine`(UE 5.8 로컬 클론). Rocks 이름과 UE 이름 대응은 42.2절 표에만 둔다.

### 42.1 근거(UE 5.8)

- **show flag.** `ApplyViewMode`(UE/Source/Runtime/Engine/Private/ShowFlags.cpp:292–444)가 정한다.
  - PostProcessing은 Wireframe·Unlit에서 끄고 나머지에서 켠다(:294–385, :424).
  - OverrideDiffuseAndSpecular(Detail Lighting), LightingOnlyOverride, ReflectionOverride(:392–394), Wireframe(:427)을 켠다.
  - `EngineShowFlagOverride`가 Wireframe·Unlit에서 LightFunctions(:554–561), DynamicShadows(:563–576), Lighting·Atmosphere·Fog(:583–610)를 끈다. Lighting Only는 Materials를 끈다(:623–628).
- **재정의 값.** 기본은 항등이다: Diffuse·Specular·Normal = (0, 0, 0, 1), Roughness = (0, 1)(SceneView.cpp:905–908). 에디터가 `FEditorViewportClient::SetupViewForRendering`(UE/Source/Editor/UnrealEd/Private/EditorViewportClient.cpp:4669–4692)에서 넣는다. 셰이더 식은 다음과 같다.
  - 확산 = (BaseColor − BaseColor·Metallic)·D.w + D.xyz, 반사율 = F0·S.w + S.xyz다. base pass와 GBuffer 해독에서 둘 다 적용한다(BasePassPixelShader.usf:1277–1281, DeferredShadingCommon.ush:850–856, 1160–1165).
  - 법선 = N·Nw + Nxyz(MaterialTemplate.ush:3718–3729), 거칠기 = saturate(R)·Ry + Rx(:3818)다.
  - 값: Detail Lighting D = (0.3, 0.3, 0.3, 0), S = (0.1, 0.1, 0.1, 0). Lighting Only D = (0.3, 0.3, 0.3, 0), S = 0. Reflections D = 0, S = (1, 1, 1, 0), N = (0, 0, 1, 0), R = (0, 0). Wireframe D = S = 0.
- **Unlit.** `UnlitViewmodeMask`(SceneView.cpp:2873)면 base pass 색 = lerp(조명 색, 확산 + 0.45·F0, mask) + 발광이다(BasePassPixelShader.usf:1623–1628, 1691 — `EnvBRDFApproxFullyRough`). 간접광 색은 0이다(SceneView.cpp:2393–2397).
  - Deferred는 조명·반사·sky·SSAO·subsurface pass를 건너뛴다(DeferredShadingRenderer.cpp:2284, IndirectLightRendering.cpp:584·2175·2467, CompositionLighting.cpp:86, PostProcessSubsurface.cpp:333).
  - PostProcessing 끔이면 motion blur·후처리 머티리얼·FXAA·SMAA·bloom·DOF·eye adaptation 없이 반투명 합성 뒤 gamma만 한다: pow(색·(1/노출 전 배율)·노출, 1/2.2)(PostProcessing.cpp:1710–1770, PostProcessTonemap.usf:497–506). Lighting 끔이면 노출 보정은 1이다(PostProcessEyeAdaptation.cpp:498, 634–638).
- **Lighting Only.** Materials 끔으로 불투명 lit 머티리얼을 `LevelColorationLitMaterial`(× 0.3 `LightingOnlyBrightness`)로 바꾼다(PrimitiveDrawingUtils.cpp:1666–1701 — 법선 맵이 빠진다). unlit·반투명은 그대로다.
- **Reflections.** 직접광을 건너뛴다(LightRendering.cpp:1458–1460 — "blindingly bright"). 반사 환경·SSR만 남는다.
- **Wireframe.** 머티리얼을 `WireframeMaterial`(색 = `GetWireframeColor` × 0.5^2.2 — 선택 1.0, hover 0.65^2.2)로 바꾸고 fill mode wireframe으로 editor primitive 대상에 그린다(PrimitiveDrawingUtils.cpp:1532–1557·1631–1661, MeshPassProcessor.cpp:1847–1858).
  - 장면 색은 배경색으로 지운다(BasePassRendering.cpp:988–1028 — 레벨 viewport는 `C_WireBackground` 검정). editor 합성은 가림 dither 없이 한다(PostProcessCompositeEditorPrimitives.cpp:214·408).
  - 메시 기본 색: Static (0, 255, 255), Stationary (128, 128, 255), Movable (255, 0, 255)(MeshComponent.cpp:746–767).

### 42.2 Rocks 설계(결정 — 권장안)

| Rocks `RenderViewMode` | UE EViewModeIndex |
|---|---|
| `Lit`(기본) | VMI_Lit |
| `Unlit` | VMI_Unlit |
| `Wireframe` | VMI_Wireframe |
| `DetailLighting` | VMI_Lit_DetailLighting |
| `LightingOnly` | VMI_LightingOnly |
| `Reflections` | VMI_ReflectionOverride |

- **VM1 ViewDesc.** `ViewDesc::viewMode`(기본 `Lit`)를 둔다. 렌더러가 view마다 파생값을 정한다: 조명 켬, 그림자·광원 함수·안개·대기 켬, 후처리 켬(아니면 gamma만), 재정의 넷(D·S·N·R), unlit 표지, 직접광 건너뜀, wireframe.
- **VM2 재정의 상수.** View 상수에 `diffuseOverride`·`specularOverride`·`normalOverride`(float4)·`roughnessOverride`(float2)·`unlitViewModeMask`를 더한다. 머티리얼 셰이더(base pass·GBuffer 인코딩·Forward)와 Deferred 해독이 UE 식대로 쓴다. 기본값은 항등이라 Lit 결과는 지금과 byte가 같다. Shipping도 같은 셰이더다(UE는 dev 셰이더만 — Rocks는 permutation을 늘리지 않으려고 늘 둔다 — 상수 넷 읽기).
- **VM3 Unlit.**
  - 색 = 확산 + 0.45·F0 + 발광(UE `EnvBRDFApproxFullyRough` 식)이다.
  - 조명·반사·sky·AO·subsurface·안개·대기·그림자·광원 함수 pass를 그리지 않는다.
  - 후처리 사슬은 gamma만이다: pow(색 / 노출 전 배율, 1/2.2), 노출 1.
- **VM4 Detail Lighting·Lighting Only·Reflections.** 재정의 값은 UE와 같다.
  - Lighting Only는 UE처럼 머티리얼을 바꾸지 않고 법선 재정의 (0, 0, 1, 0)으로 법선 맵을 뺀다. 결과는 같은 0.3 확산·반사 0이다. WPO·마스크는 머티리얼 그대로다(UE 대체 머티리얼은 이를 잃을 수 있다 — 주의).
  - Reflections는 직접광(Deferred 조명 pass·Forward 직접광 루프)을 건너뛴다.
- **VM5 Wireframe.**
  - 장면 색을 배경색(view `wireframeBackground` — 기본 검정)으로 지운다. 불투명·반투명 메시를 fill mode wireframe pipeline으로 그린다. 색 = 인스턴스 wireframe 색 × 0.5^2.2이고, 단순 요소 PC9a 대상과 같은 합성을 쓰되 dither는 없다.
  - 인스턴스 wireframe 색은 `RenderInstanceDesc::wireframeColor`(호스트가 mobility로 채움 — UE 기본 색 셋)다.
  - fill mode는 장치 능력이다. D3D12·D3D11·Vulkan은 된다. GLES 3.1에는 polygon mode가 없다(주의 — 에디터 기본은 D3D12). GLES view에서 Wireframe을 요청하면 Error 한 번을 내고 그 view는 Lit으로 그린다는 사실을 Log에 남긴다(조용한 대체 아님 — Strata 메뉴는 장치 능력으로 항목을 끈다).

### 42.3 나눔

| 단계 | 내용 | 시험 |
|---|---|---|
| RN6a | VM1·VM2(상수만 — 항등)·VM3 Unlit | 단위: 모드 → 파생값 표. Sandbox: Lit = 지금 결과(byte), Unlit 상자 픽셀 = 확산 + 0.45·F0 + 발광 CPU 참조(gamma) |
| RN6b | VM4 재정의 셋 | Sandbox: Detail Lighting 판 = 0.3 회색 확산 + 0.1 F0 CPU 참조, Reflections에서 직접광 0 |
| RN6c | VM5 Wireframe | Sandbox: 배경 검정, 상자 모서리 픽셀만 wireframe 색, GLES는 Error 한 번 |

### 42.4 완료 기준

- (a) 형식 넷 PASS(Wireframe은 GLES 제외).
- (b) Lit 결과가 지금과 byte 동일.
- (c) Strata View Modes 메뉴가 여섯 모드를 쓴다.

### 42.5 단계 세부

#### 42.5a RN6a 세부(개정 363)

- **ViewDesc·RenderView.**
  - `RenderViewMode`(uint8 — 42.2절 표 순서)와 `ViewDesc::viewMode`를 둔다. 모르는 값은 `ValidateViewDesc`가 거부한다.
  - `RenderView`는 모드와 파생값 둘을 갖는다.
    - `lighting`: Unlit·Wireframe이면 거짓이다. 이때 조명·AO·SSR·subsurface·GI·안개(height·볼륨)·대기 하늘 pass를 그리지 않는다. 그림자 깊이 pass는 장면 단위라 그대로 둔다(결과를 읽지 않는다 — 주의).
    - `postProcessing`: Unlit·Wireframe이면 거짓이다. 이때 view 후처리 설정을 AA 없음·bloom 0·sharpen 0·grain 0·vignette 0·양자화 dither 끔·수동 노출(보정 0)로 바꾸고, tone map은 gamma만이다.
- **View 상수.** `ViewConstants::viewMode`(uint)는 스칼라 묶음 끝의 빈 칸에 들어가 벡터 수가 늘지 않는다(GLES uniform 상한 — 40.5c절). 재정의 값은 셰이더가 모드로 정한다(42.2절 VM2 값 — 상수 벡터를 더하지 않는다). `Common/ViewMode.rsh`가 모드 상수와 `ViewModeUnlit()`을 둔다.
- **Unlit 색(UE BasePassPixelShader.usf:1623–1628).** 색 = 확산 + 0.45·F0 + 발광이고, 확산·F0는 `MakeShadingParameters`의 값이다.
  - Forward+ 불투명은 조명 합 대신 이 값을 쓴다.
  - Deferred GBuffer pass는 장면 색에 발광 대신 이 값을 쓴다(조명 pass가 없으므로 그대로 남는다).
  - 투명 lit 머티리얼도 같은 식이다. 단 Unlit shading model은 발광 그대로다(UE와 같다 — 확산·F0가 0).
- **gamma만(UE PostProcessTonemap.usf:497–506, bGammaOnly).** tone map 상수 `bloom.w` = 1이면 출력 = pow(장면 색 × (1/노출 전 배율), 1/2.2)다.
  - LUT·vignette·bloom·grain·dither·sharpen은 하지 않는다. 노출은 1이다(UE Lighting 끔이면 노출 보정 1 — eye adaptation 값은 읽지 않는다, 주의).
  - sRGB 표시 대상에는 SrgbToLinear(pow(…))로 써서 저장 byte가 UE 화면 값 pow(c, 1/2.2)와 같다.
- **시험.**
  - 단위: 모드 → (lighting, postProcessing), 모르는 모드 거부, 후처리 설정 바꿈.
  - Sandbox 장면 VM(형식 넷 — 장면 X의 상자에 M_LitConstant, 장면 Y의 directional 광원과 높이·볼륨 안개): Lit(Forward+)·Unlit(Forward+)·Unlit(Deferred) view 셋을 그린다.
    - Unlit view 둘의 상자 앞면 가운데 32×32 픽셀이 모두 round(255 × pow(확산 + 0.45·F0 + 발광, 1/2.2))(±1)이다. 기대 색은 CPU 참조 `ReferenceUnlitViewColor`가 원본 값에서 구한다. 안개·광원이 섞이면 이 값에서 벗어난다.
    - Lit은 같은 픽셀이 Unlit과 다르다(조명이 있다).
- **RN6a 구현 기록(개정 364).**
  - View 상수 `viewMode`는 `deferredShading` 바로 뒤 칸(byte 220–224)이라 벡터 수가 그대로다. 셰이더 형식 넷 컴파일(GLES uniform 상한 포함)이 통과한다.
  - Forward+ 불투명은 조명을 계산한 뒤 Unlit이면 결과를 바꾼다(UE도 lerp로 둘 다 계산한다). GBuffer pass는 `MakeShadingParameters`로 확산·F0를 구해 장면 색에 더한다.
  - 기대 색은 Sandbox CPU 참조 `ReferenceUnlitViewColor`(ForwardLightingReference — 셰이더와 같은 F0 규칙)가 구한다. 장면 VM은 장면 id 17이다(16은 장면 lane 시험).
  - 형식 넷 PASS다: Unlit 기대 byte (219, 178, 143)에 Forward+·Deferred 모두 최대 차 1(Vulkan 0), Lit 가운데 (49, 49, 49)(Vulkan 50)이다. 기존 장면 대조가 모두 그대로라 Lit 결과는 바뀌지 않았다(42.4절 (b)).
