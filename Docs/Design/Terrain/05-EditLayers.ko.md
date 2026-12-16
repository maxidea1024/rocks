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
8. **조작**(`LandscapeEditLayers.cpp`): `CreateLayer`(8871 — 상한 `MaxNumberOfLayers` 8, `LandscapeSettings.h:98`, `IsMaxLayersReached` 8816), `DeleteLayer`(8244 — 마지막 layer·잠긴 layer는 못 지움), `CollapseLayer`(8318 — 바로 아래 layer로 합침), `CollapseAllEditLayers`(8212), `ReorderLayer`(8954), `ClearLayer`·`ClearEditLayer`·`ClearPaintLayer`(8437–8490), `ShowOnlySelectedLayer`·`ShowAllLayers`(8593·8609), `DuplicateLayerAndMoveBrushes`(8834), 이름 유일성(8970·7984). spline layer가 필요할 때 없으면 늘 만들고, `bShowDialogForAutomaticLayerCreation`(기본 참 — `LandscapeSettings.h:102`)이 참이면 넣을 자리를 고르는 대화상자를 띄운다(`LE/Private/LandscapeEditorModule.cpp:680–695`).
9. **갱신 시점.** `TickLayers`(7639) → `UpdateLayersContent`(7182). 도구 적용은 적용마다 바뀐 영역을 병합한다. `bShouldUpdateEditLayersDuringInteractiveChanges`(기본 끔 — `LandscapeSettings.h:141`)는 **속성을 끌어 바꾸는 동안**(`EPropertyChangeType::Interactive` — edit layer alpha 슬라이더, layer info 속성)의 병합 여부다(`LandscapeEditLayers.cpp:7989–7994` `OnEditLayerDataChanged`, `L/Private/Landscape.cpp:7617·7627`). 붓 획과는 상관없다.
10. **합성 읽기**(`bCombinedLayersOperation`, 기본 참 — `LE/Private/LandscapeEditorObject.cpp:45`). 높이 대상의 Smooth·Flatten·Erosion·Hydro Erosion·Ramp는 고른 layer만이 아니라 **아래 layer까지 합성한 높이**를 읽어 계산하고, 그 결과와 합성 높이의 차이만 고른 layer에 쓴다(`FLandscapeEditLayerStackDataCache` — `LE/Private/LandscapeEdModeTools.h:783–`, 쓰는 곳 `LandscapeEdModePaintTools.cpp:929·1116`, `LandscapeEdModeErosionTools.cpp:92·355`, `LandscapeEdModeRampTool.cpp:559`).

### 5.2 Rocks 데이터

- `Terrain::editLayers`: `ObjectRefArray<TerrainEditLayer>`(Terrain 하위 객체, 아래가 0번 — 참조 목록은 `ObjectRefArray`, [리플렉션 기초](../ReflectionFoundations.ko.md) 5.1절). 선택 layer 번호는 에디터 상태(저장 안 함). 상한은 `TerrainSettings::maxNumberOfLayers`(기본 8 — UE와 같다).
- `TerrainEditLayer`(리플렉션 추상 클래스): `guid`, `name`, `visible`, `locked`, `heightAlpha`(−1–1), `weightAlpha`(0–1), `subtractiveLayers`(`Array<SoftObjectRef<TerrainLayerInfo>>` — 정렬·중복 없음, UE 표지 맵의 참 항목), 능력 질의 일곱(UE 1과 같은 이름 뜻).
- 하위: `TerrainStandardLayer`(기본 이름 "Layer"), `TerrainSplineLayer`("Splines" — 6장이 래스터로 채운다), `TerrainProceduralLayer`(추상 — TN15 스크립트 brush가 쓴다).
- **TN2a 세부**(근거 `L/Classes/LandscapeEditLayer.h:112–183·225·343–375·389–467`, `L/Private/LandscapeEditLayer.cpp:15–18·87–104·204–207·419–429`):
  - 필드(`guid`·`name`·`visible`·`locked`·`heightAlpha`·`weightAlpha`·`subtractiveLayers`)는 UE처럼 모두 `#if ROCKS_WITH_EDITOR_DATA` 안의 `EditorOnly`다(UE `WITH_EDITORONLY_DATA` — `LandscapeEditLayer.h:343–375`, `ALandscape::LandscapeEditLayers`도 같다). 게임은 병합·쿠킹 결과만 읽는다(TND2). 필드를 읽는 `AlphaForTargetType`·`Validate`와 `MakeTerrainEditLayerState`도 에디터 데이터 빌드만이고, 클래스와 능력 질의·`AlphaRange`·`DefaultName`·`HeightBlendMode`는 모든 빌드에 있다.
  - 대상 종류 enum `TerrainToolTargetType`(Heightmap·Weightmap·Visibility — UE `ELandscapeToolTargetType`, 리플렉션 없는 값 형식).
  - 능력 질의 일곱(virtual, 이름은 UE 그대로, BP brush는 Rocks 스크립트 brush): `SupportsTargetType(type)`·`NeedsPersistentTextures()`·`SupportsEditingTools()`·`SupportsMultiple()`·`SupportsBeingCollapsedAway()`·`SupportsCollapsingTo()`·`SupportsScriptBrushes()`. 값은 UE와 같다 — 표준: 셋 모두·참·참·참·참·참·참. spline: 셋 모두·참·거짓·거짓·거짓·참·거짓. 절차(추상 기반): 대상 종류는 하위가 정함·하위가 정함·거짓·하위가 정함·거짓·거짓·거짓.
  - 그 밖의 질의: `DefaultName()`("Layer"·"Splines"), `SupportsAlphaForTargetType(type)`(기반: Heightmap·Weightmap 참, spline은 늘 거짓 — UE 재정의), `AlphaRange(type)`(높이 [−1, 1], 그 밖 [0, 1] — `LandscapeEditLayer.cpp:87–104`), `AlphaForTargetType(type)`(높이·weight는 그 필드, Visibility는 1 — `:48–66`, spline은 늘 1 — UE 재정의), `HeightBlendMode()`(기반 Additive, spline LegacyAlphaBlend — UE `GetBlendMode`, 절차 alpha 섞기 layer는 TN15가 AlphaBlend로 재정의).
  - 그래서 높이 섞기 방식 enum `TerrainHeightBlendMode`는 런타임 모듈 `Terrain`(`Terrain/EditLayers/`)으로 옮긴다(edit layer 클래스가 돌려주므로). TN1e 입력 변환 `MakeTerrainEditLayerState(layer, out)`은 `TerrainTools`에 둔다: `layerGuid` = `guid`, `heightBlendMode` = `HeightBlendMode()`, `heightAlpha` = `AlphaForTargetType(Heightmap)`, `visible`·`locked`, `supportsEditingTools` = `SupportsEditingTools()`. `guid`가 null이면 `InvalidArgument`다(편집 원천과 이을 수 없다 — 만드는 조작 전의 layer).
  - `guid` 기본은 0이다(UE는 생성자에서 `NewGuid` — Rocks는 로드 객체도 같은 생성자를 거치므로 만드는 조작 `TerrainEditLayerOps`(TN2d)가 새 GUID를 넣는다). `name` 기본은 빈 이름이고 만드는 조작이 UE `GenerateUniqueLayerName` 규칙으로 정한다. 메뉴는 종류의 `DefaultName()`을 넘긴다(UE `CreateLayer(DefaultName, Class)` — `LE/Private/LandscapeEditorDetailCustomization_EditLayersStack.cpp:598`, 5.5절 TN2d2 세부).
  - 값 경계 검사 `Validate`: `heightAlpha` 유한한 [−1, 1], `weightAlpha` 유한한 [0, 1], `subtractiveLayers`는 null 없음·정렬·중복 없음. 어기면 `InvalidArgument`.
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
- **GPU 경로를 두지 않는 이유와 조건.** UE는 GPU로 병합하고 다시 읽는다. CPU 병합은 GPU readback 지연이 없고 쿠커·서버 프로세스에서 그대로 돈다. 붓 적용마다 병합하므로(5.4절) 예산은 **적용 한 번**에 걸린다: 브러시 반경 2048 cm(기본 — scale 100이면 지름 약 41 quad)가 63 quad component에 걸치는 최대 4개, 합성 읽기(5.1절 10)와 layer마다 양자화를 포함한 한 번 적용이 Development 빌드에서 4 ms 이하. 지형 전체(505×505 정점, layer 4개, 칠 layer 8개) 재병합이 200 ms 이하. TN1에서 재서(12.5절) 넘으면 GPU 병합(UE 셰이더와 같은 식)을 그 단계에서 더하고, CPU 결과와 byte 비교 시험을 둔다. TN1f 측정은 모두 예산 안이라(조각 붓 1.6 ms·칠 붓 1.9 ms·지형 전체 52 ms — 12.5절) GPU 병합은 두지 않는다. 조각 붓은 heightmap만, 칠 붓은 weightmap만 다시 병합한다(UE `ELandscapeLayerUpdateMode`의 `Update_Heightmap_*`·`Update_Weightmap_*`와 같다 — 5.4절). 절차 layer(TN15)는 GPU 렌더가 본질이라 그 layer만 GPU에서 그려 CPU로 읽는다(UE `PerformSelectiveRenderEditLayersHeightmapsRT` 대응).

### 5.4 갱신 시점

- 에디터에서 도구가 적용될 때마다 바뀐 영역을 병합한다(UE와 같다 — 획 중에도 화면이 최종 결과다).
- 붓 적용은 바뀐 쪽만 병합한다. 높이를 바꾸는 도구(조각·평탄·침식 등)는 heightmap 병합과 법선만, weight를 바꾸는 도구(칠)는 weightmap 병합만 예약한다(UE `ULandscapeComponent::RequestHeightmapUpdate`·`RequestWeightmapUpdate` — `LandscapeEditLayers.cpp:6868`·`:6895`가 `Update_Heightmap_Editing`·`Update_Weightmap_Editing`을 따로 건다). layer 속성 변경·순서 바꾸기·layer 빼기는 둘 다 예약한다. layer 더하기는 결과를 바꾸지 않아 예약하지 않는다(UE는 `RequestLayersInitialization` — Rocks 최적화, 5.5절 TN2d2 세부).
- layer 속성 변경(보임·alpha·순서·빼기 표지)은 지형 전체 병합을 예약한다. 에디터의 지형 병합 처리기(TN2d4c)가 World Registry 편집 관찰자로 예약한다: 보통 편집은 `OnAfterEdit`·`OnEditCancelled`, undo·redo는 `OnUndoApplied`(UE `PostEditChangeProperty`·`PostEditUndo`의 전체 갱신 — 타입 hook은 World에 닿지 못해 쓰지 않는다, 개정 57). 그래서 Inspector 직접 편집과 undo도 덮는다.
- **예약과 처리.** 예약은 `TerrainWorldSubsystem`의 병합 예약 표(component·heightmap/weightmap 표지 — `#if ROCKS_WITH_EDITOR_DATA`)에 둔다. 처리(비우기)는 `TerrainEditor`가 정해진 시점에 동기로 한다(UE `TickLayers` 대응. 프레임 처리 지점 `Tick()`(TN2d4c2)도 시간을 보지 않고 표지가 있을 때만 처리하며 시험은 직접 부른다 — 시간 의존 없이 결정적이다):
  - 도구 적용 한 번과 `TerrainEditLayerOps` 조작 직후.
  - 열린 Transaction이 끝나기 전(획 끝). **열린 Transaction의 병합은 그 Transaction이 끝나기 전에 끝낸다.** 병합이 바꾸는 배치 필드(`weightmapLayerAllocations` — 2.4절 규칙 6)를 `EditObjects`로 쓰는 때 그 Transaction이 열려 있어야 undo가 되돌린다.
  - undo·redo 적용 뒤(`TransactionListener`). 다시 병합해 나온 배치는 되돌린 필드 값과 같으므로 `EditObjects`의 값 비교에서 빠져 쓰지 않는다(시험한다).
  - 저장 전(아래).
  - 진행 중인 `InteractiveEdit`(alpha 끌기) 동안에는 다른 `EditObjects`가 `Busy`다. `updateEditLayersDuringInteractiveChanges`가 켜져 있으면 끄는 동안의 병합은 높이·weight 결과만 바꾸고 배치 필드는 놓을 때 한 번 쓴다. 속성을 끌어 바꾸는 동안(alpha 슬라이더 등)은 `TerrainSettings::updateEditLayersDuringInteractiveChanges`(기본 끔, UE와 같음)가 켜져 있을 때만 병합하고, 꺼져 있으면 놓을 때 한 번 병합한다.
- 저장 전에 남은 병합을 끝낸다(UE `ALandscapeProxy::PreSave` — 5.7절 TN2d5).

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

- **변경 기록 sink.** `TerrainEditData`는 쓰기마다 변경 기록 sink interface(`TerrainChangeSink` — 쓰기 전 사각형 값을 받는다)를 부른다. 에디터는 Transaction에 사각형 차이 단계를 쌓는 sink(5.7절)를, commandlet·쿠커는 기록하지 않는 sink를 넘긴다. 그래서 Developer 모듈이 Editor 모듈(EditorBackend Transaction)에 의존하지 않는다. 에디터 sink는 열린 Transaction이 없으면 `NotFound`(`TransactionHistory::RecordStructural`과 같은 오류)를 돌려 쓰기를 막는다(조용히 기록 없이 쓰지 않는다). 기록 시점: 획(열린 Transaction 하나)의 첫 기록에서 `ReserveStructural` 뒤 `RecordStructural`로 단계를 넣고 그 Transaction id를 쥔다. 다음 기록마다 열린 Transaction이 있고 id가 같은지 보고, 아니면(그 사이 닫힘·취소) `NotFound`다. 같으면 이미 넣은 단계에 덧붙인다. 예약을 첫 기록에서 하므로 획을 배타 상호작용으로 감싸도 `CheckStructuralEntry`의 `Busy`와 부딪히지 않는다.
- **기록 종류.** 사각형 기록(평면 값 — 아래 쓰기) 말고 layer 항목 기록이 있다: component의 `layers` 항목(`layerGuid`) 더하기와 빼기(빼기는 그 항목 전체 — 높이·height alpha·weight 평면 — 를 담는다). edit layer Create·Delete·Collapse가 쓰고, `TerrainRectChangeStep`이 같은 단계 안에서 멱등 규칙으로 되돌린다(5.5절 TN2d2 세부).
- 사각형이 없는 component(지형 밖·빈 칸)에 걸치면 그 부분은 건너뛰고 결과에 건너뛴 칸 수를 돌려준다.
- 잠긴 layer, `SupportsEditingTools`가 거짓인 layer에는 쓰지 못한다(`InvalidArgument`).

**TN1e 세부(World 없는 핵심).** `TerrainEditData`는 World 없는 값 묶음 위에서 돈다. `TerrainInfo`·`TerrainComponent`가 생기는 TN2가 그 값을 채운다.

- **만들기.** `TerrainEditData::Create(componentSizeQuads, components, layers, sink)`.
  - `TerrainEditComponent`: `sectionBase`(`IntVec2` — 지형 정점 좌표, UE `SectionBase`)와 `data`(`TerrainComponentEditData*`).
  - `TerrainEditLayerState`: edit layer마다 `layerGuid`·`heightBlendMode`(`TerrainHeightBlendMode`)·`heightAlpha`·`visible`·`locked`·`supportsEditingTools`. 순서는 아래가 0번이다(`Terrain::editLayers` 순서).
  - 입력 오류(`InvalidArgument`):
    - 허용 밖 component 크기.
    - component 쪽: null `data`, `data`의 component 크기가 다름, `sectionBase`가 component 크기의 배수가 아님, `sectionBase + componentSizeQuads`가 `int32`를 넘침, 같은 `sectionBase` 두 번.
    - layer 쪽: null이거나 겹친 `layerGuid`, layer 데이터가 없는 component.
    - `data->Validate()` 실패는 그 오류 그대로 돌려준다.
  - 수명: component 편집 원천과 sink는 `TerrainEditData`가 사는 동안 빌린다. 묶음이 바뀌면 다시 만든다(component 추가·삭제, edit layer 추가·삭제·순서·속성). 병행 사용은 소유자가 막는다.
- **사각형.** `TerrainVertexRect`(`min`·`max`)는 지형 정점 좌표이고 양끝을 포함한다(UE X1·Y1·X2·Y2). 값 배열은 행 우선이고 길이가 (max.x − min.x + 1) × (max.y − min.y + 1)이다. min > max이거나 길이가 다르면 `InvalidArgument`다. 길이 비교는 곱이 넘치지 않게 나눗셈으로 한다(int32 전체 사각형의 정점 수 2⁶⁴가 0으로 넘쳐 빈 배열이 통과하지 않게).
- **걸친 component.** component의 정점 범위 [sectionBase, sectionBase + CSQ]가 사각형과 겹치면 걸친 것이다. 경계 줄을 함께 가진 이웃도 모두 든다(UE `CalcComponentIndicesOverlap`). `ComponentsInRect(rect, out)`는 걸친 component의 입력 번호를 행 우선 `sectionBase` 순서(y 먼저, 그다음 x)로 준다. 걸친 칸 범위가 component 수보다 작으면 칸마다 찾고(칸 수 · log N — UE처럼 붓 크기에 비례), 아니면 모든 component를 본다(N). 읽기·쓰기도 같은 순회를 쓴다.
- **건너뛴 정점.** 읽기·쓰기 결과 `TerrainEditAccess::skippedVertices`는 사각형 정점 가운데 어느 component에도 없는 정점 수다. 읽기는 그 자리의 값을 바꾸지 않는다(UE `GetHeightDataFast`와 같다 — 보간하지 않는다).
- **읽기.**
  - `ReadHeights(layerGuid, rect, out)`.
  - `ReadHeightAlpha(layerGuid, rect, out)`: 평면이 없는 component는 0이다(alpha 0, 표지 없음 — 섞기에 영향이 없다).
  - `ReadWeights(layerGuid, layerInfo, rect, out)`: 평면이 없는 component는 0이다. null `layerInfo`는 `InvalidArgument`다(쓰기와 같다).
  - `ReadMergedHeights(rect, out)`.
  - `ReadMergedWeights(layerInfo, rect, out)`: 평면이 없는 component는 0이다. null `layerInfo`는 `InvalidArgument`다.
  - `ReadCombinedHeights(layerGuid, rect, out)`: 0번 layer부터 그 layer까지를 component마다 `TerrainMerge::MergeHeights`로 병합한 값이다. 보임·alpha·섞기 방식은 layer 상태 그대로다(5.3절 2).
  - 겹친 정점은 그 정점을 가진 component 가운데 `sectionBase`가 행 우선으로 가장 작은 것에서 읽는다. 겹침 맞춤과 같은 기준이다.
  - 모르는 `layerGuid`는 `InvalidArgument`다.
- **쓰기.** `WriteHeights`·`WriteHeightAlpha`·`WriteWeights(layerGuid, layerInfo, rect, values)`.
  - 다음 경우 `InvalidArgument`를 돌려주고 아무것도 바꾸지 않는다.
    - 잠긴 layer, `supportsEditingTools`가 거짓인 layer에 쓰기.
    - `heightBlendMode`가 Additive인 layer에 `WriteHeightAlpha`.
  - 걸친 component 모두에 같은 값을 쓴다. 그래서 겹친 정점이 같아진다.
  - **기록.** 바꾸기 전에 걸친 component마다 sink의 `RecordChange(TerrainChangeRecord)`를 부른다. 기록에 드는 것은 다음과 같다.
    - component 번호, `layerGuid`, 평면 종류(`TerrainChangePlane` — Heights·HeightAlpha·Weights), `layerInfo`(Weights만).
    - component 안 사각형, 쓰기 전 값(행 우선 — 16 bit 평면은 `before16`, weight는 `before8`).
    - 쓰기 전에 평면이 있었는가.
  - 모든 기록이 성공한 뒤에만 평면을 바꾼다. sink가 실패하면 그 오류를 돌려주고 아무 평면도 바꾸지 않는다. 이미 받은 기록은 바뀌지 않은 값이라 되돌려도 결과가 같다.
  - **평면 만들기·빼기.**
    - 없는 평면(height alpha·weight)은 0으로 채워 만든다. weight 쓰기가 그 component에 0만 쓰고 평면이 없으면 만들지 않는다. 새 weight 평면에는 alpha 평면을 두지 않는다(alpha 1·더하기 — 5.3절 3).
    - 평면을 다 만든 뒤에 값을 쓴다. 만들다 할당에 실패하면 이번 호출에서 만든 평면을 빼고 `OutOfMemory`를 돌려준다(바뀐 값 없음).
    - weight 쓰기 뒤 그 component의 평면이 전부 0이면 평면을 뺀다(UE `SetAlphaData`의 `DeleteLayerIfAllZero` — `L/Private/LandscapeEditInterface.cpp:2347–2365`·`:1447`). alpha 평면이 있는 weight 평면(절차 alpha 섞기 layer — TN15)은 빼지 않는다. 0 weight도 섞기 표지(AlphaBlend·Min·Max)로 병합 값을 바꾸기 때문이다. 그래서 빼기로 alpha 값을 잃는 일이 없고 기록은 weight 값만으로 되돌릴 수 있다. UE 표준 layer에는 weight alpha가 없어 같은 결과다.
  - 병합은 부르지 않는다. 쓴 쪽이 병합을 예약한다(5.3절·5.4절).
- **겹침 맞춤** `ReconcileSharedVertices(terrainName)`.
  - 기준: component 경계 정점마다, 그 정점을 가진 component 가운데 `sectionBase`가 행 우선으로 가장 작은 것의 값이다(2.3절).
  - 맞추는 평면: layer 높이, height alpha, edit layer weight와 그 alpha, 병합 높이, 법선 X·Y, 병합 weight. 없는 height alpha·weight 평면은 0, 없는 weight alpha 평면은 alpha 1·더하기(`TerrainAlphaCodec::PackedOpaqueAdditive` = 0xFFFC — UE `PackWeightAlpha(1, NONE)`)로 본다. 기준에 그와 다른 값이 있는데 맞출 쪽에 평면이 없으면 그 값으로 채운 평면을 만든다(weight 평면은 weight나 alpha 어느 쪽이 달라도 만든다).
  - 어긋난 (component, 기준 component, 평면)마다 Error 로그 하나를 남긴다. 로그에는 지형 이름, 두 component의 `sectionBase`, 평면(edit layer 평면이면 layer GUID), 첫 어긋난 정점의 지형 좌표, 맞춘 값 수가 든다.
  - 맞춘 값 수(평면마다 센다)를 돌려준다. sink는 부르지 않는다(열 때 하는 검사라 기록할 Transaction이 없다). 정점 배열에는 subsection 경계 중복이 없으므로, 맞출 것은 component 경계뿐이다.
- **안 쓰는 칠 layer 빼기** `RemoveUnusedPaintLayers()`. 모든 component에서 전부 0인 weight 평면을 뺀다(edit layer weight 평면과 병합 weight 평면 모두). UE `DeleteUnusedLayers`(`L/Private/LandscapeEditLayers.cpp:1949`·`:7703–7773`)와 같다.
  - 병합 결과를 넣은 뒤(5.3절 6) 부르고, 뺀 평면 수를 돌려준다.
  - alpha 평면이 있는 edit layer weight 평면은 남긴다(쓰기의 빼기 규칙과 같은 까닭).
  - sink는 부르지 않는다. 읽는 값과 병합 결과가 바뀌지 않기 때문이다. 배치 필드(`weightmapLayerAllocations`)의 변경은 TN2의 Transaction 필드 단계가 기록한다.

**edit layer 조작**(UE 5.1절 8 대응). `TerrainTools`의 `TerrainEditLayerOps`가 한다(에디터 데이터 빌드만). Collapse·Duplicate·Clear가 병합과 편집 원천을 쓰므로 런타임 모듈이 아니라 Developer 모듈이다. 리플렉션 필드(`editLayers`·layer 속성·배치 필드)는 `EditObjects`(`Object/EditObjects.h` — 호출자가 `ObjectAccessContext`를 준다)로 바꿔 Transaction 기록기가 값 기록으로 남기고, 편집 원천은 sink로 기록한다(layer 항목 더하기·빼기 포함). 에디터는 조작마다 Transaction 하나로 감싼다:

| 조작 | 규칙 |
| --- | --- |
| Create(이름, 종류) | 상한(`maxNumberOfLayers` — 기본 8)에 이르면 거부. 이름은 유일하게(겹치면 번호를 붙임) |
| Delete | 마지막 layer·잠긴 layer는 못 지움(UE 이유 글 그대로) |
| Collapse | 고른 layer를 바로 아래 layer로 합침. 첫 layer·잠긴 layer·`SupportsBeingCollapsedAway`/`SupportsCollapsingTo`가 거짓인 쪽은 못 함 |
| Collapse All Layers | 보이는 layer를 모두 첫 layer로 합치고 숨은 layer 데이터는 버림 |
| Reorder | 끌어 순서 바꾸기(잠긴 layer는 끌지 못함) |
| Duplicate | UE 메뉴에 없다 — 8.5절 Resize 도구의 `DuplicateLayerAndMoveBrushes` 몫(아래 TN2d2 세부) |
| Clear | 대상별(높이·칠 layer 전부·칠 layer 하나) 지우기 |
| Rename·보이기·잠그기·alpha·빼기 표지 | 속성 변경(alpha 끌기는 5.4절) |
| Show Only Selected·Show All Layers | 보임 일괄 변경 |

spline이 필요한데 spline layer가 없으면 늘 만든다. `TerrainSettings::showDialogForAutomaticLayerCreation`(기본 참)이 참이면 넣을 자리를 고르는 끌기 대화상자를 띄운다(UE `GetOrCreateEditLayer` — `LE/Private/LandscapeEditorModule.cpp:680–695`, `SLandscapeLayerListDialog`가 `ReorderLayer`로 옮긴다).

**TN2d2 세부**(개정 42·43 — UE 5.8 근거: 조작 `ALandscape::CreateLayer`·`DeleteLayer`·`CollapseLayer`·`CollapseAllEditLayers`·`ReorderLayer`·`GenerateUniqueLayerName`·`IsLayerNameUnique`·`ShowOnlySelectedLayer`·`ShowAllLayers`·`ClearEditLayer`(`L/Private/LandscapeEditLayers.cpp:8871·8244·8318·8212·8954·8970·7984·8593·8609·8490–8591`), 메뉴 거부 규칙 `FLandscapeEditLayerCustomizationCommon`(`LE/Private/LandscapeEditorDetailCustomization_EditLayers.cpp:22–400`)·`FLandscapeEditorCustomNodeBuilder_Layers`(`…_EditLayersStack.cpp` — Create 591·626, Rename 432·513, 끌기 726–745), layer 잠금 `ULandscapeEditLayerBase::CanEditChange`(`L/Private/LandscapeEditLayer.cpp:295`)). 단계는 TN2d2a1(기반 — 끝, 3bc974b3a), TN2d2a2(Reorder·속성·Show Only·Show All·질의 함수·hook 출처 — 끝, f88c5a927), TN2d2a3(Create·Delete — TNR20 뒤), TN2d2b1(Clear — 개정 46), TN2d2b2(Collapse·Collapse All — 개정 51)다.

- **자리.** `TerrainTools/World/TerrainEditLayerOps.h`(에디터 데이터 빌드). 함수는 `World&`와 주인 `Terrain` handle을 받는다. 편집 원천을 쓰는 조작(Create·Delete·Collapse·Collapse All·Clear)은 `TerrainChangeSink&`도 받고, Create는 `TerrainSettings`(상한 — 호출자가 등록 설정에서 읽어 넘긴다)도 받는다(개정 45·46). 쓰기 출처는 늘 `Tool`이다(UE `ALandscape`·`ULandscapeEditLayerBase` API 대응 — 출처 인자는 없다, 개정 43). layer는 GUID로 가리킨다(UE는 번호 — Rocks는 Transaction 사이에도 바뀌지 않는 GUID, 번호는 `editLayers`에서 찾는다. 없는 GUID는 `NotFound`).
- **layer 잠금 hook.** `TerrainEditLayer::CanEdit`(UE `ULandscapeEditLayerBase::CanEditChange`)은 출처 `User`만 본다(개정 43). `locked`는 늘 참, 잠긴 layer의 다른 필드는 거짓, `heightAlpha`·`weightAlpha`는 `SupportsAlphaForTargetType`. UE `CanEditChange`는 속성 편집기만 부르고, API(`SetVisible`·`SetAlpha`·`ShowOnlySelectedLayer`·`ShowAllLayers`)와 스크립트 쓰기는 잠금을 보지 않는다. 메뉴만 아래 거부 규칙으로 막는다. 그래서 Inspector 편집만 hook이 막고, 조작 함수는 `Tool`로 써서 hook에 걸리지 않고 메뉴 거부 규칙을 스스로 본다. TN2b2b2 region 잠금이 `Tool`도 막는 것과 다르다: region 잠금은 주인과 값이 같아야 하는 데이터 일관성이고, layer 잠금은 사용자 의도 표시다.
- **기록.** 리플렉션 필드(`editLayers`·layer 속성)는 `EditObjects`로 바꾼다. 기록기가 값 기록으로 남긴다. `editLayers`는 `ObjectRefArray`라 `CaptureUndoValue`가 `Unsupported`이고, 기록기가 `CaptureUndoReferences`와 A2 참조 기록 고정으로 남긴다(Strata 17장 ST4c3b). `editLayers` 원소 더하기·빼기는 `PathInsertElement`·`PathRemoveElement`(`EditObjects` 쓰기 콜백 안 — `EditField`의 경로 쓰기와 같은 자리)다. 자리 바꾸기는 원소 쓰기 연쇄(`PathWrite` → `SetReferenceAt` — 할당 없음)다. layer 객체의 생성·삭제는 sink의 구조 함수로 한다(아래 "layer 객체 수명"). 편집 원천은 sink로 기록한다. 에디터는 조작마다 Transaction 하나로 감싼다(TN6 — 함수는 열린 Transaction 안이라고 본다).
- **바꾸기 전 확인과 실패.** 조작은 무엇이든 바꾸기 전에 거부 검사, 입력 검사, 대상 객체의 `CanEditTargets`(origin `Tool` — 다른 형 hook의 거부는 `Unsupported`), 편집 진입(`ObjectRegistry::CheckEditEntry` — 진행 중 `InteractiveEdit`·열린 편집이면 `Busy`)을 본다. 그래서 흔한 실패는 아무것도 바꾸기 전에 난다. 그 뒤의 실패(할당·sink·`EditObjects`)는 함수가 자기가 바꾼 것을 거꾸로 되돌리고 그 오류를 돌려준다. 이미 sink에 들어간 기록은 Transaction에 남으므로 **호출자(TN6)는 조작이 실패하면 그 Transaction을 Cancel한다**(`StructuralEdits.h` 사용 예와 같은 명령 계층 규칙). 항목 기록은 멱등이라 Cancel이 되돌려도 결과가 같다.
  - 이미 그 값이라 쓰지 않는 조작(빼기 표지가 이미 그 상태, layer가 없는 Show All)도 편집 진입은 본다. `EditObjects`가 같은 값을 거르기 전에 진입을 보는 것과 같게 한다(개정 45).
  - 되돌리기(개정 45). Reorder 원소 쓰기 연쇄가 중간에 실패하면 쓴 자리를 원래 handle로 거꾸로 다시 쓰고 `NotWritten`으로 알린다. Show Only·Show All이 일부 layer만 쓰고 실패하면, 쓴 layer의 보임을 원래 값으로 돌리는 `EditObjects`를 한 번 더 부른다. 되돌리기도 실패하면 Error를 남기고 첫 오류를 돌려준다. 남은 것은 호출자 Cancel이 되돌린다.
  - 불변식 위반은 Error와 그 오류다(개정 45). `editLayers`의 null 항목은 `InvalidArgument`, 사라진 handle·다른 형 항목은 읽기 오류(`StaleHandle`·`TypeMismatch`)다. 생성 스키마에서 필드 id를 못 찾으면 `InvalidArgument`다. 병합 예약 실패는 원인(subsystem 없음, 예약 오류)을 적은 Error다.
- **거부.** UE 메뉴의 거부 규칙을 함수 안에서 다시 본다. 메뉴 상태는 질의 함수로 미리 묻는다: `CanCreateTerrainEditLayer`·`CanDeleteTerrainEditLayer`·`CanReorderTerrainEditLayer`·`CanRenameTerrainEditLayer`(새 이름 포함 — UE 입력 중 검사 `CanRenameLayerTo`)·`CanSetTerrainEditLayerVisibility`·`CanSetTerrainEditLayerAlpha`(대상 종류)·`CanCollapseTerrainEditLayer`·`CanCollapseAllTerrainEditLayers`. 질의 함수는 `TerrainEditLayerRefusal` 값만 낸다(로그 없음). 조작 함수는 거부면 `InvalidArgument`와 Warning 하나(이유 글 — 포맷 인자를 채운 영어)다. UI 글은 TN6에서 Loc 키로 만든다. 이유 글은 UE 원문이되 UE 이름은 Rocks 이름으로 바꾼다(landscape → terrain, Blueprint Brush → script brush, "landscape project settings : MaxNumberOfLayers" → "terrain settings : maxNumberOfLayers"). UE에 글이 없는 Rocks 거부는 (Rocks)로 적는다. 검사 순서는 표의 순서다.

| 조작 | 거부 값 | 이유 글 |
| --- | --- | --- |
| Create | `MaxLayersReached`(`editLayers` 수 ≥ `maxNumberOfLayers` — UE `IsMaxLayersReached`) | "Currently disabled as the max number of layers has been reached. This can be adjusted in the terrain settings : maxNumberOfLayers" |
| Create | `SingleLayerKindExists`(종류의 `SupportsMultiple` 거짓이고 그 종류 layer가 있음 — IsA, UE `GetLayersOfTypeConst`는 `IsChildOf`) | "Cannot create layer of type {0} : {1} layer(s) of this type already exist(s) and only 1 is allowed"(UE 복수 형식 그대로 — 1이면 "1 layer of this type already exists") |
| Delete | `LastLayer` | "The last layer cannot be deleted" |
| Delete | `Locked` | "Cannot delete a locked edit layer" |
| Reorder | `Locked`(옮기는 layer — UE 끌기는 잠긴 layer에서 시작하지 않는다, 내려놓는 자리는 보지 않는다) | (Rocks) "Cannot reorder a locked edit layer" |
| Rename | `Locked` | "Cannot rename a locked edit layer" |
| Rename | `NameExists`(UE `IsLayerNameUnique` — 자기 자신도 센다, Name 비교라 대소문자 무시) | "This edit layer name already exists" |
| 보이기 | `Locked` | "Cannot change the visibility of a locked edit layer" |
| alpha | `AlphaUnsupported`(그 대상 종류의 `SupportsAlphaForTargetType` 거짓 — UE는 잠금보다 먼저 본다) | "Cannot change alpha : the type of layer {0} ({1}) doesn't support alpha"(이름, 종류 — 종류는 형 조각 — 도구 이름 또는 C++ 이름의 마지막 조각, 개정 50. UE는 클래스 표시 이름이고, UI 글은 TN6 Loc가 표시 이름으로 만든다. Rocks 로그 결정, 개정 45) |
| alpha | `Locked` | "Cannot change the alpha of a locked edit layer" |
| Collapse(i → i−1) | `NotEnoughLayers`(layer 하나 이하) | "Not enough layers to do collapse" |
| Collapse | `FirstLayer`(i = 0) | "Cannot collapse the first layer" |
| Collapse | `CannotCollapseTo`(i의 `SupportsCollapsingTo` 거짓) | "Cannot collapse layer '{0}' onto layer '{1}'. The type of layer '{0}' ({2}) doesn't support collapsing to another one" |
| Collapse | `CannotBeCollapsedAway`(i−1의 `SupportsBeingCollapsedAway` 거짓) | "Cannot collapse layer '{0}' onto layer '{1}'. The type of layer '{1}' ({2}) doesn't support being collapsed away" |
| Collapse | `TopLocked`(i 잠김) | "Cannot collapse layer '{0}' onto layer '{1}'. Layer '{0}' will be deleted in the operation but it is currently locked" |
| Collapse | `BottomLocked`(i−1 잠김) | "Cannot collapse layer '{0}' onto layer '{1}'. Destination layer '{1}' is currently locked" |
| Collapse | brush 검사(UE `Brushes.Num() > 0` — 두 글)는 TN15 brush가 생길 때 더한다 | "Cannot collapse layer '{0}' onto layer '{1}'. Layer '{0}' contains brush(es)" |
| Collapse All | `NotEnoughLayers` | "Not enough layers to do collapse" |
| Collapse All | `CannotBeCollapsedAway`(0번) | "Cannot collapse all layers onto layer '{0}'. The type of layer '{1}' doesn't support being collapsed away"(이름, 종류) |
| Collapse All | `Locked`(잠긴 layer가 있음) | "Cannot collapse all layers. '{NameList}' is(are) included in the collapse but is(are) locked."(이름 목록은 ", "로 잇는다) |

  - 잠그기·빼기 표지·Show Only Selected·Show All은 거부가 없다(UE와 같다 — 빼기 표지 체크 칸 `OnLayersSubstractiveBlendChanged`(`LE/Private/LandscapeEditorDetailCustomization_TargetLayers.cpp:2463`)도 잠금을 보지 않는다). Reorder의 도구 조건(UE `DoesCurrentToolAffectEditLayers`)은 메뉴(TN6) 몫이다.
  - 거부 값이 없는 입력 오류는 `InvalidArgument`와 Error 로그다(계약 위반): 종류가 구체 `TerrainEditLayer` 하위가 아님, alpha가 범위 밖·유한하지 않음(`Validate`와 같다 — UE API는 자르지만 Rocks는 자르지 않는다, Rocks 결정), Reorder의 같은 자리·범위 밖 자리(UE `ReorderLayer`는 거짓). Rename의 None 이름은 UE처럼 받는다(UE `SetName`이 막지 않는다).
- **layer 객체 수명**(개정 43 — TNR20). 레벨 저장은 Actor 아래 Inner를 모두 모은다(`World/Private/LevelSaveChecks.cpp:148` `CollectInners`). 그래서 `editLayers`에서 떼어 기록 고정으로만 사는 layer(Delete 뒤, Create를 undo한 뒤)가 저장되어 다시 열면 고아로 돌아온다. UE는 참조로 닿는 객체만 export로 모아 저장하지 않는다. 그래서 Create·Delete는 layer 객체를 Strata의 기록되는 하위 객체 생성·삭제(TNR20 — `NewSubobjectRecorded`·`DestroySubobjectsRecorded` 모양으로 요청, Component의 `AddComponentRecorded`·`DestroyComponentsRecorded`와 같은 같은-handle 되살리기)로 만들고 없앤다(Strata SO1로 접수 — 40장 개정 19, ea6d9dc1b). `TerrainTools`는 EditorBackend에 의존하지 않으므로 sink에 구조 함수 둘(만들기·없애기)을 둔다. 에디터 sink(TN2d4)는 TNR20 진입점을 부르고, 기록하지 않는 sink는 `NewObject`·파괴를 직접 한다. TNR20은 Strata SO1(ee0a994d4 — 40.13절)로 끝났다. 구조 함수와 순서는 아래 TN2d2a3 세부다(개정 48).
- **layer 항목 기록.** `TerrainChangeSink::RecordLayerEntry(const TerrainLayerEntryRecord&)`(TN2d2a1). 기록: component handle, `layerGuid`, 종류(`Added`·`Removed`), 자리(`layers` 번호 — 되돌릴 때 같은 자리), `Removed`면 뺀 항목 전체(`removed`), `Added`면 넣은 항목 전체 또는 null(`added` — null은 중립 항목, 개정 46). 둘 다 `const TerrainEditLayerData*`이고 호출 동안만 유효하다(sink가 복사). 바꾸기 전에 component마다 부르고 모두 성공해야 바꾼다(사각형 기록과 같은 규칙 — 실패하면 그 오류이고 아무 component도 바꾸지 않는다). 적용은 멱등이다(TN2d4 `TerrainRectChangeStep`):
  - `Added`: undo는 그 항목이 있으면 뺀다. redo는 없으면 기록한 자리에 넣을 항목을 넣는다: 기록의 `added`(넣은 항목 전체 — Clear·Collapse의 바꿔 넣기, 개정 46)의 사본, `added`가 null이면 중립 항목(높이 32768·평면 없음 — Create).
  - `Removed`: undo는 없으면 기록한 자리에 담은 항목을 넣는다. redo는 있으면 뺀다.
  - 한 단계 안의 기록(사각형 기록과 섞인 것 포함 — TN2d2b Collapse = 쓰기 + Delete)은 undo가 뒤에서부터, redo가 앞에서부터 적용한다.
  - 기록하지 않는 sink(`TerrainDiscardChangeSink`)는 Success다. component 편집 원천 항목 빼기 `TryRemoveLayer`·자리 넣기 `TryInsertLayer`·자리 찾기 `FindLayerIndex`는 TN2d2a1에 있다.
- **component 순회.** Create·Delete는 TN2d1처럼 `PruneGone` → `TerrainInfo::ComponentsInRowMajorOrder` → Borrow로 주인·region component를 모두 돈다. 바꾸기 전에 모두 검사한다: 편집 원천이 없는 component는 `InvalidArgument`와 Error(2.7절 TN2d1 규칙), Delete할 GUID 항목이 없거나 Create할 GUID 항목이 이미 있는 component(모든 component가 모든 layer를 가진다는 불변식 위반)도 `InvalidArgument`와 Error다.
- **Create(종류, 이름)** → 새 GUID(TN2d2a3):
  1. 거부·입력·진입 검사.
  2. 이름은 UE `GenerateUniqueLayerName`: 이름이 None이 아니고 같은 이름이 없으면 그대로, 아니면 base(None이면 "Layer")에 1부터 번호를 구분자 없이 붙인 첫 빈 이름("Layer1"·"Layer2"…, Name 비교라 대소문자 무시). 메뉴(TN6)는 종류의 `DefaultName()`을 넘긴다(spline은 "Splines").
  3. 주인 아래에 sink 구조 함수로 객체를 만든다. 객체 이름은 `<형 조각>_<n>`(n은 0부터 `IsNameTaken`이 거짓인 첫 수 — 아래 TN2d2a3 세부). `guid`는 새 GUID, `name`은 2의 이름이다. 새 객체의 첫 값은 편집 밖 직접 쓰기다(아직 어디에도 이어지지 않았다 — UE도 생성 뒤 `SetName`).
  4. component마다 sink 기록(`Added`) 뒤 항목을 넣는다(중립 — 높이 32768·평면 없음). 중간 실패(sink·`OutOfMemory`)면 이번에 넣은 항목을 빼고 객체를 없앤 뒤 그 오류다(5.5절 평면 만들기 규칙과 같다).
  5. `EditObjects`(주인, 항목 `editLayers`)로 끝에 넣는다(맨 위 — UE `Emplace`).
  6. 실패 되돌림은 거꾸로(항목 빼기 → 객체 없애기)다.
  7. 병합 예약은 없다(새 layer는 결과를 바꾸지 않는다 — Rocks 최적화, UE는 `RequestLayersInitialization`). spline layer를 만들면 spline layer 갱신을 요청한다(UE `RequestSplineLayerUpdate` — `OnLayerCreatedInternal` `LandscapeEditLayers.cpp:8929–8930`, 이미 spline이 있을 때 래스터한다). 요청 함수는 TN10(6.2절 "갱신")이 만들고 그때 Create에 건다.
- **Delete(guid)**(TN2d2a3): 거부·입력·진입 검사 → 기록 크기 셈(component 수 × 항목 byte) → component마다 sink 기록(`Removed` — 항목 전체) → 기록이 모두 성공하면 셈이 sink 예산 `TerrainChangeSink::SnapshotBudgetBytes()`(에디터 sink는 `TransactionLimits::maxSnapshotBytes`)를 넘을 때 Warning(5.7절, 큰 Clear·가져오기와 같다 — 개정 47) → `EditObjects`로 `editLayers`에서 뺀다 → 항목 빼기 → sink 구조 함수로 layer 객체를 없앤다 → 전체 병합 예약(높이·weight). 실패 되돌림은 거꾸로다. 선택 layer 번호는 편집 모드(TN6) 몫이다.
- **TN2d2a3 세부**(개정 48 — UE `ALandscape::CreateLayer`·`OnLayerCreatedInternal`·`GenerateUniqueLayerName`·`DeleteLayer`(`L/Private/LandscapeEditLayers.cpp:8871·8899·8970·8244`), Strata SO1(ee0a994d4 — 40.13절)):
  - 함수. `CanCreateTerrainEditLayer(World&, terrain, TypeId kind, const TerrainSettings&)`(거부 값만 — 로그 없음), `CreateTerrainEditLayer(World&, terrain, TypeId kind, Name name, const TerrainSettings&, TerrainChangeSink&)` → 새 layer GUID, `DeleteTerrainEditLayer(World&, terrain, guid, TerrainChangeSink&)` → `Result<void>`(늘 바뀐다). Delete 질의(`CanDeleteTerrainEditLayer`)는 TN2d2a2에 있다.
  - **sink 구조 함수.** `TerrainChangeSink`의 가상 함수 둘이고 기본 구현은 기록하지 않는다(`TerrainTools` `Private/Edit/TerrainChangeSink.cpp`):
    - `CreateSubobject(World&, ObjectHandle outer, TypeId type, StringView name)` → `Result<ObjectHandle>`. 기본은 World Registry 생성(`ConstructionContext::Create` + `CreateDeclaredSubobjects` + `Commit` — 형이 선언한 subobject도 같은 생성에서 만든다. Strata SO1 리뷰 반영 bf1570e9b의 `NewSubobjectRecorded`와 같은 결과, 개정 49). 에디터 sink(TN2d4)는 `NewSubobjectRecorded`다. 돌려준 handle은 강한 참조로 쥐지 않는다(World Registry에서 Outer는 Inner를 살리지 않는다). 조작이 같은 게임 스레드 안에서 바로 `editLayers`에 잇거나 없앤다.
    - `DestroySubobjects(World&, Span<const ObjectHandle>)` → `Result<void>`. 기본은 객체마다 `ObjectRegistry::Discard`다(이름이 바로 풀리고 `CollectInners`·이름 찾기에서 빠진다 — SO1의 기록 삭제와 같은 결과). 에디터 sink는 `DestroySubobjectsRecorded`다.
    - 실패는 그 오류이고 조작이 원인을 적은 Error를 남긴다.
    - 없애기는 component Borrow를 놓은 뒤에 부른다(Create 되돌림도 편집 원천 묶음을 닫은 뒤 — Strata `DestroySubobjectsRecorded`는 GC 안전 지점이 아니면 `Busy`다, 개정 50).
  - **종류 입력.** `kind`는 등록된 형이고 `TerrainEditLayer` 파생(IsA)이며 추상(`TypeFlags::Abstract`)이 아니어야 한다. 아니면 입력 오류(Error·`InvalidArgument` — 조작)이고, 질의는 같은 경우 로그 없이 `InvalidArgument`다. UE의 null 클래스 → 표준 layer 대체는 두지 않는다(호출자가 늘 종류를 준다 — 조용한 대체 금지).
  - **`SingleLayerKindExists`.** UE는 종류의 기본 객체(CDO)에 `SupportsMultiple`을 묻는다. Rocks 형에는 기본 객체가 없으므로 그 종류(IsA)인 기존 layer 첫 개에 묻는다. 그런 layer가 없으면 거부할 일이 없다. 값은 형마다 고정이라 지금 종류(표준·spline — 끝 형)에서 UE와 결과가 같다. 종류를 더 파생해 값을 바꾸는 형이 생기면 그 파생 layer의 값이 된다(Rocks 한계 — 그런 형이 생길 때 형 정보로 옮긴다). 이유 글의 {0}은 형 조각(`TerrainSplineLayer` — 아래 객체 이름과 같은 조각, 개정 50), {1}은 그 종류 layer 수다.
  - **Create 순서.** 목록 읽기 → 종류 입력 → 거부(`MaxLayersReached` → `SingleLayerKindExists`) → 편집 진입(`CheckEditEntry` — `Busy`) → 주인 `CanEditTargets`(`editLayers`, 출처 `Tool` — 거부는 `Unsupported`) → 편집 원천 묶음 열기(`TerrainWorldEdit::Open` — 주인·region component 모두, 편집 원천 없음·불변식 위반은 Error) → 이름 → 객체 만들기 → 첫 값 → 항목 기록·넣기 → `editLayers` 끝에 넣기. 앞 넷의 실패는 아무것도 바꾸기 전이다.
    - 이름: UE `GenerateUniqueLayerName` 그대로다. `name`이 None이 아니고 같은 이름(Name 비교 — 대소문자 무시)인 layer가 없으면 그대로 쓴다. 아니면 base(None이면 "Layer", 아니면 `name`의 글)에 1부터 번호를 구분자 없이 붙여 처음 비는 이름이다("Layer"·"Layer1"이 있으면 "Layer2"). 새 이름은 World Registry 이름 pool에 넣는다. pool이 없는 Registry는 새 이름을 만들 수 없어 Error·`NotReady`다.
    - 객체 이름: `<형 조각>_<n>`이다. 형 조각은 도구 이름, 없으면 C++ 이름이고 한정 이름(`rocks::TerrainSplineLayer`)·Sparks 이름(`A.B`)은 마지막 조각이다. 이름이 `MaxNameComponentBytes`(64)를 넘지 않게 형 조각을 자른다(`World::ComposeComponentName` — Component 이름과 같은 규칙, 개정 49). n은 0부터 주인 아래 `IsNameTaken`이 거짓인 첫 수다(UE `MakeUniqueObjectName`의 클래스 이름·번호). UE와 `World::ComposeComponentName`은 클래스별로 올라가기만 하는 번호를 쓰지만, layer는 처음 비는 수를 쓴다(Rocks 결정, 개정 50 — 번호 칸 상태를 두지 않는다. `Discard`로 풀린 이름을 다시 써도 되돌리기는 거꾸로 순서라 되살릴 이름과 겹치지 않는다: 지운 뒤 같은 이름으로 만든 layer는 지우기를 되돌리기 전에 먼저 되돌려진다).
    - 실패 로그: 묶음 열기 실패는 `TerrainWorldEdit::Open`이 component·layer 원인 Error를 남기고 조작이 무엇을 하다 실패했는지 Error를 하나 더 남긴다(둘 — Clear와 같다, 개정 50). 목록 확보·항목 준비·이름 짓기·종류 읽기 실패도 원인 Error다.
    - 이름 후보 찾기는 이름 pool `TryFind`로 한다. pool에 없는 글이면 어느 layer도 그 이름이 아니므로 고른 이름만 intern한다(후보마다 pool을 늘리지 않는다 — 개정 49).
    - 첫 값: `guid`는 새 GUID(`TryNewGuid`), `name`은 위 이름이다. 새 객체에는 편집 밖에서 직접 쓴다(아직 어디에도 이어지지 않았다 — UE도 `NewObject` 뒤 `SetName`). 에디터 sink의 기록 생성은 undo 때 스냅샷을 찍으므로 redo가 이 값으로 되살린다.
    - 항목: 중립 항목(높이 32768·평면 없음)을 component마다 먼저 만들고, 각 component `layers`의 자리 하나를 미리 잡는다(용량만 바뀐다 — 넣기가 할당하지 않는다, 개정 49). 그다음 component마다 sink에 `Added`(자리 = 그 component의 항목 수 — 끝, `added` null = 중립)를 기록하고, 모두 성공하면 항목을 끝에 넣는다. 넣기 중간 실패면 이번에 넣은 항목을 빼고 객체를 없앤 뒤 그 오류다(자리를 미리 잡아 나지 않지만 둔다).
    - `editLayers` 끝에 넣기는 `EditObjects`(주인, 항목 `editLayers` — 쓰기 콜백 `PathInsertElement`, 값은 새 layer 참조) 한 번이다(맨 위 — UE `Emplace`). 실패하면 넣은 항목을 빼고 `DestroySubobjects`로 객체를 없앤 뒤 그 오류다. 되돌리기도 실패하면 Error를 남기고 첫 오류다(남은 것은 호출자 Cancel이 되돌린다 — 기록은 멱등).
    - 병합 예약은 없다(새 layer는 중립이라 결과를 바꾸지 않는다). spline layer 갱신 요청은 TN10이 건다.
  - **Delete 순서.** 목록 읽기 → 거부(`LastLayer` → `Locked`) → 편집 진입 → 주인 `CanEditTargets` → 묶음 열기 → component마다 그 GUID 항목 찾기(없으면 불변식 위반 Error·`InvalidArgument`) → 기록 byte 셈 → component마다 `Removed`(항목 전체) 기록 → 예산 Warning(기록이 모두 성공한 뒤) → `EditObjects`로 `editLayers`에서 빼기(`PathRemoveElement`) → 항목 빼기 → `DestroySubobjects`로 layer 객체 없애기 → 전체 병합 예약(높이·weight — UE `RequestLayersContentUpdateForceAll`).
    - 객체 없애기는 `editLayers`에서 뺀 뒤라 부분 트리 밖에서 그 layer를 가리키는 강한 참조가 없다(Strata `DestroySubobjectsRecorded`는 열린 Transaction 없이 그런 참조가 있으면 `Unsupported` — SO1 리뷰 반영 bf1570e9b).
    - 항목 빼기는 할당이 없어 실패하지 않으므로 `editLayers` 빼기 뒤에 한다. 그래서 `EditObjects`가 실패하면 아무것도 바뀌지 않는다(받은 `Removed` 기록은 항목이 그대로라 되돌려도 결과가 같다).
    - 객체 없애기가 실패하면(`Busy` 등) 목록·항목은 이미 바뀌었다. Error와 그 오류이고 호출자 Cancel이 되돌린다. 병합 예약 실패도 같다(공통 규칙).
    - 선택 layer 번호 옮기기(UE `SetSelectedEditLayerIndex`)는 편집 모드(TN6) 몫이다.
  - **기록 순서와 되돌리기.** Create는 객체 만들기(구조) → 항목 `Added` → `editLayers` 값 기록 순이고, undo는 거꾸로(목록 → 항목 → 객체)다. Delete는 항목 `Removed` → `editLayers` 값 기록 → 객체 없애기(구조) 순이고, undo는 객체를 같은 handle로 되살린 뒤 목록·항목을 되돌린다. 저장 집합에 떼어 낸 layer가 남지 않는 것(Create undo 뒤·Delete 뒤)은 에디터 sink가 SO1 진입점을 쓰는 TN2d4 시험이 본다. 기록하지 않는 sink 시험은 `Discard`된 객체가 `CollectInners`에 없음을 본다.
- **Reorder(guid, 새 자리)**(TN2d2a2): 거부(`Locked`)·입력·진입 검사 → `EditObjects` 한 번(옛 자리와 새 자리 사이 원소를 한 칸씩 밀고 새 자리에 그 layer를 쓰는 원소 쓰기 연쇄) → 전체 병합 예약. 편집 원천은 그대로다(GUID로 잇는다).
- **속성**(TN2d2a2): Rename·보이기·잠그기·alpha(대상 종류)·빼기 표지(칠 layer info 하나 — 정렬 자리에 넣기·빼기)는 그 layer의 `EditObjects` 한 번이다. 이미 그 값이면 쓰지 않고 변화 없는 Success다(differs). Show Only Selected(고른 layer만 보이고 나머지 숨김)·Show All은 모든 layer를 대상으로 한 `EditObjects` 한 번이고 바뀌는 layer만 쓴다. **잠긴 layer도 바꾼다**(UE `ShowOnlySelectedLayer`·`ShowAllLayers`는 잠금을 보지 않는다 — 개정 43). alpha 끌기(Interactive)는 5.4절이고 함수는 Committed만 한다. Visibility 대상 alpha는 쓸 필드가 없다(UE 기반 클래스도 Heightmap·Weightmap만 지원). 그 대상을 지원한다고 답하는 형이 생기면 Error와 `Unsupported`다(조용히 weight alpha에 쓰지 않는다 — 개정 45).
- **병합 예약.** 주인 `terrainGuid`로 `TerrainWorldSubsystem::RequestFullMerge`(Heightmap·Weightmap)다. 보이기·alpha·빼기 표지·Show Only·Show All·Reorder·Delete가 예약하고, 쓴 값이 없으면 예약하지 않는다. Rename·잠그기는 예약하지 않는다(UE는 `OnEditLayerDataChanged`로 전체 갱신을 요청하지만 결과가 같다 — Rocks 최적화). TN2d4c 병합 처리기가 편집 관찰자 예약을 더해도 조작 함수의 직접 예약은 둔다(예약 표는 표지 OR라 두 번은 무해하고, 관찰자가 없는 commandlet 경로도 덮는다).
- **TN2d2b1 Clear**(개정 46 — UE `ALandscape::ClearEditLayer`·`ClearPaintLayer`(`L/Private/LandscapeEditLayers.cpp:8445–8592`), `ULandscapeComponent::DeleteLayerInternal`(`L/Private/LandscapeEditInterface.cpp:1482`), 메뉴 `ClearEditLayerData`·`CanClearEditLayerData`(`LE/Private/LandscapeEditorDetailCustomization_EditLayers.cpp:610–664`), 칠 layer 목록 메뉴 `OnClearLayer`·`CanClearLayer`(`…_TargetLayers.cpp:2136·2170`), 편집 가능 판정 `FEdModeLandscape::CanEditLayer`·`CanEditTargetLayer`(`LE/Private/LandscapeEdMode.cpp:4264·4327`)):
  - 함수. `ClearTerrainEditLayer(World&, terrain, guid, TerrainEditLayerClearTargets, TerrainChangeSink&)`(UE `ClearEditLayer` — 대상 표지 `Heightmap`·`Weightmap`·`Visibility`의 조합, 지형 전체 component). UE의 `InComponents` 부분 지우기는 부르는 곳(TN8 도구)이 생길 때 더한다. `ClearTerrainEditLayerPaintLayer(World&, terrain, guid, const AssetId& layerInfo, TerrainChangeSink&)`(UE `ClearPaintLayer`). 질의는 `CanClearTerrainEditLayer(World&, terrain, guid)`(UE `CanEditLayer` — 대상 표지와 무관)와 `CanClearTerrainEditLayerPaintLayer(…, layerInfo)`(UE `CanEditTargetLayer`)다. `TerrainEditLayerClearTargets`는 표지 형이다(`TerrainTools/World` — 한 형 한 헤더, `|`·`HasTerrainEditLayerClearTarget`).
  - 거부(이 순서, UE `CanEditLayer`·`CanEditTargetLayer` 글 — Rocks 이름):

    | 거부 값 | 조건 | 이유 글 |
    |---|---|---|
    | `Hidden` | layer가 숨김 | "Painting or sculpting in a hidden layer is not allowed." |
    | `Locked` | layer가 잠김 | "This layer is locked. You must unlock it before you can work on this layer." |
    | `ReservedForSplines` | spline layer(`TerrainSplineLayer` — UE는 현재 도구가 spline 도구가 아닐 때 본다. Clear 메뉴는 edit layer를 다루는 도구에서만 보이므로 늘 본다) | "This layer is reserved for terrain splines." |
    | `EditingUnsupported` | `SupportsEditingTools` 거짓 | "This layer's type ({0}) doesn't support direct editing."(종류 — 형 조각, 개정 45·50 결정과 같다) |
    | `NoLayerInfo`(칠 layer 하나만) | null `layerInfo` | "This layer has no layer info assigned yet. You must create or assign a layer info before you can paint this layer." |

    빈 대상 표지는 입력 오류(Error·`InvalidArgument`)다. UE의 `Invalid` 글("No target layer data to clear for this edit layer.")은 메뉴에 고를 대상이 없을 때라 함수 입력이 아니다. 거부는 TN2d2a2와 같이 Warning 하나와 `InvalidArgument`다.
  - 지운 항목. component마다 그 layer 항목을 `TryClone`한 뒤 고친다. Heightmap은 높이를 모두 32768(UE `GetTexHeight(0)`)로 한다. height alpha 평면은 그대로다(Additive layer는 평면이 없다. UE가 alpha 최대·표지 없음으로 채우는 비Additive layer는 spline·절차 layer뿐이라 거부에 걸린다. TN10 spline 래스터가 spline layer를 지울 때 그 경로를 정한다). Weightmap은 구멍 layer(`EngineTerrainHoleLayerId`)가 아닌 weight 평면을 alpha 평면과 함께 뺀다(UE `DeleteLayerAllocation` — 다른 layer 보정 없음, 병합이 정규화한다). Visibility는 구멍 layer 평면만 뺀다. 칠 layer 하나는 그 `layerInfo` 평면만 뺀다(구멍 layer도 받는다). layer 객체의 빼기 표지(`subtractiveLayers`)는 그대로다(UE `WeightmapLayerAllocationBlend`도 남는다).
  - 바꿔 넣기. 지운 항목이 원래와 같은 component(이미 지워짐)는 건너뛴다. 모두 같으면 변화 없는 `Success(false)`이고 예약이 없다(편집 진입은 본다 — 개정 45). 지운 항목은 기록 전에 모두 만들어 둔다(할당 실패면 아무것도 바꾸지 않는다). 바뀌는 component마다 두 항목 byte를 더해 둔다. 그 합이 sink 예산을 넘으면 기록이 모두 성공한 뒤(바꾸기 전) Warning이다(Delete와 같다 — 개정 47, 기록이 실패해 아무것도 바꾸지 않은 조작에는 Warning을 남기지 않는다). 예산은 sink가 알려 준다: `TerrainChangeSink::SnapshotBudgetBytes()`(개정 46 — `TerrainTools`는 EditorBackend의 `TransactionLimits`를 볼 수 없다. 에디터 sink(TN2d4)는 `TransactionLimits::maxSnapshotBytes`를 돌려주고, 기록하지 않는 sink의 기본값은 한없음이다). 그다음 바뀌는 component마다 sink에 `Removed`(원래 항목)와 `Added`(`added` = 지운 항목)를 같은 자리로 기록한다. 기록이 모두 성공해야 바꾼다(중간 실패는 그 오류이고 아무 component도 바꾸지 않는다). 바꾸기는 항목 내용 맞바꾸기라 할당이 없다. undo는 뒤에서부터(`Added` 빼기 → `Removed` 넣기), redo는 앞에서부터(`Removed` 빼기 → `Added` 넣기)라 한 쌍이 원래 항목과 지운 항목을 오간다.
  - 병합 예약. Clear는 전체(높이·weight — UE `Update_All`), 칠 layer 하나는 weight만(UE `Update_Weightmap_All`)이다. 칠 layer 사용 표 갱신(UE `RequestUpdateLayerUsageInformation`)과 확인 대화상자는 메뉴(TN6) 몫이다.
  - component 순회와 불변식 검사는 Create·Delete와 같다(위 "component 순회").
- **TN2d2b2 세부**(개정 51 — UE `ALandscape::CollapseLayer`(`L/Private/LandscapeEditLayers.cpp:8318`)·`CollapseAllEditLayers`(8212)·`DeleteLayer`(8244)·`CopyDataToEditLayer`(1402)·`ULandscapeComponent::CopyComponentDataToEditLayer`(`L/Private/Landscape.cpp:2782`)·`ALandscapeProxy::DeleteUnusedLayers`(`LandscapeEditLayers.cpp:7755`), 선택 렌더 `GetEditLayerRendererStatesEnableOverride`(2439)·`PerformSelectiveRenderEditLayersHeightmapsCPU`·`…WeightmapsCPU`(4752·6207), weight 읽기 `BlitWeightChannelsToUint8`(`L/Private/LandscapeUtilsPrivate.cpp:171`), 칠 쓰기 `FLandscapeEditDataInterface::SetAlphaData`(`L/Private/LandscapeEditInterface.cpp:2106–2375`), 메뉴 `CanCollapseLayer`·`CollapseLayer`·`CanCollapseAllLayers`·`CollapseAllEditLayers`(`LE/Private/LandscapeEditorDetailCustomization_EditLayers.cpp:70–240`)). 끝이 Delete라 TN2d2a3 뒤다:
  - 함수. `CollapseTerrainEditLayer(World&, terrain, guid, TerrainPaintLayerSource&, TerrainChangeSink&)`(guid layer i를 i−1로)와 `CollapseAllTerrainEditLayers(World&, terrain, TerrainPaintLayerSource&, TerrainChangeSink&)`이고 `Result<void>`다(늘 바뀐다). 칠 layer 섞기 값은 병합이 칠 layer 묶음 섞기·구멍을 다르게 섞어서 받는다(병합 처리 TN2d1과 같은 원천). 질의 `CanCollapseTerrainEditLayer`·`CanCollapseAllTerrainEditLayers`는 TN2d2a2에 있다. 거부는 위 표의 순서·이유 글이다. Collapse All 잠김 글은 잠긴 layer가 하나면 "is … is", 둘 이상이면 "are … are"다(UE plural 그대로).
  - **Collapse 결과 항목**(component마다 — UE 선택 렌더 뒤 `SetHeightData`·`SetAlphaData`):
    - 섞는 layer는 i−1과 i 둘뿐이고 둘 다 보이게 켠다(UE `ActiveEditLayers` — 숨긴 layer도 켜고 다른 layer는 끈다). 나머지는 병합과 같다: 각 layer의 alpha·높이 섞기 방식·빼기 표지·weight alpha를 그대로 쓰고 alpha 0 layer는 섞지 않는다(5.3절). 첫 값은 높이 32768·weight 0이다.
    - 높이. 두 layer `TerrainMerge::MergeHeights` 결과를 i−1 높이로 쓴다. i−1의 height alpha 평면은 그대로다(UE `SetHeightData`는 높이만 쓴다).
    - weight 값. 칠 layer 목록은 두 항목 weight 평면 `layerInfo`의 합집합이고 순서는 병합 처리와 같다(info 칠 layer 표 순, 표에 없으면 AssetId 순). UE는 지형의 모든 대상 layer(`GetTargetLayerNames(true)` — 구멍 포함)를 렌더한다. 두 layer에 평면이 없는 칠 layer는 값이 0이라 쓰지 않으므로 결과가 같다. 각 값은 최종 정규화(`FinalWeightBlending` 칠 layer끼리 합으로 나누기 — 5.3절 3)까지 한 뒤 16 bit로 묶은 값이다(개정 53 정정 — UE 선택 렌더 `PerformSelectiveRenderEditLayersWeightmapsCPU`(`L/Private/LandscapeEditLayers.cpp:6207–6231`)도 `PrepareEditLayersMergeRenderContext`(`:3707–3729`)가 FinalWeightBlending 칠 layer가 있으면 `ULandscapeWeightmapWeightBlendedLayersRenderer`를 붙이고, 이 렌더러는 enable override를 받지 않는다. 읽기는 묶음이 끝난 뒤 `SignalBatchMergeGroupDone` — `LandscapeEditLayerMergeRenderContext.cpp:1168–1177`). 이것을 UE `BlitWeightChannelsToUint8`처럼 `w · 255 / 65535`(내림)로 8 bit로 바꾼다. 병합 처리와 다른 점은 이 마지막 8 bit 변환(반올림 대신 내림)뿐이다. 함수는 새 `TerrainMerge::MergeIntermediateWeights`다(아래).
    - weight 쓰기는 `SetAlphaData` 규칙이다(다른 칠 layer 보정 없음 — `bWeightAdjust`를 받는 오버로드는 비권장이고 그 인자를 버린다). i−1에 있던 평면은 그 자리에서 값만 바꾸고 alpha 평면은 그대로 둔다. 없던 칠 layer는 값에 0이 아닌 것이 있을 때만 평면을 목록 끝에 더한다(칠 목록 순). 그 뒤 값이 모두 0인 평면을 뺀다(alpha 평면이 있는 것은 두다 — 5.5절 쓰기 규칙).
    - i−1의 alpha·높이 섞기 방식·빼기 표지는 바꾸지 않는다(UE와 같다). 그래서 i−1 alpha가 1이 아니면 합친 값에 그 alpha가 한 번 더 곱해지고, 빼기 표지인 칠 layer는 합친 값을 뺀다. 합치기 전과 결과가 달라지는 UE 동작 그대로다(주의만 적는다).
    - 구멍 layer. UE는 구멍 머티리얼이 visibility mask를 쓰지 않는 component에는 구멍 weight를 쓰지 않는다(`IsLandscapeHoleMaterialValid` — `L/Private/Landscape.cpp:1221`). 이 머티리얼 판정은 TN8 칠 쓰기(5.6절)와 함께 더하고, 지금은 늘 쓴다.
  - **Collapse 순서.** 목록 읽기 → 거부(표 순서) → 편집 진입 → 주인 `CanEditTargets` → 묶음 열기 → component마다 i−1·i 항목 찾기(없으면 불변식 위반 Error·`InvalidArgument`) → 결과 항목 만들기 → 기록 byte 셈 → 기록 → 예산 Warning(기록이 모두 성공한 뒤) → `editLayers`에서 i 빼기 → 결과 항목 맞바꾸기와 i 항목 빼기 → i 객체 없애기 → 전체 병합 예약(높이·weight — UE `RequestLayersContentUpdateForceAll`).
    - 결과 항목은 기록 전에 모두 만든다. 할당 실패·섞기 값 없음·병합 입력 오류면 원인 Error와 그 오류이고 아무것도 바꾸지 않는다.
    - 묶음을 열 때 묶음의 layer 순서가 목록 읽기의 순서(`editLayers`)와 같은지 본다(layer 번호를 두 쪽에 같이 쓴다). 다르면 불변식 위반 Error와 `InvalidArgument`이고 아무것도 바꾸지 않는다(개정 53 — 모든 layer 조작의 묶음 열기에 둔다).
    - 항목 자리는 `editLayers` 순서와 다를 수 있다(Reorder는 항목을 옮기지 않는다). 기록 자리는 항목 자리다.
    - 결과가 원래 i−1 항목과 같은 component도 바꿔 넣는다(UE도 늘 쓴다. 기록이 component마다 같은 모양이다).
    - 기록 순서: component마다 i−1 `Removed`·`Added`(`added` = 결과 — Clear와 같은 바꿔 넣기), 그다음 component마다 i `Removed`(항목 전체)다. byte 셈은 i−1 두 항목과 i 항목이다.
    - 맞바꾸기는 `editLayers` 빼기 뒤에 한다. 그래서 목록 빼기가 실패하면 아무것도 바뀌지 않았다(받은 기록은 항목이 그대로라 되돌려도 같다 — Delete와 같다). 맞바꾸기와 항목 빼기는 할당이 없다. 묶음을 닫은 뒤 component를 다시 빌려(`World::With`) 하고, 그 자리의 GUID가 다르면 불변식 위반 Error다(호출자 Cancel이 되돌린다).
    - 객체 없애기·병합 예약 실패는 Delete와 같다. 선택 layer를 i−1로 옮기기(UE `OnLayerSelectionChanged(InLayerIndex − 1)`)와 확인 대화상자는 TN6 몫이다.
  - **Collapse All 결과 항목**(UE `CopyOldDataToDefaultLayer` — 마지막 최종 병합 데이터를 0번에 복사):
    - Rocks는 항목에서 최종 병합을 다시 구한다. 식은 병합 처리와 같다: 모든 layer를 그 보임·alpha대로 섞고, 칠 layer 목록은 모든 항목의 합집합이며, `MergeWeights`의 최종 정규화와 8 bit 쓰기를 한다. 예약된 병합이 남아 낡은 `merged`를 복사하는 일을 막는다. UE는 편집 중 Tick마다 갱신해 최신 값을 복사하므로 결과가 같다(Rocks 결정).
    - 0번 결과 항목: 높이는 병합 높이이고 height alpha 평면은 그대로다. weight는 값이 모두 0이 아닌 최종 칠 layer 평면이다(칠 목록 순, alpha 평면 없음). UE는 최종 배치·weightmap을 통째로 복사한 뒤 `DeleteUnusedLayers`가 모두 0인 배치를 뺀다.
    - 0번의 보임·alpha·빼기 표지는 바꾸지 않는다(UE와 같다). 그래서 0번이 숨김이면 합친 결과도 숨은 채로 남는다(주의만 적는다).
  - **Collapse All 순서.** 목록 읽기 → 거부 → 편집 진입 → 주인 `CanEditTargets` → 묶음 열기 → component마다 모든 layer 항목 찾기 → 결과 항목 만들기 → 기록 byte 셈 → 기록 → 예산 Warning → `editLayers` 빼기 → 맞바꾸기·항목 빼기 → 객체 없애기 → 전체 병합 예약.
    - 기록 순서: component마다 0번 `Removed`·`Added`, 그다음 위 layer부터(N−1 … 1 — UE 지우기 순) layer마다 component마다 `Removed`다. 자리는 그때 자리다(앞에서 뺀 항목을 셈한다).
    - `editLayers` 빼기는 `EditObjects` 한 번이다(끝에서부터 1번까지 `PathRemoveElement`). 중간 빼기가 실패하면 이미 뺀 handle을 앞에서부터 제자리에 다시 넣고(`PathInsertElement`) 쓰기 결과는 `NotWritten`이다. 그래서 목록 실패면 아무것도 바뀌지 않았다(Collapse와 같다). 다시 넣기도 실패하면 `Partial`과 원인 Error다(호출자 Cancel이 되돌린다 — Reorder 되돌리기와 같은 규칙, 개정 53). 객체 없애기는 `DestroySubobjects` 한 번이다(위 layer부터).
    - 선택 번호 0(UE `SetSelectedEditLayerIndex(0)`)·brush 떼기는 TN6·TN15 몫이다.
  - **새 병합 함수.** `TerrainMerge::MergeIntermediateWeights(paintLayers, editLayers, vertexCount, output)`(UE `SelectiveRenderEditLayersWeightmaps`). 입력·검사·오류·보이는 layer만 섞기는 `MergeWeights`와 같다. 최종 정규화까지 같고, 다른 점은 16 bit로 묶은 값을 `w · 255 / 65535`(내림)로 8 bit에 쓰는 것뿐이다(개정 53 정정). Collapse는 두 layer를 보이게 넘긴다.
  - **병합 처리와 나눠 쓰기.** 칠 layer 목록 순서, 섞기 값 찾기(구멍 표지 확인과 Error 포함), component 높이 병합 입력 만들기는 병합 처리(`TerrainWorldMerge`)와 같은 내부 함수다(같은 입력이면 같은 결과).
  - **시험**(12장 — TN2d2a3과 같은 장면):
    - 거부 순서·이유 글(질의는 로그 없음).
    - Collapse: 숨긴 layer도 켜서 합침, 다른 layer는 섞지 않음, 높이 = 두 layer 직접 병합, weight = 최종 정규화 뒤 값의 내림(FinalWeightBlending 칠 layer 포함 — 정규화 없는 값·반올림과 갈리는 값), 구멍 layer, i−1 alpha·빼기 표지 그대로, 0이 된 평면 빼기와 새 평면 끝에 더하기(병합 순서와 다른 결과 순서).
    - 항목 자리가 `editLayers` 순서와 다를 때(Reorder 뒤) Collapse·Collapse All 기록 자리와 되돌리기.
    - 기록 순서(바꿔 넣기 뒤 `Removed`)와 되돌리기·다시 적용, 예산 Warning, sink 기록·구조 함수 실패와 목록 쓰기 실패 뒤 바뀐 것 없음, Busy.
    - Collapse All: 결과 = 직접 최종 병합(숨긴 layer 버림), 1번부터 끝까지 빼기·객체 없애기, 합친 뒤 병합 처리 높이 = 합치기 전 병합 높이(정규화 대상이 아닌 칠 layer는 weight도 같다).
- **Duplicate는 여기서 하지 않는다**(개정 43 — 개정 42 정정). UE 메뉴에 없고, `DuplicateLayerAndMoveBrushes`(8834)는 component·subsection 크기를 바꿔 새 지형을 만드는 경로(`L/Private/LandscapeConfigHelper.cpp:547–551`)와 Resize 도구(`FEdModeLandscape::ChangeComponentSetting` — `LE/Private/LandscapeEdMode.cpp:3702`·`:3902` → `ALandscapeProxy::Import` — `LandscapeEdit.cpp:3768`)만 부른다. 격자 크기만 바꾸기(`ChangeGridSize` — `LandscapeConfigHelper.cpp:478–493`)는 layer를 복제하지 않는다. 그래서 8.5절 Resize 도구 몫이다. Resize는 새 지형을 만드는 구조 생성이라 layer 항목 기록을 쓰지 않는다.
- **메뉴(TN6) 목록**(12장 화면 행 "메뉴 항목이 UE와 같다"가 볼 것): Inspect 단추, Hide/Show Selected, Toggle Splines Tool(spline 범주 — 두 번 누르기), Assign Existing Brush(TN15), Clear 글 세 변형(현재 도구 대상에 따라 — edit layer를 다루는 도구일 때만), Delete·Collapse·Collapse All·Clear 확인 대화상자, 조작 뒤 선택 바뀜(Create → 새 layer, Collapse → i−1, 보이게 하면 그 layer, Reorder → 도착 자리).

### 5.6 칠 쓰기 규칙

UE `FLandscapeEditDataInterface::SetAlphaData`의 칠 동작을 따른다(TN8에서 줄 번호와 함께 다시 대조한다 — 12.3절).
- 칠 layer가 component에 처음 쓰이면 배치를 늘린다. 늘릴 수 있는지는 도구 설정 칠 제한(UE `ELandscapeLayerPaintingRestriction` — `L/Classes/LandscapeProxy.h:227–239`: None·UseMaxLayers(`maxPaintedLayersPerComponent`)·ExistingOnly·UseComponentAllowList(component `layerAllowList`))이 정하고, 막히면 그 component에는 쓰지 않는다(8.4절).
- weight blending 방식 layer를 칠할 때 배타 모드면 같은 방식의 다른 layer weight를 줄여 합 1을 지킨다. 배타 모드는 Ctrl 키 규칙(UE `ELandscapeWeightBlendPaintMode` — `LE/Public/LandscapeEditorObject.h:294–310`, 기본 `ExclusiveRequiresNoCtrl` — `:774`)으로 켠다.
- 모든 weight가 0이 된 칠 layer는 component 배치에서 뺀다(UE `DeleteUnusedLayers` — `LandscapeEditLayers.cpp:1949`).

### 5.7 실행 취소(TND10)

- 기록 단위는 (component, edit layer, 평면, 바뀐 사각형)의 이전·이후 값이다. 필드 상자는 쓰지 않는다: 편집 원천은 리플렉션 밖 메모리 객체라(2.3절) 필드 상자로 되돌릴 수 없고, 큰 배열이다(255 quad × 2 subsection component 하나의 높이 평면이 511² × 2 = 522,242 B ≈ 510 KiB).
- Strata Transaction에는 이미 사용자 단계 interface가 있다: `StructuralStep`(`EditorBackend/Transactions/StructuralStep.h:44–144`)과 `TransactionHistory::ReserveStructural`·`RecordStructural`(`TransactionHistory.h:266–283`)이 UE `FChange`(`Engine/Source/Runtime/Core/Public/Misc/Change.h`)와 같은 몫이다. `TerrainEditor`가 `TerrainRectChangeStep`(StructuralStep 구현)을 두고, 에디터 sink(5.5절)가 사각형 차이를 Transaction 단계에 모은다(사이에 다른 단계가 끼지 않은 이어진 기록은 한 단계 — TN2d4 세부).
  - `CheckApply`: World Tick·hook 안이면 `Busy`만 본다(`World::CheckSettle()`처럼). 하나라도 실패하면 그 Transaction 아래 undo가 모두 막히므로(Strata 17.11절), 기록 밖에서 사라진 component(region 내림 — TN12b)로 거부하지 않는다.
  - `Apply(toRedoSide)`: 사각형 값을 맞바꾸고(평면 있음·없음 포함) layer 항목 기록을 멱등 규칙으로 적용한 뒤(5.5절 TN2d2 세부 — undo는 뒤 기록부터, redo는 앞 기록부터) 그 영역 병합을 예약한다. 이미 그 쪽인 기록은 건드리지 않는다. 없는 component의 기록은 Warning을 남기고 건너뛰며 첫 오류(`NotFound`)를 돌려준다(`SubtreeRecord`가 잃은 루트를 건너뛰는 것과 같다).
  - 객체를 만들거나 없애지 않고 hold·고정도 없으므로 `TouchesObjects` 거짓·`Covers` 거짓·`Objects` 비움이다. `ChangesContent` 참.
  - `VisitPackageAnchors`: 기록한 component의 소유 Actor(`Terrain`·`TerrainRegion`)를 준다(패키지 dirty — Strata 19.3절).
  - 예산: `BoxCount` 1, `SnapshotBytes` = 쥔 값 byte(맞바꾸기라 한 벌 — 스냅샷 예산 `TransactionLimits::maxSnapshotBytes`, 기본 64 MiB, Strata 17.8절). 255 quad × 2 subsection component 하나의 높이 평면 전체는 약 510 KiB다. 예산을 넘는 Transaction(큰 Clear·가져오기)은 다음 `Begin` 때 그 자신까지 기록부에서 버려진다(`TransactionHistory.cpp:1500–1510` — undo할 수 없게 된다). 그런 조작은 시작 전에 크기를 셈해 넘으면 Warning을 남긴다(UE도 버퍼 한도를 넘는 Transaction을 버린다).
  - **리플렉션 밖 편집 원천과 구조 스냅샷.** 구조 삭제는 리플렉션 스냅샷을 찍고 객체를 돌려준 뒤 undo 때 다시 만든다(Strata 17.2절 STD17·17.11절). 복제·복사·붙이기와 Tryout World 복제도 리플렉션만 옮긴다. 그대로면 `TerrainComponentEditData`가 사라진다. 그래서 스냅샷·복제에 component가 직접 쓰고 읽는 부가 byte hook(2.3절 byte 형식 그대로)을 요청했고(TNR15) Strata NP1·NP2로 생겼다. `TerrainComponent`가 hook 짝을 갖는다(TN2f — 2.3절 "구조 스냅샷·복제"). 복제·복사·붙이기는 Strata 복제 명령(NP3)이 같은 hook을 부른다. 그래서 삭제·복제를 막지 않는다(개정 32 — 막기는 hook이 생기기 전의 계획이었다).
- edit layer 목록·속성 변경, component 추가·삭제, 칠 layer 배치 변경은 보통 Transaction(필드·구조 단계)이다.

**TN2d4 세부 — 에디터 기록과 병합 처리 시점**(개정 56). 근거: UE 병합은 `ALandscape::TickLayers`(`L/Private/LandscapeEditLayers.cpp:7639`)가 Tick마다 하고, 속성 편집·undo는 갱신만 요청한다(`ULandscapeEditLayerBase::PostEditChangeProperty`·`PostEditUndo` — `L/Private/LandscapeEditLayer.cpp:280`·`:288`, `ALandscape::PostEditUndo` — `L/Private/LandscapeEdit.cpp:5200` `Update_All`). UE는 병합 중 weightmap 배치를 Transaction에 넣지 않고(`ReallocateWeightmaps(..., bInSaveToTransactionBuffer = false)` — `L/Private/LandscapeEditLayers.cpp:5794`) undo 뒤 다시 계산한다(`ULandscapeComponent::PostEditUndo` — `L/Private/LandscapeEdit.cpp:977`). Rocks는 배치 필드를 `EditObjects`로 쓰고 Transaction 밖 쓰기는 기록부가 Warning을 남기므로(`TransactionHistory::RecordBefore`) 5.4절 결정대로 열린 Transaction 안에서 병합해 기록한다 — undo가 배치를 그대로 되돌리고 뒤 병합은 같은 값이라 쓰지 않는다. 그래서 다른 편집기가 연 Transaction도 닫히기 전에 병합해야 한다(TNR21).

- **나누기와 순서.** TN2d4a1(TerrainTools 기록 보강 — 끝, 개정 57) → TN2d4a2(`TerrainEditor` 모듈·단계·sink — TNR21 2 = Strata TC1) → TN2d4c(병합 처리기와 관찰자 예약 — TNR21 1·3 = Strata TC1·EW1) → TN2d4d(sink `SpawnActor` — TNR22 끝). TN2d4b(타입 hook)는 지웠다(개정 57). 막힌 것은 뒤로 미루고 막히지 않은 것부터 한다.
- **TN2d4a1 — 기록 보강(TerrainTools, World 없음).**
  - `TerrainEditComponent`에 `handle`(그 `TerrainComponent` handle — World 없는 묶음은 null)을 더하고 `TerrainChangeRecord`에 `component`(같은 값)를 싣는다. `TerrainWorldEdit::Open`(TN2d1)이 채운다(`ComponentAt` — Create 입력 순서). 에디터 sink는 null이면 `InvalidArgument`와 Error다(조용히 기록 없이 쓰지 않는다). Weights 기록에는 쓰기 전 평면 자리 `planeIndex`(`weights` 목록 번호 — 평면이 없었으면 쓰기가 붙일 자리 = 목록 길이)도 싣는다. 쓰기는 모두 0이 된 평면을 그 자리에서 빼므로(`TerrainEditDataWrite.cpp` 4단계 `TryRemoveAt`) 되살릴 때 같은 자리에 넣어야 평면 순서(편집 원천 byte)가 같다. 그래서 `TerrainEditLayerData`에 자리를 정해 넣는 `TryInsertWeights(index, layerInfo, vertexCount)`(Terrain)를 더한다.
  - 사각형 맞바꾸기 `TerrainSwapChangeRect`(`TerrainTools/Edit/TerrainChangeSwap.h`): component 편집 원천의 (layer, 평면, layerInfo, 사각형)과 쥔 값(`uint16` 또는 `uint8`)·쥔 평면 있음 표지를 맞바꾼다. 쥔 쪽에 평면이 있고 지금 없으면 0으로 만든 뒤 바꾸고(Weights는 `planeIndex` 자리 — 쓰기가 만든 평면의 첫 값과 같다), 쥔 쪽에 평면이 없고 지금 있으면 바꾼 뒤 평면을 빼며, 둘 다 없으면 아무것도 하지 않는다(0만 쓴 weight 쓰기는 평면을 만들지 않고, 기록 뒤 평면 만들기가 실패해 되돌린 쓰기도 기록은 남는다 — `TerrainEditDataWrite.cpp` 2단계). 맞바꾼 뒤 쥔 쪽 평면 있음 표지는 바꾸기 전 지금 상태다. 평면 만들기 할당이 실패하면 그 기록은 바꾸지 않고 오류다. 쓰기는 weight 평면을 모두 0일 때만 빼므로(`TerrainEditDataWrite.cpp` 4단계 — UE `DeleteLayerIfAllZero`) 사각형 밖 값은 늘 0이라 맞바꾸기로 되돌릴 수 있다. HeightAlpha 평면도 쓰기가 0으로 만든다. 그 불변식은 뺄 때 확인한다: 맞바꾼 뒤 평면 전체가 0이 아니거나 weight alpha 평면이 있으면 `CorruptData`이고 아무것도 바꾸지 않는다(기록이 순서를 벗어났거나 원천이 바뀐 것 — 빼면 값이 조용히 사라진다, 개정 57). 평면 길이가 component 정점 수와 다르거나 Weights의 layerInfo가 null이면 `InvalidArgument`, layer 항목이 없으면 `NotFound`(모두 아무것도 바꾸지 않는다). weight 평면 자리 찾기는 `TerrainEditLayerData::FindWeightsIndex`(없으면 목록 길이 — 쓰기와 맞바꾸기가 함께 쓴다).
  - 항목 적용 `TerrainApplyLayerEntry`(같은 헤더): 기록 사본 하나를 방향에 맞게 멱등 적용한다(5.5절 TN2d2 — undo는 Added 빼기·Removed 넣기, redo는 거꾸로, added null은 중립 항목, 이미 그 쪽이면 아무것도 하지 않는다). 시험 쪽 `OpsApplyEntries`는 이 함수를 부른다.
- **TN2d4b — (지움, 개정 57) 타입 hook 예약.** 타입 hook으로는 World에 닿지 못한다: Object의 Registry 포인터는 private이고(`Object.h:170`) Object에서 Registry·World로 가는 공개 API가 없다. 예약은 TN2d4c 병합 처리기가 World Registry 편집 관찰자(`EditObserver` — `OnAfterEdit`·`OnEditCancelled`·`OnUndoApplied`, `EditObjects.h:73`)로 한다(아래 TN2d4c "관찰자 예약").
- **TN2d4a2 — `TerrainEditor` 모듈과 기록 단계.** 모듈 `Engine/Source/Editor/TerrainEditor`(Editor 모듈 — 에디터 데이터 빌드만, `ROCKS_TERRAINEDITOR_API`, 의존 EditorBackend·TerrainTools·Terrain·World).
  - **`TerrainRectChangeStep`**(`editor::StructuralStep` 구현 — 5.7절). 기록 목록을 순서대로 쥔다: 사각형 기록(component handle·layer·평면·layerInfo·사각형·쥔 값·쥔 평면 있음)과 항목 기록(`TerrainLayerEntryRecord` 사본 — 항목은 `TryClone`). 기록마다 교환 상태(그 기록이 지금 redo 값을 쥐는가 — undo를 적용하면 참, Strata `toRedoSide`와 같은 뜻)를 둔다.
    - `CheckApply`는 `World::CheckSettle()`(Busy)만 본다. `Apply(toRedoSide)`: undo는 뒤 기록부터, redo는 앞 기록부터, 이미 그 쪽인 기록은 건너뛴다. 사각형은 `TerrainSwapChangeRect`, 항목은 `TerrainApplyLayerEntry`. component가 없으면(기록 밖에서 사라짐) Warning을 남기고 건너뛰며 첫 오류 `NotFound`를 돌려준다. 바꾼 component마다 병합을 예약한다(Heights·HeightAlpha는 `RequestMerge(Heightmap)`, Weights는 `Weightmap`, 항목은 주인 `RequestFullMerge(둘 다)`).
    - `TouchesObjects` 거짓·`Covers` 거짓·`Objects` 비움·`ChangesContent` 참. `VisitPackageAnchors`는 기록한 component의 소유 Actor. `RemapObjects`는 component handle을 바꾸고 끝난(ended) component의 기록은 뺀다(바뀌었으면 참). `BoxCount` 1, `SnapshotBytes`는 쥔 값과 항목 사본 byte 합(맞바꾸기라 한 벌).
  - **에디터 sink `TerrainEditorChangeSink`**(`TerrainChangeSink` 구현, `TransactionHistory&`·`World&`를 빌린다).
    - 조작 범위: `BeginOperation()`이 열린 Transaction id를 묶고(없으면 `NotFound`와 Error) `EndOperation()`이 푼다. 획 하나(도구 Transaction 하나)·`TerrainEditLayerOps` 조작 하나가 범위 하나다(`TerrainEditor`가 감싼다). 범위 밖 기록은 `InvalidArgument`와 Error, 열린 Transaction이 묶은 id와 다르거나 없으면 `NotFound`와 Error다(12.2절 "획 중 Transaction이 바뀐 쓰기 거부").
    - 단계 고르기: 기록마다 지금 단계(sink가 마지막으로 넣은 단계)가 같은 Transaction의 마지막 단계(`TransactionHistory::LastOpenStep()` — Strata `SelectionSet`의 선택 단계 합치기와 같은 방법)이고 그 기록의 기준 Actor가 이미 그 단계의 기준 Actor 중 하나면 붙인다. 아니면 `ReserveStructural` → 새 단계 → `RecordStructural`로 넣는다. 그래서 사이에 값 단계(목록 `EditObjects`·병합의 배치 쓰기)나 구조 단계(`NewSubobjectRecorded` 등)가 끼면 새 단계가 되어 Transaction 안 단계 순서가 조작 순서와 같고(5.5절 "기록 순서와 되돌리기"), 패키지 기록은 `RecordStructural`이 기록 때 한 번 `VisitPackageAnchors`로 하므로(`TransactionHistory.cpp:336–348`) 새 기준 Actor(다른 패키지의 `TerrainRegion`)는 늘 새 단계로 들어가 dirty·패키지 기록이 빠지지 않는다. 기록부의 스냅샷 byte 합은 단계에 그때그때 묻는 값이라(`Transaction.cpp:19–28`) 붙인 만큼 센다.
    - `CreateSubobject`는 `NewSubobjectRecorded`, `DestroySubobjects`는 `DestroySubobjectsRecorded`. `SnapshotBudgetBytes`는 기록부 예산 `maxSnapshotBytes`(TNR21 2). `SpawnActor`는 TN2d4d.
  - **구현 규칙**(개정 60 — TN2d4a2 끝).
    - 단계 하나는 기준 Actor 하나(`Owner()`)와 지형 GUID 하나를 쥔다. 기준이 다른 기록은 늘 새 단계로 가기 때문이다. 기록의 기준과 GUID는 sink가 component의 `GetOwner()`와 그 proxy의 `terrainGuid`로 읽는다. 읽기가 실패하면 그 오류와 Error다.
    - 사라진 component와 적용 실패를 나눈다.
      - component를 읽지 못하면(`World::With` 실패) Warning을 남기고 건너뛰며, 첫 오류로 `NotFound`를 돌려준다.
      - 읽은 뒤 맞바꾸기나 항목 적용이 실패하면(없는 layer 항목의 `NotFound` 포함) Error를 남기고 거기서 멈춘다.
      - 편집 원천이 없는 component는 `InvalidArgument`로, 적용 실패와 같이 다룬다.
    - 구조 함수(`CreateSubobject`·`DestroySubobjects`)도 범위 검사를 한다. 범위 밖이면 `InvalidArgument`와 Error다. 넘어온 World가 sink의 World가 아니어도 `InvalidArgument`와 Error다.
    - `SpawnActor`(새 지형 만들기)는 TN2d4d 전까지 Error와 `Unsupported`다. Actor를 만들지 않고 준비도 부르지 않는다(기록 없이 만들지 않는다).
    - remap에서 기준 Actor가 끝났으면 `Destroyed`이고 아무것도 바꾸지 않는다(StructuralStep 계약 — 기록부가 구간 끝에 비운다).
    - 기록 배열은 `TryEnsureCapacity`로 늘린다(긴 획의 기록 추가가 기하급수로 자란다).
    - `CurrentStep()`은 이 범위에서 마지막으로 기록을 넣은 단계다. 확인용이다.
    - `TerrainRectChangeStep::RecordComponent(index)`는 remap 확인용이다.
    - 단계와 sink의 배열은 `TerrainAllocator()`를 쓴다.
    - 시험은 EditorTests의 `TerrainEditor_`다. 공용 장면은 TerrainTools `OpsScene`에 `RegistryEditing`을 얹은 것이다.
- **TN2d4c — 병합 처리기 `TerrainEditorMerge`**(편집 World마다 하나 — TNR21 3의 묶음 자리(Strata EW1 `EditorWorldServices`)로 셸이 만들고 푼다).
  - **관찰자 예약**(개정 57 — 지운 TN2d4b 대신). 처리기는 편집 World Registry의 편집 관찰자다. 규칙은 UE 그대로다(개정 62 — 세부는 아래 TN2d4c1 예약). UE는 edit layer의 모든 속성 편집(이름·잠그기·guid 포함 — `ULandscapeEditLayerBase` setter `LandscapeEditLayer.cpp:119–196`, `PostEditChangeProperty` `:280–286`)과 모든 undo(`PostEditUndo` `:288–292`, `ALandscape::PostEditUndo` `LandscapeEdit.cpp:5200–5205`)에 `Update_All`을 걸고, component undo에는 그 component의 높이·weight 갱신을 건다(`ULandscapeComponent::PostEditUndo` `LandscapeEdit.cpp:977–1011`). outer는 `GetOuter`, 주인 GUID는 `Resolve<Terrain>`로 읽는다. Resolve가 Busy면 Warning을 남긴다(예약을 잃으면 화면이 낡는다). 관찰자가 편집 World에만 있어도 된다: commandlet·쿠커는 조작 함수의 직접 예약으로 덮는다. `ProcessPending()`이 그 World 지형 색인의 예약을 모두 처리한다(`TerrainWorldMerge::Process` — 칠 layer 섞기 값은 에디터 원천이 layer info 에셋을 불러 `TerrainLayerInfo::MakePaintLayerBlend`로, 2.7절 TN2d1 — 에셋 적재 모듈 의존은 이때 더한다). 병합은 배치(`weightmapLayerAllocations`) 말고도 `cachedLocalBox`·`mipToMipMaxDeltas`를 `EditObjects`로 쓴다(`TerrainWorldMerge.h:31–32`) — 아래 "다시 쓰지 않음"은 셋 모두다. 부르는 때(5.4절):
  - `TerrainEditor` 조작 범위 끝(`EndOperation` 뒤 — 그 Transaction 안).
  - Transaction 닫기 직전(TNR21 1 — 다른 편집기가 연 Transaction의 hook 예약을 그 Transaction 안에서 기록).
  - undo·redo·Cancel 적용 뒤(`TransactionListener` — `UndoApplied`·`RedoApplied`·`Canceled`·`Finalized`, 기록부가 적용 표지를 내린 뒤 온다). 되돌린 배치·경계·mip 차이와 같은 값이라 보통 쓰지 않는다. 쓸 것은 기록 없는 편집 구간 안에서 쓴다(TN2d4c1 — 기록부 Warning 0).
  - 진행 중 `InteractiveEdit` 동안은 `TerrainSettings::updateEditLayersDuringInteractiveChanges`가 켜져 있을 때만 높이·weight 결과만 병합하고 경계·mip 차이·배치 필드는 놓을 때 쓴다(5.4절 — 세부 TN2d4c2, 지형 이동은 설정과 상관없다).
  - 저장 전은 TN2d5다.
- **TN2d4c 나누기**(개정 61). 처리기가 칠 layer 섞기 값을 얻으려면 layer info 에셋(soft 참조)을 열어야 하는데, 에디터 에셋 세션(`EditorAssetSession`·`EditorPackageSet`)은 지금 패널·메뉴 문맥으로만 넘어가고 셸 API(`EditorShell`)와 편집 World 서비스 콜백에는 없다. 그래서 에셋에 닿지 않는 본체를 먼저 하고 에셋 원천과 셸 등록은 TNR23 뒤로 둔다.
  - **TN2d4c1 — 처리기 본체**(끝 — 개정 63, 리뷰 반영 포함). `TerrainEditor`의 `TerrainEditorMerge`(공개 헤더 하나). 편집 World·문서 기록부·칠 layer 원천(`TerrainPaintLayerSource` — 빌림)을 받아 만든다. 편집 관찰자(`EditObserver`)·기록부 구독자(`TransactionListener`)·닫기 구독자(`TransactionClosingListener`) 셋을 겸한다.
    - `Attach()`: World Registry의 관찰자 목록(`ObjectRegistry::GetEditObservers` — 편집 기반 `RegistryEditing`이 건 목록)에 관찰자를, 기록부에 구독자 둘을 단다. 예약 규칙이 보는 필드 id(`Terrain::editLayers`·`SceneComponent::relativeTransform` — 생성 스키마의 도구 이름)를 여기서 찾는다(개정 63 — 처음 쓸 때 조용히 빈 id로 넘어가지 않게). 이미 달았거나 필드를 찾지 못하면 `InvalidArgument`, 관찰자 목록이 없으면 `NotFound`, 다는 중 실패하면 앞에 단 것을 떼고 그 오류다(모두 Error 로그). `Detach()`는 셋을 뗀다(달지 않았으면 아무것도 하지 않는다 — EW1 `ended`에서 부른다). 소멸자는 달린 채면 뗀다.
    - **예약**(관찰자 — 개정 62 리뷰 반영, UE 그대로). 예약은 주인 `terrainGuid`로 건다. edit layer는 outer(`ObjectRegistry::GetOuter`)를 `Terrain`으로, component는 주인 Actor를 `TerrainProxy`로 읽는다(`Resolve`). outer가 `Terrain`이 아니면(TerrainRegion 등) 예약하지 않는다. 읽기가 `Busy`이거나 예약이 실패하면 Warning을 남긴다(예약을 잃으면 화면이 낡는다 — 다음 조작이 다시 예약한다).
      - 편집(`OnAfterEdit`): 결과가 바뀐(`results[i].changed`) 객체만 본다. `TerrainEditLayer`면 어느 필드든 `RequestFullMerge(Heightmap | Weightmap)`다(이름·잠그기·guid 포함 — UE와 같다. 병합 결과가 같으면 쓰는 것이 없다). `Terrain`이면 배치 항목 경로의 첫 필드가 `editLayers`일 때만 같은 예약이다. `changed`는 객체 단위라 같은 배치에서 다른 필드만 바뀌어도 예약되는데, 이 과예약은 받아들인다.
      - 취소(`OnEditCancelled`): 취소된(`results[i].cancelled`) 객체에 편집과 같은 규칙이다(미리보기 값을 되돌렸다). `BeforeEdit` 실패 취소는 쓴 것이 없어 낭비일 뿐이다.
      - undo(`OnUndoApplied` — undo·redo·Cancel·구조 단계 되돌리기): 쓰기가 있은(`results[i].write`가 `NotWritten`이 아닌) 객체만 본다. 필드는 보지 않는다. `editLayers`는 강한 참조라 `UndoEvent::fields`가 아니라 `referenceFields`로 오는데(`EditChange.h:163–168`), 필드를 보지 않으니 Create·Delete·Reorder undo와 `CutStrongReferences`도 빠지지 않는다. `TerrainEditLayer`·`Terrain`이면 `RequestFullMerge(Heightmap | Weightmap)`다. `TerrainComponent`면 그 component만 `RequestMerge(guid, component, Heightmap | Weightmap)`다. 이것은 무관한 Transaction의 닫기에서 처리된 남은 예약의 병합 쓰기를 undo가 옛 값으로 돌린 경우를 다시 맞춘다. 병합 쓰기는 `OnAfterEdit`로 오고 component 편집은 예약하지 않으므로 고리가 없다.
      - 지형 이동·회전·크기(개정 63 — 리뷰 반영): UE `ALandscape::PostEditChangeProperty`는 `RelativeScale3D`·`RelativeLocation`·`RelativeRotation` 편집에(`LandscapeEdit.cpp:6693–6705`), `ALandscape::PostEditMove`는 끌기에(`:5182`) `Update_All`을 건다. 병합 법선이 지형 → world 변환의 scale을 쓴다(`TerrainWorldMerge.cpp` `grid.scale`). Rocks에서 이 값은 주인 Actor root `SceneComponent`의 `relativeTransform`이다. 그래서 편집·취소는 객체가 `SceneComponent`이고 항목 첫 필드가 `relativeTransform`일 때, undo는 되쓴 필드(`UndoEvent::fields`)에 `relativeTransform`이 있을 때 주인(`GetOwner`)이 `Terrain`이고 그 root(`Actor::RootComponent`)가 이 component면 `RequestFullMerge(Heightmap | Weightmap)`다. absolute 플래그와 region proxy(`TerrainRegion`)의 root는 보지 않는다(UE도 `ALandscape`의 세 필드만 본다). UE가 같은 갈래에서 하는 `FixupProxiesTransform`(region proxy를 주인 변환에 맞추기)은 병합이 아니라 region 배치 몫이라 이 처리기는 하지 않는다.
      - `OnBeforeEdit`는 아무것도 하지 않는다. `batch.companions`는 보지 않는다(edit layer에 `AfterEdit` hook이 없다). 진행 중 `InteractiveEdit`의 갱신(kind Interactive)도 예약만 하고 처리는 놓을 때다(TN2d4c2가 설정에 따라 바꾼다 — 아래).
      - 관찰자가 예약하면 처리기의 새 예약 표지를 켠다(아래 사건 뒤 처리의 조건). `ProcessPending`이 처리할 지형 목록을 만든 뒤 끈다(개정 63 — 목록을 못 만들면 표지를 남겨 다음 통지가 다시 한다).
    - **처리** `ProcessPending()`: 지형 색인(`TerrainWorldSubsystem`)의 정보 가운데 예약이 있는(`HasMergeRequests`) 지형 GUID를 먼저 모은 뒤 차례로 `TerrainWorldMerge::Process(world, guid, paintLayers, world.Access())`를 부른다. 결과는 처리한 지형 수이고, 한 지형의 실패는 이어 처리한 뒤 첫 오류로 돌려준다(Process가 예약을 되돌린다). 닫기 직전·사건 뒤 처리가 실패하면 처리기가 어느 지점인지와 오류를 적은 Warning을 남긴다(개정 63 — Process가 로그 없이 돌려주는 실패(정보 사라짐·예약 꺼내기·편집 열기 할당)도 조용히 묻히지 않게, 예약은 남아 다음 처리 지점이 다시 한다). 지형 색인이 없으면 0이다(처리할 것이 없다). 처리 중 다시 부르면 `Busy`다(처리 쓰기의 관찰자 콜백은 component 편집이라 예약하지 않는다). 부르는 때:
      - 도구·조작 직후: `TerrainEditorChangeSink`를 쓰는 쪽이 `EndOperation` 뒤 부른다(sink는 처리기를 모른다 — 도구는 TN6, 시험은 직접). 전제: 도구는 component를 빌린 `TerrainWorldEdit`를 먼저 놓고 부르며, Transaction은 그 뒤 닫는다.
      - Transaction 닫기 직전(`OnTransactionClosing`): 예약이 있으면 그 Transaction 안에서 처리한다(쓰기는 그 Transaction 기록 — 다른 편집기가 연 Transaction의 예약과 앞 처리가 실패해 남은 예약 포함). 끌기를 놓을 때도 여기다. 단 `InteractiveEdit`가 열려 있거나(`history.OpenEditCount() > 0` — `End`는 끌기 중에도 닫을 수 있다) Registry 편집 진입이 `Busy`면(`CheckEditEntry`) 처리하지 않고 예약을 둔다(Debug 로그 — 그동안 다른 `EditObjects`가 모두 Busy라 처리하면 component마다 Error가 난다).
      - 사건 뒤(`OnTransactionEvent` — `UndoApplied`·`RedoApplied`·`Canceled`·`Finalized`): 관찰자가 새로 예약했을 때만(새 예약 표지) 기록 없는 편집 구간(`TransactionHistory::BeginUnrecorded` — TNR18 2) 안에서 처리한다. `Finalized`는 보통 커밋 `End`에서 오고, Cancel이 구조 단계를 되돌리지 못했을 때도 `Canceled` 대신 온다(개정 63 정정). 그래서 이 처리기 뒤에 단 닫기 구독자가 건 예약도 관찰자 예약이면 커밋 직후 기록 없는 구간에서 처리된다(그 Transaction에는 기록되지 않는다 — 그 Transaction을 undo하면 undo 예약이 다시 맞춘다). 닫기 직전 처리가 실패해 남긴 예약만 있으면 다시 하지 않는다(빈 `End`가 내는 `Canceled`에서 같은 Error를 두 번 내지 않는다). 구간이 열리지 않으면(`Busy`) Warning을 남기고 예약을 둔다. 그 밖의 kind(구간을 닫을 때 오는 `Unrecorded` 포함)는 무시한다. 보통은 되돌린 배치·경계·mip 차이와 같아 쓰지 않는다(시험이 기록부 Warning 0과 undo 수 그대로를 본다).
      - 남는 빈틈: Transaction 밖 값 편집(기록 없는 구간 밖)은 그 자리에 처리 지점이 없다. TN2d4c2의 프레임 처리 지점 `Tick()`이 관찰자 예약(새 예약 표지)을 다음 프레임에 기록 없는 구간에서 처리해 메운다(UE `TickLayers`). 관찰자를 지나지 않는 직접 예약(`RequestMerge` 직접 호출)을 이 처리기 뒤 닫기 구독자가 건 경우는 표지가 없어 다음 처리 지점(조작 끝·다음 Transaction 닫기·저장 전)까지 기다리고, 그때 그 Transaction에 기록된다.
    - 수명: World·기록부·원천을 빌리고 셋보다 먼저 `Detach`한다. 관찰자 목록(`RegistryEditing`)도 `Attach` 때 포인터를 쥐므로 목록이 끝나기 전에 `Detach`한다(TN2d4c3 셸 등록은 `ended` 순서를 확인한다). 게임 스레드 전용이다.
  - **TN2d4c2 — 끄는 동안 병합과 프레임 처리 지점**(끝 — 개정 64 세부, 개정 65 구현·리뷰 반영).
    - **UE.** 설정은 프로젝트 설정 `ULandscapeSettings::bShouldUpdateEditLayersDuringInteractiveChanges`다(기본 끔 — `LandscapeSettings.h:141`, 도움말: 편집이 너무 느려지면 끄라는 성능 설정). edit layer 속성의 Interactive 변경(alpha 슬라이더 끌기 등 — `EPropertyChangeType::Interactive`)은 설정이 켜져 있을 때만 `Update_All`을 요청한다(`ALandscape::OnEditLayerDataChanged` `LandscapeEditLayers.cpp:7989–7998`, layer info `L/Private/Landscape.cpp:7617·7627`). 꺼져 있으면 놓을 때의 `ValueSet` 변경이 요청한다. 지형 이동은 설정과 상관없이 끄는 동안에도 요청한다(`PostEditChangeProperty`의 `RelativeScale3D` 갈래에 Interactive 검사가 없다 — `LandscapeEdit.cpp:6693`, `PostEditMove(false)`는 `Update_All_Editing_NoCollision`, 놓을 때(`bFinished`)는 `Update_All`과 `FixupProxiesTransform` — `:5182–5195`). 이동 중 갱신의 근거는 BP brush다(주석 `:5194`·`:6704`). 요청은 다음 프레임의 `TickLayers`가 처리한다(PIE 중에는 하지 않는다).
    - **설정.** `TerrainSettings::updateEditLayersDuringInteractiveChanges`(Engine branch 프로젝트 설정 — 주인 Actor 설정이 아니다, 개정 64 정정)다. 처리기는 쓸 때마다 `world.Settings()`의 `FindSettings`로 읽는다(설정 창에서 바꾸면 다음 갱신부터 따른다). 설정 문맥이 없거나 `TerrainSettings`가 등록되지 않았으면 UE 기본값(끔)이다(Navigation이 물리 설정을 읽는 규칙과 같다 — 명령줄 World·시험).
    - **예약**(`OnAfterEdit`만 — 취소·undo는 TN2d4c1 그대로).
      - Interactive 판정은 항목마다다: `batch.kind`가 `General`이면 그 항목의 `kind`, 아니면 `batch.kind`를 `HasEditKind(…, Interactive)`로 본다(`AssetEditing.cpp:40–46`과 같다 — `EditField(…, Interactive)` 묶음도 덮는다). `InteractiveEdit`는 Update가 Interactive, Commit이 Committed, Cancel(`OnEditCancelled`)이 Interactive로 온다(`EditObjects.cpp:1130·1253–1262`).
      - Interactive 항목의 edit layer·`Terrain` `editLayers` 규칙은 설정이 켜져 있을 때만 예약한다(UE `bAllowLandscapeUpdate`). 예약할 지형(edit layer의 outer `Terrain`·root의 주인 `Terrain`)을 먼저 찾은 뒤 설정을 본다(개정 65 — 지형이 아닌 객체의 끌기는 설정 읽기·건너뛴 끌기 기억에 닿지 않는다).
      - 지형 root `relativeTransform`의 Interactive 항목도 설정을 따르고, 켜져 있으면 Heightmap만 예약한다(UE와 다르다 — 리뷰 반영: Rocks에는 BP brush가 없어 변환에 달린 병합 결과는 scale을 쓰는 법선뿐이고 weight는 변환과 상관없다. 병합이 CPU라(12.5절 지형 전체 52 ms) 끄는 동안 프레임마다 전체를 병합하면 이동이 느려진다. UE도 이 설정을 편집 성능 때문에 둔다). Commit·취소·undo는 지형 전체다(UE `Update_All`). UE `FixupProxiesTransform`은 TN2d4c1처럼 이 처리기 몫이 아니다.
      - 놓을 때 예약 보장: 설정 때문에 Interactive 갱신을 건너뛰었으면 그 편집의 `batch.serial`을 기억한다(Begin부터 Commit·Cancel까지 같은 번호 — `EditObjects.h:53–55`). 같은 serial의 Committed `OnAfterEdit`에서는 `changed` 대신 `write != NotWritten`으로 예약한다(쓰기 함수가 마지막 갱신과 같은 값이라 `changed=false`를 내도 끄는 동안 바뀐 값이 병합된다 — 지금 `EditCommands` `WriteDragValue`는 늘 `changed`지만 TN6 도구 슬라이더가 다를 수 있다). 같은 serial의 `OnEditCancelled`나 Commit 뒤 기억을 지운다. 보장은 `InteractiveEdit` 끌기(Begin부터 같은 serial)만이다(개정 65 — 구현 리뷰): `EditField(…, Interactive)` 한 번짜리 호출을 이어 끄는 쪽은 호출마다 serial이 다르고, 마지막 Interactive 값과 같은 값의 확정 `EditField`는 같은 값 객체를 빼는 규칙(`FilterObjects`)으로 관찰자에 오지 않아 놓는 때를 알 길이 없다. 끄는 조작은 `InteractiveEdit`(`EditCommands` 끌기)로 한다 — TN6 도구 슬라이더도 같다.
    - **끄는 중 판정.** `history.OpenEditCount() > 0`이다(`EditCommands::BeginInteractive`는 Transaction을 연 뒤 Begin하므로 끄는 동안 `IsOpen()`도 참이다). 이때 `ProcessPending`은 미룸 처리를 한다. `OpenEditCount`는 기록부가 센 모든 편집 전 기록이라 관찰자 콜백 안에서도 0이 아닐 수 있으므로, `Tick`은 Registry 편집 진입이 Interactive 허용으로 열려 있을 때(`CheckEditEntry(access, true)`)만 끄는 동안 처리를 하고 아니면 Debug로 다음 프레임에 둔다.
    - **미룸 처리.** 그동안 다른 `EditObjects`와 `BeginUnrecorded`가 `Busy`다. `TerrainWorldEdit::Open`·높이·법선·weight 병합·`NotifyMergedDataChanged`는 `Resolve`·`With`만 써서 열린 Interactive 편집에서도 된다. `Busy`가 나는 곳은 `EditObjects` 셋(`TerrainWorldMergeBounds`·`TerrainWorldMergeAllocations`·`TerrainWorldRestoreAllocations`)이다. 그래서 `TerrainWorldMerge::Process`에 선택 인자 `TerrainWorldMergeOptions{deferFieldWrites}`(기본 거짓)를 더한다. 미룸이면:
      - 높이·법선은 병합해 편집 데이터에 넣는다(이웃 component의 법선 포함 — 지금 규칙 그대로). 경계 상자·mip 차이는 쓰지 않는다. 새 값이 지금 필드 값과 다른 component는 Heightmap 예약을 되돌린다(놓을 때 쓴다). 같으면 되돌리지 않는다.
      - weight는 0 아닌 칠 layer 집합을 배치 필드(`weightmapLayerAllocations`)와 먼저 비교한다(지금은 `data.merged.weights`를 덮은 뒤 비교한다 — 미룸에서는 순서를 바꾼다). 같은 component만 넣고, 바뀌는 component는 merged weight를 그대로 두고 Weightmap 예약을 되돌린다(weight 평면이 배치와 어긋나지 않게 — UE는 끄는 동안에도 다시 배치하지만 Rocks 배치는 기록하는 필드라 놓을 때 한다). 집합이 줄어드는 경우(alpha → 0)도 미룬다(0 평면을 남겨 미루지 않는 최적화는 하지 않는다 — 그 component의 칠 결과는 놓을 때 보인다).
      - 배치 필드는 쓰지 않는다. 미룸으로 되돌린 component는 병합 상태의 따로 된 표지(`deferred`)로 세어 `TerrainMergeOutcome::deferredComponents`에 낸다. 남은 예약 계산이 이 표지로도 되돌린다. 미룸은 오류가 아니다(Error 로그 없음, 결과 성공).
      - 기록 없는 구간을 열지 않는다(쓰는 필드가 없다).
      - 한계: 경계 상자를 놓을 때 쓰므로 끄는 동안 높이가 지금 상자를 넘으면 culling에 잘릴 수 있다(놓으면 맞는다).
    - **처리기 표지.** 미룸 처리가 예약을 되돌렸으면(`deferredComponents > 0`) 미룸 표지를 켠다. 새 예약 표지(관찰자)와 따로라 실패로 남은 예약과 가른다. 보통 처리(`ProcessPending` 미룸 아님)가 목록을 만든 뒤 두 표지를 끈다.
    - **끄는 동안 실패.** 미룸 처리가 실패하면 Warning 한 번을 남기고 그 끄는 상태(`OpenEditCount() > 0`) 동안 끄는 동안 처리를 멈춘다(프레임마다 갱신이 표지를 다시 켜도 같은 Error·Warning을 되풀이하지 않는다 — 놓을 때 닫기 직전 처리가 다시 한다). 끄는 상태가 끝나면 푼다. 실패로 남은 예약을 위해 새 예약 표지를 켜 둔다(개정 65 — 구현 리뷰): Transaction 없이 끈 경우 놓는 Commit이 같은 값이라 예약하지 않아도 끄는 상태가 끝난 첫 `Tick`이 한 번 다시 한다.
    - **놓을 때.** Commit 편집이 예약하고 닫기 직전 처리가 미룬 경계·mip·배치를 그 Transaction에 쓴다(TN2d4c1). Cancel은 취소 예약으로 되돌린 값을 다시 병합한다(설정을 끄는 중에 바꿔도 취소는 늘 예약한다). Transaction 없이 끈 경우(기록 없는 구간 등)는 닫기 지점이 없으므로 `Tick`이 끄는 상태가 끝난 첫 프레임에 미룸 표지로 처리한다.
    - **프레임 처리 지점 `Tick()`**(UE `TickLayers` — TN2d4c3이 셸 서비스 `tick`에서 부른다. 셸이 Tryout·모달·resize 프레임에 부르지 않는 것은 UE가 PIE 중 처리하지 않는 것과 같다). 달려 있지 않거나 처리 중이면 아무것도 하지 않는다.
      - 끄는 중: 새 예약 표지가 켜져 있고 멈춤이 아니고 편집 진입이 열려 있으면 미룸 처리다.
      - `Detach`는 처리기 표지(새 예약·미룸·끄는 동안 멈춤·건너뛴 끌기 serial)를 지운다(개정 65 — 멈춘 채 떼고 다시 단 뒤 새 끌기가 막히지 않게. 예약은 지형 색인에 남아 다음 처리 지점이 한다). 관찰자는 단 뒤 시작한 편집만 받으므로(`EditObservers` 등록 순번) 끄는 중 다시 단 처리기는 그 끌기를 보지 않는다.
      - 끄는 중이 아님: 멈춤을 푼다. 새 예약 표지나 미룸 표지가 켜져 있을 때만 처리한다. 열린 Transaction이 있으면(`IsOpen`) 닫기 직전 처리에 맡긴다. 없으면 `CanProcessNow` 뒤 기록 없는 구간에서 처리한다. 구간이 열리지 않으면(`Busy` — 준비·교체 구간 등) Debug로 남기고 다음 프레임에 다시 한다(표지 그대로). 처리 실패(목록을 못 만든 실패 포함 — 개정 65)는 Warning이고 두 표지를 꺼 다시 하지 않는다(실패로 남은 예약은 프레임마다 되풀이하지 않는다 — 다음 조작·닫기·저장 전이 다시 한다). 이것이 TN2d4c1의 남는 빈틈(Transaction 밖 값 편집)을 메운다.
    - **남는 한계(UE 대응).** layer info 편집의 Interactive 판정(`Landscape.cpp:7627`)은 TN2d4c3 `packagesChanged` 경로 몫인데 그 알림에는 변경 종류가 없어 설정을 적용하지 못한다(늘 놓은 뒤 알림처럼 처리한다). UE `NoCollision`(끄는 동안 collision 갱신 생략)은 병합이 collision을 만들게 되는 단계에서 같은 구분을 둔다.
    - **시험.** 설정 끔이면 Interactive 갱신이 예약하지 않고 놓을 때 한 번 병합(쓰기 함수가 마지막 값과 같아 `changed=false`인 Commit도 예약), 켬이면 갱신마다 예약하고 `Tick`이 끄는 동안 높이를 병합(편집 데이터 바뀜, 경계 상자 그대로, Heightmap 예약 되돌림, Error 0), 놓은 뒤 닫기 처리가 경계 상자를 그 Transaction에 쓰고 undo가 병합 결과·경계를 되돌림(기록부 Warning 0), 켬에서 Cancel은 병합 결과를 되돌리고 기록 0, 끄는 중 설정 바꾸기, 지형 이동 끔은 끄는 동안 예약 없음·켬은 Heightmap만 예약하고 `Tick`이 법선을 병합, 칠 layer 집합이 바뀌는 component는 weight를 미루고 놓을 때 배치와 함께 씀, 끄는 동안 지속 실패는 여러 `Tick`에 Warning 1, Transaction 없는 Interactive 편집 뒤 `Tick`이 미룬 예약을 처리, `Tick`은 표지가 꺼져 있으면·열린 Transaction 중이면·`Detach` 뒤면 처리하지 않음, `Tick` 중 기록 없는 구간 `Busy`는 Debug·다음 프레임, Transaction 밖 편집 뒤 `Tick`이 기록 없는 구간에서 처리(기록부 Warning 0), 설정 문맥 없음·미등록은 끔. `TerrainWorldMerge::Process` 미룸 단위 시험(TerrainTools — 필드 그대로·예약 되돌림·쓰는 component와 미루는 component가 섞일 때 `deferredComponents`·이웃 법선·경계가 같은 component는 미루지 않음). 알림 실패(`NotifyMergedDataChanged`)는 미룸과 같은 코드 길이고 시험에서 일으킬 주입 지점이 없어(할당 실패·색인 빠짐) 시험하지 않는다(개정 65).
    - **구현**(개정 65): EditorTests `TerrainEditor_MergeDrag*` 11개(`SettingOff`·`SettingUnregistered`·`SettingToggle`·`SettingOn`·`Cancel`·`WeightsDeferred`·`MoveNormals`·`Move`·`FailureOnce`·`FailureWithoutTransaction`·`WithoutTransaction`)와 `TerrainEditor_MergeTickRules`·`TerrainEditor_MergeTickBusy`, EngineTests `TerrainTools_WorldMergeDeferFieldWrites`. 에디터 시험 러너는 설정 시험 도구 `ConfigFixture` 생성자 소스(`Config/Tests/ConfigTestSupport.cpp`)를 `AssetTestSupport.cpp`처럼 따로 넣고 `TerrainEditor` 시험 묶음에 `ConfigTestFixtures`를 보인다(`FoundationTests.Build.cs`). 구현 리뷰 반영: 위 개정 65 항목들과 경계 미룸 판정이 쓰기 비교 함수(`TerrainWorldBoundsDiffer`)를 다시 씀.
  - **TN2d4c3 — 에디터 칠 layer 원천과 셸 등록**(TNR23 뒤 — 세부는 그 답을 따른다).
    - `TerrainEditorPaintLayers`(`TerrainPaintLayerSource`): 에디터 패키지 집합에서 layer info 패키지를 이미 열린 것(`EditorPackageSet::Find(AssetId)`)부터 찾고, 없으면 `EditorPackageSet::Open`으로 연다. 읽기는 그 집합의 Registry·access로 하고(`set.Registry()` — World Registry와 따로다) `TerrainLayerInfo::MakePaintLayerBlend`로 답한다. 따로 cache하지 않는다(연 패키지는 집합이 쥔다). 못 열면 `NotFound`다. `Open`이 원천 재빌드 hook으로 패키지를 dirty로 두거나 닫기·undo 안에서 동기 파일 IO를 하는 것이 괜찮은지는 TNR23 답에 따른다.
    - 모듈 Startup이 셸(`EditorShell::WorldServices().Add`)에 서비스 `TerrainMerge`를 등록한다. 서비스 `context`는 모든 편집 World에 하나이므로 모듈이 `World*` → 처리기 표를 갖는다. `started`는 그 World의 처리기를 만들어 표에 넣고 `Attach`한다. `ended`는 표에서 찾아 `Detach`한 뒤 지운다. `saving`은 TN2d5다. Shutdown이 토큰을 놓는다. 모듈 의존에 `EditorShellApi`·`ModuleLoader`·`AssetDatabase`를 더한다.
    - layer info 에셋 편집: UE `ULandscapeLayerInfoObject` setter(`BlendMethod`·`BlendGroup` 등)는 `bRequiresLandscapeUpdate`로 알려 다시 병합한다(`LandscapeLayerInfoObject.cpp:53–209`). Rocks의 layer info는 패키지 Registry에 있어 World 관찰자가 보지 못한다. 그래서 패키지 쪽 변경 알림을 받아 그 layer info를 쓰는 지형에 `RequestFullMerge(Weightmap)`를 건다(알림 길은 TNR23 답에 따른다).
    - 프레임 처리 지점: 셸 서비스 `tick`(Strata WA2)에서 처리기의 `Tick()`(TN2d4c2)을 부른다.
- **TN2d4d — sink `SpawnActor`**(TNR22 뒤): `SpawnActorRecorded(history, world, type, params, SpawnPrepare{함수, user})`로 `TerrainSpawnPrepare`를 감싼다. prepare 안에서 Recorded 함수를 부르지 않는다(Busy — 8.5절 TN2d3 prepare는 기본 Registry 생성만 쓴다).
- **시험**(12.2절 "undo"): 맞바꾸기(평면 만들기·빼기·둘 다 없음, 가운데 weight 평면 자리 되살리기 포함)와 항목 적용의 멱등, 단계 고르기(이어 붙이기·사이에 낀 단계 뒤 새 단계·다른 기준 Actor 새 단계와 그 패키지 dirty), 맞바꾸기 불변식 거부(`CorruptData`), 단계 undo·redo 뒤 편집 원천 byte와 병합 결과 일치, 배치 필드 다시 쓰지 않음(기록부 Warning 0), 범위 밖·Transaction 없는·바뀐 기록 거부, 없는 component 건너뛰기와 Warning, Create·Delete·Collapse·Clear의 Transaction undo·redo(단계 순서), `BoxCount`·`SnapshotBytes`, remap, 패키지 기준, 관찰자 예약(edit layer는 어느 필드든·`Terrain`은 `editLayers`만, 바뀌지 않은 편집은 아님, 취소는 취소된 객체, undo는 edit layer·`Terrain` 늘(`editLayers` 추가·삭제 undo 포함)·component는 그 component만, region outer는 아님, 지형 root `relativeTransform` 편집·undo는 지형 전체·absolute 플래그와 region root는 아님, Create의 `editLayers` 관찰자 예약, 기록부 Create·Delete·이동 undo 뒤 다시 병합), 처리기(`Attach` 거부·구간 안에서 뗀 뒤 예약 없음·`Detach`, `ProcessPending` 여러 지형·실패 이어 하기·재진입 `Busy`, 닫기 직전 처리가 그 Transaction에 기록, 끌기 중 닫기와 `Finalized`는 새 예약 표지가 켜져 있어도 처리하지 않고 예약을 둠(Warning 0), undo 뒤 처리가 기록 없는 구간에서 쓰기 0·남은 예약은 기록부 Warning 없이 씀, 닫기 처리 실패는 Warning이고 빈 `End`의 `Canceled`·커밋의 `Finalized`에서 다시 하지 않음).

**TN2d5 세부 — 저장 쪽**(개정 58, 리뷰 반영 개정 59). 근거: UE `ALandscapeProxy::PreSave`(`L/Private/Landscape.cpp:4276` — 절차 저장(`IsProceduralSave`)이 아니면 `FlushLayerContentThisFrame`로 남은 병합을 끝내고 잔디 맵을 만든다(자동 저장도 한다 — `:4281`), 자동 저장이 아니면 Nanite(`:4312`). 병합 결과는 Transaction에 기록하지 않는다), `ULandscapeInfo::MarkObjectDirty`(`:5888` — 강제 재저장인데 dirty로 둘 수 없으면(적재 중) `ModifiedPackages`에 넣는다, `bDirtyOnlyInMode`면 편집 모드 밖 변경도), `MarkModifiedPackagesAsDirty`(`:5806` — 메뉴 "Save Modified Landscapes"가 목록을 dirty로 두고 비운다).

- **저장 전 병합.** Strata 레벨 저장(`WorldDocument::SaveLevel`과 자동 저장 사본 `WorldDocument::WriteLevelCopy` — LevelAssetsEditor `SaveLevelCopy`를 부른다) 직전에 병합 처리기(TN2d4c)가 그 World의 남은 예약을 처리한다(TNR18). 저장은 기록부가 쉴 때만 되므로(`CheckIdle`·끌기 없음 — `WorldDocument.cpp:42`, 자동 저장 `AutosaveBlocked`) 이때 열린 Transaction은 없다. 예약은 조작 끝·Transaction 닫기(끌기를 놓을 때 포함)·undo 때 처리하므로, 남는 것은 앞 처리가 실패해 남은 예약뿐이다.
  - **기록하지 않는 쓰기.** 남은 예약 처리는 Transaction을 열지 않는다. 처리기가 Strata의 기록 없는 편집 구간(TNR18 2 — `UnrecordedEditScope`) 안에서 처리한다. 그 구간의 Transaction 밖 값 편집은 기록부 Warning 없이 패키지만 dirty로 두고, 구간이 닫힐 때 `NoteUnrecorded`가 한 번 문서 revision을 올린다. UE도 병합 결과를 기록하지 않는다.
  - **Transaction을 열지 않는 까닭.** 독립 Transaction을 열면 두 가지가 틀어진다. 닫힐 때 redo 목록이 버려진다(`TransactionHistory.h:148` — 자동 저장만으로 사용자의 redo가 사라진다). 또 그것만 undo하면 배치·경계·mip 차이가 옛 값으로 돌아가는데, 원천과 병합 결과는 그대로라 서로 어긋난다(component 필드 undo는 병합을 예약하지 않는다).
  - **undo 뒤 처리도 같은 구간.** undo·redo·Cancel 적용 뒤의 처리(TN2d4c)도 Transaction 밖이라 같은 구간 안에서 한다. 보통은 되돌린 값과 같아 쓰지 않는다. 앞 처리가 실패해 남은 예약이 있을 때만 쓴다.
  - **실패.** 처리가 실패하면 Error를 남기고 저장은 막지 않는다. UE `PreSave`도 저장을 막지 않는다. 남은 예약은 다음 처리 때 다시 한다.
  - **나머지.** 잔디 맵·Nanite는 TN11·렌더 단계다. 레벨을 다시 저장하는 commandlet(TN2e)은 `WorldDocument`를 거치지 않아 TNR18 hook이 닿지 않으므로, 저장 전에 `TerrainWorldMerge::Process`를 직접 부른다.
- **재저장 목록.** 등록 맞추기(2.7절 TN2c1 — region에 공유 속성 복사·transform 맞춤)가 적재 중 바꾼 proxy는 그때 dirty로 둘 수 없어 `TerrainInfo` 재저장 목록(`ModifiedProxyCount`·`ModifiedProxyAt`)에 든다. 병합 처리기는 목록 proxy의 패키지를 dirty로 두고 목록을 비운다(UE `MarkModifiedPackagesAsDirty`). 쓰는 함수는 셋이다: `TransactionHistory::MarkPackages`(기록 없이 dirty), `NoteUnrecorded`(문서 revision 통지), 새 함수 `TerrainWorldSubsystem::ClearModifiedProxies(guid)`(에디터 데이터 빌드만 — `#if ROCKS_WITH_EDITOR_DATA`, `RequestFullMerge`·`PruneGone`과 같은 자리). 비운 뒤 저장이 그 패키지를 쓴다.
  - **열린 Transaction이 없을 때만.** 열린 Transaction 안의 `MarkPackages`는 그 Transaction에 기록 밖 변경 표지를 켜고(`TransactionHistory.cpp:408` — 버려도 dirty를 되돌리지 않는다), `NoteUnrecorded`는 열린 Transaction이 없을 때의 함수다. 그래서 비우는 때는 넷이다: 편집 World 시작(EW1 `started`) 뒤, `TransactionListener`의 `Finalized`·`UndoApplied`·`RedoApplied`·`Canceled` 통지 뒤, 저장 전 처리 안. 모두 기록 없는 편집 구간 안에서 한다.
  - **추적기가 없으면 비우지 않는다.** 패키지 dirty 추적기가 없으면(`WorldDocument`가 `TrackLevels`를 하지 않은 기록부) `MarkPackages`가 아무것도 하지 않는다. 그때는 목록을 비우지 않는다. 추적기가 있는지는 `TransactionHistory::HasPackageTracker()`로 본다(TNR18 3). Rocks에는 편집 모드에서만 dirty로 두는 설정(UE `bDirtyOnlyInMode`)이 없다: 바뀐 것은 늘 dirty이고 메뉴 "Save Modified Landscapes"도 두지 않는다(목록이 늘 바로 비므로 할 일이 없다).
- **시험**(12.2절):
  - 실패로 남은 예약이 저장 전 처리되고, 그 쓰기가 Transaction을 만들지 않음: undo 수 그대로, redo 목록 유지, 기록부 Warning 0, 패키지 dirty, revision 한 번.
  - 처리 실패 때 Error를 남기고 저장은 계속.
  - undo 뒤 처리가 같은 구간에서 됨: 보통은 쓰기 0, 남은 예약이 있으면 Warning 없이 씀.
  - 적재 맞추기로 바뀐 region 패키지가 시작 뒤 dirty가 되고 목록이 빔.
  - 열린 Transaction 동안에는 목록을 비우지 않고 `Finalized` 뒤에 비움.
  - 추적기가 없으면 목록을 비우지 않음.
  - 그 뒤 등록(undo로 되살린 region)도 다음 통지 때 dirty.
