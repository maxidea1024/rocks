# Rocks 지형(Terrain) — 8.10 칠하기 도구

[지형 README](README.ko.md)의 일부다. 붓과 편집 모드의 바탕은 [8.9절](08-SculptTools.ko.md), 파일은 [8.9.8절](08-ImportExport.ko.md), 칠 layer의 데이터는 [2.6절](02-DataModel.ko.md)과 [5절](05-EditLayers.ko.md)이다.

### 8.10 TN8 — 칠하기(2026-12-24, 개정 189–190)

줄임말: PT = `LE/Private/LandscapeEdModePaintTools.cpp`, EO = `LE/Public/LandscapeEditorObject.h`, EI = `L/Private/LandscapeEditInterface.cpp`, TL = `LE/Private/LandscapeEditorDetailCustomization_TargetLayers.cpp`, IL = `LE/Private/LandscapeEditorDetailCustomization_ImportLayers.cpp`.

칠 layer(UE target layer)의 weight를 붓으로 고치고, 지형이 쓰는 칠 layer 목록과 layer info 에셋을 편집기에서 만들고 관리하고, weight를 파일로 주고받는다.

#### 8.10.1 단계

| 단계 | 내용 | 모듈 |
| --- | --- | --- |
| TN8a | 계산: 칠 도구 넷의 식, 칠 제한, component의 허용 목록, 섞기 묶음 | `Terrain`, `TerrainTools` |
| TN8b | 편집 모드: Paint 탭과 도구 다섯, 지금 칠 layer, 설정과 줄, 허용 목록 칠하기, Visibility의 칠 제한 | `TerrainEditor` |
| TN8c | 칠 layer 조작: 더하기, 이름 바꾸기, 지우기, layer info 바꾸기, 채우기, 비우기. layer info 에셋 만들기와 찾기 | `TerrainTools`, `TerrainEditor` |
| TN8d | Target Layers 묶음: 목록, 차례, 거르기, 메뉴, 썸네일 | `TerrainEditor` |
| TN8e | weight 파일: 형식, 가져오기와 내보내기, 새 지형의 칠 layer, 상자의 weight, 명령줄 | `TerrainTools`, `TerrainEditor` |

TN8c와 TN8d의 세부는 각 단계를 시작할 때 이 절에서 확정한다. 아래에는 UE에서 확인한 규칙과 정한 것을 적는다.

#### 8.10.2 TN8a — 계산

**값.** 리플렉션 struct `TerrainPaintValues`(`TerrainTools/World`). Sculpt와 다른 것만 갖는다. 잡음, 평균 반경, Flatten 방식, 붓 모양, 영역 mask는 UE처럼 두 탭이 `TerrainSculptValues`를 나누어 쓴다.

| 필드 | 기본 | 화면 이름 | UE |
| --- | --- | --- | --- |
| `strength` | 0.3 (0–10, 끌기 0–1) | Tool Strength | `PaintToolStrength` |
| `usesTargetValue`, `targetValue` | 거짓, 1 (0–10, 끌기 0–1) | Use Target Value | `bUseWeightTargetValue`, `WeightTargetValue` |
| `brushRadius` | 2048 | Brush Size | `PaintBrushRadius` |
| `brushFalloff` | 0.5 | Brush Falloff | `PaintBrushFalloff` |
| `restriction` | None | Painting Restriction | `PaintingRestriction` |
| `exclusiveMode` | RequiresNoCtrl | Exclusive Paint Mode | `WeightBlendedTargetLayerPaintMode` |

`BrushValues(shared)`는 `shared`의 세기, 반경, 감쇠를 칠하기의 것으로 바꾼 `TerrainSculptValues`다. 붓 값을 만드는 함수(`TerrainStrokeValues`)와 붓의 화면 표시가 이것을 받으므로 두 탭이 같은 길을 쓴다.

**세기.** `paintStrength = pow(strength, paintStrengthGamma)`이고 펜 압력을 곱한다(PT:102–104). 압력은 `TerrainBrushPosition::pressure`(0–1, 마우스는 1)이고 적용마다 마지막 자리의 것을 쓴다. Sculpt의 붓도 같은 값을 도구 세기에 곱한다. 지수는 프로젝트 설정 `TerrainSettings::paintStrengthGamma`(2.2)다. dt는 곱하지 않는다(UE).

**Paint**(PT:250–460). 고른 칠 layer 하나를 올리고, 배타 칠이면 같은 섞기 묶음의 다른 layer를 내린다.

- 움직임은 올림과 내림 둘이다.

| layer | Shift 없음 | Shift |
| --- | --- | --- |
| 고른 layer | 올림 | 내림 |
| 같은 묶음의 다른 layer(배타일 때) | 내림 | 그대로 |
| 같은 묶음의 다른 layer(배타가 아닐 때) | 그대로 | 그대로 |

- 양 `amount = round(붓 값 · max(paintStrength · 255, 1))`. `paintStrength`가 0이면 아무것도 하지 않는다.
- 올림 `min(max(소스 + amount, 현재), 255)`, 내림 `max(min(소스 − amount, 현재), 0)`.
- 소스는 지금 값이다. `TerrainSettings::disablePaintingStartupSlowdown`이 거짓이면 `lerp(누르기 전 값, 지금 값, min(누적 · 0.05, 1))`이고, 누적은 그 누름에서 정점이 받은 붓 값의 합이다(layer마다).
- Use Target Value이면 올림이 `lerp(현재, 목표, clamp(붓 값 · paintStrength, 0, 1))`이다. 목표는 `min(255 · targetValue, 255)`를 버린 정수다. 내림은 위 식 그대로다(PT:397).
- 목표로 가는 값은 목표 쪽으로 올림하거나 버린다(Flatten과 같다). UE는 0 쪽으로 버려서, 아래에서 올라가는 값이 목표에 닿지 못하고 멈춘다. 세기 0.3이면 255를 향해 칠해도 241에서 멈춘다. 이것은 옮기지 않는다.

**배타 칠.** UE 5.8의 배타 칠은 합을 255로 맞추는 계산이 아니라, 같은 묶음의 다른 layer에 거는 반대 방향의 붓이다. 합을 맞추는 일은 병합이 한다(5.3절). 묶음은 섞기 방식이 None이 아닌 layer를 (방식, 묶음 이름)으로 나눈 것이다(`Landscape.cpp` `GetTargetLayerBlendGroups`). 묶음 이름은 PremultipliedAlphaBlending에서만 쓴다(`MakePaintLayerBlend`).

| `TerrainExclusivePaintMode` | 화면 이름 | 배타인 때 |
| --- | --- | --- |
| `RequiresCtrl` | Hold Ctrl | Ctrl을 누름 |
| `RequiresNoCtrl` | Don't Hold Ctrl | Ctrl을 누르지 않음 |
| `Always` | Exclusive | 늘 |
| `Never` | Non-Exclusive | 없음 |

**Smooth, Flatten, Noise.** 고른 layer 하나만 고친다. 묶음의 다른 layer는 그대로다(UE). 아래 edit layer를 합쳐 읽지 않는다.

- Smooth: 8.9절의 두 식(상자 평균, 저역 통과)을 weight에 쓴다. 세기는 `clamp(paintStrength, 0, 1)`이다.
- Flatten: 기준은 누를 때 읽은 weight(쌍선형, 버림) 하나다. Both, Raise, Lower만 있다. 높이의 Interval과 Terrace가 골라져 있으면 Both로 본다. UE는 그때 아무것도 하지 않는데, 화면에 보이는 도구가 듣지 않는 까닭을 알 수 없다. 기울기, 목표 높이, 적용마다 읽기는 weight에 없다.
- Noise(PT:1605–1660): `Use Target Value`가 아니면 `clamp(버림(현재 + 잡음(붓 값 · paintStrength · 255)), 0, 255)`이다. 붓이 작을 때 줄이는 규칙(`MaximumValueRadius`)은 높이만의 것이다. 목표 값이면 크기 127.5의 잡음을 0–255로 옮겨 `targetValue`를 곱한 값이 목적지 d이고, 방식 Add는 현재 ≥ d인 정점, Sub는 d에 `(1 − targetValue) · 127.5`를 더한 뒤 현재 ≤ d인 정점을 건너뛴다. 값은 `clamp(round(lerp(현재, d, 붓 값 · strength)), 0, 255)`이다. 이때만 세기에 지수를 쓰지 않는다(UE).
- 붓이나 Smooth의 둘레가 component 없는 칸에 닿으면 이웃 칸의 weight를 이어 받아 계산한다. 이웃도 없으면 0이다. 높이와 같은 코드(`ReadTerrainGrid`)이고 기본값만 다르다. 저역 통과 필터는 붓 사각형보다 한 정점 넓게 읽는다. UE의 weight용 필터는 붓 안쪽만 읽어 붓 가장자리의 이웃을 보지 못한다.

높이와 같은 식은 `TerrainSculpt`의 함수를 그대로 쓴다. weight를 `TerrainHeightGrid`의 16 bit 자리에 담아 넘기고 0–255로 되돌린다. 식이 하나이므로 두 대상이 갈라지지 않는다. Paint와 weight 잡음의 식은 `TerrainPaint`(`TerrainTools/Paint`)에 둔다.

**칠 제한**(`TerrainPaintingRestriction`, EI:2106–2376). component마다 정한다. 막힌 component의 정점은 그대로 둔다. Paint와 weight용 Smooth, Flatten, Noise, 그리고 Visibility에 듣는다. 막힌 component에서는 배타 칠이 내리는 layer도 그대로 둔다. 내리기만 하면 새 칠 없이 있던 칠만 사라진다. UE의 붓은 덮은 component 하나라도 막히면 적용을 통째로 버린다(`LandscapeEdModeBrushes.cpp:111–164`, `:355–362`). 그러면 막힌 component 옆에서는 붓 반경만큼 칠할 수 없으므로, Rocks는 막힌 component만 뺀다.

| 값 | 화면 이름 | 막히는 component |
| --- | --- | --- |
| `None` | None | 없음 |
| `LayerCount` | Limit Layer Count | 그 edit layer에 이 칠 layer의 평면이 없고, 이미 가진 평면이 `TerrainProxy::maxPaintedLayersPerComponent` 이상(0이면 제한 없음) |
| `ExistingOnly` | Existing Layers Only | 그 edit layer에 이 칠 layer의 평면이 없음 |
| `AllowList` | Component Allow List | 그 edit layer에 이 칠 layer의 평면이 없고, 허용되지도 않음 |

- 허용: component의 `layerAllowList`에 있거나, 병합 결과에 그 칠 layer가 이미 있다. UE는 도구를 켜거나 설정을 바꿀 때 지형의 모든 component를 돌며 칠해진 layer를 목록에 적는다(`UpdateComponentLayerAllowList`, undo할 수 없다). Rocks는 도구를 켜는 것만으로 레벨을 고치지 않는다. 대신 칠할 때, 고치는 component가 그 layer를 이미 보이고 있거나 고친 edit layer에 그 평면이 있는데 목록에 없으면 같은 Transaction에서 목록에 더한다. 그래서 다 지운 뒤에도 다시 칠할 수 있다.
- 경계: 막힌 component가 하나라도 가진 정점은 읽은 값으로 되돌린다. 막힌 component에는 평면이 없으므로 그 값은 0이다. 그래서 세 제한 모두 경계에서 값이 갈라지지 않는다. UE는 허용 목록에서만 이렇게 하고(`IsLayerAllowed`), 다른 둘은 경계 정점의 값이 두 component에서 달라진다. Rocks에서 그런 상태는 레벨을 열 때 고칠 오류다(5.5절).
- 처음 칠한 layer의 평면을 만드는 것과 모두 0이 된 평면을 없애는 것은 `WriteWeights`가 이미 한다(5.5절).
- 쓰기: `TerrainPaintBlock`(`TerrainTools` 안쪽)이 막힌 component를 찾고, 계산이 끝난 `TerrainLayerWeights`에서 그 정점들을 되돌린 뒤 쓴다. 0만 받는 component에는 `WriteWeights`가 평면을 만들지 않으므로 쓰기는 바꾸지 않는다. 배타 칠이 내리는 layer도 같은 정점을 되돌린다.

**허용 목록.** `TerrainComponent::layerAllowList`(`Array<SoftObjectRef<TerrainLayerInfo>>`, EditorOnly, 세부 창의 고급)다. UE 같은 이름의 배열이다.

- `ChangeTerrainLayerAllowList(world, terrainGuid, components, layerInfo, isAllowed, layerGuid, sink)`: 목록에 더하거나 뺀다. 뺄 때는 고른 edit layer에서 그 칠 layer의 평면도 없앤다(UE `DeleteLayer`는 지금 편집하는 edit layer만 본다). 이웃이 함께 가진 경계의 정점도 0이 된다. 목록이 이미 그대로인 component의 목록은 건드리지 않는다. 결과는 목록이 바뀐 component의 수다. 목록에 없던 component의 칠을 지운 것은 세지 않는다(기록은 sink에 남는다).
- 다른 edit layer가 그 칠 layer를 보이고 있으면 뺀 뒤에도 허용이다(위 규칙).
- 필드는 `EditObjects`(출처 Tool)로 바꾸므로 열린 Transaction에 기록된다.
- 구멍은 칠 layer 목록에서 고르지 않으므로, 아직 구멍이 없는 component의 허용은 세부 창의 `layerAllowList`에서만 더한다(UE와 같다).

**`TerrainPaintStroke`**(`TerrainTools/World`). 누름 하나를 갖는다.

- `TerrainPaintStroke(tool, terrainGuid, layerGuid, layerInfo)`. 도구는 `TerrainPaintTool { Paint, Smooth, Flatten, Noise }`다.
- `SetRules(TerrainPaintRules{strengthGamma, slowsStart})`: 프로젝트 설정의 두 값이다. 기본은 2.2와 거짓이다.
- `SetPeers(layers)`: 같은 섞기 묶음의 다른 칠 layer다. `CollectTerrainBlendPeers(info, source, 칠 layer, out)`가 지형의 칠 layer 테이블과 `TerrainPaintLayerSource`로 모은다. 읽지 못한 layer info는 Warning을 남기고 뺀다. 구멍 layer와 섞기 방식 None인 layer는 들지 않고, 고른 layer가 그러면 비어 있다.
- `Apply(world, shared, paint, brush, positions, isExclusive, sink)`: 결과와 오류는 `TerrainSculptStroke::Apply`와 같은 약속이다. 바뀐 정점의 component에 weight 병합을 예약한다. 모든 값을 계산한 뒤 layer마다 쓴다.
- `FindComponents(world, shared, brush, positions, out)`: 붓 값이 0보다 큰 정점을 가진 component다. 허용 목록 칠하기와 화면 표시가 쓴다. 구멍 붓의 같은 함수를 `TerrainStrokeValues` 쪽으로 옮겨 함께 쓴다.
- 누름의 시작 값과 누적은 `slowsStart`일 때만, 정점 256 × 256 타일로 늘려 가며 갖는다.
- `TerrainHoleStroke::Apply`도 `restriction`을 받는다.

이미 구멍을 낼 수 없는 component를 덮은 적용은 통째로 막힌다(8.9.6절). 그래서 구멍 쓰기에 머티리얼 판정을 더 넣지 않는다. Collapse는 있던 구멍을 그대로 둔다(5.5절).

#### 8.10.3 TN8b — 편집 모드

**도구.** Paint 탭의 도구 막대는 Paint, Smooth, Flatten, Noise, Region Selection 차례다(`SLandscapeEditor.cpp:272–279`). `TerrainToolKind`에 `Paint`, `PaintSmooth`, `PaintFlatten`, `PaintNoise`, `PaintMask`를 더한다. 같은 이름의 도구라도 종류가 다르면 탭이 하나로 정해지고 탭마다 마지막 도구를 따로 기억한다. 화면 이름과 아이콘은 Sculpt의 것과 같다. 기본 도구는 Paint다. Paint만 새 아이콘 `Terrain/Paint`를 그린다.

| 도구 | 붓 | 멈춘 채 적용 | 제목(undo) |
| --- | --- | --- | --- |
| Paint | Circle, Alpha, Pattern, Component | `applyWithoutMovingPaint` | Terrain Editing: Paint |
| PaintSmooth, PaintFlatten, PaintNoise | Circle, Alpha, Pattern | 같음 | Smooth, Flatten, Noise |
| PaintMask | Circle, Alpha, Pattern | 같음 | Terrain Editing: Mask |

**지금 칠 layer.** `TerrainToolTarget::PaintLayer()`는 고른 칠 layer의 이름이다. 고른 것이 지형에 없으면 목록의 첫 layer다(구멍 layer는 빼고). 지형을 바꾸면 잊는다. 지운 layer가 undo로 돌아오면 다시 그 layer를 쓴다(edit layer와 같은 규칙).

누를 수 없는 까닭은 지금처럼 놓을 때 창으로 보인다(`TerrainEditBlock`). edit layer의 까닭을 먼저 본다(UE `CanEditTargetLayer`).

| 까닭 | 때 |
| --- | --- |
| `NoPaintLayer` | 지형에 칠 layer가 없다 |
| `NoLayerInfo` | 고른 칠 layer에 layer info가 없다. UE 문구: "This layer has no layer info assigned yet. You must create or assign a layer info before you can paint this layer." |
| edit layer의 까닭 | 8.9.3절과 같다 |

PaintMask는 보지 않는다.

**누름.** `TerrainPaintEffect`가 `TerrainPaintStroke`를 갖는다. 만들 때 묶음의 다른 layer를 모은다. Ctrl은 적용마다 모은 자리의 마지막 것을 본다(`TerrainBrushPosition`에 `isAlternate`를 더한다 — UE `bAlternateModifierPressed`). Shift는 지금의 `isInverted`다. Ctrl을 누른 채 시작할 수 있는지는 Sculpt와 같이 편집기의 조작 설정을 따른다(UE `LandscapeEdMode.cpp:2036–2040`).

**허용 목록 칠하기.** 칠 제한이 Component Allow List이고 도구가 Paint일 때, `=`이나 `-`를 누른 채 누르면 값을 칠하지 않고 붓 아래 component의 목록을 고친다. `=`은 더하고 `-`는 뺀다. 어느 쪽인지는 누를 때 정한다(PT:170–172). Transaction 제목은 "Terrain Editing: Paint"다. 이 도구가 아니거나 제한이 다르면 두 key는 먹지 않고 다음 처리기로 넘긴다. 이 누름은 멈춘 채 다시 적용하지 않는다(목록은 한 번이면 끝난다).

**칠할 수 없는 자리의 표시.** 붓을 올린 자리에 칠 제한이 막지 않은 component가 하나도 없으면 둥근 붓을 칠할 수 없는 색으로 그린다. Component 붓은 칠할 수 있는 component만 표시하고, 모두 막혔으면 붓 아래 전부를 칠할 수 없는 색으로 표시한다. `=`을 누른 동안에는 목록을 고칠 수 있는 자리이므로 보통 색이다. 표시는 `KeepTerrainPaintable`로 정한다. 칠하기가 쓰는 규칙과 같은 함수다.

**새 layer가 바로 보이기.** 배치가 바뀌는 병합은 Inspector의 끌기처럼 닫히지 않은 필드 편집이 있을 때만 미룬다(5.7절 TN2d4c2). 붓은 그런 편집을 열지 않으므로 누르는 동안에도 배치와 조합 머티리얼이 바뀌고 그 필드는 같은 Transaction에 기록된다. 새 조합의 셰이더가 준비될 때까지는 옛 조합으로 그린다(14.4절). 시험으로 고정한다.

**설정.** `TerrainToolSettings`에 `paint`(`TerrainPaintValues`)와 `applyWithoutMovingPaint`(참)를 더하고 사용자 설정(`TerrainEditorUserSettings`)에 저장한다. 세기와 크기를 바꾸는 키, 끌어서 크기 바꾸기는 지금 탭의 값을 고친다. Flatten Mode와 Smooth, Noise의 줄은 Sculpt 탭과 한 값을 함께 쓴다. 높이에만 있는 Flatten 방식이 골라져 있으면 Paint 탭은 Both로 보이고 그렇게 칠한다.

**줄.**

| 묶음 | 줄 | 도구 |
| --- | --- | --- |
| Tool Settings | Tool Strength | 모두 |
| | Use Target Value | Paint, Noise |
| | Filter Kernel Radius, Detail Smooth | Smooth |
| | Flatten Mode(셋) | Flatten |
| | Noise Mode, Noise Scale | Noise |
| | 영역 단추와 mask 두 줄 | 8.9.6절과 같음 |
| Brush Settings | Brush Size, Brush Falloff, Apply Without Moving, 그림 붓과 Component 붓의 줄 | 8.9절과 같음 |
| Target Layers | Painting Restriction | Paint, Smooth, Flatten, Noise, Visibility |
| | Exclusive Paint Mode | Paint |
| | 목록(TN8d) | Paint 탭의 도구 넷, Visibility |

Limit Layer Count이고 지형의 `maxPaintedLayersPerComponent`가 0이면 제한이 없다는 안내를 줄 아래 보인다. UE는 말하지 않는다.

**Visibility.** 칠 제한을 따른다. 구멍을 보일 수 없다는 주의 상자는 Tool Settings에서 Target Layers로 옮긴다(UE의 자리).

#### 8.10.4 TN8c — 칠 layer 조작과 layer info

TN8c1은 조작, TN8c2는 layer info 만들기다.

**조작**(`TerrainTools/World/TerrainTargetLayerOps.h`). 모두 열린 Transaction에 기록되고 실패하면 까닭을 남긴다.

| 함수 | 하는 일 |
| --- | --- |
| 더하기 | 주인 `targetLayers`에 이름을 더한다. 빈 이름, 구멍 layer 이름, 이미 있는 이름은 거부한다. 새 이름의 기본은 `Layer_<수>`다 |
| 지우기 | 목록에서 빼고 모든 edit layer에서 그 layer info의 weight와 빼기 표시를 없앤다. component의 `layerAllowList`에서도 뺀다. UE의 `DeleteLayer`는 고른 edit layer에서만 지워 나머지에 쓸 수 없는 칠이 남는다 |
| layer info 바꾸기 | 모든 edit layer의 weight 평면과 빼기 표시를 새 layer info로 옮긴다. 이미 새 것의 평면이 있으면 두 weight를 더해 255에서 자른다(UE `ReplaceLayer`). 그 평면의 alpha는 그대로다. null이면 weight를 없앤다. 빼기 표시는 edit layer마다 옮긴 칠을 따르고, 새 것의 칠이 이미 있던 edit layer에서는 하나라도 빼기면 빼기다. 지금 layer info가 없으면 목록의 칸만 채운다. `layerAllowList`의 옛 layer info도 새 것으로 바꾼다(null이면 뺀다) |
| 이름 바꾸기 | 목록의 자리는 그대로고 layer info를 떼어 낸다(UE). layer info가 자기 이름을 갖기 때문이다. 떼어 낸 layer info로 칠한 값은 지형에 남고, 그 layer info를 다시 고르면 이어진다. 대소문자만 바꾸면 같은 이름이다 |
| 채우기 | `FillTerrainEditLayerPaintLayer`(`TerrainEditLayerOps.h`). 고른 edit layer에서 그 layer를 모두 255로 쓴다. 다른 칠 layer와 칠 제한은 보지 않는다. 거부는 비우기와 같다 |
| 비우기 | `ClearTerrainEditLayerPaintLayer`가 이미 있다 |

- 지우기와 layer info 바꾸기는 숨기거나 잠근 edit layer도 바꾼다(UE). spline layer는 건너뛴다: 목록이 바뀌면 spline에서 다시 칠한다(8.12.3절).
- 진행 중 편집과 목록 바꾸기를 막는 타입은 칠을 건드리기 전에 본다.
- 스트리밍으로 내려간 구역의 component는 보지 않는다. 그 칠은 옛 layer info로 남는다(UE와 같다).
- 구멍 layer의 이름과 layer info, 다른 칠 layer가 쓰는 layer info는 거부한다. 이미 두 칠 layer가 한 layer info를 함께 쓰는 지형이면 지우기와 바꾸기가 그 칠을 건드리지 않는다.
- layer info 안의 이름과 목록의 이름이 같은지는 편집기가 고를 때 본다("Can't use this layer info because the layer name does not match"). TerrainTools는 에셋을 열지 않는다.
- undo 기록은 평면을 옮기면 두 주인만(`TerrainWeightPlaneRecord`), 빼면 평면의 사본을 쥔다. 큰 지형에서 layer info를 바꿔도 기록이 작다.
- 이름은 글자를 칠 때마다 `CheckTerrainTargetLayerName`으로 본다. 이름 pool에 넣지 않는다.

**layer info 만들기.** 에셋을 다루는 일은 편집기 쪽(`TerrainEditor`의 `Private/Layers/`)에 있다.

| 곳 | 하는 일 |
| --- | --- |
| `TerrainLayerInfoNames` | 폴더와 파일 이름의 규칙이다. 에셋을 열지 않는다 |
| `TerrainLayerInfoAssets` | layer info를 만들고, 이름으로 찾고, 에셋의 layer 이름을 읽는다 |
| `TerrainPaintLayerEditing` | 목록을 바꾸는 명령이다. 명령마다 Transaction 하나이고, 실패한 까닭을 알림으로 남긴다. Target Layers 패널(TN8d)과 메뉴가 쓴다 |

- 폴더는 사용자 설정 "Target Layer Asset File Path"를 켰고 비어 있지 않으면 그 폴더, 아니면 레벨 옆의 `<레벨 경로>_sharedassets`다. 우리 레벨은 늘 경로가 있으므로 UE가 저장하지 않은 레벨에 쓰는 마지막 폴더 규칙은 없다. 설정은 `TerrainToolSettings`의 `usesLayerInfoFolder`와 `layerInfoFolder`이고, 다른 도구 값처럼 사용자 층에 저장한다.
- 파일 이름은 `<layer>_LayerInfo`, 있으면 `_LayerInfo_1`부터 붙인다. 에셋 이름에 쓸 수 없는 문자는 `_`로 바꾸고, 이름 구성 요소의 상한(64 byte)을 넘는 layer 이름은 글자 경계에서 자른다.
- `TerrainSettings::defaultLayerInfoObject`가 있으면 그 에셋의 사본이고 아니면 새 에셋이다. 옮기거나 이름을 바꾼 에셋은 옛 경로로도 찾는다(`AssetService::FindEntry`). 설정한 에셋이 없거나 layer info가 아니면 Warning을 남기고 새 에셋을 만든다. 이름과 기본값은 `ApplyNewLayerInfoDefaults`, `ApplyCopiedLayerInfoDefaults`가 채운다(2.6절).
- 사본으로 만드는 길은 Strata의 `EditorAssetSession::CreateAssetFrom`이다. 복제하고, 채우고, 저장하는 일이 한 쓰기 구간이고 기록은 만들기 하나다. 필드를 하나씩 옮기지 않으므로 layer info에 필드가 늘어도 빠지지 않는다.
- 에셋 만들기는 에셋 기록에 남고 레벨 Transaction에는 들지 않는다. 레벨의 undo는 layer info를 고른 것만 되돌리고 에셋은 남긴다(UE).
- 에셋 태그 `layerName`을 낸다(`RegisterTerrainLayerInfoTags`). layer info를 고르는 칸은 이 태그로 같은 이름의 에셋만 보인다. 태그가 없는 에셋(태그가 생기기 전에 저장한 것)은 열어서 이름을 읽는다(UE). 이름 비교는 이름 토큰처럼 ASCII 대소문자를 가리지 않는다. 구멍 layer의 layer info는 이름이 있어도 찾기에서 뺀다.
- UE에는 layer info를 일반 메뉴로 만드는 길이 없다. 우리도 `TerrainLayerInfo` 에셋 종류에 만들기를 두지 않는다.
- 찾기는 정한 폴더와 그 아래 폴더에서 같은 이름의 에셋을 찾는다. 여럿이면 정한 폴더에 가장 가까운(경로가 가장 짧은) 것이다. UE는 폴더 경로의 편집 거리로 고르는데, 아래 폴더끼리는 결과가 같다.

| 명령 | 하는 일 | undo 이름 |
| --- | --- | --- |
| 더하기 | `Layer_<수>`를 더하고 고른다 | Create a Target Layer |
| 머티리얼에서 만들기 | 지형과 component가 쓰는 모든 머티리얼의 칠 layer 이름(7.9.6절) 가운데 목록에 없는 것을 더한다. 구멍 layer는 뺀다 | Create Target Layers from Assigned Materials |
| 자동으로 채우기 | 빈 layer만 또는 모든 layer에, 찾은 에셋을 넣는다. 고르면 없는 것을 새로 만든다 | Auto-Fill Target Layer Assets |
| 이름 바꾸기 | 위 조작과 같다 | Rename Target Layer |
| 채우기 | 고른 edit layer에서 채운다 | Filling Terrain Layer |
| 비우기 | 고른 edit layer에서 비운다 | Clear Edit Layer <이름> Data |
| layer info 고르기 | 에셋의 이름이 layer 이름과 다르면 거부한다("Can't use this layer info because the layer name does not match") | Assigning Asset to Target Layer |
| layer info 만들기 | 빈 layer에 새 에셋을 만들어 넣는다 | Creating New Terrain Layer |
| 지우기 | 위 조작과 같다. 묻는 일은 패널이 한다 | Delete Layer |

- 명령은 진행 중인 붓을 끝내고 시작한다. 편집을 막은 동안(Tryout 등)이나 다른 편집이 열려 있으면 까닭을 알리고 하지 않는다. 에셋을 만들기 전에 본다.
- 지워진 에셋을 가리키는 layer는 layer info가 없는 것으로 본다(UE). 만들기와 자동으로 채우기가 새 것을 넣으면 옛 것으로 칠한 값이 새 것으로 옮겨진다.
- 이름 바꾸기를 undo하면 칠할 layer는 첫 layer가 된다. 고른 것은 undo에 들지 않는다(UE).
- 자동으로 채우기는 에셋을 모두 찾고 만든 뒤에 Transaction을 연다. 한 layer가 거부되어도(다른 layer가 쓰는 layer info) 나머지는 채운다.

#### 8.10.5 TN8d — Target Layers 묶음

UE의 자리와 흐름을 그대로 따른다(TL). 세 단계다.

| 단계 | 내용 |
| --- | --- |
| TN8d1 | 목록의 값: 차례, 거르기, 줄마다의 값, 더할 명령 |
| TN8d2 | 화면: 헤더, 줄, 메뉴, 끌기, 대화상자, 안내 |
| TN8d3 | 썸네일. layer 하나만 칠한 지형 머티리얼을 구에 그린다(RocksStrata 52장의 썸네일 서비스) |

**어디에 보이나.** Sculpt 탭과 Paint 탭의 Mask를 뺀 모든 도구다. 도구가 고치는 대상의 줄만 보인다.

| 도구 | 줄 |
| --- | --- |
| Visibility | "Visibility" 하나 |
| Sculpt 탭의 다른 도구 | "Heightmap" 하나 |
| Paint, Smooth, Flatten, Noise(Paint 탭) | 칠 layer마다 하나 |

**묶음의 차례.**

1. Painting Restriction(칠 도구와 Visibility), Exclusive Paint Mode(Paint).
2. Default Layer Asset Path: 이름 앞의 체크 상자로 켜고, 값은 읽기 전용 경로 칸과 폴더 단추다. 단추는 폴더 선택 창("Set Target Layer Asset File Path")을 연다. 끄면 레벨 옆 폴더의 경로가 흐리게 보인다.
3. 구멍을 보일 수 없다는 주의.
4. "Layers" 헤더 줄. 칠 도구면 수("3 Target Layers")와 단추 셋이 있다.
5. 목록 줄. 칠 도구면 위에 차례 메뉴, 쓰지 않는 layer 메뉴, 거르기 칸이 있다.
6. 안내. 해당하는 것만 보인다.
7. 마지막 명령을 하지 못한 까닭(`TerrainPaintLayerEditing::Notice`).

| 안내 | 때 |
| --- | --- |
| There are currently no target layers assigned to this terrain. … | 칠 layer가 없다 |
| There are target layers with no layer info asset assigned. … | layer info가 없는 layer가 있다(Warning) |
| All target layers assigned to this terrain are currently filtered. … | 모두 걸러졌다. 앞의 주의와 함께 보일 수 있다 |

**헤더의 단추.** Create Layer는 더하고 고른 뒤 바로 이름을 고치게 한다. Create Layers From Assigned Materials는 더할 이름이 없으면 꺼진다. Auto-Fill Target Layer Assets는 묻는 창을 연다: 폴더를 알리는 글, "Create new assets in the default folder if none are found."(처음은 꺼짐), 단추 Unassigned Layers Only, All Layers, Cancel.

**칠 layer 줄.** 왼쪽부터 끌 손잡이, 그림 48, 두세 줄의 값이다.

| 칸 | 내용 |
| --- | --- |
| 그림 | 그 layer만 칠한 머티리얼의 썸네일이다(TN8d3). 준비되기 전과 만들지 못했을 때는 종류 그림이다. 지형의 머티리얼이 그 layer를 쓰지 않으면 물음표 그림이다. 두 번 누르면 layer info 편집기를 연다. Layer Usage 보기에서는 layer info의 표시 색이다 |
| 그림 아래쪽 띠 | 섞기 묶음의 색이다. 방식과 묶음 이름의 해시로 정하므로 늘 같다. 방식이 None이면 없다 |
| 그림 오른쪽 아래 | 지금 도구가 그 layer에 하는 일(올림, 내림)이다. 누른 Shift와 Ctrl을 따른다 |
| 이름 | 굵은 글이고 그 자리에서 고친다 |
| 섞기 방식 | 이름 오른쪽의 글이다. 이름 있는 묶음이면 묶음 이름을 덧붙인다 |
| layer info | 이름이 같은 에셋만 고를 수 있는 에셋 칸, 만들기(없을 때만 켜짐), 지우기 |
| Subtractive Blend | 고른 edit layer에서 빼기로 섞는지다. layer info가 있을 때만 보인다 |
| None, R, G, B | Layer Debug 보기에서 layer info가 있는 줄에만 보인다. 한 채널은 한 layer만 갖는다 |

- 누르면 칠할 layer가 된다. 단추나 칸을 누른 것은 줄을 고르지 않는다.
- 그림의 툴팁은 이름, Blend Method, Blend Group의 이름이다. layer info가 없으면 없다. UE는 묶음의 색도 툴팁에 그리지만, 그 색은 그림의 띠가 늘 보이므로 글만 둔다.
- F2와 Delete 같은 키는 없다(UE도 없다). 이름은 메뉴나 이름을 다시 누르기로 고친다.
- 줄을 끄는 동안의 선은 layer가 정말 들어갈 쪽에 있다. 아래로 끌면 놓을 줄의 아래, 위로 끌면 위다.
- 만들기는 에셋 경로 창("Create New Terrain Layer Info")을 정한 폴더와 `<layer>_LayerInfo`로 연다. 만든 에셋은 Asset Browser에 보인다.
- 지우기는 "Are you sure you want to delete this layer?"를 묻는다.

**오른쪽 메뉴**("Layer Actions").

| 항목 | 줄 | 하는 일 |
| --- | --- | --- |
| Import From/Export To File... | 모두 | Import/Export 도구로 옮긴다 |
| Rename Layer | 칠 layer | 이름을 고치기 시작한다 |
| Fill Layer | 칠 layer | layer info가 있을 때만 켜진다 |
| Clear Heightmap Layer, Clear Weightmap Layer, Clear Visibility Layer | 줄마다 하나 | 고른 edit layer에서 그 대상을 비운다. 할 수 없으면 꺼지고 툴팁이 까닭이다 |

UE의 Rebuild Materials는 두지 않는다. 조합 머티리얼은 내용으로 이름을 정하는 파생 에셋이라(14.4절) 소스가 바뀌면 스스로 다시 만들어진다. 다시 만들 것이 남는 때가 없다.

**차례.** 지형에 저장한다(`Terrain`의 EditorOnly 필드). 바꾸면 레벨의 undo 하나다. UE는 undo에 남기지 않고 레벨을 저장할 것으로 표시하지도 않아, 정한 차례를 잃을 수 있다.

| `TerrainTargetLayerOrder` | 메뉴 이름 | 차례 |
| --- | --- | --- |
| `Default` | Default | 목록에 더한 차례 |
| `Alphabetical` | Alphabetical | 이름. ASCII 대소문자를 가리지 않는다 |
| `BlendMethod` | By Blend Method | Premultiplied Alpha, Final Weight, None, layer info 없음. 같으면 이름 없는 묶음이 먼저, 묶음 이름, layer 이름 |
| `Custom` | Custom | `targetLayerCustomOrder`. 거기에 없는 layer는 뒤에 목록 차례로 |

- `isTargetLayerOrderDescending`은 거꾸로다. Custom에서는 고를 수 없고 듣지 않는다.
- 줄을 끌어 놓으면 지금 보이는 차례에서 옮긴 결과를 `targetLayerCustomOrder`에 쓰고 Custom이 된다. 걸러져 보이지 않는 layer도 차례를 지킨다. 처음 Custom을 고르면 지금 보이는 차례가 그대로 저장된다.
- 이름 바꾸기는 저장한 차례의 이름도 바꾸고, 지우기는 뺀다.

**거르기.** 빈칸으로 나눈 낱말이 모두 들어 있는 이름만 보인다. ASCII 대소문자는 가리지 않는다. 글은 모드가 기억하고 저장하지 않는다. "Hide unused layers"(도구 설정 `showsUnusedLayers`, 사용자 층에 저장)면 layer info가 없거나 병합 결과에 칠이 없는 layer를 숨긴다. 쓰는지는 component의 weightmap 자리로 안다.

**코드.**

| 곳 | 하는 일 |
| --- | --- |
| `TerrainTargetLayerOps` | `ReadTerrainTargetLayerOrdering`과 `SetTerrainTargetLayerOrdering`(`TerrainTargetLayerOrdering{order, isDescending, names}`를 한 번에 쓴다). 이름을 바꾸거나 지우면 사용자 차례의 이름도 따라간다 |
| `TerrainMaterialLayers`(`Private/Layers`) | 대상 지형의 머티리얼이 쓰는 layer 이름의 캐시. 목록과 "Create Layers From Assigned Materials"가 함께 쓴다 |
| `TerrainLayerOrdering`(`Private/Layers`) | 차례와 거르기의 규칙. World도 에셋도 모른다 |
| `TerrainLayerList`(`Private/Layers`) | 대상 지형에서 줄의 값(`TerrainLayerEntry`)을 모은다. 머티리얼의 layer 이름은 머티리얼 목록이나 에셋 패키지가 바뀔 때만 다시 읽는다 |
| `TerrainPaintLayerEditing` | 더하는 명령: `SetOrder`, `MoveLayer`, `SetSubtractive`, `CreateLayerInfoAt`, `ClearHeights`, `ClearHoles` |
| `TerrainEditMode` | `LayerAction(layer, held)`: 지금 도구와 누른 수식키로 정한 올림, 내림, 없음. `SetLayerDebugChannel(layer, channel)`: Layer Debug의 색 하나를 layer 하나에만 둔다 |
| `TerrainEditPrompter` | 묻는 창 둘을 더한다: `AskRemoveLayer`, `AskAutoFill`(창은 `TerrainAutoFillDialog`) |
| `TerrainToolDocument` | `SetLayerInfoFolder(isUsed, folder)`, `SetShowsUnusedLayers(shows)` |

화면은 `Private/Panel/Layers/`에 있다.

| 클래스 | 하는 일 |
| --- | --- |
| `TerrainLayerSection` | 폴더 줄, 헤더와 단추, 차례와 거르기, 목록, 안내. 패널의 줄(`TerrainPanelLayout`)이 갖는다 |
| `TerrainLayerCommands` | 화면이 부르는 명령. 모드가 끝나면(`Detach`) 남은 줄을 눌러도 아무 일도 없다 |
| `TerrainLayerListView` | 줄 맞추기, 줄의 메뉴, 이름 고치기의 시작 |
| `TerrainLayerRow` | 줄 하나: 칸, 고르기, 끌기 |
| `TerrainLayerThumbnail` | 그림, 묶음 색의 띠, 올림과 내림의 표시 |
| `TerrainLayerDragOperation` | 끄는 layer와 그 지형. 다른 지형의 목록은 받지 않는다 |

| 고친 곳 | 내용 |
| --- | --- |
| Inspector | `InspectorAssetEntryArgs::filter`: 고를 수 있는 에셋을 더 거른다. 고르기, 붙여넣기, Use Selected에 모두 듣는다 |

- 줄의 요소는 이름이 같으면 다시 쓴다. 값만 바뀐 때 요소를 새로 만들면 고치던 이름이 사라진다.
- 그림은 누른 수식키를 프레임마다 창에서 읽는다. 초점이 viewport에 없어도 된다(UE와 같다). 보기 모드도 프레임마다 읽는다.
- 새 layer의 이름 고치기는 줄이 배치된 다음 프레임에 시작한다. 그 줄이 걸러져 있으면 시작하지 않는다.

**썸네일(TN8d3).** 그 layer의 weight만 1인 머티리얼을 구에 그린다(UE `CreateLandscapeLayerThumbnailMIC` — `L/Private/LandscapeUtils.cpp:524–561`). 그리기, 저장, 줄 세우기는 Strata 썸네일 서비스([52장](../RocksStrata/52-AssetThumbnails.ko.md))가 하고, 지형은 그릴 에셋만 준다.

- **그릴 에셋(TND41).** 파생 에셋([에셋 시스템 24장](../AssetSystem/24-DerivedAssets.ko.md)) 생성기 `TerrainLayerPreview`(모듈 TerrainMaterial)다. 원본은 지형 머티리얼, 값은 접은 layer 이름 하나다. 결과는 원본을 부모로 하는 `MaterialInstance`이고, `staticLayerWeights`가 그 layer 하나, 정점 입력은 `StaticMesh`만이다. 타입이 머티리얼 instance이므로 머티리얼 편집기가 등록한 구 썸네일이 그대로 그린다. 지형 모듈은 따로 등록하지 않는다.
- **weight 1.** UE는 흰 weightmap 텍스처를 꽂는다. Rocks는 `StaticLayerWeightOverride::weightmapIndex`에 `material::FullLayerWeight`를 넣는다. 번역기가 텍스처를 읽지 않고 상수 1을 쓴다. 쓰지 않는 layer의 텍스처 읽기까지 셰이더에서 사라진다. 도달 판정 모드에서는 상수로 접지 않는다(14.6.2절). 지형 조합은 이 값을 만들지 않는다.
- **머티리얼.** 줄의 layer를 쓰는 첫 머티리얼이다. 지형 Actor, 구역, component 순으로 본다. UE는 Actor의 머티리얼만 봐서, component에만 있는 layer는 칠하지 않은 모습이 나온다. New 도구의 줄은 고른 머티리얼이다.
- **쥐는 동안.** 줄의 그림이 `DerivedAssetUse`와 썸네일 토큰을 쥔다. layer나 머티리얼이 바뀌면 새로 얻는다. 화면을 보이는 viewport의 `AssetManager`가 아직 없으면 종류 그림으로 두고 다음 맞춤에 다시 얻는다. Layer Usage 보기에서는 표시 색이 그림을 대신하므로 쥐지 않는다.
- **따라가기.** 에셋이나 프로젝트 설정(`displayTargetLayerThumbnails`)이나 보기 모드가 바뀌면 다음 Tick이 패널을 맞춘다. 어느 도구에서나 같다. 썸네일을 준비하지 못한 까닭은 layer마다 한 번만 Warning으로 남긴다.
- **새로 그리기.** 키가 원본 머티리얼과 그 텍스처의 내용이므로(52장 STD341) 머티리얼을 저장하거나 고치면 저절로 바뀐다.
- **끄기.** 프로젝트 설정 `TerrainSettings::displayTargetLayerThumbnails`가 거짓이면 종류 그림이다. layer마다 셰이더를 컴파일하므로 큰 머티리얼에서 끌 수 있어야 한다(UE와 같다).
- Layer Usage 보기에서는 표시 색이 그림을 대신한다. 섞기 묶음 띠와 하는 일 표시는 그림 위에 그린다.
- layer info에 직접 정한 썸네일은 없다. Rocks의 썸네일은 에셋 파일에 들지 않는다(STD340).

#### 8.10.6 TN8e — weight 파일

`IL`은 `LE/Private/LandscapeEditorDetailCustomization_ImportLayers.cpp`, `NL`은 `…_NewLandscape.cpp`, `IX`는 `…_ImportExport.cpp`, `CP`는 `…_CopyPaste.cpp`다. 높이 파일의 규칙은 7.9.5절과 8.9.8절이고, 여기 적지 않은 것은 모두 같다.

| 단계 | 내용 |
| --- | --- |
| TN8e1 | 형식과 파일, 가져오기와 내보내기의 계산, 새 지형의 weight |
| TN8e2 | Import/Export 도구의 칠 layer 줄 |
| TN8e3 | 새 지형의 칠 layer 줄 |
| TN8e4 | 상자의 weight 파일, 명령줄 |

목록 메뉴의 "Import From/Export To File..."은 이 도구로 옮기는 것뿐이고 TN8d2에 있다. UE의 layer마다의 Import, Export, Reimport 함수와 지형에 적는 `ReimportLayerFilePath`는 5.8의 화면에서 부르는 곳이 없다. Rocks에는 두지 않는다.

##### 형식과 파일(TN8e1)

높이는 값이 16 bit이고 weight는 8 bit라는 것만 다르다. 같은 코드가 두 벌이 되지 않게 값의 타입(`uint16`, `uint8`)을 템플릿 인자로 받는다(UE `ILandscapeFileFormat<T>`).

| 공용 | 높이 | weight |
| --- | --- | --- |
| `TerrainFileFormat`(설명, 확장자, 함께 읽는 파일, 크기 후보, `CanWrite`) | | |
| `TerrainSampleFormat<T>`(`Read`, `Encode`) | `TerrainHeightFileFormat` | `TerrainWeightFileFormat` |
| `TerrainSampleFormatRef<T>` | `TerrainHeightFormatRef` | `TerrainWeightFormatRef` |
| `TerrainSampleImage<T>{size, values}` | `TerrainHeightImage` | `TerrainWeightImage` |
| `TerrainSampleFile<T>`(타일, 바뀌었는지, 임시 파일 쓰기) | `TerrainHeightFile` | `TerrainWeightFile` |

- 타일을 찾고, 크기를 맞춰 보고, 파일이 바뀌었는지 보고, 임시 파일에 쓰고 바꾸는 일은 값의 타입과 상관없는 `TerrainFileSet`이 한다. 템플릿은 값을 읽고 붙이는 얇은 껍질이다.
- 등록부는 두 목록을 갖는다: `AddWeight`, `RemoveWeight`, `WeightFormats`, `FindWeight`. 같은 확장자를 높이와 weight가 하나씩 쓸 수 있다(`.png`, `.raw`).
- `.png`: 8 bit 회색으로 읽고 쓴다. 회색이 아니면 빨강을 쓰고 알린다. 16 bit는 가장 가까운 8 bit 값으로 줄이고(높이의 257배를 되돌림) 알린다. 8 bit보다 낮은 회색은 0–255로 편다.
- `.r8`, `.raw`: 헤더 없는 8 bit다. 크기는 같은 이름의 `.json`(`bpp`는 8)이고, `.r8`은 정사각형이면 없어도 된다. `.raw`가 높이인지 weight인지는 부르는 쪽이 고른 목록이 정하고, `.json`의 `bpp`가 다르면 거부한다. 이름이 같은 `.json`은 하나라서, 높이를 `Island.raw`로 내보낸 폴더에 weight를 `Island.r8`이나 `Island.raw`로 내보내면 앞의 높이 파일은 `bpp`가 어긋나 읽지 못한다(8.9.8절의 규칙 그대로이고 UE도 같다). 한 번에 내보내는 파일끼리는 겹치지 않게 막는다.
- 타일(`_x0_y0`)과 `flipY`도 같다.

##### 계산(TN8e1)

**가져오기** `ImportTerrainWeights(World&, terrainGuid, layerGuid, layerInfo, TerrainWeightImage, TerrainImportPlacement, sink)`. `TerrainImportMap<T>`이 높이와 같은 식으로 정점마다의 값을 만든다. 다른 점:

- 파일이 덮지 않는 곳의 값(Subregion)은 0이다.
- 쓰는 것은 칠 layer 하나의 weight 평면뿐이다. 다른 칠 layer와 weight alpha는 그대로다. 합은 병합이 맞춘다(UE도 edit layer에서는 맞추지 않는다).
- 칠 제한을 보지 않는다(UE `None`). 평면이 없는 component에는 0이 아닌 값이 있을 때만 새로 만든다.
- 구멍은 `EngineTerrainHoleLayerId`의 평면이고 다른 칠 layer와 같게 넣는다.
- 지형의 목록에 없는 layer info도 받는다. 그 layer도 병합에 들므로 목록에 있는 것만 넘기는 것은 부르는 쪽의 몫이다. null은 `InvalidArgument`다.

**내보내기** `ReadTerrainLayerWeights(World&, terrainGuid, layerGuid, layerInfo, TerrainWeightImage&)`는 edit layer 하나의 값이고 `ReadTerrainMergedWeights`는 병합된 값이다. component가 없는 정점은 0이다. 높이와 달리 이웃의 값을 늘이지 않는다: 빈 칸에 칠이 있는 것처럼 보이지 않게 한다(UE도 0이다).

**새 지형.** `TerrainCreateTargetLayer`에 `weights`(지형의 정점 수만큼, 비면 칠 없음)를 더한다. 처음 edit layer의 평면이 된다. 모두 0인 component에는 평면을 만들지 않는다. layer info가 null인데 weight가 있거나 수가 다르면 `InvalidArgument`다. 파일을 지형 크기에 맞추는 것은 `TerrainImportSizing::Fit`을 높이와 함께 쓴다.

**나머지 방식의 weight** `ResolveLayeredWeights(Span<TerrainLayeredWeights{values, isBlended}>)`. UE의 `Layered`는 layer마다의 값이 앞 layer들이 남긴 것 가운데 차지하는 비율이다. 목록의 마지막이 맨 위이고, 위에서부터 0.5, 0.6, 1.0이면 50%, 30%, 20%다: `값 = 파일의 값 · ∏(1 − 위 layer들의 파일의 값 / 255)`(마지막에 한 번 반올림). 맨 아래가 255면 합은 255에서 layer마다의 반올림만큼만 다르다. 섞지 않는 layer(`None` 방식)는 줄지도 않고 아래를 줄이지도 않는다. UE와 다른 점이 둘이다(LandscapeEdit.cpp:3351). UE는 이미 줄인 위 layer의 값으로 다시 줄여, 제 주석의 예(`ELandscapeImportAlphamapType::Layered`)를 넣어도 50%, 30%, 35%가 나온다. 그리고 섞지 않는 layer도 아래를 줄여 다른 layer의 칠을 지운다.

##### Import/Export 도구의 줄(TN8e2)

| 줄 | 이름 쪽 | 값 쪽 |
| --- | --- | --- |
| Heightmap File, Heightmap Export File | 체크 상자, 이름 | 8.9.8절과 같음. 체크하지 않으면 꺼진다 |
| Layers | "Layers" | (헤더) |
| 칠 layer마다 | 체크 상자, 작은 그림, 이름 | 오류 표시, 파일 칸, "..." |

- **차례와 자리.** 높이 줄들 다음, 단추 앞이다(UE). 칠 layer는 지형의 목록 순서이고 마지막이 Visibility다. 목록에 없는 layer는 나오지 않는다. 지형에 칠 layer가 없으면 Visibility만 나온다.
- **체크.** 높이와 layer마다 하나이고 가져오기와 내보내기가 함께 쓴다(UE). layer info가 없는 layer는 체크할 수 없다: "This layer doesn't have a valid Layer Info object assigned.". layer info 칸은 두지 않는다. UE의 칸은 지형이 아니라 이 도구의 복사본을 바꾸어 지형의 목록과 어긋난다. 정하는 곳은 Paint 탭의 목록이다.
- 높이의 체크는 처음에 켜져 있다. UE는 꺼져 있어 파일을 골라도 단추가 켜지지 않는다.
- **파일.** 가져올 파일과 내보낼 파일이 따로다. 체크하지 않은 줄의 파일 칸은 꺼진다. 되돌리기 화살표는 체크했거나 경로가 있을 때 나오고 둘 다 비운다. 여는 창의 제목은 "Import Layer", 저장 창은 "Export Layer"이고 처음 이름은 layer 이름이다. 마지막 폴더는 높이와 함께 쓴다.
- 값은 도구 문서의 `layerFiles`(`TerrainLayerFileSettings{layerName, isSelected, importFile, exportFile}`)와 `usesHeightmapFile`이다. 바꾸면 undo 하나다. 기본값이 아닌 layer만 담고 이름으로 찾는다. 그래서 목록이 바뀌어도 맞출 것이 없고, 같은 이름이 돌아오면 값도 돌아온다. 저장하지 않는다.

**읽기.** 고른 파일은 작업 스레드에서 연다: 크기 후보와 까닭만 알아내고 값은 두지 않는다. 큰 지형의 칠 layer 전체를 도구를 켜 둔 동안 들고 있지 않기 위해서다. 줄의 오류 표시와 단추가 이 결과를 쓴다. Import를 누르면 골라진 파일을 다시 열어 값까지 읽고, 다 읽으면 한 번에 넣은 뒤 값을 버린다. 누른 뒤 읽는 동안의 알림은 "Reading files…"다.

**크기.** 골라진 파일은 모두 같은 크기여야 한다. 기준은 높이가 골라졌으면 높이 파일의 고른 크기이고, 아니면 목록에서 첫 layer 파일이다(지형과 같은 크기 후보, 없으면 첫 후보). 다른 파일은 그 크기가 후보에 없으면 줄에 "The size of this file (W×H) is not the same as the other files (W×H)."를 보이고 단추가 꺼진다. gizmo와 그림이 보이는 사각형이 모든 파일의 것이 된다. UE는 높이와 다를 때만 막는다.

**단추.** 골라진 것이 하나 이상이고, 골라진 것마다 파일이 있고, Error가 없고, 기준 크기가 지형에 닿을 때 켜진다. 내보내기는 모두 쓸 수 있는 형식이고 서로 다른 파일일 때다. 두 줄의 경로나 함께 쓰는 파일(`.json`)이 겹치면 "Two exports write to the same file."을 알리고 꺼진다. UE는 말없이 덮어쓴다. 골라진 것 가운데 일부만 파일이 있으면 "Choose a file for every checked row."를 알린다. 아직 아무 파일도 고르지 않았으면 알리지 않는다.

**가져오기.** 크기가 지형과 다를 때의 물음은 모두에 한 번이다. Transaction 하나로 높이, layer들의 차례로 넣고 한 번 병합한다. 하나라도 실패하면 모두 되돌린다. 제목은 높이만이면 "Importing Terrain Heightmap", layer만이면 "Importing Terrain Layers", 둘 다면 "Importing Terrain Heightmap and Layers"다. UE는 파일마다 묻고 파일마다 Transaction이다. 읽는 동안 고른 것, 방식과 자리, 목록의 layer, layer info 가운데 하나라도 바뀌었으면 넣지 않고 "The files or the target layers changed while the files were read. Import again."을 알린다. 다시 연 파일의 크기가 달라졌으면 멈추고 알린다. 높이를 고르지 않은 가져오기는 높이 파일을 새로 고르거나 되돌려도 그대로 간다. 읽는 동안 같은 layer 파일을 다시 골라도 멈추지 않는다. 값은 줄이 연 것과 따로 읽는다. 높이 파일은 고를 때 값까지 읽으므로, 같은 것이라도 다시 고르면 멈춘다.

**내보내기.** 골라진 것을 모두 게임 스레드에서 읽고 작업 스레드가 차례로 쓴다. 같은 때의 지형이다. `exportEditLayer`는 weight에도 쓴다. 한 파일을 쓰지 못해도 나머지는 쓰고, 알림은 실패한 첫 파일의 까닭이다. 로그에는 실패한 파일마다 남는다. 성공하면 하나일 때 그 이름, 여럿이면 수를 알린다.

##### 새 지형의 줄(TN8e3)

New 도구에 UE와 같은 차례로 더한다: Material, Layer Alphamap Type, Default Layer Asset Path, Layers(NL:370–400).

| 줄 | 내용 |
| --- | --- |
| Layer Alphamap Type | 콤보 Additive(기본), Layered. 파일에서 가져올 때만 보인다. 사용자 설정이다 |
| Default Layer Asset Path | 8.10.5절의 폴더 줄과 같은 값 |
| Layers | 헤더. 오른쪽에 Auto-Fill 단추. 칠 layer가 없으면 단추가 꺼지고 다음 줄이 UE의 안내다: "Hint: Assign a material to see the terrain layers it handles. Use Auto-Fill button to populate layer assets." |
| 칠 layer마다 | 작은 그림, 이름 / layer info 칸과 "+", 가져올 때는 그 아래에 오류 표시, 파일 칸, "..." |

- 목록은 고른 머티리얼의 칠 layer이고 늘 지금의 머티리얼에서 만든다. 줄의 값은 도구 문서의 `newLayers`(`TerrainNewLayerSettings{layerName, layerInfo, file}`)에 이름으로 둔다. 규칙은 `layerFiles`와 같다. 되돌리기 화살표는 값이 있을 때 나오고 layer info와 파일을 함께 비운다.
- 구멍은 줄이 아니다. UE는 가져올 때 Visibility 줄을 보인다. Rocks에서는 만든 뒤 Import/Export 도구로 넣는다.
- layer info 칸은 이름이 맞는 것만 보인다. 다른 줄이 쓰는 에셋은 거부하고 알린다. "+"(Create Layer Info)는 비어 있을 때만 켜지고 이름과 폴더를 묻는 창을 연다. Auto-Fill은 8.10.5절의 창에서 "create new assets"만 있는 것이고 빈 칸만 채운다. 다른 줄이 쓰는 에셋은 넣지 않고 로그와 알림을 남긴다. 에셋을 만드는 규칙은 8.10.4절이다.
- 파일 칸은 가져올 때만 있다. 파일이 있는데 layer info가 없으면 "Can't import a layer file without a layer info"이고 만들 수 없다. 크기는 높이 파일과 같아야 한다.
- 만들면 줄마다 지형의 목록에 하나씩 들어간다. layer info가 없는 것도 빈 채로 들어간다. 파일이 있는 것은 `Fit`과 방식 풀기를 거쳐 처음 edit layer의 weight가 된다. 새로 만들기(파일 없음)는 칠이 없다.
- 읽기와 다시 읽기는 TN8e2의 것을 쓴다: Create를 누르면 weight를 읽고, 끝나면 만든다. 읽는 동안 줄(파일이 없는 것도), 높이 파일, 머티리얼, 크기와 배치, Layer Alphamap Type 가운데 하나라도 바뀌었으면 만들지 않고 같은 문구로 알린다. 두 줄이 같은 layer info를 쓰면 만들지 않고 "Another target layer already uses this layer info"를 알린다. 에셋을 넣은 뒤에 그 안의 이름을 바꾸면 그렇게 될 수 있다. 높이의 크기만 달라졌으면 배치를 새 크기에 맞추고 다시 누르게 한다(7.9.6절).
- 알림은 하나다. 읽는 중, 만들지 못한 까닭, 줄의 명령을 하지 못한 까닭, 파일의 Warning의 차례로 앞의 것이다. 줄의 명령을 하거나 높이 파일을 고르면 앞의 까닭을 지운다.

##### 상자의 weight와 명령줄(TN8e4)

**상자의 줄.** Copy/Paste의 "Gizmo Import / Export"에서 높이 파일 다음에 "Layers" 줄들을 더한다. UE는 이름을 손으로 적는 배열(`FGizmoImportLayer{LayerFilename, LayerName, bNoImport}`)이고, 없는 이름이면 말없이 버린다. Rocks는 TN8e2의 줄을 그대로 쓴다: 지형의 칠 layer마다, 그리고 Visibility에 체크 상자와 파일 칸이다. 값은 도구 문서의 `regionLayerFiles`이고 `layerFiles`와 따로다. `importFile`만 쓴다. 단추의 이름은 UE처럼 "Import"와 "Export"다.

**상자로 가져오기.**

- 높이 파일은 반드시 있어야 한다(UE). 체크한 layer는 모두 파일이 있어야 하고, 하나라도 없으면 단추가 꺼지고 "Choose the gizmo heightmap file and a file for every checked layer."를 알린다. 높이 파일만 비어 있고 체크한 것이 없으면 알리지 않는다.
- Import를 누르면 높이를 읽고, 그 크기로 weight를 읽는다. 읽기가 끝나야 까닭을 알 수 있으므로 줄의 오류 표시는 쓰지 않는다: 하나라도 읽지 못했거나 크기가 높이와 다르면(TN8e2의 문구) 아무것도 바꾸지 않고 그 까닭을 알린다. 앞선 것의 까닭이 먼저다. weight 파일의 까닭 앞에는 파일 이름을 붙인다("Grass.png: …").
- 체크한 두 줄이 같은 layer info를 쓰면 읽지 않고 "Another target layer already uses this layer info"를 알린다. 목록의 조작은 이것을 막지만 Inspector에서 목록을 직접 고치면 생긴다. Import/Export 도구도 같다.
- 고른 것은 누른 때의 값이다. 읽는 동안 줄을 바꾸거나 파일을 다시 골라도 그 읽기는 그대로 간다. 버리는 때는 8.9.8절과 같다.
- 복사본에는 높이와 체크한 layer가 든다. weight는 파일의 값이고 샘플마다의 비율은 1이다. 모두 0인 파일도 복사본의 layer다(값 배열은 비운다). 그래서 붙이면 그 layer를 지운다. 체크하지 않은 layer는 복사본에 없고 붙여도 그대로다.

**상자의 내보내기.**

- 복사본에 든 것마다 저장 창을 차례로 연다: 높이, 그다음 layer마다(CP:575). 칠이 하나도 없는 layer는 묻지 않는다. 지형의 칠 layer가 모두 복사본에 들므로 묻는 창이 칠하지 않은 layer만큼 늘기 때문이다. 처음 이름은 `Heightmap.png`와 `<layer 이름>.png`(파일 이름에 쓸 수 없는 글자는 `_`)이고 창의 제목은 "Export Heightmap"과 "Export Layer <이름>"이다. 다음 창은 앞에서 고른 폴더에서 연다.
- 늘 모두 묻는다. UE는 `bApplyToAllTargets`를 끄면 지금 고른 대상만 묻는다(기본은 켜짐). Rocks에는 그 옵션이 없다.
- layer의 이름은 대상 지형의 목록에서 layer info로 찾는다. 목록에 없으면(다른 지형에서 복사함) layer info 에셋의 이름, 그것도 없으면 `AssetId`의 글이다. 구멍은 `Visibility`다.
- 하나를 취소하면 아무것도 쓰지 않는다. 묻는 동안 복사본이 바뀌었으면 다음 창을 열지 않고, 쓰지도 않고 "The copied data changed while the files were chosen. Export again."을 알린다. 모드나 도구가 바뀌었으면 말없이 버린다.
- 쓸 수 없는 확장자나 겹치는 파일은 TN8e2와 같은 문구를 알리고 하나도 쓰지 않는다. 한 파일을 쓰지 못해도 나머지는 쓴다.
- 비율이 0인 샘플은 weight도 0이다. 비율이 1보다 작으면 복사한 값을 그대로 쓴다(UE도 비율을 곱하지 않는다).

**명령줄.**

- `terrain-import`, `terrain-export`에 `--weight=<칠 layer>=<파일>`을 더한다. 여러 번 줄 수 있다. 처음 `=`에서 나누므로 파일 이름에는 `=`이 있어도 된다. 이름이나 파일이 비었거나 같은 layer를 두 번 주면 사용법 오류다. layer 이름은 대소문자를 가리지 않는다.
- `--weight`가 있으면 `--file`은 없어도 된다. 둘 다 없으면 사용법 오류다.
- 구멍은 `Visibility`다. 지형에 같은 이름의 칠 layer가 있으면 그 layer다. 목록에 없으면 후보를 적고, layer info가 없으면 그렇다고 적고 실행 실패다.
- 가져오기의 크기 기준은 TN8e2와 같다: 높이 파일(지형과 같은 크기 후보, 없으면 첫 후보), 높이가 없으면 처음 준 weight 파일. 다른 크기의 파일이 있으면 그 파일을 적고 실패한다. weight 파일의 까닭과 주의 앞에는 파일 이름을 붙인다. Transaction은 도구와 같은 함수(`ApplyTerrainImport`)를 쓰고 하나라도 실패하면 레벨을 저장하지 않는다.
- 내보내기는 파일이 겹치거나 형식을 모르면 레벨을 열기 전에 실패한다. 한 파일을 쓰지 못해도 나머지는 쓰고, 종료 코드는 1이다.

#### 8.10.7 시험

| 항목 | 단언 |
| --- | --- |
| Paint 식 | 올림과 내림의 참조 계산, 펜 압력, 255와 0에서 자름, 세기 0은 그대로, 작은 세기의 최소 1, 지수, 느린 시작의 두 번째 적용, 목표 값(위와 아래에서 모두 닿음, 1보다 큰 목표) |
| 배타 | 네 방식과 Ctrl, Shift의 조합, 다른 묶음과 None은 그대로, 합 맞춤은 병합만 함 |
| Smooth, Flatten, Noise | 높이와 같은 식의 참조 계산, 합쳐 읽지 않음, Interval이 골라져 있을 때, 빈 칸 곁, 목표 값 잡음의 건너뛰기 |
| 칠 제한 | 네 값마다 새 평면, 있는 평면, 이웃한 두 component의 경계(두 쪽 값이 같음), 0만 쓰는 layer, 구멍 붓, 막힌 component에 평면이 생기지 않음 |
| 허용 목록 | 더하기와 빼기, 이미 그대로, undo와 redo, 보이는 layer는 칠하면 목록에 들어감, 다른 edit layer가 보이는 layer |
| 섞기 묶음 | 방식과 이름으로 나눔, 읽지 못한 layer info, 구멍 layer |
| 편집 모드 | 탭마다의 도구 기억, 누를 수 없는 까닭, `=`과 `-`, Ctrl과 Shift를 누른 채 시작, 세기와 크기의 키가 지금 탭의 값을 고침, 끄는 동안 새 layer의 배치가 바뀜, undo 한 번 |
| 조작 | 이름 규칙, 지우기와 바꾸기의 모든 edit layer(잠근 것 포함), 있는 평면에 더하기와 자르기, 빼기 표시, 허용 목록, 이름 바꾸기의 자리와 남은 칠, 채우기, 거부는 아무것도 바꾸지 않음, undo와 redo |
| 목록 | 네 차례와 거꾸로, 목록에 없는 이름과 사라진 이름, 끌어 옮기기(앞, 뒤, 걸러진 줄 너머), 이름 바꾸기와 지우기 뒤의 차례, 낱말 거르기, 쓰지 않는 layer, undo |
| 화면 | 도구마다의 줄, 줄을 다시 쓰는지, 고르기, 이름 고치기의 까닭, 메뉴의 켜짐, 만들기와 지우기의 창, 안내 셋, 수식키와 올림/내림 표시, 보기 모드마다의 칸 |
| 파일 | 형식마다 왕복, 16 bit와 색 PNG, `bpp`가 다른 `.json`, 타일, 높이와 같은 확장자의 두 형식 |
| 가져오기와 내보내기 | 네 방식의 참조 계산, 덮지 않는 곳의 0, 고르지 않은 layer와 다른 edit layer는 그대로, 평면이 없는 component, 구멍, 빈 칸의 0, 내보낸 파일을 다시 넣으면 바뀌는 정점이 없음, undo |
| 새 지형의 weight | 처음 edit layer의 값, 모두 0인 component, 나머지 방식의 참조 계산(섞지 않는 layer 포함), 잘못된 입력 |
| 도구의 줄 | 체크와 파일의 undo, 이름이 돌아온 layer, 크기가 다른 파일, layer info가 없는 layer, 겹치는 내보낼 파일, 물음 한 번, 실패하면 모두 되돌림, 읽는 동안의 변경 |
| 새 지형의 줄 | 머티리얼을 바꾼 뒤의 줄, Auto-Fill, 파일만 있고 layer info가 없음, 만든 지형의 목록과 weight |
| 상자와 명령줄 | 왕복, 크기가 다른 파일, 읽는 동안의 변경, 저장 창의 취소와 차례, 묻는 동안 바뀐 복사본, 칠이 없는 layer, `--weight`의 사용법 오류, 겹치는 파일, 저장한 레벨을 다시 열어 읽은 값 |
