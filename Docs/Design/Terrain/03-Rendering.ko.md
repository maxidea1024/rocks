# 지형 — 3. 렌더

[목차](README.ko.md)

## 3. 렌더

### 3.1 UE 5.8 방식(확인한 사실)

1. **LOD 설정 계산**(`L/Private/LandscapeRender.cpp:1490–1595`). 화면 크기 비율 r₀ = `LOD0ScreenSize` / `r.StaticMeshLODDistanceScale`(지형이 이 값에 영향받지 않게 상쇄 — `:1551`). LOD1 비율 = r₀ / max(`LOD0DistributionSetting`, 1.01). 그 뒤 LOD마다 max(`LODDistributionSetting`, 1.01)로 나눈다. 값은 제곱으로 둔다(`LODScreenRatioSquared`). `bUseScalableLODSettings`면 세 값을 품질 수준(`LandscapeQuality`)별 값에서 읽는다(`:1500–1505`). 마지막 LOD = max(최소 스트리밍 mip LOD, MaxLOD)를 `MaxLODLevel`로 자른다(`:1574–1584`). `ForcedLOD`는 범위 안으로 자르고 처음·마지막 LOD를 그 값으로 고정한다(`:1586–1594`).
2. **화면 크기 → 연속 LOD**(`ComputeLODFromScreenSize` — `:575–590`). s = bounds 화면 반경². s ≤ 마지막 LOD 값이면 마지막 LOD. s > LOD1²이면 (LOD0² − min(s, LOD0²)) / (LOD0² − LOD1²) ∈ [0, 1]. 그 밖은 1 + log_{dist²}(LOD1² / s).
3. **view별 LOD**(`ComputeLODForView` — `:4479–4507`). 강제 값은 뒤에 적용한 것이 이긴다(`:4493–4496`): component `ForcedLOD` → render system `ForcedLODOverride` → view 강제 값(`GetViewLodOverride` — `r.ForceLOD`·에디터 LOD override·ShowFlag LOD 끔·custom pass, `:514–534`) → 충돌 보기(Pawn = max(`SimpleCollisionMipLevel`, `CollisionMipLevel`), Visibility = `CollisionMipLevel` — `:537`, `:1607–1608`). 즉 우선순위는 충돌 보기 > view > render system > component다. 결과는 `LastLODIndex`로 자른다. 강제가 없으면 bounds 화면 반경² / (LOD 배율)².
4. **정점 단위 연속 LOD**(`SH/LandscapeVertexFactory.ush`).
   - 정점 입력은 UByte4 하나 (x, y, subX, subY)다(`:155–158`). 높이는 정점 셰이더가 heightmap을 읽는다(vertex texture fetch).
   - 정점 xy는 그리는 LOD(floor(section LOD)) 격자 좌표다. LOD n의 index 버퍼는 xy가 0…(SubsectionSizeVerts >> n) − 1인 정점만 가리킨다(`LandscapeRender.cpp:3339–3342`).
   - `CalcLOD`(`:121–152`): 정점의 component 정규화 좌표 xy = (정점 xy × `LodValues.w` + subsection 번호) / NumSubsections(`LodValues.w` = 1 / ((SubsectionSizeVerts >> 그리는 LOD) − 1) — `GetLodValues` `:63–75`, `:644·653`, `:123–135`)에서 LB = max(|2x − 1|, |2y − 1|)를 구하고(`InvLODBlendRange`로 범위를 좁힘), component 경계에 가까울수록 가장 가까운 이웃 component LOD 쪽으로 섞는다. 경계 LOD는 max(자기, 이웃)이라 양쪽이 같은 값을 얻는다(`:98–118`). 격자 밖 이웃 좌표는 clamp한다(`:101–103`).
   - section LOD = min(view LOD + view LOD bias, LastLOD)(`GetSectionLod` — `:43–55`). view LOD bias는 `View.FarShadowStaticMeshLODBias`(먼 그림자 cascade 전용)다. component LOD bias(스트리밍으로 빠진 앞 mip 수)는 section LOD가 아니라 heightmap mip 번호에서 뺀다(`LodValue − LodBias` — `:673·677`).
   - 정점 처리(`:640–688`): LodValue = floor(LOD), MorphAlpha = frac(LOD). 정점 좌표를 그 LOD 격자로 내리고(floor(x · 2^−(LodValue − 기본 LOD))) 다음 LOD 격자 좌표(그 값의 floor(× 0.5))를 구해, heightmap mip LodValue − LodBias와 LodValue + 1 − LodBias에서 높이·법선을 읽어 MorphAlpha로 위치·높이·법선을 lerp한다.
   - 이웃 LOD 값은 view마다 component 격자 LOD 버퍼(`View.LandscapePerComponentData`, `LandscapeContinuousLODParameters` Min·Size)에서 읽는다(`:30–40`). 이 격자는 LOD 그룹 단위다(2.1절 13).
5. **index buffer.** (subsection 정점 수, subsection 수)마다 공유 버퍼(`FLandscapeSharedBuffers` — `L/Public/LandscapeRender.h:343`)에 LOD별 index 범위를 둔다. LOD 선택은 component마다 한 번이고 경계의 거친 정점은 셰이더의 격자 내림으로 겹친다.
6. **머티리얼.** 칠 layer 조합마다 조합 머티리얼 instance(`ULandscapeMaterialInstanceConstant`)를 만든다. 키는 머티리얼 경로 + 정렬한 `_<layer 이름><weightmap 번호>`다(`L/Private/LandscapeEdit.cpp:549–581`). 조합 instance는 지형 layer weight 정적 파라미터(셰이더 맵 키)를 갖고, component instance가 그 아래에서 `Weightmap<i>` 텍스처와 `LayerMask_<이름>` 벡터(channel mask)를 준다(`LandscapeEdit.cpp:720–745`). 구멍이 있는 component는 `LandscapeHoleMaterial`을 쓴다. `PerLODOverrideMaterials`로 LOD마다 머티리얼을 바꾼다(`LODIndexToMaterialIndex` — `LandscapeComponent.h:481`). `bUseDynamicMaterialInstance`면 component마다 런타임 머티리얼 instance를 만들고 `SetLandscapeMaterialScalar/Vector/TextureParameterValue`가 모두에 값을 준다(`LandscapeProxy.h:945·1044–1052`).
7. **머티리얼 사용 조건.** 지형 정점 팩토리는 `bIsUsedWithLandscape`(조합 instance의 머티리얼 resource가 세운다)이거나 special engine material일 때만 컴파일된다(`LandscapeRender.cpp:3724–3729`).
8. **변형.** `FIXED_GRID`(고정 LOD — grass map·RVT·물리 머티리얼 렌더), `LANDSCAPE_TILE`(GPU 타일 culling — `landscape.SupportGPUCulling`·`EnableGPUCulling` — `L/Private/LandscapeCulling.cpp:14–26`).
9. **heightmap 스트리밍.** 텍스처 그룹 `TEXTUREGROUP_Terrain_Heightmap`·`_Weightmap`이다. 상주 mip이 모자라면 그 LOD 아래로 그리지 않는다(`MinStreamedLOD` — `LandscapeRender.cpp:1576`). 강제 LOD는 해당 해상도를 요청한다(`:4371`).
10. **콘솔 변수**(`LandscapeRender.cpp:90–300`): `landscape.OverrideLOD0ScreenSize`·`landscape.OverrideLOD0Distribution`·`landscape.OverrideLODDistribution`·`landscape.OverrideLODBlendRange`(개발 빌드만 — `:92–119`), `r.LandscapeLOD0DistributionScale`·`r.LandscapeLODDistributionScale`(`:158·167`), `r.AllowLandscapeShadows`(`:176`), `r.LandscapeUseAsyncTasksForLODComputation`(`:184`), `Landscape.DebugViewMode`(`:300`).

### 3.2 Rocks 구조

렌더러 규칙(렌더러 [4.2절](../Renderer/04-SceneRepresentation.ko.md))대로 가상 proxy를 두지 않는다. 렌더러 쪽 테이블 `RenderTerrainTable`과 `SceneChangeList` 지형 목록이 지형 component를 받는다(렌더러 [45장](../Renderer/45-TerrainDesign.ko.md) — 처음 요청의 인스턴스 종류 `Terrain`과 처리기는 접수 때 이렇게 바뀌었다). 처리기와 정점 입력 타입은 렌더 모듈(`Renderer`·`RendererShaders`)에 있고 렌더 세션 소관이다(요청 TNR1 — 10.3절).

**게임 쪽 장면 송신.** 지금 게임 쪽 렌더 장면(`WorldIntegration`의 `RenderSceneSubsystem` — `RenderSceneSubsystem.h:34–36·81`)은 정적 메시 component만 `AddPrimitive`로 받고, 광원만 World 쪽 interface(`World/Lights/RenderLightScene.h`)로 받는다. 인스턴스 종류도 StaticMesh·SkinnedMesh뿐이다(`RenderData/SceneChangeList.h:28–33`). 지형은 광원과 같은 방식을 쓴다: World 모듈에 interface `RenderTerrainScene`(추가·제거·변환·값 바뀜·텍스처 부분 갱신)을 두고 `RenderSceneSubsystem`이 구현한다. 텍스처 올리기(`RenderBase`)와 packet 작성은 `WorldIntegration` 쪽 구현이 한다. 그래서 `Terrain` 모듈은 World와 값 모듈 `RenderData`(`TerrainRenderDesc`)에만 의존하고 렌더 모듈·`WorldIntegration`·`RenderBase`를 모른다(TND7). 이 접점은 TNR1의 WorldIntegration 몫이다.

```text
Terrain 모듈(게임 lane)                    World interface            WorldIntegration                Renderer(렌더 lane)
TerrainComponent ─ TerrainRenderDesc(값) ─▶ RenderTerrainScene ─────▶ RenderSceneSubsystem ─────────▶ Terrain 처리기
  (텍스처 byte 출처·배치)                    추가·제거·갱신             텍스처 올리기(RenderBase)          LOD 그룹별 LOD 격자
                                                                      SceneChangeList(종류 Terrain)     view별 LOD 계산·업로드
                                                                      편집 갱신은 RenderBlob             그리기 항목(공유 index)
```

- **`TerrainRenderDesc`**(값, `RenderData`에 둔다 — 요청 TNR1): LOD 그룹 키(같은 키의 component가 한 LOD 격자를 쓴다 — TND16), component 격자 좌표(LOD 그룹 좌표), 크기 3값, heightmap 텍스처(byte 출처와 scale·bias), weightmap 목록, LOD별 머티리얼(조합 instance 또는 런타임 instance), LOD 설정(3.1절 1의 결과 — 값 테이블), component LOD bias(스트리밍 첫 mip — 3.1절 4), 그림자·custom depth·표시 거리 마커, bounds, `mipToMipMaxDeltas`.
- **LOD 계산 자리.** 렌더 lane, view마다, component마다 3.1절 2·3 식 그대로(TND8 — 강제 우선순위 포함). 결과는 LOD 그룹마다 component 격자 크기의 float 버퍼(view 하나 = 한 덩어리)로 올리고 정점 셰이더가 읽는다. component 수가 많으면 Task로 나눈다(UE `r.LandscapeUseAsyncTasksForLODComputation`).
- **정점 입력 타입 `TerrainVertexInput`**(RenderBase 10.2절 등록): stream 하나, `UByte4`(x, y, subX, subY — `GraphicsTypes/VertexFormat.h:55`에 이미 있다). 셰이더 `.rsh`는 3.1절 4의 `CalcLOD`·`GetSectionLod`·morph와 같은 식이다.
- **공유 index buffer.** (subsection 정점 수, subsection 수)마다 하나, LOD별 범위. 렌더러 공용 자원 캐시에 둔다.
- **그리기 항목.** component마다 LOD 하나(floor)로 subsection 전부를 그린다. LOD가 다른 subsection 사이 이음매는 정점 셰이더가 맞춘다(UE와 같다). depth·base·그림자 pass 모두 같은 정점 입력이다.
- **편집 갱신.** 에디터에서 높이가 바뀌면 바뀐 texel 사각형만 heightmap 텍스처에 올린다. 지금 `RenderLane` `UpdateTexture`는 mip 하나 전체만 바꾸므로(`RenderLane.h:350`) 사각형 부분 갱신이 요청 TNR2다. LOD 오차가 커지면 bounds도 갱신한다.

### 3.3 heightmap·weightmap 배치

2.4절. 렌더러는 그 배치를 그대로 읽는다: `HeightmapUVScaleBias`(component 시작 texel·텍스처 크기), `WeightmapUVScaleBias`, `SubsectionOffsetParams`, `SubsectionSizeVertsLayerUVPan`. 이름은 Rocks 파라미터 구조체 규칙(셰이더 시스템)에 맞추고 뜻은 UE와 같다.

### 3.4 머티리얼

- **지형 머티리얼 노드 8개**(머티리얼 [19.7절](../MaterialSystem/19-NodeCatalog/README.ko.md) 플러그인 등록, Developer 모듈 `TerrainMaterial`):

| UE | Rocks 노드 | 뜻 |
| --- | --- | --- |
| `UMaterialExpressionLandscapeLayerBlend` | `Terrain.LayerBlend` | 칠 layer마다 입력을 weight·높이 섞기(`LB_WeightBlend`·`LB_AlphaBlend`·`LB_HeightBlend`)로 합친다 |
| `UMaterialExpressionLandscapeLayerSample` | `Terrain.LayerSample` | 칠 layer 하나의 weight |
| `UMaterialExpressionLandscapeLayerWeight` | `Terrain.LayerWeight` | weight로 기본값과 layer 값을 섞는다 |
| `UMaterialExpressionLandscapeLayerSwitch` | `Terrain.LayerSwitch` | layer가 component에 있으면 앞 입력, 없으면 뒤 입력(정적) |
| `UMaterialExpressionLandscapeLayerCoords` | `Terrain.LayerCoords` | 지형 UV(매핑 종류·크기·회전·이동) |
| `UMaterialExpressionLandscapeVisibilityMask` | `Terrain.VisibilityMask` | 구멍 mask(opacity mask에 연결) |
| `UMaterialExpressionLandscapeGrassOutput` | `Terrain.GrassOutput` | grass type마다 밀도 출력(6장) |
| `UMaterialExpressionLandscapePhysicalMaterialOutput` | `Terrain.PhysicalMaterialOutput` | GPU 물리 머티리얼(TN15e — [4.7절](04-MaterialCollision.ko.md)) |

- **정적 파라미터.** 조합 instance가 칠 layer마다 (이름, weightmap 번호)를 정적 파라미터로 갖는다. Rocks 머티리얼 정적 파라미터 테이블(머티리얼 [9장](../MaterialSystem/09-Parameters.ko.md) 9.3절)에는 "지형 layer weight" 종류가 없다(UE 테이블 9.1절에만 있다 — `FStaticTerrainLayerWeightParameter`). 요청 TNR4.
- **조합 instance 수명.** 에디터: `TerrainComponent` 병합 결과의 weightmap 배치가 바뀌면 키(3.1절 6)로 찾아 없으면 만든다. 같은 Terrain 안에서 공유한다. 쿠킹: 쓰인 조합만 쿠킹한다. 조합 instance는 파생 에셋이다(14장 TND-M1 — UE는 레벨 패키지의 하위 객체).
- **런타임 머티리얼 instance.** component마다 조합 instance를 부모로 런타임 instance를 만든다(14장 TND-M2). `useDynamicMaterialInstance`면 `TerrainProxy::SetTerrainMaterialScalarParameterValue`·`…VectorParameterValue`·`…TextureParameterValue`가 그 proxy의 모든 component instance에 값을 준다(UE와 같다). 머티리얼 시스템의 런타임 instance 기능을 쓴다.
- **머티리얼 사용 마커 "지형".** UE `bIsUsedWithLandscape`와 같은 뜻이다(3.1절 7): `TerrainVertexInput` 셰이더는 이 마커가 선 머티리얼만 컴파일한다. 조합 instance를 만들 때 마커를 세운다. 이 마커가 없으면 TN4가 한 장도 그리지 못하므로 TNR4의 "사용 마커" 부분은 TN4 선행이다(10.3절).

### 3.5 구멍

구현 단계는 TN5다(3.10절). 구멍은 픽셀마다 정한다: 구멍이 있는 component만 구멍 머티리얼(`Terrain.VisibilityMask`를 opacity mask에 연결한 Masked 머티리얼)로 그리고, mask가 문턱 아래인 픽셀을 버린다(UE와 같다). 구멍 머티리얼이 비면 지형 머티리얼을 쓰고 Opaque면 Masked로 바꿔 쓴다(2.5절). 충돌 구멍(칸 단위)은 4.1절 4·4.2절.

### 3.6 스트리밍

- heightmap·weightmap은 텍스처 스트리밍의 "지형" 그룹이다(숨김 축소 없음). 렌더 데이터는 레벨 패키지 bulk라 에셋이 아니다.
- **텍스처 스트리밍은 아직 없다.** [텍스처 스트리밍](../TextureStreaming.ko.md)은 설계만 있고 착수 전이며(`:15`), 스트리밍 상태가 에셋 객체 `StreamableRenderAsset`(`:409`)에 묶여 있다. 그 문서 3.1절에는 heightmap·weightmap 그룹을 나누지 않고 "Terrain" 하나만 있다(`:66·:162·:201`). 그래서 TN4·TN12는 **mip 전체 상주**로 간다(component LOD bias 0). 스트리밍 시스템이 생기면 에셋이 아닌 삽입 텍스처를 받는 접점과 그룹 둘(TNR3)로 스트리밍하고, 상주 mip이 LOD를 제한한다(3.1절 1의 `MinStreamedLOD`, 3.1절 4의 LOD bias).
- 가장자리 높이·법선 일치는 쿠킹이 맞춘다(9.3절).

### 3.7 GL ES·모바일

UE는 모바일에서 weightmap을 텍스처 배열 하나로 묶는다(`MobileWeightmapTextureArray` — `LandscapeEdit.cpp:7784`)·조합 키에 `M`을 붙인다. Rocks GL ES 경로의 픽셀 셰이더 텍스처 slot 수(셰이더 시스템 7.2절)를 TN5에서 재고, 칠 layer 8개 지형이 넘으면 같은 방식을 넣는다. 정점 셰이더 텍스처 읽기는 GL ES 3.0 필수 기능이라 막힘이 아니다.

### 3.8 콘솔 변수

Rocks CVar 이름은 소문자 snake_case 마디만 받는다(`Config/ConfigTypes.h` `IsConsoleSettingName`, 어기면 `CVarBuilder` 컴파일 오류 — [CVar 시스템](../CVarSystem/README.ko.md) 4.3절). UE 이름은 대응 열에만 둔다.

| Rocks | UE | 기본 |
| --- | --- | --- |
| `terrain.override_lod0_screen_size`·`terrain.override_lod0_distribution`·`terrain.override_lod_distribution`·`terrain.override_lod_blend_range` | `landscape.OverrideLOD0ScreenSize` 등(개발 빌드) | 끔(−1) |
| `terrain.lod0_distribution_scale`·`terrain.lod_distribution_scale` | `r.LandscapeLOD0DistributionScale`·`r.LandscapeLODDistributionScale` | 1 |
| `terrain.allow_shadows` | `r.AllowLandscapeShadows` | 1 |
| `terrain.async_lod_computation` | `r.LandscapeUseAsyncTasksForLODComputation` | 1 |
| `terrain.forced_lod` | `r.ForceLOD`의 지형 몫(`GetViewLodOverride`) | −1 |
| `terrain.render_polyte` | `landscape.RenderNanite` | 1 |
| `terrain.debug_view_mode`(편집기 — TN6a) | `Landscape.DebugViewMode`(`LandscapeRender.cpp:298–302`) | 0(2 Layer Debug, 3 Layer Density, 4 Layer Usage, 5 LOD, 6 Wireframe on Top, 7 Layer Contribution) |

### 3.9 편집 표시

에디터 view 전용이다. UE는 지형에 도구 머티리얼을 덧그리거나(붓·선택 region·mask·Layer Contribution·Wireframe on Top) 바탕 머티리얼을 바꾼다(Layer Debug·Layer Density·Layer Usage·LOD — `LandscapeRender.cpp:2643–2958`, `FLandscapeEditToolRenderData`). Rocks도 같다.

- **렌더러 몫(TNR5 — 렌더러 45.2.14절).** component마다 바탕 머티리얼과 덧그릴 머티리얼 목록을 받는다. 붓이나 보기 모드의 뜻은 모른다. 지형 모듈의 입구는 `TerrainComponent::SetEditorDisplay`다.
- **지형 편집기 몫(TN6a).** 보기 모드·붓·선택·mask의 머티리얼은 엔진 콘텐츠이고, `TerrainTools`의 `TerrainWorldDisplay`가 지금 상태에서 component마다 표시를 정한다. 선택 mask는 component마다 삽입 텍스처 하나다(UE `DataTexture`). 세부는 7.8절이다.
- 선·원·상자(gizmo, 붓 바깥 모양의 보조선, component 경계)는 렌더러의 simple element 묶음(RS13)이다.
- 구멍 칸을 따로 표시하지 않는다. UE에도 없다(Visibility 도구는 구멍 머티리얼로 뚫린 모습을 바로 보인다).

### 3.10 TN4 세부 — 지형 component의 렌더 송신

TNR1a 접점(`RenderTerrainScene`)에 지형 모듈이 heightmap과 component 값을 보낸다. 자료를 만드는 쪽(도구)과 보내는 쪽(런타임)은 충돌 데이터(4.6절)와 같이 나눈다: `TerrainTools`가 병합 결과로 만들어 넣고, `Terrain`은 받은 자료만 보낸다. 쿠킹 게임(TN12)은 같은 자료를 bulk에서 읽어 같은 자리에 넣는다.

**나눔.**

| 단계 | 내용 | 완료 기준 |
|---|---|---|
| TN4a(끝 — 개정 101) | 공유 속성·component 덮어쓰기 필드(머티리얼·scalable LOD), LOD CVar와 품질 묶음, `TerrainLodSettings` 계산, LOD 머티리얼 목록, component bounds, `CreateTerrain` 머티리얼 인자 | 단위: 필드 복사·덮어쓰기, LOD 설정 값(UE 식), LOD 머티리얼 번호, bounds 확장 |
| TN4b(끝 — 개정 101) | 렌더 자료 자리(`TerrainHeightmap`·`TerrainHeightmapSlot`), 연결 번호와 64개 제한 없애기(WorldIntegration), lane 텍스처 수명, component Render 상태와 desc 송신, LOD 그룹 격자 좌표 | World 시험(가짜 `RenderTerrainScene`과 실제 `RenderSceneSubsystem`): 송신 값·텍스처 수명·늦은 연결·다시 연결·실패 뒤 다시 보내기 |
| TN4c(끝 — 개정 101) | 렌더 예약, `TerrainTools` 렌더 자료 만들기와 부분 갱신, 에디터 처리기 연결, Tryout 복제 | World 시험: 전체 만들기, 붓 한 번에 바뀐 component만 갱신, 부분 갱신 = 전체 만들기(byte 비교), 병합할 것이 없는 지형을 연 직후 자료 있음, Tryout World에서 보임 |
| TN4d(끝 — 개정 103) | 패키지 태그 `TerrainMaterial`, World에서 만든 지형의 Sandbox 장면(렌더러 TNR1b4와 같은 장면) | 형식 넷 이미지 해시, 이음매, 화면 직접 확인 |

**구멍은 TN5로 옮긴다.** 구멍 mask는 노드 `Terrain.VisibilityMask`(TN5)와 weightmap 텍스처 파라미터(조합 instance — TN5·TNR1c)가 있어야 픽셀을 버린다. TN4는 `holeMaterial`을 null로 보내고, 구멍 weight가 있는 component는 구멍 없이 그린다. World마다 한 번 Info를 남긴다. `terrainHoleMaterial`·`overrideHoleMaterial`·`useDynamicMaterialInstance`는 쓰는 단계인 TN5가, `streamingDistanceMultiplier`는 텍스처 스트리밍(TNR3)이 더한다.

#### 3.10.1 TN4a — 필드와 계산

- proxy(2.5절): `terrainMaterial`, `perLodOverrideMaterials`(`TerrainPerLodMaterial` — `lodIndex`·`material`, UE `FLandscapePerLODMaterialOverride`), `useScalableLodSettings`와 품질별 세 값. component: `overrideMaterial`, `perLodOverrideMaterials`. 새 공유 필드는 모두 `TerrainSharedProperties` 테이블에 넣는다(구조체 배열은 항목 순서까지 같아야 같은 값이다).
- 머티리얼 필드는 `MeshComponent`와 같은 `SoftObjectRef<MaterialBase>`다. 접점에는 그 AssetId를 보낸다.
- `TerrainCreateParams`에 `material`(AssetId)을 더한다. null이면 비워 둔다. `TerrainSettings::defaultTerrainMaterial`은 새 지형 화면(TN6)이 이 인자에 미리 채우는 값이고 `CreateTerrain`은 읽지 않는다(UE `DefaultLandscapeMaterial`과 같다).
- **LOD n의 머티리얼**(UE `GetLandscapeMaterial(LODIndex)`): component LOD 덮어쓰기 → component `overrideMaterial` → proxy LOD 덮어쓰기 → proxy `terrainMaterial` → null(엔진 기본 머티리얼). LOD 덮어쓰기 항목은 머티리얼이 null이면 건너뛴다(`L/Private/Landscape.cpp:1163–1190`·`:5327–5344`). region도 주인 값으로 넘어가지 않는다(`:5351–5379` — 덮어쓰기는 공유 속성 복사가 정한다).
- **LOD 머티리얼 번호**(UE `UpdateMaterialInstances_Internal` — `LandscapeEdit.cpp:659–697`). `lodToMaterial` 수는 `lastLodIndex` + 1이다.
  1. LOD n의 머티리얼이 기본 머티리얼(LOD 덮어쓰기를 뺀 값)과 같고 LOD 0의 머티리얼이 기본과 다르면 LOD 0의 머티리얼을 쓴다(LOD 0 덮어쓰기는 뒤 LOD까지 덮는다).
  2. 처음 나온 머티리얼은 목록 끝에 더하고 그 번호를 쓴다. 이미 있으면 max(그 번호, 마지막으로 더한 번호)다. 번호는 줄지 않는다(A, B, A → 0, 1, 1).
  3. UE와 다른 점: UE는 목록 번호 대신 처음 나온 LOD 번호를 기억해 A, A, B, B에서 목록 밖 번호 2가 나온다. Rocks는 목록 번호를 기억한다(→ 0, 0, 1, 1).
- **LOD 설정** `TerrainLodSettings`(값). 입력은 proxy LOD 필드·subsection quad 수·component `forcedLod`·CVar, 출력은 desc의 LOD 칸이다. 식은 3.1절 1이고 순서는 다음과 같다(`LandscapeRender.cpp:1500–1592`).
  1. 세 값: `useScalableLodSettings`면 품질 수준의 값이고 배율 CVar는 곱하지 않는다. 아니면 proxy 값에 `terrain.lod0_distribution_scale`·`terrain.lod_distribution_scale`을 곱한다.
  2. `terrain.override_*`(0보다 크면)가 위 결과를 바꾼다. 치트 변수(`Cheat()` — UE `ECVF_Cheat`)라 출시 빌드에서는 등록되지 않고 늘 끔이다. 섞기 범위도 같다. 섞기 범위는 0.01 이상으로 올린다.
  3. 화면 크기 사슬은 subsection 크기에서 나온 최대 LOD까지 만든다. `maxLodLevel`로 자르고, `forcedLod`가 0 이상이면 0과 마지막 LOD 사이로 맞춘 뒤 마지막 LOD를 그 값으로 둔다. `lastLodScreenSizeSquared`는 자르기 전 사슬에서 `lastLodIndex` 자리 값이다.
  4. 나눔수가 1.01 이상이라 렌더러 검사(`RenderTerrainTable.cpp` — LOD0² > LOD1², 분포² > 1)를 늘 지난다. `lod0ScreenSize`(품질별 값 포함)는 덮어쓰기 전에 0.1–1000, 덮어쓴 값은 0.001–1000으로 맞춘다. 분포는 1.01–1000, 섞기 범위는 0.01–1이다(품질별 값에는 편집 범위가 없어 제곱이 무한대가 될 수 있다). `forcedLod` 음수는 모두 −1로 보낸다.
- **CVar와 품질.** 위 여섯 CVar와 묶음 `quality.terrain`(UE `sg.LandscapeQuality` — 0–4, 기본 3, 오디오 `quality.audio`와 같은 `CVarGroup`)은 `Terrain` 모듈이 등록한다. 묶음의 수준은 다른 CVar를 바꾸지 않는다(UE `BaseScalability.ini`에도 `LandscapeQuality` 절이 없다). 품질별 값은 `TerrainPerQualityFloat`(기본값과 수준별 항목 — UE `FPerQualityLevelFloat`)이고 수준 항목이 없으면 기본값이다. 값이 바뀌면 다음 프레임에 모든 지형 component를 다시 보낸다(UE `OnCVarNeedingRenderStateInvalidationChanged`).
- component `lodBias` 필드는 desc `lodBias`로 보내지 않는다. desc `lodBias`는 스트리밍으로 빠진 mip 수이고 TN4는 mip 전체가 상주하므로 0이다. 필드 뜻이 다르다는 주석을 양쪽에 단다.
- **bounds**(UE `CalcBounds` — `Landscape.cpp:2308–2320`). world 상자 = local 상자를 world로 옮긴 뒤 Z를 넓힌 것(component 값, 이어서 proxy 값 — cm). desc `localBounds`는 local 상자를 확장 / |world scale Z|만큼 넓힌 것이다. scale Z가 0에 가까우면 넓히지 않는다. 회전한 지형에서는 두 상자의 넓힘 방향이 다르다(가시성 판정은 world 상자를 쓴다).

#### 3.10.2 TN4b — 자료 자리와 수명

- **TN5e2가 바꿈(개정 131, 14.7.2절).** `TerrainHeightmap`은 weightmap도 쓰는 `TerrainRenderTexture`가 됐고, `SetHeightmaps`는 heightmap 자리와 weightmap 묶음을 함께 바꾸는 `SetRenderData`가 됐다. 보낸 상태는 weightmap 묶음과 머티리얼 instance도 갖는다. 아래의 수명과 실패 규칙은 weightmap 텍스처에도 그대로 적용된다.
- **`TerrainRenderTexture`**(`SharedPtr`로 나누는 객체): `size`, `mipCount`, `mipChain`(BGRA8), lane handle, 그 handle을 만든 연결 번호, 쓰는 component 수. 한 텍스처는 한 proxy 안 component만 묶는다(2.4절 규칙 4).
- **`TerrainHeightmapSlot`**(component가 드는 값): `SharedPtr<TerrainRenderTexture>`, texel 오프셋, `scaleBias`, local 상자, `mipToMipMaxDeltas`(float), `heightBlocks`(8칸 묶음마다 최소·최대 높이 — 렌더러 45.2.12절 TNR1d3a). 상자와 LOD 오차를 자리에 두는 까닭은 끄는 동안 `cachedLocalBox`·`mipToMipMaxDeltas` 필드 쓰기를 미루기 때문이다(5.4절 `deferFieldWrites`) — 필드로 보내면 올라온 높이가 옛 상자로 잘린다. 둘 다 리플렉션 밖 값이고 저장하지 않는다.
- 넣는 API: `TerrainProxy::SetRenderData(assignments)`는 넘긴 component의 자리를 한 번에 바꾼다(할당을 먼저 끝내고 바꾸므로 실패하면 모두 그대로다). `TerrainComponent::UpdateHeightmap(mips, box, deltas, heightBlocks)`는 그 component 영역 하나를 바꾼다(아래 "부분 갱신").
- **보낸 상태.** component는 보낸 값을 따로 기억한다: 잡은 `TerrainRenderTexture`(`SharedPtr`), component handle, LOD 그룹 키. 자리가 새 텍스처로 바뀌어도 옛 텍스처는 보낸 상태가 놓을 때까지 산다. proxy가 바뀌거나 먼저 파괴돼도 proxy를 빌릴 필요가 없다.
- **lane 텍스처 잡기·놓기.** 잡을 때 handle이 null이거나 연결 번호가 지금 연결과 다르면 `AddTexture`로 새로 만들고 쓰는 수를 1로 둔다. 아니면 수만 늘린다. 놓을 때 연결 번호가 같으면 수를 줄이고, 0이면 `RemoveTexture`를 부른다. 연결 번호가 다르면 lane 쪽은 이미 비워졌으므로 수를 건드리지 않는다.
- **연결 번호.** `RenderTerrainScene::ConnectionSerial()`을 더한다. 연결이 없으면 0, 붙을 때마다 새 값이다(렌더러 45.2.1절에 적는다). 월드보다 연결이 늦게 오거나 다시 붙으면 component가 하나씩 Destroy·Create되므로 "쓰는 수가 0이 되면 다시 만든다"로는 새 연결에 텍스처가 가지 않는다.
- **늦은 연결의 64개 제한.** `RenderSceneSubsystem::AttachConnection`은 Actor마다 앞 64개 component만 다시 표시한다(`RenderSceneRescanComponents`). 지형 주인 하나에 렌더·충돌 component가 128개를 넘으므로 이 제한을 없앤다: component 수만큼 배열을 잡아 모두 표시하고, 할당에 실패하면 Error를 남기고 연결을 실패로 끝낸다.
- **실패 규칙.** `CreateSystemState(Render)`는 늘 성공을 돌려준다. 등록 중 실패를 돌려주면 component가 파괴 대기가 되어 편집 소스를 잃고, 갱신 지점의 실패는 상태 bit가 꺼져 다시 표시할 수 없다(`WorldComponents.cpp` `RegisterComponentNow`·`FlushSystemStateUpdates`).
  - 자료 없음·렌더 접점 없음·연결 없음은 정상인 "보내지 않음"이다. 콘솔 변수는 연결이 있을 때만 읽는다(설정 문맥이 없는 World가 있다 — 묶이지 않은 스레드의 읽기는 Fatal이다).
  - `AddTexture`·`AddComponent`·`UpdateComponent`가 실패하면 Error 하나를 남기고 "보내지 않음"으로 둔다. 프레임마다 되풀이하지 않는다. 다음 값 변경이나 자료 갱신이 다시 보낸다. 머티리얼 값을 되풀이해 주어 다시 보내는 동안의 같은 오류는 한 번만 알린다.
- **보이기.** 규칙은 `MeshComponent`와 같다(`:249–253`).
  - 보이면 `visibleInMainPass` 참이다. 숨었으면 `castHiddenShadow`·`castShadow`·`castDynamicShadow`가 모두 참일 때만 `visibleInMainPass` 거짓으로 보내고, 아니면 보내지 않는다.
  - desc `castShadow` = `castShadow` && `castDynamicShadow`. contact shadow·custom depth·stencil 값·최대 그리기 거리는 component 값 그대로다.
  - `holdout`은 desc 칸이 생기는 TNR1d가 보낸다.
- **다시 보내기.** 보낸 component의 필드·transform·머티리얼·CVar 변경은 `UpdateComponent`(값 전체)다. 새 머티리얼이 준비될 때까지 옛 값이 남아 지형이 깜빡이지 않는다. 보이기 변경과 "보내지 않음"에서 넘어올 때만 Render 상태를 다시 만든다. 텍스처를 바꿀 때 순서는 새 텍스처 잡기 → `UpdateComponent` → 옛 텍스처 놓기다. 그림자·custom depth처럼 `PrimitiveComponent` setter를 거치는 값은 모든 primitive와 같이 Render 상태를 다시 만들게 표시한다. 지형은 다시 만드는 동안(`Component::IsRecreatingSystemState`) 보낸 값을 빼지 않고 남겨 두었다가, 다음 PreRender의 다시 만들기에서 `UpdateComponent`로 고친다(개정 132 — 전에는 뺐다가 다시 넣어 머티리얼 instance도 새로 만들었다). 보내지 않게 되면(숨음, 연결 없음) 그때 뺀다.
- **보내기를 부르는 곳.** proxy의 `AfterEdit`·`AfterUndo`, region 맞춤(`SyncTerrainRegionWithOwner` — 필드를 직접 써서 hook이 불리지 않는다), component의 `AfterEdit`·`AfterUndo`(새로 더한다), transform 통지, CVar 변경이다. 모두 같은 함수 `TerrainComponent::ResendRenderValues`를 부른다.
- **구멍과 가상 텍스처(개정 299).** `weightmaps`에는 그 component가 잡은 weightmap 모두를, `holeWeightmap`과 `holeChannel`에는 그 가운데 엔진의 구멍 layer(`EngineTerrainHoleLayerId`)가 있는 텍스처와 채널을 넣는다. 구멍 layer가 없으면 null이다. 가상 텍스처의 값은 주인 proxy의 것이고(2.5절) component의 필드는 읽지 않는다.
- `localToWorld`는 component world transform, `actorWorldPosition`은 proxy Actor 위치, `sectionBase`는 component 값이다.
- `lodGroupKey` desc 값: proxy 키가 0이면 지형 GUID에서 만든 64 bit 값이고(UE `ComputeLandscapeKey`), 아니면 proxy 키다. 두 종류가 겹치지 않게 최상위 bit로 가른다.
- **`gridCoord`.** 키 0이면 `sectionBase / componentSizeQuads`다. 그룹이면 `TerrainWorldSubsystem`의 그룹 테이블(키 → 원점·두 축·해상도·component 수)이 정한다(UE `CreateResources_Internal` — `LandscapeRender.cpp:725–773`).
  - 축은 component 한 변의 world 벡터(world transform을 거친 local X·Y 축 × `componentSizeQuads`)다. 좌표 = round((중심 − 원점) · 축 / |축|²).
  - 첫 component가 원점·축·해상도를 정한다. 뒤 component의 해상도가 다르거나 축 차이가 0.01을 넘으면 그룹마다 한 번 Warning이다. 마지막 component가 나가면 행을 지운다.
  - `TerrainInfo`가 아니라 따로 둔다. component Render 상태는 proxy 등록보다 먼저 생기고 proxy 해제보다 늦게 사라진다. 키는 주인 proxy에서 읽고, 나갈 때는 들어갈 때 기억한 키를 쓴다.
  - 보낸 component의 transform만 바뀌면 `gridCoord`를 유지한다(UE도 만들 때만 정한다). 옛 원점에 다시 맞추면 돌린 지형의 두 component가 한 칸에 겹칠 수 있다. 키가 바뀌면 나갔다 다시 들어간다.
  - 알려진 한계(UE와 같다): 그룹이 통째로 움직인 뒤 component 하나만 Render 상태를 다시 만들면, 그 component의 좌표는 옛 원점에서 다시 셈한다. 이웃과 어긋난 칸을 얻을 수 있다. 그룹의 모든 component가 나갔다 들어오면(레벨을 다시 열기 등) 맞는다.
- World가 내려갈 때 접점이 이미 없으면(`GetRenderTerrainScene()` null) 기억만 지운다.

#### 3.10.3 TN4c — 만들기와 갱신

- **렌더 예약.** `TerrainWorldSubsystem`이 지형마다 병합 예약과 따로 든다(에디터 데이터 빌드).
  - 종류 셋: proxy의 Structure(배치와 텍스처를 모두 다시 만듦), component의 Heightmap(그 영역만 갱신)과 Weightmap(TN5e2 — 처리는 14.7.2절). 같은 proxy에 Structure가 있으면 나머지는 버린다. 자리가 없는 component의 예약은 그 proxy의 Structure로 바꾼다.
  - API: `RequestRenderData(guid, proxy)`, `RequestRenderHeightmap(guid, component)`, `RequestRenderWeightmap(guid, component)`, `TakeRenderRequests(guid, out)`, `RestoreRenderRequests(guid, requests)`, `HasRenderRequests(guid)`, `RenderRequestSerial()`. `PurgeGone`·`DropProxy`·component 해제가 예약도 지운다. component가 빠지면 남은 proxy에 Structure를 건다.
  - `RenderRequestSerial`은 새 예약마다 커지는 World 하나의 번호다. 되돌리기(`RestoreRenderRequests`)는 올리지 않는다.
  - 거는 곳: 지형 색인에 component가 들고 날 때와 편집 소스를 바꿀 때 Structure, `NotifyMergedDataChanged`의 Heightmap 종류가 Heightmap, Weightmap 종류가 Weightmap이다. 병합은 법선 값이 바뀐 이웃에만 이 통지를 보낸다. 그래서 안쪽만 고친 붓은 그 component만 올리고, 경계에 닿은 붓은 이웃도 올린다.
- **`TerrainWorldRenderData::Process(world, terrainGuid)`**. 지형 전체 편집 묶음(`TerrainWorldEdit::Open`)을 열지 않고 component마다 병합 결과를 빌려 읽는다. 편집 소스나 병합 결과가 없는 component는 그 component만 건너뛰고(Warning 한 번, 다시 예약하지 않는다) 나머지를 만든다.
  - 실패한 proxy·component는 Error를 남기고 예약을 되돌린다. 나머지는 이어서 처리하고 첫 오류를 돌려준다.
  - Structure: 그 proxy의 component(병합 결과가 있는 것) 칸을 감싸는 사각형이 `TerrainHeightmapSharing`의 묶음 격자다. component가 하나라도 놓이는 텍스처만 만든다. 병합 결과가 없는 component의 자리는 비운다.
- **처리 지점.** 에디터 병합 처리기(`TerrainEditorMerge`)가 병합 바로 뒤에 부른다.
  - 병합할 것이 없어도 렌더 예약이 있으면 부른다. 병합이 오류여도 부른다(바뀐 component가 있을 수 있다). 끄는 동안의 처리도 같다.
  - 새 예약은 마지막에 처리한 `RenderRequestSerial`과 지금 번호를 비교해 안다. 처리기를 달 때 기억 번호가 0이므로, 이미 병합된 지형도 첫 Tick에 자료를 얻는다.
  - 렌더 자료 실패는 로그로만 남고 `ProcessPending`의 결과(병합 결과)에는 넣지 않는다.
  - 실패로 되돌린 예약은 번호를 올리지 않는다. 프레임마다 다시 하지 않고 다음 편집·Transaction 닫기·저장 전이 다시 한다(병합과 같은 규칙).
  - 렌더 자료는 필드를 쓰지 않으므로 기록하지 않는 편집 구간이 필요 없다. 게임 스레드의 Tick에서 하므로 렌더 연결의 BuildFrame과 Commit 사이에 들지 않는다.
- **부분 갱신**(`TerrainComponent::UpdateHeightmap`). 값을 넘기고 mip을 만드는 단위는 component 영역 전체다. 올리는 것은 mip마다 달라진 사각형 하나다(14.7.3절. UE GPU 병합은 component·mip 단위로 복사한다 — `LandscapeEditLayers.cpp:4690–4728`). mip을 사각형만 만드는 것은 붓 비용을 잰 뒤 판단한다.
  1. 넘어온 mip 사슬의 크기를 검사한다. 2. CPU 사슬에 복사한다(할당 없음 — 실패하지 않는다). 3. handle이 있으면 달라진 mip마다 `UpdateTextureRegion`으로 달라진 사각형을 올린다(14.7.3절). 4. 상자나 LOD 오차가 마지막에 보낸 값과 다르면 `UpdateComponent`를 부른다.
  - 3이 실패하면 CPU는 새 값이고 lane은 섞인 상태다. Error를 남기고 그 component의 Heightmap 예약을 되돌린다(다시 처리하면 올리지 못한 mip부터 올린다).
- **Tryout.** Tryout World에는 병합 처리기가 없다(편집 World 서비스 전용). 렌더 자료는 `TerrainProxy`의 native 편집 데이터 hook 짝이 복제한다: 용도 Tryout일 때만 heightmap과 weightmap(크기·mip 사슬), component 자리(`sectionBase`로 찾는다)와 weightmap 배치를 쓰고, 읽는 쪽이 component에 넣는다. 다른 용도에서는 아무것도 쓰지 않는다(편집 World가 예약으로 다시 만든다).
  - 읽기는 World 등록 전이라 component를 찾을 수 없다. proxy가 자리를 `sectionBase`별로 들고 있다가(`TerrainPendingRenderData`), component가 등록될 때(`TerrainComponent::OnRegister`) 자기 자리를 가져간다. 그래서 첫 Render 상태가 바로 보낸다. 가져간 자리가 그 component에 맞지 않으면 Error를 남기고 자료 없이 등록한다. Actor의 component 등록이 끝나면 남은 자리를 버린다.
  - hook은 타입에 붙으므로 다른 용도에서도 지형 Actor가 "native 데이터가 있는 노드"로 잡힌다. 레벨 저장에는 Actor마다 0 byte 행이 하나 생긴다. 배치로 펼친 지형의 저장 Warning도 Actor 몫이 하나 더 나온다(같은 지형의 component가 이미 내는 Warning이다). 용도별 hook 판정은 메타 형식을 바꿔야 해서 두지 않는다.
  - native 레코드 하나는 4 GB까지다. proxy 하나의 mip 사슬이 이를 넘으면 Tryout 시작이 `CapacityExceeded`로 실패한다(큰 지형은 region으로 나눈다).
  - 복제 전에 따로 처리할 예약은 없다: 셸은 편집 World 서비스 Tick(병합 처리기)을 부른 바로 다음에 Tryout을 시작한다. 그 사이 취소한 Transaction은 취소 통지가 처리한다.
- **메모리.** CPU mip 사슬은 편집 World에서 계속 든다(늦은 연결·다시 연결·Tryout 복제가 읽는다 — UE 에디터도 heightmap 소스를 든다). 8192 × 8192 지형이면 약 358 MB이고 병합 결과와 GPU 사본은 따로다. 쿠킹 게임은 올린 뒤 놓고 다시 필요하면 bulk에서 읽는다(TN12가 정하고 잰다).

#### 3.10.4 TN4d — 태그와 화면

- **TN5e1이 바꿈(개정 129, 14.7.1절).** 태그는 이제 component가 쓰는 조합 머티리얼의 레시피이고, 아래의 `TerrainMaterial` 태그와 정점 입력 유도는 없앴다. 태그를 모으는 길(노드 타입별 hook)은 그대로다.
- 지형이 그릴 수 있는 머티리얼 id마다 레벨 패키지 태그 `TerrainMaterial`(`material::TerrainMaterialTagKey`, AssetId 36자 소문자)을 한 번씩 낸다. 대상은 proxy `terrainMaterial`·`perLodOverrideMaterials`와 component `overrideMaterial`·`perLodOverrideMaterials`다. null은 내지 않는다(null 태그 값은 쿠킹 유도를 멈춘다 — 10.3절 TNR4). 유도는 레벨이 Hard로 참조하는 머티리얼만 따라가므로, 네 필드가 모두 레벨 패키지의 Hard 의존으로 적히는지 시험으로 확인한다.
- **태그를 내는 길.** 레벨 태그 hook(`LevelTags`)은 `LevelAsset` 필드만 본다(노드는 bulk 안에 있다). 그래서 배치 원소 타입(`placementTypes` — Prefab 16.37.3절 B5)과 같은 꼴로 저장이 노드에서 모아 필드에 둔다.
  - LevelAssetsEditor에 노드 타입별 확장 `LevelNodeTagsExtension`과 `RegisterLevelNodeTags(table, nodeType, hook)`를 둔다. hook은 `collect(registry, access, node, LevelNodeTagSink&)`이다. 특정 모듈 이름을 레벨 쪽에 넣지 않으려는 것이다(LevelAssetsEditor는 Terrain에 의존하지 않는다). UE에서 Actor가 태그를 내는 것은 외부 패키지 Actor뿐이고(`AActor::GetAssetRegistryTags`), `UWorld::GetAssetRegistryTags`는 Actor를 돌지 않는다. 레벨 하나로 모으는 것은 Rocks 방식이다.
  - 레벨 저장은 본문 인코딩이 낸 `encoded.nodes`를 돌며 hook이 있는 노드만 부르고(노드 타입에서 base 사슬로 가장 가까운 등록 하나 — UE 가상 함수처럼 하위 타입에도 쓰인다), 결과를 (키, 값) byte 순·중복 없이 `LevelAsset::nodeTags`(EditorOnly)에 쓴다. hook 오류면 저장하지 않는다. 사본 저장의 되돌리기(`LevelCopyFields`)도 이 필드를 옛 값으로 돌린다. 저장이 필드를 통째로 바꾸므로 지형을 지우고 저장하면 태그도 없어진다.
  - 값이 에셋인 태그는 글이 아니라 참조로 둔다(`LevelNodeTagSink::AddAsset` → `LevelNodeTag::asset`).
    - 레벨 저장이 그 에셋을 plain 쓰임으로 본문 Soft 값에 합쳐 Hard 의존으로 적는다. 머티리얼이 클래스 기본값이라 본문에 적히지 않아도 유도가 레벨에 닿는다.
    - 묶음 복제(Advanced Copy)는 태그를 원본 필드에서 먼저 모으고 나서 사본을 쓴다. 그래서 에셋 값 태그는 `AssetTagSink::AddAsset`이 참조 바꾸기 표로 사본 id를 내고, 필드의 참조는 writer가 같은 표로 바꾼다. `Bundle.*` 태그(AssetSystem 10.2절)도 같은 길을 쓴다. 전에는 함께 복사한 에셋을 가리키는 `Bundle.*` 태그가 원본 id로 남았다.
  - `LevelTags`는 `nodeTags` 행을 그대로 낸다. 예약 접두사 `Level.`·`Bundle.`로 시작하는 키와 `LightBake.LevelData`는 저장이 `InvalidArgument`로 거부한다(레벨·패키지 저장이 내는 태그와 섞이지 않게).
  - 지형 hook은 TerrainTools가 두고(`RegisterTerrainLevelTags`) 제품 hook 묶음(ProductAssetHooks)이 등록한다. 에디터·commandlet·쿠킹이 같은 묶음을 쓰므로 어디서 저장해도 태그가 같다.
  - 이 단계 전에 저장한 레벨은 다시 저장할 때까지 태그가 없다(하위호환을 두지 않는다). 그런 레벨의 지형은 쿠킹에서 `Terrain` 정점 입력을 얻지 못해 엔진 기본 머티리얼과 오류 진단으로 보인다.
  - 배치(prefab)로 펼친 지형은 태그를 내지 않는다. `encoded.nodes`에 들지 않고, 그 편집 데이터도 레벨에 저장되지 않는다(저장이 Warning을 남긴다 — `WarnExpandedLevelComponentData`). 지형 Actor는 레벨에 직접 놓는다.
- Sandbox 장면은 두 가지다. 렌더러 장면 TR(desc를 직접 넣음)은 그대로 두고, World 장면은 `CreateTerrain`으로 만든 지형을 병합·렌더 자료 처리까지 거쳐 그린다. 같은 높이면 두 장면의 깊이가 같아야 한다.
  - World 장면은 편집 데이터와 TerrainTools(Developer)가 있어야 하므로 `SandboxSource`(같은 소스를 에디터 데이터로 빌드하는 Program 타깃)에서만 돈다. Game 타깃 `Sandbox`는 그 장면을 NOT RUN으로 알린다(쿠킹 게임의 렌더 자료는 TN12다).
  - **장면 TW(World 지형)의 구성.** self-test 장치마다 실행 넷과 그림 하나를 그린다. 실행마다 렌더러·연결·World를 새로 만들고 프레임 둘을 그려 둘째 프레임을 본다(시간에 기대지 않는다).
    - World 쪽: 편집 World에 `RenderSceneSubsystem`·`TerrainWorldSubsystem`을 두고, `CreateTerrain` → `TerrainWorldMerge::Process` → `TerrainWorldRenderData::Process` → `World::Tick` → `RenderSceneConnection::BuildFrame` → 렌더러 순으로 간다. 렌더 자원은 엔진 기본 머티리얼만 답하는 시험 구현이다.
    - 직접 쪽: 장면 TR과 같은 높이 식·`TerrainRenderDesc`를 packet에 바로 넣는다. 높이 식·heightmap·desc 만들기는 두 장면이 나눠 쓰는 파일로 옮긴다.
    - (a) 깊이 비교: 두 쪽 모두 `forcedLod` 0, 같은 카메라다. 깊이 byte가 같고(D24면 깊이 24 bit), 지형 픽셀이 하한 이상이다. 법선과 거친 mip을 만드는 식이 서로 달라 색은 비교하지 않는다.
    - (b) 이음매: 비스듬히 내려다보는 카메라로 화면을 지형으로 채우고 component를 엇갈려 LOD 0과 강제 LOD 2로 둔다. 깊이가 지우기 값인 픽셀이 0이고, 그린 LOD에 0과 2가 모두 있다.
      - 고운 쪽은 강제하지 않고 지형 `lod0ScreenSize`를 작게 두어 화면 크기로 LOD 0이 나오게 한다. LOD를 강제한 component는 마지막 LOD도 그 값이라 이웃 LOD를 자기 LOD로 자르고 가장자리를 맞추지 않는다(UE와 같다 — `LandscapeRender.cpp:1588–1592`, `LandscapeVertexFactory.ush` `GetSectionLod`). 그래서 강제 0과 강제 2 사이의 틈은 UE에도 있다.
      - 카메라는 component 경계 평면(y = 0) 위에 두지 않는다. 그 위에서는 세로 틈이 옆날로만 보여 (b)가 늘 통과한다.
    - (c) 음성 대조: 직접 쪽에 같은 LOD 값을 주고 component마다 `lodGroupKey`를 다르게 둔다(이웃 LOD를 모른다). 같은 카메라에서 지우기 값 픽셀이 0보다 많아야 한다. (b)가 틈을 볼 수 있음을 확인하는 것이다.
    - 네 실행 모두 둘째 프레임에 component 넷이 다 그려지고(렌더러가 거부한 desc가 있으면 빠진다) 검정 fallback heightmap이 없다.
    - 그림: 63 quad component 4 × 4 지형에 해·하늘 대기·실시간 capture sky light를 놓은 World를 그려 `TerrainWorld_<장치>.png`로 쿠킹 루트 옆(`HdriSky.png`와 같은 곳)에 쓴다. 사람이 볼 화면이고, 시험은 지형 픽셀이 단색이 아닌지만 본다.
- 이음매 시험은 이웃 component LOD 0과 2에서 경계 틈 픽셀 0이다(렌더러 45.4절). 장면 TW의 (b)·(c)가 이것이다.
- **강제한 LOD 사이의 T자 이음매(개정 276에서 결함으로 적었던 것).** `terrain-display` 쇼케이스를 D3D12, 1920 × 1080으로 찍으면 픽셀 (758, 758) 하나에 배경색이 보인다. LOD를 0과 3으로 고정한 component 0과 3의 경계 위다. 셰이더 결함이 아니다.
  - 원인: 강제한 component는 이웃 LOD에 가장자리를 맞추지 않는다(위 (b), UE와 같다). 그래서 LOD 3의 긴 변 하나 위에 LOD 0의 중간 정점 열넷이 따로 놓인다. rasterizer가 정점을 1/256픽셀 격자로 반올림하면 평평한 지형에서도 두 변이 1/512픽셀쯤 벌어지고, 그 사이에 중심이 든 픽셀은 어느 쪽도 그리지 않는다.
  - 확인: 강제한 LOD가 닿는 경계 일곱을 정점의 격자 반올림까지 넣어 계산하면 비는 픽셀은 (758, 758) 하나이고 사진과 같다(중심이 LOD 0 변의 밖이면서 LOD 3 변의 밖이다). 개정 276의 계산은 변의 끝점만 견주어 이것을 놓쳤다.
  - 강제하지 않은 component는 가장자리 정점이 이웃 LOD의 정점 자리로 모이므로 이 이음매가 없다.
  - `TerrainDisplayJudge`는 지형 안쪽의 배경색 픽셀을 실패로 센다. 이 이음매만 예외다(7.8.6절).

#### 3.10.5 시험

단계마다 위 테이블의 완료 기준과 다음을 본다.

- 수명: component 하나를 지운 뒤 공유 텍스처가 남고 마지막을 지우면 회수됨, 텍스처를 바꾸는 동안 옛 텍스처가 `UpdateComponent` 뒤에 놓임, proxy가 먼저 파괴됨, World 파괴 순서.
- 연결: World가 먼저이고 연결이 나중(텍스처를 나누는 component 둘 이상, component 64개를 넘는 Actor), 떼고 다시 붙임, 렌더 연결 없는 World에서 무동작.
- 실패: `AddTexture`·`AddComponent` 실패 뒤 component와 편집 소스가 남고 다음 변경에 다시 보냄, `SetRenderData` 할당 실패 뒤 자료가 그대로임, mip 올리기 하나가 실패한 뒤 다시 처리하면 전체 만들기와 같음, 실패가 프레임마다 로그를 내지 않음.
- 다시 보내기: region 맞춤·undo·CVar 변경이 값을 보냄, 머티리얼 변경에 `RemoveComponent`가 불리지 않음, 끄는 동안 상자가 높이를 따라감.
- LOD 그룹: 두 지형의 격자 좌표, 돌린 그룹에서 칸이 겹치지 않음, 해상도가 다르면 Warning 한 번.

### 3.11 산맥 장면(TN5 완료 조건)

사용자 요구(2026-12-22): 지형은 기능 시험만으로 끝내지 않는다. 산맥이 제대로 표현되고 텍스처 스플래팅까지 갖춘 스크린샷을 보여 준다. 장면 TR·TW(3.10.4절)는 깊이·이음매 시험용이라 이 요구를 채우지 못한다. 세부는 TN5 스펙 때 확정한다.

- **목표는 시스템이다.** 이 장면은 재사용할 수 있는 온전한 지형 시스템이 섰는지 확인하는 자리다(사용자, 2026-12-22 — 보여 주는 것이 급하지 않다). 장면을 앞당기려고 단계를 건너뛰거나 장면 전용 길을 만들지 않는다. 장면은 다른 프로젝트도 쓰는 공개 API·노드·에셋만 쓰고, 장면에 필요한데 시스템에 없는 기능은 그 기능의 모듈과 단계에 넣는다. 장면 코드에는 입력 값과 배치만 남긴다.
- **지형.** `CreateTerrain`으로 만든 실제 World 지형이다. 크기는 정점 1009×1009(component 8×8, subsection 63칸 둘 — UE 권장 크기), 가로·세로 수 km다. 높이는 능선·계곡·퇴적 비탈이 보이는 산맥이다: ridged noise에 물 침식과 흙 무너짐을 계산해 만들고, 같은 seed면 결과 byte가 같다.
- **칠 layer.** 풀·흙과 자갈·바위 절벽·눈 넷 이상. weight는 높이·경사·물이 모이는 양에서 계산하고, 칠 layer 데이터로 넣어 병합과 weightmap을 거친다. 머티리얼이 높이·경사로 layer를 직접 고르는 방식은 스플래팅 확인이 되지 않으므로 쓰지 않는다.
- **머티리얼.** `Terrain.LayerBlend`(높이 섞기 포함)와 `Terrain.LayerCoords`로 layer마다 색·법선·거칠기 텍스처를 섞는다. 절벽의 늘어남과 먼 거리의 반복 무늬가 보이지 않게 한다. 조합 머티리얼 instance(3.4절)로 그린다.
- **텍스처.** 저장소에 지면 텍스처가 없다. 출처와 라이선스를 기록할 수 있는 CC0 원본을 들인다(HDRI 하늘과 같은 방식 — 렌더러 28.10절).
- **조명.** 낮은 해와 그림자, 하늘 대기와 하늘빛, 거리 안개.
- **스크린샷.** 1920×1080 이상 셋: 산맥 전경, layer 경계가 보이는 중간 거리, 텍스처 결이 보이는 지면 가까이. 같은 자리의 layer weight 색 그림을 함께 남겨 섞인 비율과 비교한다.
- **완료 판정.** 네 layer가 모두 화면에 보이고, weight 경계가 부드럽게 섞이고, component 경계에 색·법선 줄이 없고, LOD 틈이 없다. 그림은 직접 열어 확인한 뒤 사용자에게 보인다.
