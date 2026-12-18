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
6. **머티리얼.** 칠 layer 조합마다 조합 머티리얼 instance(`ULandscapeMaterialInstanceConstant`)를 만든다. 열쇠는 머티리얼 경로 + 정렬한 `_<layer 이름><weightmap 번호>`다(`L/Private/LandscapeEdit.cpp:549–581`). 조합 instance는 지형 layer weight 정적 파라미터(셰이더 맵 키)를 갖고, component instance가 그 아래에서 `Weightmap<i>` 텍스처와 `LayerMask_<이름>` 벡터(channel mask)를 준다(`LandscapeEdit.cpp:720–745`). 구멍이 있는 component는 `LandscapeHoleMaterial`을 쓴다. `PerLODOverrideMaterials`로 LOD마다 머티리얼을 바꾼다(`LODIndexToMaterialIndex` — `LandscapeComponent.h:481`). `bUseDynamicMaterialInstance`면 component마다 런타임 머티리얼 instance를 만들고 `SetLandscapeMaterialScalar/Vector/TextureParameterValue`가 모두에 값을 준다(`LandscapeProxy.h:945·1044–1052`).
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

- **`TerrainRenderDesc`**(값, `RenderData`에 둔다 — 요청 TNR1): LOD 그룹 키(같은 키의 component가 한 LOD 격자를 쓴다 — TND16), component 격자 좌표(LOD 그룹 좌표), 크기 3값, heightmap 텍스처(byte 출처와 scale·bias), weightmap 목록, LOD별 머티리얼(조합 instance 또는 런타임 instance), 구멍 머티리얼, LOD 설정(3.1절 1의 결과 — 값 테이블), component LOD bias(스트리밍 첫 mip — 3.1절 4), 그림자·custom depth·표시 거리 마커, bounds, `mipToMipMaxDeltas`.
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
| `UMaterialExpressionLandscapePhysicalMaterialOutput` | `Terrain.PhysicalMaterialOutput` | GPU 물리 머티리얼(후속 TN15 — 그 전에는 노드를 받되 쿠킹 Warning) |

- **정적 파라미터.** 조합 instance가 칠 layer마다 (이름, weightmap 번호)를 정적 파라미터로 갖는다. Rocks 머티리얼 정적 파라미터 테이블(머티리얼 [9장](../MaterialSystem/09-Parameters.ko.md) 9.3절)에는 "지형 layer weight" 종류가 없다(UE 테이블 9.1절에만 있다 — `FStaticTerrainLayerWeightParameter`). 요청 TNR4.
- **조합 instance 수명.** 에디터: `TerrainComponent` 병합 결과의 weightmap 배치가 바뀌면 열쇠(3.1절 6)로 찾아 없으면 만든다. 같은 Terrain 안에서 공유한다. 쿠킹: 쓰인 조합만 쿠킹한다. 조합 instance는 레벨 패키지의 하위 객체다(UE와 같다).
- **런타임 머티리얼 instance.** `useDynamicMaterialInstance`면 component마다 조합 instance를 부모로 런타임 instance를 만들고, `TerrainProxy::SetTerrainMaterialScalarParameterValue`·`…VectorParameterValue`·`…TextureParameterValue`가 그 proxy의 모든 component instance에 값을 준다(UE와 같다). 머티리얼 시스템의 런타임 instance 기능을 쓴다.
- **머티리얼 사용 마커 "지형".** UE `bIsUsedWithLandscape`와 같은 뜻이다(3.1절 7): `TerrainVertexInput` 셰이더는 이 마커가 선 머티리얼만 컴파일한다. 조합 instance를 만들 때 마커를 세운다. 이 마커가 없으면 TN4가 한 장도 그리지 못하므로 TNR4의 "사용 마커" 부분은 TN4 선행이다(10.3절).

### 3.5 구멍

구멍은 픽셀마다 정한다: 구멍이 있는 component만 구멍 머티리얼(`Terrain.VisibilityMask`를 opacity mask에 연결한 Masked 머티리얼)로 그리고, mask가 문턱 아래인 픽셀을 버린다(UE와 같다). 구멍 머티리얼이 비면 지형 머티리얼을 쓰고 Opaque면 Masked로 바꿔 쓴다(2.5절). 충돌 구멍(칸 단위)은 4.1절 4·4.2절.

### 3.6 스트리밍

- heightmap·weightmap은 텍스처 스트리밍의 "지형" 그룹이다(숨김 축소 없음). 렌더 데이터는 레벨 패키지 bulk라 에셋이 아니다.
- **텍스처 스트리밍은 아직 없다.** [텍스처 스트리밍](../TextureStreaming.ko.md)은 설계만 있고 착수 전이며(`:15`), 스트리밍 상태가 에셋 객체 `StreamableRenderAsset`(`:409`)에 묶여 있다. 그 문서 3.1절에는 heightmap·weightmap 그룹을 나누지 않고 "Terrain" 하나만 있다(`:66·:162·:201`). 그래서 TN4·TN12는 **mip 전체 상주**로 간다(component LOD bias 0). 스트리밍 시스템이 생기면 에셋이 아닌 삽입 텍스처를 받는 접점과 그룹 둘(TNR3)로 스트리밍하고, 상주 mip이 LOD를 제한한다(3.1절 1의 `MinStreamedLOD`, 3.1절 4의 LOD bias).
- 가장자리 높이·법선 일치는 쿠킹이 맞춘다(9.3절).

### 3.7 GL ES·모바일

UE는 모바일에서 weightmap을 텍스처 배열 하나로 묶는다(`MobileWeightmapTextureArray` — `LandscapeEdit.cpp:7784`)·조합 열쇠에 `M`을 붙인다. Rocks GL ES 경로의 픽셀 셰이더 텍스처 slot 수(셰이더 시스템 7.2절)를 TN4에서 재고, 칠 layer 8개 지형이 넘으면 같은 방식을 넣는다. 정점 셰이더 텍스처 읽기는 GL ES 3.0 필수 기능이라 막힘이 아니다.

### 3.8 콘솔 변수

Rocks CVar 이름은 소문자 snake_case 마디만 받는다(`Config/ConfigTypes.h` `IsConsoleSettingName`, 어기면 `CVarBuilder` 컴파일 오류 — [CVar 시스템](../CVarSystem/README.ko.md) 4.3절). UE 이름은 대응 열에만 둔다.

| Rocks | UE | 기본 |
| --- | --- | --- |
| `terrain.override_lod0_screen_size`·`terrain.override_lod0_distribution`·`terrain.override_lod_distribution`·`terrain.override_lod_blend_range` | `landscape.OverrideLOD0ScreenSize` 등(개발 빌드) | 끔(−1) |
| `terrain.lod0_distribution_scale`·`terrain.lod_distribution_scale` | `r.LandscapeLOD0DistributionScale`·`r.LandscapeLODDistributionScale` | 1 |
| `terrain.allow_shadows` | `r.AllowLandscapeShadows` | 1 |
| `terrain.async_lod_computation` | `r.LandscapeUseAsyncTasksForLODComputation` | 1 |
| `terrain.forced_lod` | `r.ForceLOD`의 지형 몫(`GetViewLodOverride`) | −1 |
| `terrain.debug_view_mode` | `Landscape.DebugViewMode` | 0(LOD 색·layer 사용·구멍) |

### 3.9 편집 표시

에디터 view 전용: 브러시 원(감쇠 안·밖 두 원과 세기 색), 선택 component 외곽, 선택 영역 mask 색, 구멍 칸 표시, 보기 모드(LOD 색·layer 사용·Layer Density·Layer Debug·Layer Contribution·Wireframe on Top — UE `LE/Private/LandscapeEditorCommands.cpp:125–131`). UE는 지형 머티리얼에 도구 머티리얼을 덧그린다(`FLandscapeEditToolRenderData` — `LandscapeComponent.h:55–113`). Rocks 렌더러의 편집 표시는 RS13에서 프레임별 simple element 묶음으로 바뀌었다(렌더러 [4장](../Renderer/04-SceneRepresentation.ko.md) `:37`). 선·원·외곽은 그 묶음으로 내고, 지형 표면을 따라 칠하는 표시(붓 감쇠 색·mask·layer 보기)는 지형 처리기의 편집 표시 상태(view 상수 — 원 중심·반경·감쇠, 선택 mask는 component별 작은 텍스처, 보기 모드 번호)로 지형 정점 입력을 다시 그린다. 렌더 세션 요청 TNR5.
