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
| `LightmapDensity`(개정 747) | VMI_LightmapDensity |
| `StationaryLightOverlap`(개정 748) | VMI_StationaryLightOverlap |
| `LightmapTexels`(개정 750) | 없음(Rocks가 더함) |
| `VirtualTextureResidency`(개정 910) | VMI_VisualizeVirtualTexture(기다리는 mip) |
| `VirtualTexturePages`(개정 910) | 없음(Rocks가 더함) |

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

#### 42.5b RN6b 세부(개정 396)

- **적용 위치(UE와 같다).**
  - 확산·반사율: UE는 확산색·반사율을 만드는 두 곳(base pass BasePassPixelShader.usf:1277–1281, GBuffer 해독 DeferredShadingCommon.ush:850–856·1160–1165)에서 확산 = 확산·D.w + D.xyz, 반사율 = 반사율·S.w + S.xyz를 건다. GBuffer에 저장하는 base color·metallic·specular는 그대로다.
    - Rocks는 둘 다 `MakeShadingParameters`가 만든다. 그래서 `Common/ViewMode.rsh`에 `MakeViewShadingParameters`(= `MakeShadingParameters` 뒤 재정의)를 두고, View 상수가 있는 호출자가 이것을 부른다: Forward 조명, Deferred 조명, 반투명, single layer water(base·합성).
    - Eye·Hair 같은 shading model 갈래가 확산을 정한 뒤에 건다(UE도 shading model 조정 뒤다).
  - 법선: UE `GetMaterialNormal`(MaterialTemplate.ush:3712–3729)이 머티리얼 법선 출력에 N·Nw + Nxyz를 건다. tangent 공간 법선이면 (0, 0, 1)이 되어 정점 법선이고, world 공간 법선 머티리얼은 정점 법선(TangentToWorld[2])이다.
    - Rocks는 정점 입력이 `EvaluateMaterialNormal` 바로 뒤에 `pixelNormal`을 정점 법선(정규화한 tangent 기저 z)으로 바꾼다(StaticMeshVertexInput.rsh — skinned 포함). 반사 벡터도 그 법선으로 다시 구한다.
    - decal은 바꾸지 않는다. 주의: UE decal도 `GetMaterialNormal`을 거치지만 Rocks는 1차 범위에서 뺀다.
  - 거칠기: UE `GetMaterialRoughness`(:3810–3822)가 머티리얼 출력에 건다(GBuffer에 저장되고 SSR도 본다). Rocks는 표면 속성을 만든 직후(base pass·GBuffer pass·Forward·반투명 공통 경로) `surface.roughness` = saturate(r)·R.y + R.x다.
- **값.** 셰이더가 `viewMode`로 정한다(상수를 더하지 않는다 — 42.5a절). 42.1절 값 그대로다.
  - Detail Lighting: D = (0.3, 0.3, 0.3, 0), S = (0.1, 0.1, 0.1, 0)
  - Lighting Only: D = (0.3, 0.3, 0.3, 0), S = 0, 법선 재정의
  - Reflections: D = 0, S = (1, 1, 1, 0), 법선 재정의, R = (0, 0)
  - 나머지 모드는 항등이다(Lit 결과 byte 그대로 — 42.4절 (b)).
- **Reflections 직접광.** `RenderView::directLighting`(Reflections면 거짓)을 둔다. 거짓이면 Deferred 직접광 pass(광원 pass·contact shadow)를 그리지 않고, Forward 직접광 루프(directional·local·rect)는 `viewMode`로 건너뛴다(UE LightRendering.cpp:1458–1460). 그림자 깊이 pass는 장면 단위라 그대로다(주의 — RN6a와 같다).
- **Lighting Only 한계(주의).** UE는 대체 머티리얼(`LevelColorationLitMaterial`)로 바꿔 WPO·마스크를 잃을 수 있다. Rocks는 머티리얼을 그대로 두고 재정의만 건다(42.2절 VM4). 결과 색은 UE와 같다.
- **시험.**
  - 단위: 모드 → `directLighting` 표(Reflections만 거짓).
  - Sandbox 장면 VO(보기 모드 재정의 — 장면 id 20, 형식 넷). 안개·sky·반사 capture 없는 장면에 directional 광원 하나를 둔다. 같은 방향을 보는 상자 둘(왼쪽 M_LitConstant, 오른쪽 엔진 기본 머티리얼)을 view 여섯으로 그린다: Lit(Forward+), Detail Lighting(Forward+·Deferred), Lighting Only(Forward+), Reflections(Forward+·Deferred).
    - Detail Lighting·Lighting Only: 두 상자 앞면 가운데 픽셀이 같다(±1 — 머티리얼과 무관). Lit은 두 상자가 다르다.
    - Detail Lighting의 Forward+와 Deferred가 같다(±1).
    - Reflections: 두 상자 앞면이 검정이다(직접광 없음, 반사 환경 없음, 확산 0). Lit은 검정이 아니다.
- **RN6b 구현 기록(개정 397).**
  - 셰이더: `Common/ViewModeIds.rsh`(모드 값 — 정점 입력도 쓴다), `ViewMode.rsh`의 `ApplyViewModeShadingOverride`·`MakeViewShadingParameters`·`ApplyViewModeSurface`(Reflections 거칠기 0)·`ApplyViewModeOpaqueSurface`·`ViewModeDirectLighting`. Forward 셰이딩·Deferred 해독(subsurface 산란 조정 뒤)·single layer water(base·합성)·ThinTranslucent F0가 재정의 값을 쓴다. 정점 입력은 Lighting Only·Reflections에서 `normalize(TangentToWorld[2]) × 양면 부호`다.
  - **Lighting Only 발광(정정).** UE는 불투명 lit 머티리얼을 발광 없는 `LevelColorationLitMaterial`로 바꾸므로 불투명 pass(GBuffer·Forward 불투명)의 lit 모델 발광을 0으로 둔다. Unlit 모델·반투명은 그대로다.
  - `RenderView::directLighting`(Reflections·조명 없는 모드면 거짓)이고 거짓이면 Deferred 직접광 pass를 넣지 않는다. Forward는 셰이더가 직접광을 건너뛴다.
  - **장면 VO(정정).** 엔진 기본 머티리얼은 보기 모드와 무관한 발광 격자라 상자 1은 M_LitOccluded(발광 0.01 — M_LitConstant와 같은 발광)다. view 사이 대조라 수동 노출이다. Detail Lighting은 거칠기를 재정의하지 않아 두 상자 반사가 다르므로, 머티리얼 무관 대조는 반사가 없는 Lighting Only가 맡고 Detail Lighting은 두 경로 같음·Lighting Only 이상을 본다. Reflections는 두 상자의 같은 발광만 남는다(UE도 발광은 그대로).
  - D3D12: Lighting Only 두 상자 169.3·169.4, Detail Lighting Forward+·Deferred 차 0.1, Reflections 17.3·17.4(두 경로 같음 — Lighting Only의 1/10), Lit은 두 상자가 다르다.
  - 쿠킹 주의: 엔진 셰이더 include(`ViewMode.rsh`·정점 입력)를 바꾸면 엔진 nugget(`Engine/Intermediate/AssetNuggets`)을 지우고 다시 쿠킹해야 엔진 기본 머티리얼이 새 셰이더를 쓴다.

#### 42.5c RN6c 세부(개정 398)

- **근거 보충(UE 5.8).**
  - 색: 프록시 wireframe 색은 컴포넌트가 정한다. `UStaticMeshComponent::GetWireframeColor`(StaticMeshComponent.cpp:1345–1352)는 `bOverrideWireframeColor`면 재정의 색이다. 아니면 `UMeshComponent::GetWireframeColorForSceneProxy`(MeshComponent.cpp:746–767)가 Static (0, 255, 255), Stationary (128, 128, 255), Movable이고 물리 시뮬레이션이면 (0, 255, 128), Movable이면 (255, 0, 255)다. 프록시 기본은 흰색이다(PrimitiveSceneProxy.cpp:309). FColor → FLinearColor라 sRGB 해독 뒤 선형 값이다.
  - 세기: `ApplySelectionIntensity`(PrimitiveDrawingUtils.cpp:1531–1546)가 선택·hover가 아니면 0.5^2.2를 곱한다.
  - 머티리얼: 위치를 바꾸는 머티리얼(WPO)은 원래 머티리얼에 색만 바꾼다(:1640–1650 — 정점 변형·마스크가 남는다). 나머지는 `WireframeMaterial`로 바꾼다(:1652–1658). fill mode는 `Mesh.bWireframe`가 정하고(MeshPassProcessor.cpp:1848·1853–1858), cull은 그리는 머티리얼의 양면 여부다(:1860–1868).
  - pass: base pass가 따로 지운 editor primitive 색·깊이에 깊이 쓰기로 그린다(BasePassRendering.cpp:1119–1134). 그 뒤 editor 합성이 가림 dither 없이 합친다. Wireframe이면 occlusion query를 하지 않는다(DeferredShadingRenderer.cpp:2356–2357).
- **Graphics fill mode.**
  - `RasterState::fillMode`(`FillMode::Solid` 기본, `Wireframe`)를 둔다. 장치 능력은 `DeviceFeatures::wireframeFill`이다.
    - D3D12·D3D11은 늘 참이다(`D3D12_FILL_MODE_WIREFRAME`·`D3D11_FILL_WIREFRAME`).
    - Vulkan은 `fillModeNonSolid`를 지원하면 켜고 참이다(`VK_POLYGON_MODE_LINE`).
    - OpenGL은 데스크톱 core context면 참이다(`glPolygonMode(GL_FRONT_AND_BACK, GL_LINE)`). ES context는 `GL_NV_polygon_mode`가 있을 때만 참이다(`glPolygonModeNV`).
  - 42.2절 VM5의 "GLES에는 polygon mode가 없다"를 정정한다. 없는 것은 확장 없는 ES context다.
  - `CheckPipelineFeatures`는 능력이 없는데 Wireframe이면 `Unsupported`로 거부한다(depth clamp와 같다). pipeline cache 키에 fill mode를 넣는다. OpenGL은 pipeline을 묶을 때 polygon mode를 세우고, Solid pipeline에서 되돌린다(depth clamp 상태와 같은 방식).
- **인스턴스 색.**
  - `RenderInstanceDesc::wireframeColor`(`Color` — sRGB 8bit, 기본 흰색 = UE 프록시 기본)를 둔다. 바꾸려면 인스턴스를 다시 추가한다(UE 프록시 재생성과 같다).
  - WorldIntegration이 UE 규칙대로 채운다: StaticMesh 재정의 색, 그다음 mobility 색(물리 시뮬레이션 Movable은 (0, 255, 128)). 둘 다 바뀌면 render state를 다시 만든다(재정의 setter·mobility setter가 이미 그렇게 하는지 구현 때 확인한다).
  - GPU Scene 항목 크기는 그대로다. `GpuSceneActorFloat4`의 w(빈 칸)에 r + g·256 + b·65536을 정수값 float로 담는다(2^24 미만이라 정확하다 — 21.7절 정수값 float 규칙). `GpuSceneInstance::wireframeColor`가 풀고 sRGB → 선형으로 바꾼다.
- **그리기 항목.**
  - `MeshPass::Wireframe`(10, `MeshPassCount` 11)를 둔다. 모든 Draw section(불투명·투명·물)이 항목 하나를 갖는다.
  - WPO section은 section 머티리얼과 그 cull을 쓴다(UE 원래 머티리얼 경로). 나머지는 머티리얼 null·cull None이다.
  - 주의: UE `WireframeMaterial`(EngineDebugMaterials)은 로컬 클론에 에셋이 없어 양면 여부를 확인할 수 없다. UE 편집기 Wireframe 화면이 뒷면 모서리를 보이는 것에 맞춰 None으로 둔다.
- **셰이더.**
  - 엔진 셰이더 `BasePass/WireframePass.rsf`: `WireframeVertex`는 위치 전용 depth와 같은 위치 식에 인스턴스 색을 nointerpolation으로 낸다. `WireframePixel`은 그 색을 쓴다. 정점 입력 종류는 `DepthPositionOnlyVertex`와 같다.
  - 머티리얼 셰이더 `BasePass/WireframeMaterialPass.rsf`: `WireframeMaterialVertex`·`WireframeMaterialPixel`은 WPO 머티리얼만 컴파일한다. VS는 머티리얼 정점(WPO)이고, PS는 마스크를 버린 뒤 인스턴스 색을 쓴다.
  - 색 = 선형(wireframeColor) × 0.5^2.2이다. 선택·hover 세기(1.0·0.65^2.2)는 아직 넣지 않았다(개정 747 정정 — 선택 상태는 이제 인스턴스 플래그 `EditorSelectionMark`로 있고, `LightmapDensity` 보기는 그것을 쓴다).
- **pass(Wireframe view).** 장치에 `wireframeFill`이 있으면 `RenderView::wireframe`이 참이다.
  - 이 view는 depth prepass·velocity·base pass·decal·투명·굴절·물·하늘 pass와 occlusion cull을 하지 않는다. 조명·후처리는 RN6a대로 꺼져 있다.
  - Wireframe pass가 장면 색을 `ViewDesc::wireframeBackground`(선형 `LinearColor`, 기본 검정 — UE `C_WireBackground`)로, 장면 깊이를 먼 값으로 지운다. 그다음 보이는 행의 Wireframe 항목을 Wireframe pipeline·깊이 시험·깊이 쓰기·블렌드 없음으로 그린다.
  - 결과는 gamma만 후처리로 간다. 배경 값은 유한하고 음수가 아니어야 하며, 아니면 `ValidateViewDesc`가 거부한다.
  - 능력이 없는 장치: 렌더러가 처음 한 번 Error를 낸다(`Wireframe view mode needs DeviceFeatures::wireframeFill; the view is drawn as Lit`). 그 view는 Lit 파생값으로 그린다(조용한 대체가 아니다 — Strata 메뉴는 능력으로 항목을 끈다).
- **나눔.**
  - RN6c1: Graphics fill mode(네 backend·검사·cache 키)다. 시험은 단위 시험이다: 능력 거짓이면 거부, 키가 fill mode로 갈린다.
  - RN6c2: 인스턴스 색·항목·셰이더·pass·WorldIntegration 색이다. 시험은 다음과 같다.
    - 단위: 색 묶음(GPU Scene w)과 sRGB 해독 참조, Wireframe 항목(WPO section은 머티리얼·cull 유지, 나머지는 null·None), `RenderView::wireframe`(능력 거짓이면 Lit 파생과 Error 한 번), 배경 검증, mobility·재정의 색 규칙.
    - Sandbox 장면 VW(장면 id 21, 형식 넷). 같은 방향을 보는 상자 둘을 둔다: 왼쪽 M_LitConstant 색 (0, 255, 255), 오른쪽 M_Wpo 색 (255, 0, 255). view는 Lit(Forward+), Wireframe(Forward+·Deferred), 수동 노출이다.
      - Wireframe view의 모든 픽셀이 배경(0)이거나 두 색 중 하나다(±1). 255 성분은 round(255 × 0.5) = 128이다(±1).
      - 각 색 픽셀이 문턱보다 많고, 두 상자 앞면 가운데 32×32는 배경이다(면을 채우지 않는다).
      - 각 상자 wireframe 픽셀의 화면 경계가 Lit view 그 상자의 경계와 같다(±1 픽셀). 오른쪽 상자는 WPO 20cm만큼 올라간 경계라 머티리얼 경로를 확인한다.
      - Forward+와 Deferred가 같다(byte).
      - 능력이 없는 장치면 Error 한 번과 Lit과 같은 결과를 본다.
- **RN6c 구현 기록(개정 399).**
  - RN6c1(Graphics): `FillMode`·`RasterState::fillMode`·`DeviceFeatures::wireframeFill`을 두었다.
    - D3D12·D3D11은 `*_FILL_WIREFRAME`이다.
    - Vulkan은 `fillModeNonSolid`를 켜고 `VK_POLYGON_MODE_LINE`이다.
    - OpenGL은 pipeline마다 `glPolygonMode`(데스크톱)·`glPolygonModeNV`(ES 확장)를 세우고 상태 초기화 때 FILL로 되돌린다.
    - Metal은 `setTriangleFillMode`다(Mac 미빌드 — 확인 남음).
    - pipeline 키와 `ValidatePipelineDesc`·`CheckPipelineFeatures` 검사를 더했다.
  - RN6c2(렌더러):
    - 인스턴스 색은 `GpuSceneActorFloat4` w(`GpuSceneWireframeGreenScale`·`BlueScale`)이고, 셰이더는 `GpuSceneWireframeColorSrgb`·`WireframeLinearColor`(BasePass/WireframeColor.rsh)로 푼다.
    - section마다 항목이 하나 늘어 예약 상수 `DrawItemsPerSection`을 5로 고쳤다. 그림자 항목이 생긴 뒤로 3이라 모자랐다(TryPushBack이 늘려 결과는 같았다).
    - 셰이더 타입은 넷 늘어 117이다. 엔진 기본 머티리얼은 머티리얼 타입 전부라 Wireframe 머티리얼 둘도 컴파일한다(대체 대상과 같은 규칙).
  - **Wireframe view 흐름.**
    - 렌더러는 Wireframe 묶음만 만든다. 후보 그룹은 `InstanceCandidateUnculledGroup`(0 — 간추리지 않음)이다.
    - RendererGpu는 그 view를 경로와 무관하게 Forward 모양으로 그린다: prepass·GBuffer·decal 없음, base pass 자리에 Wireframe pass.
    - 장면 깊이를 지워 쓴다. UE는 editor primitive 깊이를 따로 지우지만, Wireframe view에서는 장면 깊이를 읽는 다른 pass가 없어 결과가 같다.
  - **WPO 경로의 컬.** 머티리얼 cull(단면이면 Back)이라 상자 1은 뒷면 모서리가 그려지지 않는다(UE 원래 머티리얼 경로와 같다). 엔진 경로는 cull None이다.
  - 장치 능력 없음은 `Renderer::SetWireframeFill`(lane이 매 프레임 장치 값)로 판정한다. 단위 시험 `WireframeView_LoweredToLitWithoutDeviceFeature`가 Lit 파생과 Error 한 번을 본다. 형식 넷은 모두 능력이 있어 장면 VW의 대체 분기는 돌지 않는다(주의).
  - 주의: 물리 시뮬레이션 색 (0, 255, 128)은 body가 있는 fixture가 없어 단위 시험이 mobility·재정의만 본다. MSAA view Wireframe은 장면 VW가 다루지 않는다(AA 없음).
  - D3D12 장면 VW:
    - 상자 0은 647 픽셀 (0, 127, 127)이고 경계 (61, 102)–(117, 153)이 CPU 투영과 같다.
    - 상자 1은 341 픽셀 (127, 0, 127)이고 경계 (138, 92)–(194, 143)이 WPO 위치와 같다(이동 10 픽셀).
    - 다른 색 픽셀은 0이고, Forward+와 Deferred가 byte 같다.
  - 형식 넷 PASS다. D3D11·GLES(데스크톱 context — glPolygonMode)는 D3D12와 같은 수다. Vulkan(lavapipe)은 상자 0이 649 픽셀이고 나머지는 같다.

#### 42.5d Lightmap Density(개정 747 — Ignis IG7g1)

라이트맵 texel 밀도를 색으로 보는 보기 모드다. 색, 물체의 갈래, 굽지 않은 물체의 해상도 규칙은 [Ignis 14.19.3절](../Ignis/14-Stages/14.19-IG7gVisualization.ko.md)이 정한다. 여기에는 렌더러가 지키는 것만 적는다.

- **pass.** 렌더 경로와 상관없이 pass 하나가 장면 색(검정)과 깊이를 지우고 그린다. 조명과 후처리는 꺼진다. `RenderView::IsViewModePass()`가 Wireframe과 함께 이 길을 가른다.
- **그리기 항목.** 새 항목을 만들지 않고 base pass의 항목(하늘과 물 제외)을 그대로 쓴다. cull은 원래 머티리얼의 것이다. `MeshPass::LightmapDensity`(20)는 파이프라인과 로그가 가르는 값이다.
- **셰이더.** 마스크나 WPO가 있는 머티리얼은 `LightmapDensityMaterialPass.rsf`, 나머지는 엔진 셰이더 `LightmapDensityPass.rsf`로 그린다. 넷 모두 개발 전용이고 진단 버퍼를 쓰지 않는다(ShaderSystem 12.2.1절 `WithoutDebugBuffer`). 묶음 완결 검사는 요구하지 않는다.
- **없을 때.** 엔진 셰이더가 없으면 Error를 한 번 내고 Lit으로 그린다. 머티리얼 하나의 셰이더만 없으면 Error를 한 번 내고 그 물체를 엔진 셰이더로 그린다.
- **지형.** 아직 그리지 않는다. 지형 그리기(TNR1b3b2)가 들어온 뒤 받지 않는 물체로 넣는다.

#### 42.5e Stationary Light Overlap(개정 748 — Ignis IG7g2)

Stationary 광원이 겹친 수를 색으로 보는 보기 모드다. 광원 목록, 세는 범위, 색은 [Ignis 14.19.4절](../Ignis/14-Stages/14.19-IG7gVisualization.ko.md)이 정한다. 여기에는 렌더러가 지키는 것만 적는다.

- **pass.** depth prepass와 전체 화면 pass `Renderer.StationaryLightOverlap` 하나다. `render.depth_prepass`가 꺼져 있어도 이 view는 prepass를 그린다. 표본은 1이다. `RenderView::IsViewModePass()`가 base pass의 색을 그리지 않게 한다.
- **목록.** `SceneChangeList`의 `stationaryLightOverlapChanged`·`hasStationaryLightOverlap`·`stationaryLightOverlap`(`RenderOverlapLight`)으로 받아 `RenderLightTable`이 갖는다. 바뀐 프레임에만 통째로 넘긴다. 값이 틀린 목록은 위반으로 알리고 앞의 목록을 그대로 둔다. "없음"과 "광원 0개"는 다르다.
- **셰이더.** `Lighting/StationaryLightOverlap.rsf`다. 위치는 올릴 때 카메라 기준으로 바꾸고, 채널을 받은 광원을 앞에 모은다. 장면 색에는 화면 색의 2.2 제곱 × 노출 전 배율을 쓴다.
- **없을 때.** 엔진 셰이더가 없으면 Error를 한 번 내고 Lit으로 그린다. 목록이 없으면 장면마다 Warning을 한 번 내고 검정으로 둔다.

#### 42.5f 볼륨 라이트맵 표본 구(개정 749 — Ignis IG7g3)

볼륨 라이트맵의 표본을 구로 보이는 표시 설정 `ViewDesc::showVolumeLightmapSamples`다. 보기 모드가 아니다. 구의 크기와 색은 [Ignis 14.19.5절](../Ignis/14-Stages/14.19-IG7gVisualization.ko.md)이 정한다.

- **켜지는 때.** `RenderView`가 `lighting`이 참인 보기 모드에서만 받는다. 켜진 볼륨 라이트맵이 있는 장면의 view에서만 그리고, 반사 capture의 view에서는 그리지 않는다.
- **pass.** `Renderer.VolumeLightmapSamples` 하나다. 불투명 장면과 하늘 뒤, 단순 요소와 안개 앞이다. 표본 수는 view의 것이고, 장면 깊이를 시험하고 쓴다.
- **셰이더.** `StaticLighting/VolumeLightmapSamples.rsf`의 VS와 PS이고 개발 전용이다. 없으면 Error를 한 번 내고 구를 그리지 않는다.
- **설정.** `RendererSystemSettings::volumeLightmapSamples`다. CVar는 `render.volume_lightmap.sample_radius_scale`(0.01)과 `render.volume_lightmap.sample_min_screen_fraction`(0.001)이다.

#### 42.5g Lightmap Texels(개정 750 — Ignis IG7g4)

구운 라이트맵의 texel 상태(유효, 무효, 빈 자리)를 색으로 보는 보기 모드다. 색과 버퍼의 배치는 [Ignis 14.19.6절](../Ignis/14-Stages/14.19-IG7gVisualization.ko.md)이 정한다.

- **pass.** Lightmap Density(42.5d절)의 pass, 항목, 셰이더를 그대로 쓴다. `RenderView::lightmapDensity`가 두 모드에서 모두 참이고, 셰이더는 `viewMode`로 색을 가른다. 셰이더가 없을 때의 처리도 같다.
- **목록.** `SceneChangeList`의 `lightmapTexelMarksChanged`·`lightmapTexelMarks`(`RenderLightmapTexelMarks`)로 통째로 받아 장면이 갖는다(`RenderLightmapTexelTable`). 비면 모든 atlas가 "모름"이다. 값이 틀린 목록은 위반으로 알리고 앞의 목록을 그대로 둔다.
- **버퍼.** 장면마다 typed 버퍼(R32_UINT) 하나이고 `LightmapTexelBuffer`가 갖는다. OpenGL ES의 PS는 raw 버퍼를 읽지 못한다. 크기는 `Renderer::SetMaxLightmapTexelElements`가 받은 장치의 원소 한도도 넘지 않는다. 이 모드의 view가 있고 목록의 판이 바뀐 프레임에만 만든다. 그 밖의 프레임과 밀도 보기는 낱말 하나(칸 수 0)인 버퍼를 묶는다.
- **GPU Scene.** 라이트맵 행의 float4 7 y가 atlas의 번호다. 라이트맵 없는 물체의 float4 9 w(음수)에는 물체의 상태가 2^18 배로 더해진다.

#### 42.5h Virtual Texture Residency와 Pages(개정 910 — VirtualTexture VT7d)

런타임 가상 텍스처가 읽은 level과 페이지를 색으로 보는 보기 모드 둘이다. 색과 세는 법은 [VirtualTexture 9.1.5절](../VirtualTexture/09-EditorAdaptiveStreaming.ko.md)이 정한다. 여기에는 렌더러가 지키는 것만 적는다.

- **pass.** 새 pass가 없다. 조명과 후처리를 끄고(`Unlit`과 같다) 장면을 그대로 그린다. `RenderView::IsViewModePass()`는 거짓이다.
- **자리.** 머티리얼을 모두 계산한 뒤 `IsVirtualTextureViewMode()`이면 장면 색을 바꾼다. Forward+ 불투명, GBuffer, LayeredGBuffer, 물의 두 pass, 반투명이 그 자리다. 물의 GBuffer는 shading model을 Unlit으로 적는다. 데칼은 장면 색에 더하지 않는다.
- **분기.** permutation을 더하지 않는다. 가상 텍스처를 읽지 않는 머티리얼에는 색 하나를 고르는 분기만 들어간다.
- **글자.** `render.virtual_texture.stats`의 글자는 사슬의 단 `PostChainStage::OverlayText`가 그린다. 순서는 VisualizeReprojection 뒤, Upscale 앞이다. 글자의 자리는 `PostChainScreenSize`로 잡는다. 시간 방식이 화면을 키우면 사슬의 크기가 `renderSize`가 아니기 때문이다. 반사와 하늘빛 capture의 view에는 적지 않는다.

### 42.6 후속 계획: Quad Overdraw와 Shader Complexity(개정 803)

2026-12-26 사용자 요청이다. 지금 오버드로우를 볼 수 있는 것은 Polyte뿐이고([Polyte 6.5.1절](../Polyte/06-Shading.ko.md)), 보통 메시, 데칼, 반투명은 볼 수 없다. 겹친 반투명은 바로 비용이 되므로 Plume 입자를 데모 장면에 넣기 전에 있어야 한다. 이 절은 계획이다. 세부는 구현 전에 42.5절에 단계별로 덧붙인다.

**UE 근거(5.8).**

- 모드는 셋이다: `VMI_ShaderComplexity`, `VMI_QuadOverdraw`, `VMI_ShaderComplexityWithQuadOverdraw`(ShowFlags.cpp:415–417).
- 그리기: 장면 색에 더하기 blend(One, One)로 쌓는다. 불투명은 깊이를 쓰며 가까운 것만, masked는 prepass가 있으면 Equal, 반투명은 깊이를 쓰지 않고 가까운 것만 그린다(DebugViewModeInterface.cpp:53–79).
- 값: Shader Complexity는 PS·VS 명령 수를 `MaxPixelShaderAdditiveComplexityCount`(2000)로 나눈 값이다(DebugViewModeRendering.cpp:893–901, BaseEngine.ini:313). Quad Overdraw는 그리기마다 1/16이다(PostProcessVisualizeComplexity.h:14).
- quad: 2×2 quad에서 같은 삼각형이 덮은 픽셀 수를 PS UAV로 세고, 값에 4 / 덮은 수를 곱한다(QuadOverdraw.ush, DebugViewModePixelShader.usf:430–452). 그래서 작은 삼각형이 비싸게 보인다.
- 색: `ShaderComplexityColors`(BaseEngine.ini:233–241)와 `QuadComplexityColors`를 후처리 자리에서 칠한다.

**결정(권장안).**

- **VM6 모드.** `RenderViewMode`에 `QuadOverdraw`, `ShaderComplexity`, `ShaderComplexityWithQuads`를 더한다. 편집기 전용이 아니다. 게임 view도 `ViewDesc::viewMode`로 고른다(SkyCarrier 데모의 DEBUG 탭이 쓴다).
- **VM7 PS 저장.** quad를 세는 모드는 장치 기능 `pixelStores`가 있어야 한다. 없으면 Wireframe처럼 Error를 한 번 내고 Lit으로 그린다. 여러 겹 화소(LayeredSurface)의 GBuffer pass도 PS UAV를 쓰므로, 세는 버퍼의 slot이 그것과 겹치지 않게 정하고 두 기능을 함께 켠 시험을 둔다. Shader Complexity는 어디서나 된다.
- **VM8 명령 수.** 엔진에는 아직 셰이더의 명령 수가 없다. 쿠킹이 형식마다 재서 셰이더 항목에 넣고, 렌더러가 그리기마다 넘긴다. 형식마다 세는 단위가 달라 형식끼리는 비교하지 않는다. 출시 쿠킹에는 넣지 않는다.
- **VM9 Polyte.** Polyte 픽셀은 이미 있는 Overdraw 수를 같은 눈금으로 더한다. 빼고 그리면 그 자리가 싸 보이므로, 넣지 못하는 view에서는 화면에 그렇다고 적는다.
- **VM10 범위.** 불투명, masked, 데칼, 반투명, 굴절, 물, Plume 입자를 센다. 전체 화면 pass와 볼륨(안개, 구름)은 UE처럼 세지 않는다. 광선 추적도 화면에 그리는 pass가 아니므로 이 수에 들어가지 않는다.

| 단계 | 내용 | 시험 |
|---|---|---|
| RN6d | VM6·VM7·VM9·VM10의 Quad Overdraw | Sandbox: 겹친 반투명 판 n장의 픽셀 = n/16, 불투명 뒤의 판은 0, quad 일부만 덮은 가장자리 = 4 / 덮은 수, Polyte 켬·끔, 기능이 없으면 Error 한 번 |
| RN6e | VM8과 Shader Complexity, quad를 곱한 모드 | 단위: 쿠킹한 항목의 명령 수가 0이 아니고 읽어도 같다. Sandbox: 판의 색 = CPU로 계산한 색, 출시 쿠킹에는 값이 없다 |

RN6d가 먼저다. RN6e는 셰이더 항목 형식을 올리므로 재쿠킹이 따른다. RT7도 형식을 올릴 수 있지만 서로 기다리지 않고, 나중에 들어가는 쪽이 다음 번호를 쓴다. 착수는 렌더러 묶음(LS3–LS7, RayScene RT1–RT6)이 trunk에 들어간 뒤다. 그 묶음이 `RendererGpu`, 셰이더 타입 목록, 머티리얼 그리기를 크게 바꾼다. 구현은 SkyCarrier 세션, 리뷰는 렌더 세션이 맡는다. Plume 입자(PU6)를 데모에 넣기 전에 마치고, 끝나면 Strata의 View Modes 메뉴와 데모 DEBUG 탭의 View Mode에 항목을 더한다.
