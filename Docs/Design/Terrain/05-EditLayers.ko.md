# 지형 — 5. edit layer·병합·편집 데이터

[목차](README.ko.md)

## 5. edit layer·병합·편집 데이터

### 5.1 UE 5.8 방식(확인한 사실)

1. **layer 종류**(`L/Classes/LandscapeEditLayer.h`).
   - `ULandscapeEditLayerBase`(42, 추상): GUID·이름·보임(350)·잠금(353)·heightmap alpha(−1–1, 356)·weightmap alpha(0–1, 359)·칠 layer별 빼기 표지(`WeightmapLayerAllocationBlend` — 참 = 빼기, 거짓 = 더하기 — 373). 능력 질의 `SupportsTargetType`·`NeedsPersistentTextures`·`SupportsEditingTools`·`SupportsMultiple`·`SupportsBeingCollapsedAway`·`SupportsCollapsingTo`·`SupportsBlueprintBrushes`(112–148).
   - `ULandscapeEditLayer`(411): 표준. 도구로 고친다, 여럿, 합쳐 없앨 수 있음, 기본 이름 "Layer".
   - `ULandscapeEditLayerSplines`(450): 하나만, 도구로 못 고침, 섞기 AlphaBlend 고정, alpha 1(463–466).
   - `ULandscapeEditLayerProcedural`(433, 추상): 도구로 못 고침, 합치기 불가.
2. **섞기 방식.** 기본 `GetBlendMode`는 Additive(`L/Private/LandscapeEditLayer.cpp:204–207`). 높이 섞기는 Additive → `EHeightmapBlendMode::Additive`, AlphaBlend(spline 경우) → `LegacyAlphaBlend`(`L/Private/LandscapeEditLayers.cpp:579–581`). 칠 layer는 더하기·빼기(`:2964–2971`).
3. **높이 병합**(`SH/Landscape/LandscapeEditLayersHeightmaps.usf:99–158`). **layer 하나씩** 섞는다: 이전 layer들의 결과 텍스처와 현재 layer를 읽어 결과를 다시 16 bit로 포장한다. 그래서 layer마다 양자화된다. 한 번의 식(상대값 H = 이전 결과 − 32768, Hₗ = 현재 layer − 32768):
   - Additive: H ← H + a · Hₗ (a = layer heightmap alpha).
   - LegacyAlphaBlend: texel B·A에 16 bit 값 — 하위 2 bit가 내림(1)·올림(2) 표지, 나머지가 alpha β(`ExtractAlpha` — `:60–65`). N = a · Hₗ + β · H. (올림이고 N > H) 또는 (내림이고 N < H)일 때만 H ← N.
   - AlphaBlend(절차 renderer 몫): B·A에 상위 14 bit alpha α와 하위 2 bit 표지(`PackHeightAlpha`·`UnpackHeightAlpha` — `SH/Landscape/LandscapeCommon.ush:43–60`, α = (값 >> 2) / (2¹⁴ − 1)). 표지 AlphaBlend: lerp(H, Hₗ, aα), Min: lerp(H, min(H, Hₗ), aα), Max: lerp(H, max(H, Hₗ), aα), Additive: H + Hₗ · aα.
   - 끝에 32768을 더하고 [0, 65535]로 자른 뒤(`:154–155`) `PackHeight` = clamp(round(값), 0, 65535)로 포장한다(`LandscapeCommon.ush:26–30`). 다음 layer는 이 포장 값을 읽는다.
4. **weight 병합**(`SH/Landscape/LandscapeEditLayersWeightmaps.usf`). 섞기 방식 Additive 0·Subtractive 1·Passthrough 2·AlphaBlend 3(`:20–23`).
   - 표준: W ← W + wₗ · aα(Additive), W ← W − wₗ · aα(Subtractive), AlphaBlend는 높이와 같은 lerp·min·max(`:314–`).
   - **layer마다 양자화**: 중간 결과는 16 bit `PackWeight` = clamp(round(W · 65535), 0, 65535)로 포장하고(`LandscapeCommon.ush:63–67`, 읽기 `:146–154`) 다음 layer가 읽는다. 최종 8 bit 텍스처는 `PackWeightmapPS`(`:81–`)가 만든다.
   - layer 사이 섞기(칠 layer `BlendMethod`): FinalWeightBlending은 모든 edit layer를 섞은 뒤 W / Σ W(그 방식 layer끼리)(`:27–31`). PremultipliedAlphaBlending은 edit layer마다 같은 `BlendGroup` 안에서 W ← W · (1 − min(S, 1)) + a · wₗ / max(S, 1)(S = 그 edit layer에서 그 group weight 합 — `:33–40`, 구현 `:140–312`).
   - 구멍 layer는 layer 사이 섞기에서 빠진다(`:104–125`).
5. **법선**(`GenerateNormalsPS` — `…Heightmaps.usf:165–238`): 정점 주변 삼각형 여섯(N0–N5 배치 주석)의 법선을 더해 정규화. 높이는 world scale을 곱한 위치로 계산한다.
6. **mip**(`GenerateMipsPS` — `:244–311`): 아래 mip 2×2 texel을 평균하되, subsection 경계 texel은 경계 줄에 놓인 표본만 쓴다(이웃 subsection이 같은 값을 얻게). 마지막 mip(1 texel)은 넷 모두 쓴다. 높이와 법선 B·A를 같이 평균한다. CPU 함수 `GenerateHeightmapMips`(`L/Private/LandscapeEdit.cpp:2300`)는 비례 위치 bilinear 방식으로 다르다 — 5.7 이후 병합 결과는 GPU 함수 쪽이고, Rocks는 이 규칙 하나를 쓴다(2.1절 8).
7. **병합 경로.** 5.7부터 batched merge(GPU) 하나다(`Landscape.h:215` 폐기 enum). 결과는 다시 CPU로 읽어(readback) 충돌·grass·내비를 갱신한다(`UpdateAfterReadbackResolves` — `LandscapeEditLayers.cpp:7569`, `UpdateCollisionAndClients` — `:7450`). 일부 CPU 경로도 남아 있다(`PerformSelectiveRenderEditLayersHeightmapsCPU` — `:4752`).
8. **조작**(`LandscapeEditLayers.cpp`): `CreateLayer`(8871 — 상한 `MaxNumberOfLayers` 8, `LandscapeSettings.h:98`, `IsMaxLayersReached` 8816), `DeleteLayer`(8244 — 마지막 layer·잠긴 layer는 못 지움), `CollapseLayer`(8318 — 바로 아래 layer로 합침), `CollapseAllEditLayers`(8212), `ReorderLayer`(8954), `ClearLayer`·`ClearEditLayer`·`ClearPaintLayer`(8437–8490), `ShowOnlySelectedLayer`·`ShowAllLayers`(8593·8609), `DuplicateLayerAndMoveBrushes`(8834), 이름 유일성(8970·7984). spline layer가 필요할 때 없으면 자동으로 만들지 묻는다(`bShowDialogForAutomaticLayerCreation` 기본 참 — `LandscapeSettings.h:102`).
9. **갱신 시점.** `TickLayers`(7639) → `UpdateLayersContent`(7182). 도구 적용은 적용마다 바뀐 영역을 병합한다. `bShouldUpdateEditLayersDuringInteractiveChanges`(기본 끔 — `LandscapeSettings.h:141`)는 **속성을 끌어 바꾸는 동안**(`EPropertyChangeType::Interactive` — edit layer alpha 슬라이더, layer info 속성)의 병합 여부다(`LandscapeEditLayers.cpp:7989–7994` `OnEditLayerDataChanged`, `L/Private/Landscape.cpp:7617·7627`). 붓 획과는 상관없다.
10. **합성 읽기**(`bCombinedLayersOperation`, 기본 참 — `LE/Private/LandscapeEditorObject.cpp:45`). 높이 대상의 Smooth·Flatten·Erosion·Hydro Erosion·Ramp는 고른 layer만이 아니라 **아래 layer까지 합성한 높이**를 읽어 계산하고, 그 결과와 합성 높이의 차이만 고른 layer에 쓴다(`FLandscapeEditLayerStackDataCache` — `LE/Private/LandscapeEdModeTools.h:783–`, 쓰는 곳 `LandscapeEdModePaintTools.cpp:929·1116`, `LandscapeEdModeErosionTools.cpp:92·355`, `LandscapeEdModeRampTool.cpp:559`).

### 5.2 Rocks 데이터

- `Terrain::editLayers`: `ObjectRefArray<TerrainEditLayer>`(Terrain 하위 객체, 아래가 0번 — 참조 목록은 `ObjectRefArray`, [리플렉션 기초](../ReflectionFoundations.ko.md) 5.1절). 선택 layer 번호는 에디터 상태(저장 안 함). 상한은 `TerrainSettings::maxNumberOfLayers`(기본 8 — UE와 같다).
- `TerrainEditLayer`(리플렉션 추상 클래스): `guid`, `name`, `visible`, `locked`, `heightAlpha`(−1–1), `weightAlpha`(0–1), `subtractiveLayers`(`Array<SoftObjectRef<TerrainLayerInfo>>` — 정렬·중복 없음, UE 표지 맵의 참 항목), 능력 질의 일곱(UE 1과 같은 이름 뜻).
- 하위: `TerrainStandardLayer`(기본 이름 "Layer"), `TerrainSplineLayer`("Splines" — 6장이 래스터로 채운다), `TerrainProceduralLayer`(추상 — TN15 스크립트 brush가 쓴다).
- 데이터는 component의 편집 원천(2.3절 `TerrainComponentEditData::layers`)에 layer GUID로 붙는다. 표준·spline layer는 높이가 상대값이다(32768 = 0). spline layer는 높이 alpha 평면에 UE LegacyAlphaBlend 값(올림·내림 표지 + alpha)을 갖는다.
- 새 지형은 표준 layer 하나("Layer")로 시작하고 가져온 높이를 그 layer에 둔다(UE와 같다).

### 5.3 병합(TND9)

`TerrainMerge`(`TerrainTools` 모듈 공개 — 에디터·쿠킹·commandlet 공용)가 CPU에서 한다. 병합은 편집·쿠킹 코드라 런타임 모듈 `Terrain`에 두지 않는다(TND2 — 게임에는 쿠킹 결과만 있다).

1. **입력.** 바뀐 영역(지형 quad 사각형) → 걸친 component 목록. component마다 경계 한 줄을 더한 사각형을 읽는다(법선에 이웃 높이가 필요하다).
2. **높이.** 5.1절 3의 식 그대로, layer 하나를 섞을 때마다 +32768·[0, 65535] clamp·round로 16 bit 값을 만들고 다음 layer가 그 값을 읽는다(UE와 같은 layer마다 양자화). 보이지 않는 layer와 높이 alpha가 0인 layer는 건너뛴다(UE `GetEnabledTargetTypeMask` — `LandscapeEditLayer.cpp:342–360`; LegacyAlphaBlend는 alpha 0이어도 β · 앞 값으로 바뀔 수 있어 건너뛰기가 결과를 정한다). layer 순서는 아래부터다. 첫 layer 앞의 값은 32768(로컬 0 — UE 병합 render target의 초기값 `GetTexHeight(0)`)이다. 상대값·alpha 계산은 셰이더처럼 32 bit float로 하되, 16 bit 값은 정수 그대로 읽는다(셰이더의 unorm 두 byte 재구성 오차를 따르지 않는다 — 11.2절). round는 HLSL `round`(정확히 반이면 짝수 쪽 — DXIL `Round_ne`)다. alpha 섞기 표지는 `TerrainAlphaCodec`(UE `PackHeightAlpha`·`UnpackHeightAlpha`·`ExtractAlpha`)이 푼다. layer 종류별 섞기 방식: 표준 = Additive, spline = LegacyAlphaBlend, 절차 alpha 섞기 = AlphaBlend(5.1절 2). 높이 alpha는 UE처럼 [−1, 1]이다(`HeightmapAlpha` ClampMin·ClampMax — `L/Classes/LandscapeEditLayer.h:357`). 병합 함수는 섞는 layer의 alpha가 이 범위 밖(NaN 포함)이거나 평면이 출력과 겹치면(제자리 병합) `InvalidArgument`로 거부한다.
3. **weight.** 5.1절 4의 식 그대로(`…Weightmaps.usf:140–351` `MergeEditLayerPS`·`:355–394` `PerformFinalWeightBlendingPS`·`:400–420` `PackWeightmapPS`) 줄 단위로 옮긴다.
   - **입력.** 칠 layer 목록(`TerrainPaintLayerBlend` — 순서는 지형의 칠 layer 목록 순서, UE target layer 번호 순서와 같은 뜻으로 합의 float 순서를 정한다)과 edit layer마다 칠 layer별 평면(weight `uint8 × V`, 선택 alpha `uint16 × V`, 섞기 방식)이다. 평면이 없으면 그 edit layer는 그 칠 layer에 weight 0이다(UE 빈 render target slice와 같은 결과). 8 bit weight w는 16 bit w · 257로 읽는다(UE `CopyQuadsMultiSourcePS`의 `PackWeight(w / 255)` — `LandscapeEditLayersUtils.usf:180`). alpha 평면이 없으면 alpha 1·표지 Additive다(UE `PackWeightAlpha(1, NONE)` = 0xFFFC). alpha 평면은 `TerrainAlphaCodec`으로 푼다(UE `UnpackWeightAlpha`).
   - **섞기 방식**(edit layer·칠 layer마다 — UE `EWeightmapBlendMode`): 표준 layer는 Additive, 그 layer의 `subtractiveLayers`에 든 칠 layer는 Subtractive(`LandscapeEditLayers.cpp:2964–2978`). Passthrough(앞 값 그대로)와 AlphaBlend(alpha 평면의 표지로 lerp·min·max·더하기)는 절차 layer가 쓴다. 구멍 layer는 늘 Additive·edit layer alpha 1이다(`LandscapeEditLayerMergeRenderContext.cpp:858–863`). Passthrough 평면은 UE의 "renderer가 켰지만 섞기 값이 없음"과 같아서 Premultiplied 묶음의 합 S·S′에는 그 칠 layer 값이 그대로 든다. UE에는 renderer가 아예 켜지 않은 target layer를 묶음에서 빼는 경우도 있다(`LandscapeEditLayers.cpp:3774–3783` — 셰이더가 묶음 크기만큼만 돈다). 표준 layer는 모든 칠 layer를 켜므로(`:2531–2537`) 지금은 생기지 않고, 절차 layer 단계(TN15)가 평면 상태 "제외"를 더해 맞춘다.
   - **건너뛰기**(UE `GetEnabledTargetTypeMask` — `LandscapeEditLayer.cpp:342–360`): 보이지 않는 edit layer는 모두 건너뛴다. 보이는 layer라도 weight alpha가 0이면 구멍 아닌 칠 layer는 건너뛰고(앞 값 그대로) 구멍 layer는 처리한다. weight alpha는 UE처럼 [0, 1]이다(`WeightmapAlpha` ClampMin·ClampMax — `L/Classes/LandscapeEditLayer.h:360`).
   - **한 edit layer 계산.** 칠 layer마다 앞 layer들의 병합 값(16 bit)에서 새 값을 만들고, 모든 칠 layer의 새 값을 다 만든 뒤 다음 edit layer로 넘어간다. 식은 셰이더 그대로다: Subtractive W − w · aₑ · aₚ. Premultiplied 칠 layer(구멍 아님)는 같은 `blendGroup` 묶음의 합 S를 **출력 칠 layer의 섞기 방식으로** 묶음 모든 칠 layer에 대해 구하고(UE와 같다), 표지가 Additive 아닌 AlphaBlend 칠 layer가 묶음에 있으면 둘째 단계(각 칠 layer 값을 다시 구해 합 S′로 나눔 — 특이 섞기의 lerp는 edit layer alpha 없이 칠 layer alpha만 쓴다, `:227–312`)를 한다. 그 밖은 표준 식(Additive W + w · aₑ · aₚ, AlphaBlend는 높이와 같은 lerp·min·max·더하기). 결과는 16 bit `PackWeight` = clamp(round(W · 65535), 0, 65535)(round는 짝수 쪽)로 양자화하고 다음 edit layer가 읽는다. 첫 edit layer 앞 값은 0이다.
   - **최종 정규화.** 모든 edit layer 뒤 한 번, FinalWeightBlending 칠 layer(구멍 아님)끼리 합 Σ를 목록 순서로 더해 Σ > 0이면 saturate(W / Σ), 아니면 W 그대로, 그리고 16 bit로 다시 양자화한다. 다른 칠 layer는 그대로다.
   - **8 bit.** 최종 16 bit v를 float v / 65535로 읽어 RGBA8 unorm 쓰기처럼 floor(clamp(f) · 255 + 0.5)로 둔다(UE `PackWeightmapPS`).
   - 16 bit 값은 높이처럼 정수 그대로 읽는다(셰이더 `UnpackWeight`의 두 byte 재구성 오차를 따르지 않는다 — 11.2절). 계산은 32 bit float다. 결과가 모두 0인 칠 layer를 component에서 빼는 일(UE allocation 정리)은 병합 뒤 `TerrainEditData`(TN1e)가 한다.
   - **입력 오류.** 알 수 없는 칠 layer 섞기 방식, 출력 길이 다름(칠 layer 수 × 정점 수의 넘침 포함), 그리고 보이는 edit layer의 평면 수·평면 길이·weight 없는 alpha 평면·알 수 없는 평면 섞기 방식·[0, 1] 밖 alpha(NaN 포함)·출력과 겹친 평면(제자리 병합)은 `InvalidArgument`다. 보이지 않는 edit layer는 보지 않는다.
4. **법선.** 5.1절 5의 여섯 삼각형 평균. 위치는 ((x + 0.5) · scaleX, (y + 0.5) · scaleY, (h − 32768) · scaleZ / 128)로 계산한다(UE `ExtractSampleInfo`가 texel 중심 좌표에, `ScaleHeight`가 높이에 Actor scale을 곱한다). x·y는 **지형 전체 정점 좌표**(중복 경계 없는 격자에서 지형 첫 정점이 0)다. UE는 병합 batch render target 안 좌표를 써서 같은 정점도 batch 원점에 따라 float 값이 달라질 수 있지만, Rocks는 component마다 따로 계산하므로 이웃 component가 공유하는 경계 정점과 지역 편집·전체 쿠킹 결과가 bit까지 같도록 원점을 지형에 고정한다(11.2절). 그래서 UE와 float bit가 늘 같지는 않다. 삼각형 법선은 `normalize(cross(P0 − P1, P1 − P2))`, 합은 N0부터 N5 순서로 더한다. 쓸 삼각형이 하나도 없으면(격자 한 변이 정점 하나이거나, 둘레 표본이 모두 없는 정점 — component 없는 칸에 둘러싸인 경우) UE는 `normalize(0)`의 NaN을 unorm으로 써 byte 0이 되지만 Rocks는 (0, 0, 1)(byte 128·128)을 쓴다. 표본이 없는 정점 자체(component 없는 칸)에는 기본 법선 byte 127·127을 쓴다(UE는 그 칸을 읽지 않는다). 격자는 component 경계 중복이 없는 지형 정점 격자다(UE 병합 render target도 `bInWithDuplicateBorders = false` — `LandscapeEditLayers.cpp:3534`). 지형 가장자리 바깥·component가 없는 칸의 표본은 없는 것으로 친다(그 삼각형을 뺀다 — UE `ComputeNullableTriangleNormal`, component id 없음). 이웃 region이 로드되지 않았으면 `neighborEdges`(2.3절)를 쓴다. 결과 법선 (n + 1) / 2의 X·Y는 render target unorm 8 bit 쓰기처럼 가장 가까운 정수 byte(floor(v · 255 + 0.5))로 둔다(`TerrainHeightCodec::PackNormal`의 자름과 다르다 — 그쪽은 UE CPU 경로다). 계산은 셰이더처럼 32 bit float다.
5. **렌더 데이터.** 바뀐 component의 heightmap 텍스처 영역(subsection 경계 중복 배치)과 mip(5.1절 6 규칙), weightmap과 mip을 다시 만든다. 렌더 데이터 생성 함수도 `TerrainTools`에 있고 쿠커가 같은 함수를 쓴다(9.4절).
6. **결과 반영.** 병합 높이·weight 배열 갱신 → 렌더 부분 갱신(3.2절) → 편집 충돌 형상(4.2절) → bounds·`mipToMipMaxDeltas` → grass map 무효화(6.6절) → 내비 dirty 영역(4.5절).
- **병렬.** component마다 독립이라 Task로 나눈다. 같은 입력이면 결과 byte가 같다(쿠킹 재현 — 12장 시험).
- **GPU 경로를 두지 않는 이유와 조건.** UE는 GPU로 병합하고 다시 읽는다. CPU 병합은 GPU readback 지연이 없고 쿠커·서버 프로세스에서 그대로 돈다. 붓 적용마다 병합하므로(5.4절) 예산은 **적용 한 번**에 걸린다: 브러시 반경 2048 cm(기본 — scale 100이면 지름 약 41 quad)가 63 quad component에 걸치는 최대 4개, 합성 읽기(5.1절 10)와 layer마다 양자화를 포함한 한 번 적용이 Development 빌드에서 4 ms 이하. 지형 전체(505×505 정점, layer 4개, 칠 layer 8개) 재병합이 200 ms 이하. TN1에서 재서(12.5절) 넘으면 GPU 병합(UE 셰이더와 같은 식)을 그 단계에서 더하고, CPU 결과와 byte 비교 시험을 둔다. 절차 layer(TN15)는 GPU 렌더가 본질이라 그 layer만 GPU에서 그려 CPU로 읽는다(UE `PerformSelectiveRenderEditLayersHeightmapsRT` 대응).

### 5.4 갱신 시점

- 에디터에서 도구가 적용될 때마다 바뀐 영역을 병합한다(UE와 같다 — 획 중에도 화면이 최종 결과다).
- layer 속성 변경(보임·alpha·순서·빼기 표지)은 지형 전체 병합을 예약한다. `TerrainWorldSubsystem` Tick이 처리한다(UE `TickLayers`). 속성을 끌어 바꾸는 동안(alpha 슬라이더 등)은 `TerrainSettings::updateEditLayersDuringInteractiveChanges`(기본 끔, UE와 같음)가 켜져 있을 때만 병합하고, 꺼져 있으면 놓을 때 한 번 병합한다.
- 저장 전에 남은 병합을 끝낸다(UE `OnPreSave`).

### 5.5 편집 데이터 접점 `TerrainEditData`

UE `FLandscapeEditDataInterface`(`L/Public/LandscapeEdit.h`) 대응. `TerrainTools` 모듈에 있고 도구·가져오기·spline·복사·붙이기·commandlet이 쓴다.

| 함수 | 뜻 |
| --- | --- |
| `ReadHeights(layer, rect, out uint16[])`·`WriteHeights(layer, rect, const uint16[])` | 지형 quad 사각형(양끝 포함). 걸친 component 모두에 쓰고 겹친 정점을 같게 둔다 |
| `ReadCombinedHeights(layer, rect)` | 고른 layer와 그 아래 layer들의 합성 높이(합성 읽기 — 5.1절 10) |
| `ReadWeights(layer, layerInfo, rect, out uint8[])`·`WriteWeights(…)` | 칠 layer 하나. 쓰기에 `normalizeOthers` 선택(5.6절) |
| `ReadMergedHeights(rect)`·`ReadMergedWeights(layerInfo, rect)` | 병합 결과 |
| `ReadHeightAlpha`·`WriteHeightAlpha` | alpha 섞기 layer |
| `ComponentsInRect(rect)` | 걸친 component |
| `ChangeGridSize(gridSizeInComponents)` | region을 다시 만들고 component를 옮긴다(9.2절) |

- **변경 기록 sink.** `TerrainEditData`는 쓰기마다 변경 기록 sink interface(`TerrainChangeSink` — 쓰기 전 사각형 값을 받는다)를 부른다. 에디터는 Transaction에 사각형 차이 단계를 쌓는 sink(5.7절)를, commandlet·쿠커는 기록하지 않는 sink를 넘긴다. 그래서 Developer 모듈이 Editor 모듈(EditorBackend Transaction)에 의존하지 않는다. 에디터 sink는 열린 Transaction이 없으면 `InvalidState`를 돌려 쓰기를 막는다(조용히 기록 없이 쓰지 않는다).
- 사각형이 없는 component(지형 밖·빈 칸)에 걸치면 그 부분은 건너뛰고 결과에 건너뛴 칸 수를 돌려준다.
- 잠긴 layer, `SupportsEditingTools`가 거짓인 layer에는 쓰지 못한다(`InvalidArgument`).

**edit layer 조작**(`Terrain` 쪽 함수, 모두 Transaction 하나 — UE 5.1절 8 대응):

| 조작 | 규칙 |
| --- | --- |
| Create(이름, 종류) | 상한 8을 넘으면 `InvalidArgument`. 이름은 유일하게(겹치면 번호를 붙임) |
| Delete | 마지막 layer·잠긴 layer는 못 지움(UE 이유 글 그대로) |
| Collapse | 고른 layer를 바로 아래 layer로 합침. 첫 layer·잠긴 layer·`SupportsBeingCollapsedAway`/`SupportsCollapsingTo`가 거짓인 쪽은 못 함 |
| Collapse All Layers | 보이는 layer를 모두 첫 layer로 합치고 숨은 layer 데이터는 버림 |
| Reorder | 끌어 순서 바꾸기 |
| Duplicate | 같은 종류·데이터로 새 layer(UE `DuplicateLayerAndMoveBrushes`) |
| Clear | 대상별(높이·칠 layer 전부·칠 layer 하나) 지우기 |
| Rename·보이기·잠그기·alpha·빼기 표지 | 속성 변경(alpha 끌기는 5.4절) |
| Show Only Selected·Show All Layers | 보임 일괄 변경 |

spline이 필요한데 spline layer가 없으면 `TerrainSettings::showDialogForAutomaticLayerCreation`(기본 참)에 따라 만들지 묻고 만든다(UE와 같다).

### 5.6 칠 쓰기 규칙

UE `FLandscapeEditDataInterface::SetAlphaData`의 칠 동작을 따른다(TN8에서 줄 번호와 함께 다시 대조한다 — 12.3절).
- 칠 layer가 component에 처음 쓰이면 배치를 늘린다. 늘릴 수 있는지는 도구 설정 칠 제한(UE `ELandscapeLayerPaintingRestriction` — `L/Classes/LandscapeProxy.h:227–239`: None·UseMaxLayers(`maxPaintedLayersPerComponent`)·ExistingOnly·UseComponentAllowList(component `layerAllowList`))이 정하고, 막히면 그 component에는 쓰지 않는다(8.4절).
- weight blending 방식 layer를 칠할 때 배타 모드면 같은 방식의 다른 layer weight를 줄여 합 1을 지킨다. 배타 모드는 Ctrl 키 규칙(UE `ELandscapeWeightBlendPaintMode` — `LE/Public/LandscapeEditorObject.h:294–310`, 기본 `ExclusiveRequiresNoCtrl` — `:774`)으로 켠다.
- 모든 weight가 0이 된 칠 layer는 component 배치에서 뺀다(UE `DeleteUnusedLayers` — `LandscapeEditLayers.cpp:1949`).

### 5.7 실행 취소(TND10)

- 기록 단위는 (component, edit layer, 평면, 바뀐 사각형)의 이전·이후 값이다. 필드 상자는 쓰지 않는다: 편집 원천은 리플렉션 밖 메모리 객체라(2.3절) 필드 상자로 되돌릴 수 없고, 큰 배열이다(255 quad × 2 subsection component 하나의 높이 평면이 511² × 2 = 522,242 B ≈ 510 KiB).
- Strata Transaction에는 이미 사용자 단계 interface가 있다: `StructuralStep`(`EditorBackend/Transactions/StructuralStep.h:22–44` — `CheckApply`·`Apply(toRedoSide)`·`BoxCount`·`SnapshotBytes`)과 `TransactionHistory::ReserveStructural`·`RecordStructural`(`TransactionHistory.h:265–283`)이 UE `FChange`(`Engine/Source/Runtime/Core/Public/Misc/Change.h`)와 같은 몫이다. `TerrainEditor`가 `TerrainRectChangeStep`(StructuralStep 구현)을 두고, 에디터 sink(5.5절)가 획 하나의 사각형 차이를 모아 Transaction에 한 단계로 넣는다. `Apply`는 사각형 값을 맞바꾸고 그 영역 병합을 예약한다. `BoxCount` = ceil(기록 byte / 64 KiB)로 Transaction 예산에 든다.
- edit layer 목록·속성 변경, component 추가·삭제, 칠 layer 배치 변경은 보통 Transaction(필드·구조 단계)이다.
