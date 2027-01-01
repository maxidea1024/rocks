# 지형 — 8.12 spline과 Splines 도구

[목차](README.ko.md)

### 8.12 spline과 Splines 도구(TN10)

지형 위에 길, 강둑, 도랑을 곡선으로 놓고 그 모양대로 지형을 깎고 칠한다. UE 5.8의 사실은 [6.1절](06-SplinesGrass.ko.md)이고, 이 절이 Rocks의 구조와 도구의 동작을 정한다. UE 줄 번호는 `ST` = `LandscapeEditor/Private/LandscapeEdModeSplineTools.cpp`, `SP` = `Landscape/Private/LandscapeSplines.cpp`, `SR` = `Landscape/Private/LandscapeSplineRaster.cpp`, `SS` = `LandscapeEditor/Private/LandscapeSplineSelection.cpp`, `SD` = `LandscapeEditor/Private/LandscapeSplineDetails.cpp`다.

#### 8.12.1 단계

| 단계 | 내용 | 끝난 상태 |
| --- | --- | --- |
| TN10a1 | 데이터 타입, 곡선과 폭의 계산, 에디터에 늘 보이는 선 | 코드로 만든 spline이 저장되고 화면에 보인다 |
| TN10a2 | 래스터, spline layer 갱신 | spline을 고치면 지형이 따라 바뀐다 |
| TN10a3 | 조작 함수(더하기, 잇기, 나누기, 뒤집기, 지우기, 회전, 땅에 붙이기) | 조작마다 undo가 된다 |
| TN10a4 | Splines 도구: 고르기, 그리기, gizmo, 키, Alt 끌기 | viewport에서 모두 조작한다 |
| TN10a5 | 패널과 Inspector, edit layer 메뉴, 텍스트 복사와 붙이기, Resize가 spline 옮기기 | 화면이 온전하다 |
| TN10a6 | `EditorApplySpline` | `SplineComponent`를 지형에 바로 적용한다 |
| TN10b | 메시([8.13절](08-SplineMeshes.ko.md)) | 점과 segment에 메시가 붙는다 |

- TN10b로 가는 것: 메시와 그 값(`mesh`, 머티리얼, 크기, socket, segment의 메시 목록, 난수 seed, 그림자, 충돌), 메시가 있어야 뜻이 있는 점의 `layerName`, `raisesTerrain`, `lowersTerrain`. UE는 점의 래스터를 이어진 자리가 둘 이상일 때만 하고(`GetPoints().Num() < 2`면 건너뜀 — SR `ApplySplinesInternal`), 자리가 둘 이상인 것은 메시가 있을 때뿐이다(SP:2535–2575). 메시 없이 이 값들을 두면 아무 일도 하지 않는 필드가 된다. `SplineComponent`로 복사하기도 TN10b다(UE는 만든 메시에서 읽는다).
- 두지 않는 것(TND24): `TerrainSplineActor`, 다른 주인이나 레벨로 옮기기. region이 있는 지형에서도 spline은 `Terrain`에 있다.

#### 8.12.2 TN10a1 — 데이터와 곡선

**타입**(`Terrain/Splines/`). 게임은 병합한 높이와 weight만 쓴다. 그래서 component 클래스가 `ROCKS_CLASS(EditorOnly)`다: 쿠킹이 component와 그 하위 객체를 빼고, 게임과 Tryout World에는 만들어지지 않는다([EngineRuntime 23.2절](../EngineRuntime/23-ComponentFoundation.ko.md)).

| 타입 | 필드 |
| --- | --- |
| `TerrainSplinesComponent : PrimitiveComponent` | `points`, `segments`(하위 객체 배열) |
| `TerrainSplinePoint : Object` | `location`, `rotation`, `width`(1000, 화면 이름 "Half-Width", ≥ 0.001), `layerWidthRatio`(1, ≥ 0.01), `sideFalloff`(1000, ≥ 0), `leftSideFalloffFactor`와 `rightSideFalloffFactor`(1, 0–1), `leftSideLayerFalloffFactor`와 `rightSideLayerFalloffFactor`(0.5, 0–1), `endFalloff`(2000, ≥ 0) |
| `TerrainSplineSegment : Object` | `start`와 `end`(`TerrainSplineConnection`), `layerName`, `raisesTerrain`(참), `lowersTerrain`(참) |
| `TerrainSplineConnection` | `point`(`ObjectRef<TerrainSplinePoint>`), `tangentLength` |

- component는 지형 주인의 root에 붙고 지형마다 하나다. 상대 scale은 1 / 주인의 scale이다(UE `CreateSplineComponent`). 그래서 만든 때의 폭과 감쇠는 cm다(뒤에 지형 Actor의 scale을 바꾸면 함께 커진다. UE와 같다). 처음 점을 더할 때 실행 중에 만든다(선언한 하위 객체로 두지 않는다. EditorOnly 클래스는 그럴 수 없다). 다른 객체의 강한 참조로 가리키지 않는다. 찾는 함수는 `TerrainSplinesComponent::Find(world, terrain)`이다. terrain은 주인 Actor고, 그 Actor의 component 목록에서 첫째를 준다.
- 점에 이어진 segment는 저장하지 않고 segment 목록에서 구한다. 순서는 segment 목록의 순서다. UE는 두 곳에 저장하고 어긋난 것을 고친다(`CheckSplinesValid`).
- 계산한 곡선과 점도 저장하지 않는다(UE는 저장한다). 원본이 바뀌면 다음에 쓸 때 다시 구한다.
- segment의 한쪽 점이 없으면(손상된 자료) 그 segment는 그리지도 래스터하지도 않고 Warning을 한 번 남긴다.
- component는 등록될 때와 등록이 풀릴 때 지형 색인에 갱신을 요청한다(8.12.3절 "언제").

**계산.** `TerrainSplineNetwork`가 점과 segment의 값 사본이다(점은 번호로 가리킨다). component가 `CopyNetwork(out)`으로 준다. 계산은 이 값만 읽는 순수 함수라 World 없이 시험한다(`Terrain/Splines/TerrainSplineGeometry.h`).

- **점 하나**(SP:2550–2575): BiNormal = Quat(Tangent, −roll) · normalize(Tangent × (0, 0, −1)), Tangent = 회전의 앞쪽. 좌우 = 위치 ∓ BiNormal · width, 감쇠 가장자리 = 폭 + factor · sideFalloff. 칠 쪽은 폭 · layerWidthRatio와 칠 factor를 쓴다.
- **segment 곡선**(SP:3096–3150): `InterpCurve<Vec3d>`의 key 0과 1. 접선은 시작 = 앞쪽 · 길이, 끝 = 앞쪽 · −길이, 방식은 사용자 접선이다. 길이는 네 토막의 합이다.
- **나누기**(`Pointify` — SR:1040–): 나눔 수 = clamp(ceil(길이 / 512), 1, 1000). 폭, 감쇠, roll은 코사인 보간이다. roll의 부호는 시작이면 길이 > 0일 때 +, 끝이면 길이 > 0일 때 −다. 끝 감쇠 비율 = 이어진 segment가 하나뿐인 점의 endFalloff / 길이고, 둘의 합이 1을 넘으면 합으로 나눈다. 점의 끝 감쇠 값 = min(t / 시작 비율, (1 − t) / 끝 비율)이고 비율이 0이면 1이다.
- **겹침 고치기**(`FixSelfIntersection` — SR:905–): 굽은 안쪽에서 옆선이 거꾸로 가면 한 점으로 모은다. 좌우, 감쇠 좌우, 칠 좌우, 칠 감쇠 좌우 여덟에 한다.
- **길이 0**: 곡선의 길이가 0이면 끝 감쇠 비율을 0으로 본다. 끝 감쇠 값은 1이다. UE는 비율이 무한이나 NaN이 되지만 `> 0` 비교를 지나 같은 1이 된다.
- 접선이 곧게 위나 아래면 BiNormal이 0이다. 폭이 0인 점이 된다(UE).
- 가까운 자리: `Core` `CurveNearestPoint`.

**늘 보이는 선.** UE는 도구를 쓰지 않아도 에디터에 spline의 가운데, 왼쪽, 오른쪽 선과 점의 자리(6 px 점, 좌우 끝까지의 선)를 그린다(SP:230–430). 색은 (0, 192, 48)이고 깊이를 0.0001 당겨 평평한 땅에 붙은 선도 보인다. 도구가 더하는 것은 감쇠 선과 그림이다.

- 시각화 종류 `RenderVisualizerKind::Lines`를 더한다: `PrimitiveComponent::CollectVisualizerLines(RenderVisualizerLines& out)`가 월드 좌표의 선과 점을 담는다. 다른 컴포넌트도 쓴다. 단순 선에 깊이 당김 `depthBias`를 더한다. 렌더러 39.5e절(RS13d2d)에 적는다.
- component는 게임 World에 없으므로(`EditorOnly`) 이 선은 에디터 화면에만 있다. 숨기면 그리지 않는다.
- 그리는 점은 값이 바뀔 때만 다시 구한다.
- Splines 도구가 켜진 동안에는 그 World의 모든 지형의 component가 도구의 모양까지 그린다(8.12.5절 "그리기"). 도구가 `ShowForTool(고른 객체들, 그림의 모양)`으로 켜고 `HideForTool()`로 끈다. 저장하지 않는 표시라 undo로 되살아난 component에는 다시 켜 준다.
- 선을 눌러 지형 Actor를 고르는 것은 다른 시각화 요소와 같다.

#### 8.12.3 TN10a2 — 래스터

`TerrainTools/Spline/`에 둔다.

**삼각형.** `TerrainTriangleRaster`가 UE `FTriangleRasterizer`(`Runtime/Engine/Public/Raster.h`)의 식 그대로다: 위치는 float32, 위와 아래 점을 고르고 사다리꼴 둘로 나눈다. 칠하는 정점은 y가 [ceil(minY), ceil(maxY)), x가 [ceil(minX), ceil(maxX))다. 0에 가까운 높이 차는 ±1e-8로 바꾼다.

**segment 하나**(SR `RasterizeSegmentHeight`, `RasterizeSegmentAlpha`). 이웃한 두 점마다 삼각형 여섯이다: 가운데 둘, 왼쪽 감쇠 둘, 오른쪽 감쇠 둘. 값은 (옆 u, 끝 v, 높이). 좌표는 지형 정점 좌표고, 높이는 로컬 Z · 128 + 32768이다.

- 높이 α = c(u) · c(v), c(x) = x ≥ 1이면 1, 아니면 0.5 − 0.5 cos πx. 0–1로 자른다.
- 정점 하나: 목표 = 높이를 0–65535로 자르고 버림. 새 높이 = 버림(목표 · α + 지금 · (1 − α)). 남은 alpha = 버림(지금 · (1 − α))의 하위 2 bit를 지운 값(UE는 segment마다 0xFC로 가린다 — `LandscapeEditInterface.cpp:421`). 마커에 lowers면 1, raises면 2를 더한다.
- weight: 새 값 = 버림(lerp(지금, 255, α)).
- raises와 lowers가 모두 거짓이면 높이를 건너뛴다. `layerName`이 비었으면 칠을 건너뛴다. 이름이 지형의 칠 layer 목록에 없거나 layer info가 없으면 칠을 건너뛰고 Warning이다(UE는 조용하다).
- 차례: segment 목록의 순서대로 높이, 칠. 겹친 자리는 뒤 segment가 앞 결과 위에 섞는다.

**시작 값과 저장.** 비운 spline layer에서 시작한다: 높이 32768, 남은 alpha `0xFFFC`, 마커 0, weight 0(UE `ClearEditLayer`). 병합의 LegacyAlphaBlend는 (높이 − 32768) + 남은 alpha · 아래 결과이고, 마커가 0인 정점은 아래 결과를 그대로 둔다.

- `heightAlpha`에는 남은 alpha에 마커를 더한 값을 담는다.
- 마커가 0인 정점은 높이 32768, `heightAlpha` 0으로 쓴다. 병합은 마커가 0이면 alpha를 보지 않으므로 결과가 같고, 평면이 없는 것과 같은 값이라 이웃 component와 겹친 정점이 어긋나지 않는다(5.2절 "겹침 맞춤"). UE는 `0xFFFC`를 쓴다. 모든 정점이 0이면 alpha 평면을 두지 않는다.

**감쇠 변조**(6.4절, SR:132–221). 칠 layer info에 변조 텍스처가 있고 CVar `terrain.spline_falloff_modulation`이 1이면 α를 바꾼다: v = clamp(u, 0, 1) · clamp(v, 0, 1)이고 코사인을 쓰지 않는다. 텍스처 좌표 x = frac((정점 − 지형의 최소 정점) · tiling / 너비) · 너비, 이웃 네 점을 쌍선형으로 읽고 α = clamp(v + (샘플 − bias) · scale, 0, 1). 이웃은 min(x + 1, 너비 − 1)이고 반대쪽으로 돌지 않는다(SR:156). 샘플은 sRGB를 푼 선형 값이다.

- 텍스처를 읽는 쪽은 인터페이스 `TerrainSplineModulationSource`다. 에셋에서 읽는 부분은 `TerrainAssetSplineModulation`(TerrainTools)이고, layer info를 열어 channel과 값을 읽는다. 에셋을 여는 방법만 구현마다 다르다: 편집 World는 `TerrainEditorSplineModulation`, 편집 World 없이 레벨을 저장하는 도구는 에디터 패키지 집합으로 여는 `TerrainPackageSplineModulation`이다(메시의 상자는 8.13.6절의 `TerrainPackageSplineMeshBoxes`). 그림의 줄을 푸는 코드(`DecodeTerrainTextureStrips`)는 붓 그림과 함께 쓰지만, 샘플은 0–1로 자르지 않은 float로 읽는다. 여러 layer의 그림을 함께 쥐고, 텍스처 패키지가 바뀌면 다음에 다시 읽는다(갱신이 도는 동안 바뀌어도 쥔 값은 그대로다). 고른 channel이 텍스처의 형식에 없으면 읽지 못한 것이다(UE도 오류다).
- tiling이 0에 가까우면 변조 없이 칠하고 Warning이다(UE). 텍스처를 읽지 못하면(패키지가 없어진 것도 든다: 참조가 null이어도 layer info 패키지에 풀리지 않은 텍스처 import가 있으면 "변조 없음"이 아니다) 그 칠 layer의 weight만 지금 것을 그대로 두고 나머지는 갱신한다. Error를 남기고, 요청이 남고, 패널이 알린다(8.12.6절). UE는 변조를 끄고 칠한다. 그러면 텍스처가 잠시 없을 때 저장된 결과가 조용히 바뀐다.

**갱신**(UE `UpdateAllLandscapeSplines` — `LandscapeEditLayers.cpp:8683`). 함수는 `TerrainSplineLayerUpdate::Process(world, terrainGuid, modulation, out)`이다.

1. 지형의 주인, spline layer(종류 `TerrainSplineLayer`)를 찾는다. layer가 없으면 할 일이 없다.
2. 걸친 component를 고른다: 지금 spline layer에 alpha 평면이나 weight 평면이 있는 것과, segment의 상자에 걸친 것이다. 상자는 높이와 칠의 감쇠 가장자리를 모두 담고, 경계 정점만 닿은 component도 든다. UE의 상자는 높이의 가장자리뿐이라 더 넓은 칠은 상자에서 잘린다. Rocks는 자르지 않는다. UE는 앞의 갱신이 건드린 component를 기억하고, 없으면 모두 비운다. 데이터에서 구하면 다시 연 레벨에서도 맞다.
3. component마다 새 평면을 만든다. 칸 경계의 정점은 두 component가 같은 값을 계산한다(삼각형의 식이 자르는 범위와 상관없다).
4. 지금 평면과 다른 것만 바꾼다. 마커가 있는 정점이 없으면 높이를 32768로 하고 alpha 평면을 뗀다. 모두 0인 weight 평면은 지운다.
5. 바뀐 component마다 바뀐 종류의 병합을 예약하고, 그 proxy를 재저장 목록에 넣는다(`TerrainInfo::ModifiedProxies`). 같으면 아무것도 바꾸지 않으므로 레벨이 바뀐 것으로 표시되지 않는다. UE는 이 비교를 hash로 한다.

- 모든 것을 계산한 뒤 바꾼다. 하나라도 실패하면 아무것도 바꾸지 않고 오류를 준다(위의 변조 텍스처만 예외다).
- `TerrainEditData`(5.5절)의 쓰기 함수를 거치지 않고 component의 편집 소스를 바로 바꾼다. 그 함수는 잠긴 layer와 `SupportsEditingTools`가 거짓인 layer를 거부한다.
- 잠긴 spline layer도 갱신한다(UE). 잠금은 사람의 편집을 막는 것이고, 도구가 막는다.
- 이 데이터는 undo에 기록하지 않는다. spline이나 layer 목록을 되돌리면 다시 계산한다. 칠 layer를 지우거나 layer info를 바꾸는 조작(8.10.4절)도 spline layer의 weight는 건드리지 않는다. 그 편집이 갱신을 요청한다.
- 건너뛴 칠과 읽지 못한 텍스처는 결과 `TerrainSplineUpdateOutcome`의 문제 목록(`TerrainSplineLayerIssue`)으로 준다. TerrainTools는 로그를 남기지 않는다. 에디터(`TerrainEditorSplineUpdate`)가 앞의 갱신에 없던 문제만 로그에 남기고, 마지막 목록을 패널에 준다.

**언제.** 지형마다 "spline을 갱신해야 한다"는 표시 하나고, 병합 요청과 같이 지형 색인에 있다(`TerrainWorldSubsystem::RequestSplineUpdate(terrainGuid)`. 처리기가 World에서 떨어졌다 붙어도 남는다). 표시는 요청마다 새로 매기는 번호라(`SplineRequest`) 처리기가 이미 해 본 요청과 새 요청을 가린다. 주인이나 spline layer가 없는 지형의 요청은 버린다: 둘 중 하나가 생기면 다시 요청된다. 병합 처리기 `TerrainEditorMerge`가 편집 관찰자로 아래의 일을 보고 요청하고(5.7절), 처리 지점(`ProcessPending`)이 병합보다 먼저 처리한다.

| 일 | 요청 |
| --- | --- |
| 점, segment, spline component의 편집과 취소, undo와 redo | 그 지형. 끄는 동안은 `updateEditLayersDuringInteractiveChanges`가 켜졌을 때만이고, 건너뛴 끌기는 놓을 때 요청한다(5.7절의 규칙 그대로) |
| spline component가 생기거나 없어짐(undo 포함), spline이 있는 지형이 색인에 들어옴(놓기, 삭제의 undo) | 그 지형 |
| 주인의 `editLayers`가 바뀜(spline layer를 만들거나 되살림) | 그 지형 |
| 주인의 `targetLayers`가 바뀜(이름이 가리키는 layer info) | 그 지형 |
| 지형 component의 칸 목록이 바뀜: 더하기, 지우기, 그 undo와 redo(변조의 원점이 지형의 최소 정점이다) | 그 지형 |
| 칠 layer info나 변조 텍스처 패키지가 바뀜 | 그것을 쓰는 지형. 모르면 모두 |
| CVar `terrain.spline_falloff_modulation`이 바뀜 | 모두 |
| 레벨을 연 뒤 첫 처리 지점, Terrain 모드에 들어감 | 모두. 닫힌 동안 바뀐 layer info와 텍스처, 실패한 채 저장한 갱신을 따라잡는다. 결과가 같으면 아무것도 바뀌지 않는다 |

- 요청만 있고 병합 예약이 없는 지형도 처리 목록에 든다. Tick에서 처리한 갱신도 끝나면 바뀐 proxy를 재저장으로 표시한다.
- 갱신하는 동안 새로 온 요청은 남는다. 유한하지 않은 자리와 높이는 칠하지 않는다.
- Collapse와 Collapse All은 남은 요청을 먼저 처리하고, 그 지형의 요청이 남으면 거부한다(다른 지형의 실패는 상관없다). 아래로 합친 뒤에는 옛 데이터를 고칠 길이 없다.
- 실패는 Error로 남기고 요청은 그대로 둔다. 프레임마다 다시 하지 않고 다음 요청, 저장, Collapse가 다시 한다(5.7절의 병합과 같다).

#### 8.12.4 TN10a3 — 조작

`TerrainTools/Spline/TerrainSplineEdit.h`의 `TerrainSplineEdit` 하나다. 지형의 spline을 값의 사본(`TerrainSplineNetwork`)으로 읽고, 사본에 조작을 하고, `Apply`가 달라진 것을 한꺼번에 World에 쓴다. 도구의 누름 하나가 조작 여럿일 때가 많다(점을 더하고, 고른 점마다 잇고, 회전을 맞춘다). 조작마다 World에 쓰면 중간에 실패했을 때 반쯤 된 spline이 남는다.

```cpp
auto edit = TerrainSplineEdit::Open(world, terrain);
const uint32 point = edit.Value().AddPoint(values).Value();
(void)edit.Value().Join(selected, point);
edit.Value().AutoRotate(point, false);
auto applied = edit.Value().Apply(sink); // Transaction은 부르는 쪽이 연다
```

| 함수 | 하는 일 |
| --- | --- |
| `Open(world, terrain)` | 주인 Actor의 spline을 읽는다. component가 없으면 빈 것이다 |
| `Network()`, `FindPoint(handle)`, `PointAt(index)`, `HasPoint(index)`, `FindSegment`, `SegmentAt`, `HasSegment` | 지금 값과 객체. 번호는 바뀌지 않고, `Split`만 뒤 segment의 번호를 하나씩 민다. 지운 것의 번호는 남고 값이 없는 점, 끝이 없는 segment가 된다 |
| `ComponentToWorld()` | spline 좌표 → World. component가 아직 없으면 `Apply`가 만들 자리다 |
| `AddPoint(values)`, `SetPoint(point, values)`, `SetSegment(segment, values)` | 점을 더한다. 값을 바꾼다(segment의 끝 점은 바꾸지 않는다) |
| `CheckJoin(start, end)`, `Join(start, end)` | segment를 만든다. 같은 점, 이미 이어진 두 점, 없는 점은 거부한다(까닭 `TerrainSplineJoinRefusal`). 다른 지형의 점은 번호가 없으므로 넣을 수 없다 |
| `DeletePoint(point, isJoining, deletesLooseEnds)` | 점과 이어진 segment를 지운다. 잇기이고 서로 다른 segment가 둘이면 둘째 segment의 먼 쪽 연결(점과 접선 길이)을 첫 segment의 이 쪽에 넣고 둘째는 지운다. 두 이웃이 같은 점이거나 이미 이어졌으면 잇기여도 둘 다 지운다(UE는 겹친 segment나 자기에게 이어진 segment를 만든다). `CanJoinNeighbors(point)`가 물을지를 준다 |
| `DeleteSegment(segment, deletesLooseEnds)` | segment를 지운다. 참이면 혼자 남은 끝점도 지운다 |
| `Split(segment, location)` | 가까운 자리에 점을 넣고 둘로 나눈다 |
| `Flip(segment)` | 시작과 끝을 바꾼다 |
| `AutoRotate(point, isForward)` | 이어진 이웃에 맞춰 회전을 정한다 |
| `AutoFlipTangents(segment)` | 거꾸로 간 접선 길이의 부호를 뒤집는다 |
| `Apply(sink)` | World에 쓴다. 결과는 바뀌었는지다 |

- 조작은 World를 건드리지 않으므로 실패하거나 버려도 남는 것이 없다. 땅에 붙이기는 도구가 땅을 찾아 `SetPoint`로 한다(8.12.5절).
- `Apply`의 차례: 값을 모두 검사한다 → component가 없으면 만든다 → 새 점과 segment를 만들고 값을 넣는다 → 있던 점과 segment의 달라진 최상위 필드를 `EditObjects`(출처 Tool)로 쓴다 → 두 목록을 쓴다 → 지운 객체를 없앤다. 만들기와 없애기는 `TerrainChangeSink`로 한다. 달라진 것이 없으면 아무것도 쓰지 않는다. 새 component는 주인의 root에 붙이고, 1 / root의 scale을 넣어 spline 좌표의 단위를 cm로 지킨다(UE `CreateSplineComponent`).
- segment의 한 끝은 점의 참조와 접선 길이를 담은 struct다. 접선 길이만 끄는 interactive 편집도 그 필드를 고치므로, `InteractiveEdit`가 강한 참조를 담은 필드의 시작 내용을 보관하고 되돌리게 했다(ChangeNotification 개정 30).
- 연 뒤에 World의 spline이 바뀌었으면 `Apply`는 `StaleHandle`로 거부한다(목록과 값을 열 때의 사본과 견준다). 두 조작이 서로의 결과를 덮지 않는다.
- 중간에 실패하면 오류를 준다. 이미 쓴 값은 부르는 쪽이 Transaction을 취소해 되돌린다(5.5절의 조작과 같다). 만든 객체는 있던 segment나 목록에 쓰기 전의 실패면 없앤다. 그 뒤의 실패면 이미 가리키는 곳이 있을 수 있으므로 그대로 둔다(취소가 함께 되돌린다).
- 손상된 자료: 목록에 거듭 든 객체는 첫째만 쓰고 나머지는 빈 자리로 본다. 다음에 목록을 쓸 때 빠진다. 목록에 없는 점을 가리키는 끝은 없는 점으로 읽지만, 그 끝을 바꾸지 않는 한 참조를 고치지 않는다.

세부 값(ST:95–760, SP:2089–2195, 3011–3028):

- **잇기.** 두 접선 길이는 두 점의 거리다. 접선을 자동으로 뒤집는다. `layerName`, `raisesTerrain`, `lowersTerrain`은 시작 점의 첫 segment에서, 없으면 끝 점의 첫 segment에서 복사한다. 도구가 부를 때의 자동 회전은 8.12.5절이다.
- **나누기.** t = 가까운 자리, 새 점 위치 = 곡선의 자리, 회전 = 접선의 방향. roll, 폭, 비율, 감쇠, 끝 감쇠는 t로 보간하고 factor는 0–1로 자른다. 새 segment는 {새 점, |접선| · (1 − t)} → {옛 끝, 옛 끝 길이 · (1 − t)}. 옛 segment는 시작 길이 · t, 끝 = {새 점, −|접선| · t}. 옵션은 옛 segment의 것이다. 새 segment는 옛 segment의 바로 뒤에 둔다(겹친 자리의 결과가 그대로다. UE는 맨 뒤에 둔다).
- **자동 회전.** 이어진 segment마다 이웃을 향하는 방향과 지금 회전의 차이(정규화한 pitch, yaw, roll)를 평균해 더한다. 접선 길이가 음수면 방향을 180도 돌려 본다. forward이고 segment가 정확히 둘이면 다르다: 첫 연결의 이웃을 향하는 방향과 둘째 연결의 이웃을 향하는 방향의 반대를 slerp한 가운데고, pitch는 둘의 평균이다. 첫 연결의 이쪽 접선이 음수면 180도 돌리고, 끝으로 접선을 자동으로 뒤집는다(SP:2094–2145). 앞의 갈래는 접선을 뒤집지 않는다. 이어진 것이 없으면 그대로다(UE는 0으로 나눈다). "첫 연결"은 segment 목록의 순서다(UE는 이은 순서).
- **자동 뒤집기.** 이웃을 향하는 방향과 (회전의 앞쪽 · 길이)의 내적이 음수면 부호를 바꾼다. 끝 쪽도 같다.
- 값의 하한과 상한은 8.12.2절이다. 유한하지 않은 값은 거부한다.

#### 8.12.5 TN10a4 — Splines 도구

Manage 탭의 도구다. 자리는 UE 도구 막대의 순서를 따른다. 붓은 없다.

**쓸 수 없는 때.** 지형의 주인이 없을 때, spline layer가 있는데 숨었거나 잠겼을 때다(UE `CanEditLayer`의 예외). 고른 edit layer는 보지 않으므로 까닭의 글도 Splines edit layer를 짚어 말한다(`SplinesHidden`, `SplinesLocked`). spline layer가 없으면 도구는 되지만 지형은 바뀌지 않는다. 패널이 알리고 만드는 단추를 준다(8.12.6절).

**고르기.** 고른 점과 segment의 목록은 모드가 갖는다(`TerrainSplineSelection`). 한 번에 한 지형의 것만 고른다. 바꿀 때마다 레벨 undo에 단계를 하나 남긴다(`TerrainSplineSelectionStep`. 이 단계만 있으면 레벨을 바뀐 것으로 표시하지 않는다). 없어진 객체는 읽을 때 빠진다.

- 도구에 들어가면 고른 Actor를 놓는다. 나가면 spline의 선택을 비운다.
- 고른 것은 Inspector에 보인다(`RequestInspect`).
- 처음 segment를 고르면 gizmo의 방식을 기억하고 Scale로 바꾼다. 점을 고르거나 더하면 기억한 방식으로 돌아간다(SS:36–110). 누르기만이 아니라 고르는 단추와 Ctrl+A도 그렇다: 고른 것이 바뀌었을 때 segment가 있으면 Scale, 점만 있으면 기억한 방식이다. 비우기만 해서는 돌아가지 않는다(UE). 도구를 떠날 때도 돌아간다: UE는 Scale에 둔 채 떠나지만, 도구가 바꾼 것이니 도구가 되돌린다. 길은 `EditorModeManager::TakeGizmoMode`다(RocksStrata 51.4절).
- **차례**(TN10a5: 옮기는 단추가 Inspector에 있다. `TerrainSplinePath`). 마지막에 고른 것에서 이어진 길을 하나로 편 것이다(점과 segment). segment만 골랐으면 마지막 segment의 시작 점에서 펴고, 그 점이 갈림길이면 끝 점에서 편다. segment가 셋 이상인 점은 길을 끊는다: 그 점은 길에 들지 않지만 거기로 가는 segment는 든다. 갈림길 자신이나 홀로 있는 점의 길은 그 점과 이어진 segment 모두다. 처음, 앞, 다음, 끝으로 옮기고, 앞과 다음은 더하기도 있다. 고른 것이 서로 다른 길에 있으면 끈다(SS:237–520).
  - 길의 방향은 고른 것과 상관없다: 길의 segment 가운데 목록에서 가장 앞인 것의 시작에서 끝이 앞쪽이다. 고리는 그 segment의 시작 점에서 시작한다. UE는 고른 점에 따라 방향이 뒤집히고, 갈림길 사이의 길은 순서가 섞인다.

**누르기.** 화면에서 가까운 것을 고른다. 점은 그림과 자리의 점, segment는 그린 세 선에서 화면 거리로 보고, 없으면 좌우 선 사이의 면에 닿는지 본다(UE는 그 폭의 메시를 놓아 누르게 한다 — SP:2873). 점, 선, 면의 차례고, 같으면 카메라에 가까운 것이다. 점은 8 px, 선은 5 px 안에서 고른다. 지형에 가린 면은 고르지 않는다: 지형보다 허용치 넘게 멀면 가린 것이다. 허용치는 원근에서 max(1 cm, 눈까지 거리의 0.5%), 직교에서 max(1 cm, 그 자리의 화면 픽셀 둘)이다. 점과 선은 가려도 고른다.

고르기는 누르고 끌지 않은 채 놓을 때 한다. 끄는 것은 카메라의 것이다. Ctrl + 왼쪽은 누를 때 하고, 지형 밖이라 할 일이 없어도 누름을 먹는다.

| 입력 | 동작 |
| --- | --- |
| 왼쪽 | 점이나 segment 하나를 고른다. 빈 곳이면 모두 놓는다 |
| Shift + 왼쪽 | 더하거나 뺀다. 빈 곳이면 그대로다(UE는 놓는다. 여럿을 고르다 빗누르면 모두 잃는다) |
| Ctrl + 왼쪽, 고른 점이 있고 점 위 | 고른 점마다 그 점과 잇는다 |
| Ctrl + 왼쪽, 고른 점이 없고 segment 위 | 지형을 누른 자리에서 나눈다 |
| Ctrl + 왼쪽, 그 밖 | 누른 지형의 자리에 점을 더한다 |
| 다른 지형의 spline | 그 지형이 대상이 되고 그것만 고른다(Shift도 같다). 고른 점 없이 Ctrl로 segment를 누르면 대상을 바꾼 뒤 나눈다. 그 지형의 표면을 누르지 않았으면 아무 일도 없다 |

**점 더하기**(ST:440–560). 고른 점이 없으면 회전 0에 기본 값이다. 있으면 회전 = 첫 점에서 새 점을 향한 방향(첫 점의 첫 연결이 segment의 시작이면 반대), 폭과 감쇠는 첫 점의 값이다. 그 뒤 고른 점마다 잇는다: 그 점에 segment가 없거나 첫 연결이 끝이면 그 점이 시작이고, 아니면 새 점이 시작이다. 새 점은 늘 자동 회전하고(ST:361), 있던 점은 "Use Auto Rotate Point"가 켜졌을 때만 한다. 새 점 하나만 고른다. 나눈 뒤에는 모두 놓는다(UE).

**키.** R 자동 회전, F segment 뒤집기, T 접선 자동 뒤집기, End 땅에 붙이기, Ctrl+A 이어진 것 모두, F4 속성 창, Delete 지우기. R, T, End는 고른 점과 고른 segment의 두 끝에 한다. R은 "Auto-Rotate Always Forward"를 따른다. 고른 것이 없으면 키를 받지 않고, F는 고른 segment가 있을 때만 받는다(그 밖에는 보기 맞춤이다). 누르고 있는 동안의 되풀이와 끄는 동안의 키는 먹기만 한다. End는 점이 지형의 위든 아래든 그 자리의 합친 높이로 옮긴다. 쓸 수 없는 때 고치는 키를 누르면 까닭을 알린다. Ctrl+A와 F4는 그때도 된다.

**점 지우기.** 두 이웃을 이을 수 있으면(`CanJoinNeighbors`) 묻는다. UE는 segment가 둘이면 늘 묻지만, 이을 수 없을 때 묻는 것은 뜻이 없다: "Control point has two segments attached, do you want to join them?" — Yes, No, Cancel. 여러 점을 지우면 점마다 묻고, Cancel은 그 점만 남긴다(UE). 묻기를 마친 뒤 한 번에 지운다(undo 하나). 창을 열지 못했거나 묻는 동안 도구, 대상 지형, spline이 바뀌었거나 layer가 잠겼으면 아무것도 지우지 않는다. 답이 모두 Cancel이라 지울 것이 없으면 고른 것도 그대로고 기록도 없다(UE는 고른 것을 놓는다).

**gizmo.** 고른 점이 있으면 첫 점의 자리와 회전에 놓인다. 축은 XYZ 모두고, 크기 방식에서는 gizmo가 없다(UE `GetWidgetAxisToDraw`. 그 자리에 접선 손잡이가 보인다).

- 옮기기: 끈 만큼을 component 좌표로 바꿔 고른 점마다 더한다. 회전은 그대로다. UE는 자동 회전을 복제에만 한다(ST:1722).
- 돌리기: 끈 회전의 축을 점마다 그 점의 좌표로 돌려 회전 값에 더한다. yaw는 정규화하고 pitch와 roll은 ±85도로 자른다.
- 끌기 하나가 undo 하나다. Esc는 되돌린다.
- 끄는 동안은 화면의 spline만 바꾼다(`TerrainSplinesComponent::PreviewForTool`). 놓을 때 한 번 쓰고, 그때 Inspector의 값과 지형이 바뀐다. UE는 끄는 내내 객체를 고친다. 접선 손잡이와 Alt 복제도 같다.
- 끄는 동안 undo나 redo로 레벨이 바뀌면 사본이 낡으므로 다음 프레임에 끌기를 취소한다.

**접선 손잡이.** Scale 방식이고 원근 화면일 때, 고른 segment의 두 끝과 고른 점에 이어진 segment의 그 쪽에 보인다. 자리는 두 끝 모두 점 + 앞쪽 · 길이 / 2다(부호를 바꾸는 것은 곡선의 접선뿐이다). 화면 거리 8 px 안에서 고르고 끌면 길이 = 누를 때 길이 ± 2 · |끈 거리|다(앞쪽과 90도 안이면 +). 0이 되거나 부호가 바뀔 자리면 ±1e-8에서 멈춘다.

**Alt + 끌기**(ST:1560–1730). 옮기기 방식에서 점 하나만 골랐을 때 복제한다. 이동을 세 번 모은 뒤 네 번째에 방향을 정한다. 이어진 segment가 하나면 그 방향이 90도 안일 때 나누고, 아니면 끝에 새 점을 잇는다. 둘 이상이면 늘 방향이 가장 가까운 segment를 나눈다(UE는 바로 앞의 것과만 견줘 셋부터 틀릴 수 있다). 끄는 동안 새 점이 따라가고 회전은 원래 점의 것이다. 나눈 segment의 접선 길이와 새 점의 폭, 감쇠는 처음 값에서 다시 구한다. 끝나면 설정이 켜져 있을 때 자동 회전한다.

**그리기.** 도구가 켜진 동안 그 World의 spline 모두다(SP:230–430). 대상이 아닌 지형의 것도 같은 모양이고 눌러 고를 수 있다. 면, 선, 점, 그림은 component가 그린다(`ShowForTool`). 도구는 고른 점의 앞쪽 선과 접선 손잡이만 그린다: 화면의 gizmo 방식을 따르기 때문이다.

| 요소 | 모양 |
| --- | --- |
| 면 | 좌우 선 사이를 옅게 채운다. 고른 segment는 편집 선택색이다 |
| 가운데, 좌우 선 | 실선. 색 (0, 192, 48), 고른 것은 편집 선택색 |
| 감쇠 가장자리 | 점선, 간격 100 |
| 점 | 자리의 점 6 px, 좌우 끝까지의 실선, 감쇠 끝까지의 점선, 위쪽 `splineIconWorldZOffset`(100)에 크기 `splineIconScale`(125)인 그림. 둘은 프로젝트 설정이다. UE의 고정 크기 CVar(`landscape.Splines.EnableFixedSpriteIcons`, 기본 꺼짐)는 두지 않는다 |
| 고른 점 | 앞뒤로 20 cm의 흰 점선(토막 다섯) |
| 접선 손잡이 | 흰 선과 점 10 px, 끄는 동안 노랑 |

그림은 `/Engine/Editor/Sprites/S_TerrainSplinePoint`다(RocksStrata 45장의 sprite와 같은 길). 면의 알파는 48이다. 감쇠 점선은 선 하나에 64토막까지고, 더 길면 토막을 늘인다.

**Transaction 이름.** UE의 글에서 "Landscape"를 "Terrain"으로 바꾼다: "Add Terrain Spline Control Point", "Add Terrain Spline Segment", "Split Terrain Spline Segment", "Flip Terrain Spline Segment", "Delete Terrain Splines", "Snap Terrain Spline to Ground", "Auto-rotate Terrain Spline Control Points", "Auto-flip Terrain Spline Tangents", "Modify Terrain Spline Control Point", "Modify Terrain Spline Tangent", "Duplicate Terrain Spline Point", "Select Terrain Splines". 복사와 붙이기의 이름은 8.12.6절이다.

**코드.** `Private/Tools/Spline/`: `TerrainSplineSelection`과 `TerrainSplineSelectionStep`(고른 것과 그 undo), `TerrainSplinePicking`(화면 거리), `TerrainSplineEditing`(고르기, 더하기, 잇기, 나누기, 키), `TerrainSplineDeletion`(지우기와 물음), `TerrainSplineDrag`(gizmo, 복제, 접선), `TerrainSplineHandles`(손잡이와 앞쪽 선). 모드의 몫은 `Mode/TerrainEditModeSpline.cpp`다. 두 설정은 `TerrainEditorUserSettings`의 `splineAutoRotates`(켜짐)와 `splineRotatesForward`(꺼짐)다.

#### 8.12.6 TN10a5 — 화면과 나머지

**패널.** "Splines" 묶음(`…_MiscTools.cpp:150–205`):

| 줄 | 내용 |
| --- | --- |
| Select all | "Points"와 "Segments" 단추 |
| Use Auto Rotate Point | 체크. UE의 툴팁 그대로 "If enabled, the spline point auto-rotates to maintain a smooth spline after releasing the mouse button." 기본 켜짐 |
| Auto-Rotate Always Forward | 체크. "If enabled, the spline point auto-rotates in a forward direction to maintain a consistent orientation after releasing the mouse button." 기본 꺼짐. 위와 따로다(R 키가 이 값을 쓴다) |
| 안내 | spline layer가 없을 때 Warning "This terrain has no Splines edit layer, so splines do not change it."과 "Create Splines Layer" 단추. 마지막 갱신이 실패했을 때는 까닭(읽지 못한 변조 텍스처의 이름 따위)을 Error로 |

- 두 설정은 사용자 설정(`TerrainEditorUserSettings`)에 저장한다. UE는 저장하지 않는다. 도구 문서의 undo에는 남지 않는다.
- UE의 도구에 있지만 화면에 없는 값(`bAutoChangeConnectionsOnMove`, `bDeleteLooseEnds`, `bCopyMeshToNewControlPoint`)은 UE의 기본값으로 고정한다. 앞의 것과 마지막 것은 메시의 몫이라 TN10b다.
- 단추는 `FindOrCreateEditLayer("Splines", …)`를 부른다(8.11.4절). 고른 edit layer는 바꾸지 않는다.
- Edit Layers 목록도 보인다. Target Layers는 보이지 않는다.
- 두 단추는 앞에 고른 것을 놓고 대상 지형의 점이나 segment 모두를 고른다. 안내 상자의 단추는 만들 수 없을 때(상한) 까닭을 창으로 보인다.

**Inspector**(SD). 점과 segment를 고르면 "Terrain Spline" 묶음 맨 위에 줄을 더한다. Splines 도구가 켜져 있고 보이는 객체가 도구의 선택일 때만 줄이 있다. 줄은 클래스 배치(`InspectorClassLayouts`)로 건다. 그 등록은 지금까지 상태 없는 함수만 받았는데, 모드를 알아야 하므로 delegate도 받게 한다(RocksStrata 29장).

- "Owner: {Names}" — 주인 Actor의 이름.
- "Select Spline Points"나 "Select Spline Segments" — 단추 처음, 앞 더하기, 앞, 이어진 모두, 다음, 다음 더하기, 끝, 구분선, 점과 segment 바꾸기. segment를 하나라도 골랐으면 segment에 하고, 점은 놓는다(UE). 다만 점과 segment를 함께 고른 동안은 Inspector가 비어 이 단추들도 없다: 두 클래스에 공통된 속성이 없다(UE도 같다). 그때는 패널의 "Select all"이나 화면에서 다시 고른다. "이어진 모두"는 고른 점에 이어진 segment에서도 시작한다. 바꾸기는 고른 segment의 두 끝 점, 또는 고른 점에 이어진 segment 모두를 고른다.
- segment면 "Flip Selected Segment(s)" 단추.
- "Move to current level"은 두지 않는다(TND24). "Update Spline Mesh Levels"도 두지 않는다(8.13.1절).

**edit layer 메뉴.** spline layer의 메뉴에 묶음 "Splines"와 항목 "Toggle Splines Tool"(툴팁 "Toggles between the Splines tool and the last editing tool", 단축키 글 "Dbl-Click")을 더한다. 줄을 두 번 눌러도 같다. 도구가 Splines가 아니고 그 줄이 spline layer면 Splines 도구로, 아니면 마지막에 쓴 Sculpt나 Paint 도구로 간다(처음은 Sculpt). 그 layer를 고른다(`LandscapeEdMode.cpp:4099`). 이름 칸을 두 번 누르는 것은 이름 고치기다.

**복사와 붙이기.** Copy, Cut, Paste, Duplicate, Delete는 이 도구가 켜진 동안 spline에 한다.

- 글은 JSON이다(`TerrainSplineText`): `{"terrainSplines": 1, "points": […], "segments": […]}`. 점과 segment의 키는 필드의 이름이고 segment는 점을 글 안의 번호로 가리킨다. 자리는 spline 좌표다(UE). segment만 골라도 두 끝점이 들어간다. 점만 고르면 그 사이의 segment는 들어가지 않는다(UE). UE의 `SPLINE LOCATION`은 spline Actor의 것이라 없다.
- 붙이기: 대상 지형에 더하고 그것을 고른다(UE는 고르지 않는다. 바로 옮길 수 있게 한다). 두 끝이 모두 있지 않거나, 같은 점이거나, 앞의 것과 같은 두 점을 잇는 segment는 버리고 Warning이다. Duplicate는 (500, 500, 0)을 더해 붙이고 클립보드는 그대로 둔다. undo 하나다.
- 손상된 것(범위 밖의 값 따위)은 복사하지 않고 Warning으로 수를 알린다.
- Cut은 Copy 뒤에 Delete다. 클립보드에 넣지 못했거나 복사하지 못한 손상된 것이 있으면 아무것도 넣지 않고 지우지 않는다. 이을 수 있는 점은 Delete처럼 묻는다. 이름은 "Cut Terrain Splines"다. Paste와 Duplicate는 "Paste Terrain Splines"와 "Duplicate Terrain Splines"다.
- 잘못된 글(모르는 판, 모르는 키, 형식이 다른 값, 범위 밖의 값)은 아무것도 바꾸지 않고 Error다. 빠진 키는 기본값이다. 글의 크기(16 MiB)와 객체 수(점과 segment 합 65536)에는 상한이 있다.
- 클립보드가 spline의 글이 아니면 모드는 붙이기를 받지 않고 편집기의 붙이기(Actor)로 넘긴다(UE `GetActionEditPaste`의 Skip).
- 쓸 수 없는 때의 Cut, Paste, Duplicate는 까닭을 창으로 보인다. Copy는 된다.

**Resize**(8.9.8절). 새 지형에 spline을 옮긴다. World의 자리와 폭을 지킨다. 새 spline layer는 다시 계산한다. 옛 지형이 지워지기 전에 값을 읽어 새 지형에 새 객체로 만든다(`CopyTerrainSplines`). 값은 바꾸지 않고, 새 component를 옛 component와 World에서 같은 자리에 붙인다(`TerrainSplineEdit::PlaceLike`. UE도 component를 `KeepWorldTransform`으로 옮긴다). 그래서 지형의 scale을 바꾼 뒤여도 폭이 같다. 잘라 낸 자리 밖의 spline도 남는다(UE). 값이 범위 밖인 점처럼 손상된 것은 빼고 Warning이다. 옮기지 못하면 새 지형을 없앤다.

**코드.** TerrainTools `Spline/`: `TerrainSplineText`(글), `TerrainSplineEdit::{CopyPart, AddNetwork, PlaceLike}`, `TerrainSplineCopy`(지형에서 지형으로). TerrainEditor `Tools/Spline/`: `TerrainSplineLinks`(점에 이어진 segment), `TerrainSplinePath`(길), `TerrainSplineStep`(옮기기의 종류), `TerrainSplineClipboard`. 모드의 몫은 `Mode/TerrainEditModeSplineCommands.cpp`다. `Panel/TerrainPanelSplineCells.cpp`, `Panel/Spline/TerrainSplineDetails`(Inspector 줄).

#### 8.12.7 TN10a6 — EditorApplySpline

`ApplySplineToTerrain(world, terrainGuid, spline, args, sink)`(`TerrainTools/World/TerrainSplineApply.h`). UE `ALandscapeProxy::EditorApplySpline`(`LandscapeBlueprintSupport.cpp:20`)의 자리다. `TerrainProxy`에는 두지 않는다: 런타임 모듈이 TerrainTools를 부를 수 없다.

- 값(`TerrainSplineApplyArgs`): 시작과 끝 폭(200), 시작과 끝 옆 감쇠(200), 시작과 끝 roll(0), 나눔 수(20), 올림과 내림(참), 칠 layer info, edit layer 이름. 폭은 가운데에서 한쪽 끝까지고, 칠의 폭과 감쇠는 높이와 같다. 끝 감쇠는 없다(UE).
- `SplineComponent`의 위치 곡선을 key 0–1이 아니라 모든 key에 대해 나눈다. 나눔 수는 key 간격 1마다다. 폭의 보간은 UE처럼 key 값의 코사인이다: key가 1을 넘으면 되돌아온다. 닫힌 spline의 마지막 점에서 첫 점으로 돌아가는 구간은 그리지 않는다(UE `Pointify`는 점의 key만 돈다).
- 고른 edit layer에 쓴다. 그 layer에 저장된 높이와 lerp하고, 올림이면 커질 때만, 내림이면 작아질 때만 쓴다(SR의 alpha가 없는 갈래). 올림과 내림이 모두 거짓이면 칠만 한다. 고칠 수 없는 layer(숨김, 잠김, spline 전용, 도구로 못 고치는 종류)는 다른 도구처럼 `PermissionDenied`다. UE는 숨김과 잠김을 보지 않고, spline layer에는 쓴다: 다음 갱신이 지우므로 거부한다.
- 칠은 감쇠 변조를 쓰지 않는다(UE). 폭과 감쇠는 spline component의 로컬 단위라 그 scale이 곱해진다.
- 이름이 없으면 오류다(UE도 Error 로그). 칠 layer info는 지형의 목록에 있거나 구멍 layer여야 한다: 목록 밖의 것은 읽지 못하면 그 component의 병합이 실패한다. 나눈 점은 1,048,576개까지다.
- 높이와 칠의 새 값을 모두 만든 뒤에 쓴다. 쓰기는 sink에 기록되고 병합은 예약만 한다. 결과는 달라진 정점의 사각형이고, 지형에 닿지 않거나 달라진 것이 없으면 비어 있다.

#### 8.12.8 시험

- **계산**: UE 식을 옮긴 참조와 점마다 대조(직선, 굽음, roll, 음수 접선, 한 점에 셋), 끝 감쇠 합이 1을 넘을 때, 곡선 길이 0, 곧게 선 접선, 겹침 고치기의 시작, 끝, 가운데.
- **래스터**: 삼각형의 정점 집합과 값(겹친 변의 정점이 한 번만), segment 하나의 높이, 남은 alpha, 마커, weight를 손으로 구한 값과, component 경계의 두 값이 같음, 겹친 segment의 순서, 변조의 식과 tiling 0.
- **갱신**: spline을 고치면 병합 높이가 바뀜, 같은 값이면 아무것도 바뀌지 않음, 지우면 중립으로, layer가 없으면 할 일 없음, 텍스처를 못 읽으면 그 칠 layer만 옛 데이터, 요청 테이블의 줄 하나하나, 저장하고 다시 열면 겹침 맞춤 오류가 없고 레벨이 바뀐 것으로 표시되지 않음(빈 칸 옆에서 끝나는 spline), 높이보다 칠이 넓은 segment의 칸 경계, Collapse가 남은 요청을 먼저 처리함.
- **지형에 적용**(8.12.7절): 폭 안과 비탈의 값, component의 자리와 scale, roll, 점이 셋일 때의 폭, 닫힌 spline, 올림과 내림, 칠과 구멍 layer, 지형 밖, 병합 예약, 되돌리기, 두 번째 적용은 기록이 없음, 거부 까닭 하나하나, 이름이 같은 layer.
- **조작**: 하나마다 값과 undo, redo. 거부 까닭, 그사이 바뀐 spline의 거부, 만들다 실패했을 때의 정리, 접선 길이의 끌기와 취소. 지형 Actor를 복제하면 segment가 복제한 점을 가리킴(레벨 편집기에 Actor 복제가 아직 없어 그 기능이 생길 때 시험한다).
- **도구**: 실제 viewport 입력으로 입력 테이블의 줄 하나하나, 키, gizmo, 접선, Alt 끌기, Esc, 도구를 바꿀 때.
- **화면**: 패널의 줄, Inspector의 단추, 메뉴와 두 번 누르기, 복사와 붙이기의 왕복, 잘못된 글.
- **끝 확인**: 실제 에디터에서 새 지형에 길을 놓고 그림을 본다.
