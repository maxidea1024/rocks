# 지형 — 8.9 Sculpt 도구 세부(TN7)

[목차](README.ko.md) · [8장 편집 도구](08-EditorTools.ko.md)

## 8.9 Sculpt 도구 세부(TN7, 2026-12-23, 개정 176)

Sculpt 도구 모드의 도구 12개와 붓을 만든다. 식의 근거는 8.1–8.3절 테이블이고, 여기서는 그 식을 어디에 어떤 모양으로 두는지와 테이블에 없는 규칙을 정한다. `PT`는 UE `LE/Private/LandscapeEdModePaintTools.cpp`, `TL`은 `LE/Private/LandscapeEdModeTools.h`, `BR`은 `LE/Private/LandscapeEdModeBrushes.cpp`, `EM`은 `LE/Private/LandscapeEdMode.cpp`다.

### 8.9.1 하위 단계

| 단계 | 내용 | 완료 |
| --- | --- | --- |
| TN7a | 붓 값(원형), 높이 격자 읽기와 쓰기, 식 다섯(Sculpt, Erase, Smooth, Flatten, Noise), 적용 함수. 모두 `TerrainTools` | 식 대조 시험, World 적용 시험 |
| TN7b | 편집 모드에 연결: Sculpt 탭, 도구 다섯, 설정, 붓 표시, 키와 끌기, 멈춘 채 적용, 고칠 수 없는 layer 알림 | 입력 열 시험, 실제 화면 |
| TN7c | Alpha, Pattern, Component 붓 | 붓 값 대조 시험, 표시 |
| TN7d | Ramp, Erosion, Hydro Erosion | 식 대조 시험 |
| TN7e | Visibility, Mask와 영역 undo | 입력 열 시험 |
| TN7f | region gizmo, Copy/Paste, Mirror | 식 대조 시험, 실제 화면 |
| TN7g | 기존 지형에 가져오기, 내보내기, Resize, 명령줄 `terrain-import`와 `terrain-export` | 왕복 시험 |

TN7f의 세부는 [8.9.7절](08-RegionTools.ko.md), TN7g의 세부는 [8.9.8절](08-ImportExport.ko.md)이다.

### 8.9.2 TN7a — 계산

층은 셋이다. 아래 층일수록 World를 모른다. 그래서 명령줄과 시험이 에디터 없이 같은 식을 쓴다.

| 타입 | 자리 | 몫 |
| --- | --- | --- |
| `TerrainBrushValues` | `TerrainTools/Brush` | 정점 사각형(`IntRect` — 끝 제외)과 정점마다 0–1인 값 |
| `TerrainCircleBrush` | `TerrainTools/Brush` | 반경, 감쇠, 모양으로 붓 값을 만든다 |
| `TerrainHeightGrid` | `TerrainTools/Sculpt` | 정점 사각형과 16 bit 높이 |
| `TerrainSculpt` | `TerrainTools/Sculpt` | 도구 식. 붓 값과 높이 격자만 받는 함수들 |
| `TerrainLayerHeights` | `TerrainTools/Sculpt` | edit layer 하나의 높이를 격자로 읽고, 바뀐 정점만 쓴다. 합성 읽기도 여기서 한다 |
| `TerrainSculptStroke` | `TerrainTools/World` | 누름 하나. 자리들을 받아 World의 지형에 한 번 적용한다. 설정은 `TerrainSculptValues`다 |

**붓 값.** 누름 한 번의 적용은 자리(`TerrainBrushPosition` — 정점 좌표와 Shift 여부) 여러 개를 받는다.

- 자리가 열을 넘으면 앞뒤 끝을 포함해 고르게 열만 쓴다(번호 `i·(N − 1)/9` — BR:216–230). 자리 사이를 잇지 않는다. UE도 받은 자리만 쓴다.
- 자리마다 `floor(p − R)`부터 `ceil(p + R)`까지의 사각형을 합치고 지형의 정점 범위로 자른다. 빈 사각형이면 적용하지 않는다.
- 값은 자리들 가운데 큰 값이다. 더하지 않으므로 한 번의 적용에서 겹친 자리가 진해지지 않는다.
- 반경(정점)은 설정의 반경(cm)을 지형 scale X의 절댓값으로 나눈 값이다(BR:160). X와 Y의 scale이 다른 지형에서도 UE처럼 X만 쓴다.
- 영역 mask는 붓 값을 만든 뒤 따로 곱한다(`TerrainBrushValues::ApplyMask`). `useSelectedRegion`이 참이고 영역 값이 하나라도 있을 때만 곱한다.

**높이 격자 읽기.** 식은 붓 사각형보다 사방 한 정점 넓은 격자를 읽는다(법선과 저역 통과 필터가 둘레를 쓴다).

- 붓에 걸친 component만 빌린다. `TerrainWorldEdit::Open`에 정점 사각형을 받는 형태를 더한다. 큰 지형에서 적용 한 번이 전체 component를 검사하지 않게 하기 위해서다.
- component가 없는 칸은 이웃에서 이어 받은 높이로 채운다(`TerrainMissingHeights` — UE `GetHeightDataInternal`). 그래서 지형 가장자리의 법선과 평균이 낭떠러지를 보지 않는다. 이웃도 없는 칸은 32768이다. 채운 값은 계산에만 쓰고 쓰지 않는다.
- 사각형을 받는 `Open`은 빈 칸이 있으면 그 칸을 둘러싼 이웃 component도 빌린다(그 높이로 채워야 하므로).

**읽히지 않은 region.** UE는 붓이 읽히지 않은 component에 걸치면 듣지 않는다(BR:350). 지형을 region으로 나눠 읽는 것은 TN12b라 지금은 읽히지 않은 component가 없다. 색인도 빈 칸과 읽히지 않은 칸을 가르지 않는다. TN12b가 둘을 가르고 같은 규칙을 넣는다.

**합성 읽기와 쓰기.** Smooth, Flatten과 뒤의 Ramp, Erosion, Hydro Erosion은 `combinedLayersOperation`이 참이면 고른 layer까지 합성한 높이로 계산한다(TL:783–930).

- 읽기는 두 벌이다: 고른 layer까지 합성한 높이 C와 그 아래까지만 합성한 높이 B(맨 아래 layer면 모두 32768).
- 쓰는 값은 `(높이(새 C) − 높이(B)) / alpha`를 다시 16 bit로 바꾼 것이다. alpha가 0이면 나누지 않는다.
- **C가 바뀐 정점만 쓴다.** UE는 사각형 전체를 다시 계산해 써서 alpha가 1이 아닌 layer는 건드리지 않은 정점도 반올림으로 달라질 수 있다. Rocks는 붓 밖의 값을 바꾸지 않는다(11장 UE와 다른 점).
- Sculpt, Erase, Noise는 고른 layer의 값을 바로 읽고 쓴다(UE와 같다).

**식**(`TerrainSculpt`). 세기 인자는 도구 세기와 펜 압력을 곱한 값이다. 펜 압력은 붓의 마지막 자리가 갖는다(`TerrainBrushPosition::pressure`). 입력이 주는 값은 TNR12까지 1이다.

| 함수 | 식 |
| --- | --- |
| `Raise` | 정점마다 `max(h + round(붓·s), h)`, 내리기는 `min(h − round(붓·s), h)`. s = `RaiseAmount(세기, 반경, scale Z, 초)` = 세기·반경·128/scale Z·min(초, 0.1)·3이고 1보다 작으면 1이다. 세기나 초가 0이면 아무것도 바꾸지 않는다 |
| `RaiseClay` | 평면의 점은 붓 값을 곱한 평균 자리, 법선은 붓 값을 곱한 평균 법선이다. 평면을 법선 쪽으로 s만큼(내리기는 반대로) 밀고, 정점마다 평면의 높이로 `lerp(h, 평면, 붓)`한 뒤 `Raise`처럼 큰 값(내리기는 작은 값)을 남긴다. s는 1로 올리지 않는다 |
| `Erase` | s = clamp(붓·세기, 0, 1)로 32768 쪽 lerp. 위에서 오면 버림, 아래에서 오면 올림(끝까지 닿게) |
| `Smooth` | 정점마다 둘레 상자의 평균. 반경은 `smoothFilterKernelSize`이고 붓 사각형의 가장자리까지의 거리로 줄인다. 네 방향으로 뒤집은 자리의 붓 값이 모두 0보다 큰 샘플만 쓴다. 평균은 정수 나눗셈, 결과는 `lerp(h, 평균, 붓·세기)`를 버림 |
| `SmoothDetail` | 한 정점 안쪽 사각형을 2차원 FFT로 바꿔 `1 / (1 + d² / min((H·(1 − 세부))², (W·(1 − 세부))²))`를 곱하고 되돌린 값으로 lerp(TL:168–275). 폭이나 높이가 한 정점이어도 평균(주파수 0)은 줄이지 않는다(11장 UE와 다른 점) |
| `Flatten` | 기준 높이나 평면 쪽으로 당긴다. 모드 다섯은 아래 |
| `AddNoise` | 네 옥타브 Perlin 샘플에 붓·세기·배율·반경 보정(반경 / 10000, 1 이하)을 곱해 더한다. Add는 샘플에 진폭을 더하고 Sub는 뺀다(늘 올리거나 늘 내린다). 결과는 버림 뒤 자른다 |

- **clay 법선.** UE는 면 법선을 구할 때 아래 줄의 높이로 같은 줄을 다시 읽는다(PT:703 — `SourceDataScanline_1`이 `Y`). 그래서 Y쪽 기울기가 법선에 들어가지 않는다. 의도가 아닌 것이 분명해 Rocks는 아래 줄을 읽는다(11장 UE와 다른 점).
- **scale Z.** 음수 scale은 절댓값을 쓴다. UE는 음수면 세기가 0보다 작아 도구가 듣지 않는다.
- **기준 높이**(Flatten). `useFlattenTarget`이면 목표 높이를 지형 높이로 바꾼 값이다. 아니면 누름의 첫 자리에서 네 정점을 bilinear로 읽어 누름 내내 쓰고, `pickValuePerApply`면 적용마다 다시 읽는다(목표 높이를 쓰면 듣지 않는다 — 11장 UE와 다른 점). 첫 자리가 지형 밖이면 그 적용은 아무것도 바꾸지 않는다. 합성 계산이면 **모든** layer를 합친 최종 높이를 읽는다(PT:1130–1160).
- **기울기**(`useSlopeFlatten` — 목표 높이를 쓰지 않을 때만). 같은 네 정점의 두 면 법선으로 평면을 만든다. 평면의 높이를 d라 하면 `d' = h − (h − d)·s`이고, 결과는 `lerp(h, d', s)`다. s를 두 번 곱하는 것은 UE 그대로다. d는 0–65535로 자른다(UE는 자르지 않은 실수를 16 bit로 바꿔 결과가 정해지지 않는다).
- **모드.** Both, Raise, Lower는 lerp 뒤 위에서 오면 버림, 아래에서 오면 올림이다. Terrace와 Interval은 World 높이로 계산한다. Terrace는 간격(1–32768로 자름)마다 S자 계단으로 바꾸고 s로 lerp한다. Interval은 기준 높이를 간격의 배수로 반올림한 높이로 붓 값만큼 lerp한다(세기를 쓰지 않는다 — PT:1277). 간격이 0 이하면 1로 본다. 기울기 평면에서는 Terrace와 Interval이 Both와 같다.
- **Noise의 모양**은 UE와 같은 순열과 기울기를 쓴다. `Core`의 `PerlinNoise1D`는 순열이 다른 함수라 같이 쓰지 못한다. 음수 정점은 절댓값을 쓴다(지형이 0을 넘어 음수로 이어지면 대칭으로 보인다 — UE 그대로).
- **FFT.** 임의 길이 복소 FFT를 `Core`에 둔다(`<Core/Math/Fft.h>` `math::Fft`). 2의 거듭제곱은 radix-2, 나머지는 Bluestein이다. 오디오의 `RealFft`는 2의 거듭제곱 실수 열만 되고 `Audio` 모듈에 있어 쓸 수 없다. 배정밀도로 계산한다. UE(kissfft, 단정밀도)와 마지막 bit가 다를 수 있다.

**`TerrainSculptStroke`.** 누름 하나의 상태(도구, 지형 GUID, layer GUID, Flatten 기준)를 갖는다. `Apply(World&, 설정, 자리들, 초, sink)`가 한 번 적용한다.

1. 지형과 주인이 색인에 있는지, layer를 고칠 수 있는지(`CheckTerrainToolLayer`) 본다. 누르는 동안 layer가 잠기거나 사라질 수 있어 적용마다 본다.
2. 붓 값을 만들고 mask를 곱한다. 비었으면 끝이다.
3. 격자를 읽고 식을 적용하고 바뀐 정점만 쓴다. 쓰기는 sink에 앞 값을 기록한다.
4. 바뀐 정점에 걸친 component마다 높이 병합을 예약한다. 병합 처리는 부르는 쪽(에디터는 `TerrainToolTransaction`)이 한다.

결과는 바뀐 정점 사각형이다. 바뀐 것이 없으면 비어 있고 기록도 없다. 설정은 적용마다 받는다. 누르는 동안 키로 세기나 크기를 바꾸면 다음 적용부터 쓴다.

**`CheckTerrainToolLayer`**는 UE `CanEditLayer`(EM:4264–4320)와 같은 순서로 까닭(`TerrainEditLayerRefusal` — edit layer Clear와 같은 판정)을 준다: 숨김, 잠김, spline 전용, 도구로 못 고치는 종류. 그 GUID의 layer가 없으면 `NotFound`다.

**오류.** 설정 값이 유한하지 않으면 `InvalidArgument`다. 지형, 주인, layer가 없으면 `NotFound`이고, layer를 고칠 수 없으면 `PermissionDenied`다. World의 다른 편집이 진행 중이면 `Busy`다. 할당 실패는 `OutOfMemory`다. 실패하면 World는 그대로다. 병합 예약이 실패한 때만 높이가 이미 바뀌어 있어, 부르는 쪽이 기록을 되돌린다.

**시험**(`TerrainTools/Tests`).

- 붓: 모양 넷의 경계 값(안 반경, 가운데, 바깥), 자리 열하나를 열로 줄이는 번호, 겹친 자리의 큰 값, 지형 끝에서 자르기, 지형 밖, 감쇠 0, mask와 반전 mask.
- 식: 도구마다 UE 식을 그대로 옮긴 참조 계산과 정점마다 비교한다. 참조는 시험 파일에 따로 쓴다. 올림과 버림의 방향, 0과 65535에서 자르기, clay에서 Y 기울기가 법선에 드는지, 다섯 모드, 기울기 평면이 0–65535를 벗어나는 때.
- FFT: 길이 1–64와 소수 길이를 정의대로 계산한 DFT와 비교하고, 되돌린 값이 N배인지 본다. 할당 실패.
- 격자: component 경계에서 겹친 정점이 같은 값, 빈 칸 채우기(가장자리, 구멍 난 지형, 이웃 없는 칸), 합성 읽기 뒤 쓰면 다시 읽은 합성 높이가 쓴 값과 같음(alpha 1), 붓 밖 정점의 layer 값이 그대로(alpha 0.5).
- 누름: 다섯 도구가 실제 World를 바꾸고 병합한 높이가 맞는지, undo 기록이 되돌리는지, 잠근 layer와 숨긴 layer 거부, 바뀐 것이 없으면 기록도 예약도 없음, 사각형 `Open`이 빌리는 component 수.

### 8.9.3 TN7b — 편집 모드

셋으로 나눈다. 모두 구현했다(문법 검사까지 — 빌드와 시험 실행은 다음 묶음).

| 단계 | 내용 |
| --- | --- |
| TN7b1 | 설정 값과 저장, 도구 모드와 도구 종류, 누름(`TerrainBrushStroke`), 쓰는 edit layer, 쓸 수 없는 까닭, 붓 표시, 키와 끌기, 시험 |
| TN7b2 | 패널: Manage와 Sculpt 탭, 도구 단추와 아이콘, 붓 모양 단추, 도구마다 보이는 줄, 화면 시험 |
| TN7b3 | Flatten 목표 높이: viewport에서 고르는 eyedropper, 미리보기 평면(`bShowFlattenTargetPreview`), 지형에 맞춘 끌기 범위(UE `LandscapeEditorDetailCustomization_MiscTools.cpp:70–120`, PT:1375–1550) |

**도구 모드.** 탭 Manage와 Sculpt를 보인다. 모드마다 마지막에 쓴 도구를 기억한다(UE `FLandscapeToolMode::CurrentToolName`). 도구 막대, `,`와 `.`, 설명은 지금 모드의 도구만 본다. 지형이 없으면 Sculpt 탭은 꺼져 있다. 새 지형을 만들면 UE처럼 Sculpt의 Sculpt 도구가 된다(UE `OnCreateButtonClicked` — 7.9.6절).

**누름.** `TerrainBrushStroke`(`TerrainEditor`)가 포인터 ray를 받는 대로 정점 자리로 바꿔 모으고 `TerrainSculptStroke`에 준다. Transaction은 component 도구와 같은 `TerrainToolTransaction`이다.

- 누를 때 한 번, 그 뒤로는 `Tick`마다, 놓을 때 남은 자리를 적용한다. 놓은 자리는 포인터가 움직였을 때만 더한다. 그래서 움직이지 않고 누르고 놓으면 한 번만 적용한다. 지형을 벗어난 자리는 버린다.
- **멈춘 채 적용.** `applyWithoutMovingSculpt`가 참이면 마지막으로 움직이고 0.25초 뒤부터 `Tick`마다 마지막 자리에 적용한다(TL:1290). 그래서 누르는 동안 `NeedsTick`이 참이다. 거짓이면 자리가 있을 때만 참이다.
- 초는 `Tick`이 받은 값이다. 누를 때와 놓을 때는 잰 시간이 없어 1/60초로 본다. UE는 앞 프레임의 시간을 쓴다.
- Shift는 자리마다 적는다. Sculpt는 마지막 자리의 Shift로 올리기와 내리기를 정한다. 멈춘 채 적용할 때는 그때의 Shift다(`EditorViewportView::HeldModifiers` — 누르는 동안 새로 누른 키는 모드의 `OnKey`에 오지 않는다).
- 앞 자리와 같은 자리는 아직 적용하지 않은 자리가 있을 때만 버린다(TL:1368). 같은 자리라도 포인터가 움직였으면 0.25초를 다시 잰다.
- 설정은 적용마다 도구 설정에서 읽는다. 누르는 동안 키로 바꾼 세기와 크기가 다음 적용부터 듣는다.
- 적용이 실패하면 누름 전체를 되돌리고 Error를 한 번 남긴다.

**고칠 수 없는 layer.** 지형을 누르면 적용하지 않고 놓을 때 까닭을 창으로 알린다(7.9.4절의 `Blocked`와 같은 길). 지형 밖을 누르면 알리지 않는다(UE). 붓은 빨간색이다(`canPaint` 거짓). 문구는 UE와 같고 "Landscape"만 "Terrain"으로 바꾼다. 다만 `LayerUnsupported`의 문구에는 layer 종류의 이름을 넣지 않는다(UE는 넣는다). `TerrainEditBlock`에 `NoLayer`, `LayerHidden`, `LayerLocked`, `LayerSplines`, `LayerUnsupported`를 더한다. 주인 Actor가 열려 있지 않으면 `NoOwner`다. 누르는 동안 까닭이 생기면 그때까지 적용한 것으로 누름을 끝내고, 아직 적용하지 않은 자리는 버린다.

**쓰는 edit layer.** `TerrainToolTarget`이 고른 layer를 GUID로 갖고 있다. 고른 것이 없거나 그 layer가 지금 없으면 맨 아래 layer다. 지운 layer를 undo로 되살리면 고른 것도 돌아온다. 지형을 바꾸면 고른 것을 잊는다. 고르는 화면은 TN9다.

**설정.** `TerrainSculptValues`(8.9.2절)를 리플렉션 struct로 만들고 `TerrainToolSettings`와 사용자 층의 `TerrainEditorUserSettings`가 `sculpt` 필드로 그대로 갖는다. 값마다 필드를 두 번 적지 않아 한쪽만 바뀌는 일이 없다. `TerrainFlattenMode`, `TerrainNoiseMode`, `TerrainBrushShape`도 리플렉션 enum이 된다. `applyWithoutMovingSculpt`는 편집 모드만 쓰므로 struct 밖의 필드다. 사용자 층에는 `reflection_text::ExportJson`으로 쓴다. 읽을 때 범위 밖의 값은 자르고, 유한하지 않은 값이 있으면 기본값을 쓰고 Warning을 남긴다.

**패널(TN7b2).** 도구 막대 위에 Manage와 Sculpt 탭(`SegmentedControl`)을 둔다. 도구 막대는 탭마다 하나씩 만들어 지금 탭의 것만 보인다. 대상 지형이 없으면 Sculpt 탭이 꺼지고, 편집할 수 없으면 두 탭이 모두 꺼진다. 도구가 바뀌면 설정 줄을 다시 짓는다. 묶음의 순서는 UE와 같다(`LandscapeEditorDetails.cpp:62–84`).

| 묶음 | 줄 | 보이는 도구 |
| --- | --- | --- |
| Terrain Editor | Brush Falloff: 감쇠 모양 단추 넷(Smooth, Linear, Spherical, Tip) | 모두 |
| Tool Settings | Tool Strength | 모두 |
| | Combined Layers Operation | Smooth, Flatten |
| | Flatten Mode, Use Slope Flatten, Pick Value Per Apply, Flatten Target. 고급: Show Preview Grid, Terrace Interval, Terrace Smoothing | Flatten |
| | Filter Kernel Radius, Detail Smooth | Smooth |
| | Noise Mode, Noise Scale | Noise |
| Brush Settings | Brush Size, Brush Falloff | 모두 |
| | Use Clay Brush | Sculpt |
| | Apply Without Moving | 모두 |
| Select Mask | Use Region as Mask, Negative Mask | 모두. 선택 영역이 있을 때만(UE `ShowForMask`) |

- 붓 종류 단추(Circle, Alpha 등)는 TN7c가 Terrain Editor 묶음의 첫 줄로 더한다(8.9.4절).
- 줄은 대부분 `sculpt.` 아래의 경로 줄이라 값 편집기, 되돌리기, 복사가 그대로 붙는다. Flatten Target과 Detail Smooth의 체크 상자는 그 줄 앞에 있다.
- Brush Size는 자기 줄이다. 범위가 프로젝트 설정에서 오기 때문이다: 끌기는 1에서 `brushSizeUiMax`, 입력은 1에서 `brushSizeClampMax`까지다. 소수는 두 자리까지 보인다. 끌기 하나가 undo 하나다.
- 편집할 수 없을 때 UE는 설정 줄을 모두 감춘다. Rocks는 까닭만 위에 더하고 줄은 남긴다. 잠긴 layer에서도 붓을 미리 맞춰 둘 수 있다.
- 아이콘은 SVG다: `Terrain/Sculpt`, `Erase`, `Smooth`, `Flatten`, `Noise`, `FalloffSmooth`, `FalloffLinear`, `FalloffSpherical`, `FalloffTip`.

**Flatten 목표 높이(TN7b3).** `usesFlattenHeight`가 켜졌을 때 쓰는 `flattenHeight`를 viewport에서 고르고, 그 높이를 격자로 보인다(PT:1375–1550, `LandscapeEditorDetailCustomization_MiscTools.cpp:66–127, 595–730`, `SFlattenHeightEyeDropperButton.cpp`).

- **고르기.** Flatten Target 칸 오른쪽의 스포이드 단추가 켜고 끈다. 켜는 때의 값은 지금 목표다. 켜진 동안 포인터 아래 지형의 높이를 높이맵이 담을 수 있는 값으로 맞춰 World Z로 보인다. 지형을 벗어나면 마지막 값이 남는다. 칸은 고르는 중인 값을 보이고, 설정은 정할 때 한 번 바뀐다(undo 하나).
- **끝.** viewport를 왼쪽으로 누르면 정한다. 그 누름은 도구를 쓰지 않는다. 단추를 다시 누르거나, Esc를 누르거나, viewport 밖을 왼쪽으로 누르면 취소다. 도구나 지형을 바꾸거나(선택이 다른 지형으로 간 때 포함), 모드를 나가거나, 편집할 수 없게 되어도 취소다. 취소하면 칸은 바로 앞 값을 보인다. 카메라는 고르는 동안에도 움직이고, 카메라를 끄는 동안의 왼쪽 누름은 viewport 밖의 누름이 아니다. 붓 크기를 끄는 동안의 Esc는 끌기를 먼저 취소한다.
- UE는 단추를 다시 누르면 완료로 알리지만, 포인터가 viewport 밖이라 결과는 취소와 같다.
- 단추는 켜진 동안 아이콘이 어두워지고 그 위에 "Esc"를 보인다. Esc와 바깥 누름은 단추가 붙은 창의 입력 전처리기(`InputPreprocessorStage::Editor`)로 본다. 다른 창에 있는 viewport의 Esc는 모드의 `OnKey`가 받는다. 색을 고르는 `EyeDropperButton`은 포인터를 붙잡고 화면 색을 읽으므로 쓰지 않는다. 커서는 `MouseCursor::EyeDropper`다.
- **격자.** `usesFlattenHeight`와 `showsFlattenPreview`(Show Preview Grid, 고급 줄, 기본 참)가 켜졌으면 보인다. 가운데는 포인터 아래의 가장 가까운 정점이고, 포인터가 떠나면 그 자리에 남는다. 대상 지형이 바뀌면 그 지형 위를 지날 때까지 보이지 않는다. 높이는 목표(고르는 중이면 그 값)를 높이 한 단계로 맞추고 0.1단계 내린 것이다. 장면에 가려지는 선으로 그려 지형이 목표보다 높은 곳에서는 숨는다.
- UE 격자의 크기와 모양은 메시 에셋에 있어 알 수 없다. Rocks는 16×16칸이고, 한 칸은 1 quad에서 시작해 격자가 붓을 덮을 때까지 두 배씩 커진다.
- **칸의 범위.** Flatten Target의 끌기 범위는 높이맵 값 0과 65535의 World Z이고, 가운데 값의 World Z를 중립으로 한 지수 5다. Terrace Interval은 1에서 그 범위의 길이까지이고 지수 5다. 손으로 넣는 값은 Terrace Interval의 최소 1 말고는 자르지 않는다.
- 두 칸은 필드 줄의 값 칸만 바꾼 것이다(Strata 29.8절 ST6d7). 체크 상자, 되돌리기, 복사는 그대로다.
- `showsFlattenPreview`는 `TerrainSculptValues`의 필드다. 계산은 이 값을 보지 않는다. 같은 체크 상자를 따르지만 그 줄에는 상자를 보이지 않는다(`NoInlineToggle` — EditorMetadata 3.6절 개정 26). 편집 조건이 같은 struct의 `usesFlattenHeight`라 여기 둔다.
- 시험: 고르는 값이 높이 한 단계에 맞음, 지형 밖에서 마지막 값, 정하기의 undo 하나와 도구가 듣지 않음, Esc와 도구 바꾸기와 편집 불가의 취소, 커서, 단추와 전처리기(안쪽 누름, 바깥 누름, Esc), 격자의 자리와 높이와 칸 크기, 격자를 끄는 두 설정, 두 칸의 범위.

**키와 끌기**(EM:1840–1950, 990–1030, `LandscapeEditorCommands.cpp:134–147`).

| 입력 | 하는 일 |
| --- | --- |
| `]`, `[` | 반경 5 %씩, 적어도 1 cm. 10에서 `brushSizeUiMax`까지. component 붓은 한 칸씩 |
| Ctrl+`]`, Ctrl+`[` | 세기 5 %씩, 적어도 0.05. 0.01에서 10까지 |
| Ctrl+Shift+`]`, Ctrl+Shift+`[` | 감쇠 5 %씩, 적어도 0.05. 0에서 1까지 |
| Ctrl+Alt+오른쪽 끌기 | 가로가 크면 반경, 세로가 크면 감쇠(위로 끌면 커진다). 포인터가 움직일 때마다 한 단계. 끄는 동안 붓은 제자리에 있다 |

Shift나 Super를 함께 누른 오른쪽 끌기는 카메라의 것이다. 키 한 번과 끌기 하나는 각각 도구 설정의 undo 하나다. 세기와 감쇠 키는 Sculpt 도구에서만 듣는다. 끌기는 New를 뺀 모든 도구에서 듣고, component 붓에서는 가로만 본다(한 칸씩). 끄는 동안 Esc는 끌기 전 값으로 되돌린다.

**시험.** 탭과 기억한 도구, `,`와 `.`, 누름과 놓기의 undo 하나, 0.25초 앞뒤의 적용 횟수, Shift로 내리기, 누르는 동안 바꾼 세기, 키마다의 값과 끝 값, Ctrl+Alt+오른쪽 끌기의 가로와 세로, 잠근 layer의 알림과 붓 색, layer가 사라진 뒤의 대상, 새 지형을 만든 뒤의 도구.

### 8.9.4 TN7c — Alpha, Pattern, Component 붓

| 단계 | 내용 |
| --- | --- |
| TN7c1 | 계산(`TerrainTools`): 붓 그림, 세 붓의 값, 설정 값, 적용 함수가 받는 붓, 시험 |
| TN7c2 | 표시: 붓 그림 머티리얼, 그림 텍스처 올리기, component 붓 표시, 기본 붓 텍스처 에셋 |
| TN7c3 | 편집 모드와 패널: 도구마다 기억하는 붓 종류, 텍스처 읽기, 따라 돌기, 붓 종류 단추, 설정 줄, 명령 |

**붓 종류.** `TerrainBrushKind`는 Circle, Alpha, Pattern, Component다. 도구마다 쓸 수 있는 붓이 다르다(UE `InitializeTool_*`의 `ValidBrushes`).

| 도구 | 붓 |
| --- | --- |
| Sculpt | Circle, Alpha, Pattern, Component |
| Smooth, Flatten, Noise | Circle, Alpha, Pattern |
| Erase | Circle |

도구마다 마지막에 쓴 붓 종류를 모드가 기억한다(UE `PreviousBrushIndex`). 모드를 껐다 켜도 남고 저장하지는 않는다. 처음은 Circle이다.

**붓 그림.** `TerrainBrushImage`는 크기와 8 bit 값(0–255)이다. 텍스처 하나의 원본 mip 0을 선형으로 풀고 channel 하나를 고른 것이다(UE `LoadAlphaTextureSourceData`). 원본 형식에 없는 channel은 Red를 쓴다(UE). 사이 값은 네 texel의 쌍선형 보간이고 가장자리는 반대쪽과 잇는다. UE의 `GetAlphaSample`은 X와 Y의 소수부를 서로 바꿔 곱하는데, 실수로 보고 바르게 섞는다(11.2절).

**그림의 자리.** `TerrainImagePlacement`는 정점 좌표에서 그림의 texel 좌표로 가는 식 하나다. 계산과 화면 표시가 같은 값을 쓰므로 보이는 모양과 칠해지는 모양이 갈라지지 않는다. `s = texel + axisX·(x − center.x) + axisY·(y − center.y)`이고 `repeats`면 크기로 나눈 나머지다. `d`는 붓 가운데에서 정점까지, `R(a)`는 `(x·cos a − y·sin a, y·cos a + x·sin a)`다.

| 붓 | 식 | 값 |
| --- | --- | --- |
| Alpha(BR:1493–1595) | `s = R(각도)·d / k + 크기 / 2`, `k = √2·반경 / max(가로, 세로)` | 두 축 모두 `0 ≤ s ≤ 크기 − 1`인 정점에서 그림의 값. 그림의 네 귀퉁이가 바깥 원에 닿는다. 감쇠는 듣지 않는다 |
| Pattern, 지형에 붙임(BR:1268–1300) | `s = R(회전)·(정점 / 그림 scale + 크기·pan)` | 원형 붓의 값(감쇠 포함) × 그림의 값 |
| Pattern, World 자리 | `s = R(−회전)·(정점 − 원점)·k`, `k = 세로·\|scale X\| / 반복 크기`. 원점을 그림 가운데에 두면 `+ 크기 / 2` | 위와 같다 |
| Component(BR:576–676) | 자리마다 `TerrainComponentBrushKeys`의 칸 | 칸 안 정점은 1. `includesBorder`가 거짓이면 붓 전체 사각형의 맨 바깥 정점 줄은 0이다(이웃 component와 나누어 가진 줄) |

- 반경은 `brushRadius / |scale X|` 정점이다. Pattern의 원점은 World XY를 지형 좌표로 옮긴 것이다. 지형을 돌리면 무늬도 함께 돈다(UE "only takes scale and position into account, not rotation").
- 가운데 두기에서 UE는 가로와 세로가 다른 그림의 가운데를 정확히 맞추지 못한다(돌린 뒤 크기를 곱한다). Rocks는 늘 가운데다.
- Pattern의 모양 단추(Linear 등)는 UE에서 늘 Smooth다. UE의 Pattern 붓 묶음에 다른 모양이 없기 때문이다. Rocks도 Smooth로 하고 모양 단추는 Circle에서만 보인다.
- Alpha와 Pattern은 모은 자리 가운데 마지막 자리만 쓴다(UE `LastMousePosition`). Circle은 모든 자리의 큰 값이다(8.9.2절). Component도 모든 자리의 칸을 합친다. UE는 마지막 자리만 봐서 빨리 끌면 칸을 건너뛴다(11.2절).
- 선택 영역의 mask는 어느 붓에나 같은 식으로 곱한다. 세기의 양(`RaiseAmount`, `NoiseAmount`)은 어느 붓에서나 `brushRadius`로 정한다(UE).

**적용.** `TerrainSculptStroke::Apply`가 `TerrainStrokeBrush`를 하나 더 받는다: 종류, 그림(`SharedPtr<const TerrainBrushImage>`), 그림 설정(`TerrainBrushImageValues`), 지금 각도, component 수, `includesBorder`. Alpha와 Pattern인데 그림이 없으면 `InvalidArgument`다. `TerrainStrokeBrush`는 설정과 지형의 자리(`TerrainBrushSpace`)로 붓 값을 만들고, Alpha와 Pattern의 `TerrainImagePlacement`도 준다(표시가 쓴다).

**설정.** `TerrainBrushImageValues`는 리플렉션 struct다. `TerrainToolSettings`와 사용자 층이 `brushImage` 필드로 갖고 Paint(TN8)도 같은 것을 쓴다(UE도 Sculpt와 Paint가 나누어 쓴다).

| 필드 | 이름 | 기본값과 범위 | 보이는 붓 |
| --- | --- | --- | --- |
| `channel` | Texture Channel | Red | Alpha, Pattern |
| `followsStroke` | Auto-Rotate | 참 | Alpha |
| `usesWorldSpace` | Use World-Space | 거짓 | Pattern |
| `scale` | Texture Scale | 0.5(0.005–5, 끌기 지수 3) | Pattern, 지형에 붙임 |
| `rotation` | Texture Rotation | 0°(−360–360, 끌기 ±180) | Alpha, Pattern(지형에 붙임) |
| `panU`, `panV` | Texture Pan U, V | 0.5(0–1) | Pattern, 지형에 붙임 |
| `origin` | Origin | (0, 0) cm | Pattern, World 자리 |
| `worldRotation` | Rotation | 0°(−360–360, 끌기 ±180) | Pattern, World 자리 |
| `centersOnOrigin` | Center Texture on Origin | 거짓 | Pattern, World 자리 |
| `repeatSize` | Repeat Size | 3200 cm(1 이상, 끌기 1–25600) | Pattern, World 자리 |

`TerrainToolSettings`에는 `brushTexture`(Texture, `SoftObjectRef<Texture2D>`)와 `brushComponentIncludesBorder`(Include Border, 참)를 더한다. 사용자 층에는 텍스처를 논리 경로로 저장한다(머티리얼과 같다). 저장된 경로가 비었으면 엔진의 기본 붓 텍스처 `/Engine/Editor/Terrain/T_TerrainBrush`다. 이 텍스처는 고정된 에셋 id(`TerrainToolSettings::DefaultBrushTexture`)로 가리키고, 저장할 때는 비워 둔다. 그래서 텍스처를 비워도 모드를 다시 켜면 기본 텍스처다(UE도 빈 값에 기본을 채운다). 색인에 없는 경로는 Warning을 남기고 비운다. 이 텍스처는 `make_terrain_editor.py`가 만드는 256×256 회색 그림이다(UE `DefaultAlphaTexture`는 바이너리 에셋이라 볼 수 없다).

**텍스처 읽기(TN7c3).** Alpha나 Pattern 붓을 쓸 때 모드가 텍스처 패키지를 열고 원본을 풀어 `TerrainBrushImage`를 만든다. 텍스처나 channel이 바뀌면 다시 만든다. 텍스처를 비웠거나, 원본이 없거나, 읽지 못하면 붓을 쓸 수 없다: `TerrainEditBlock::NoBrushImage`이고 읽지 못한 까닭은 Error 로그로 한 번 남긴다. UE는 기본 텍스처로 조용히 바꾼다(11.2절). 이때 붓 자리에는 그림 없는 원을 칠할 수 없는 색으로 보인다. 가로나 세로가 8192를 넘거나 한 줄뿐인 그림은 읽지 않는다. 마지막에 읽은 그림 하나는 `TerrainEditorBrushImages`가 기억하고, 그 패키지가 바뀌었다는 알림이 오면 다시 읽는다.

**따라 돌기.** `TerrainBrushDirection`이 포인터가 움직인 방향을 갖는다(BR:1597–1620). 앞에서 적은 자리에서 0.5정점 넘게 움직일 때마다 각도가 `atan2(−dy, dx)` 쪽으로 `min(10·지난 초, 1)`만큼 간다. UE는 두 각도를 그대로 섞어 ±180° 근처에서 한 바퀴를 돈다. Rocks는 가까운 쪽으로 돈다. 누르지 않고 지나가는 동안에도 돌아서 표시와 첫 적용의 각도가 같다. 시간은 창의 시계(`ui::Application::ReadClock`)로 재서 시험이 정할 수 있다.

**표시(TN7c2).** `TerrainBrushDisplay`에 그림(`SharedPtr`)과 자리(`TerrainImagePlacement`)를 더한다. 그림이 있으면 새 머티리얼 `M_TerrainImageBrush`로 그린다: 원형 붓의 값(Alpha는 감쇠 0) × 그림의 값, 바깥 원 한 줄, 칠할 수 없으면 빨강. 그림은 삽입 텍스처로 올린다. 화면에만 쓰므로 한 변이 1024를 넘으면 절반씩 줄여 올리고, mip을 끝까지 만들어 멀리서 깜박이지 않게 한다. 그림 객체가 바뀔 때만 다시 올린다. Component 붓은 이미 있는 `SetComponentBrush`를 쓴다. 다만 이 표시에는 `canPaint`가 없었으므로 더한다. 칠할 수 없으면 빨간색이다.

**패널(TN7c3).** Terrain Editor 묶음의 첫 줄에 붓 종류 단추를 둔다. 쓸 수 있는 붓이 하나면 줄이 없다(Erase — UE `GetBrushSelectorIsVisible`). 붓이 바뀌면 설정 줄을 다시 짓는다. 그림 설정 줄의 차례는 Texture, Texture Channel, 나머지는 위 테이블과 같다(UE `FLandscapeEditorDetailCustomization_AlphaBrush`). UE의 텍스처 줄에 있는 mask 썸네일은 썸네일을 만드는 TN8에서 더한다.

| 줄 | Circle | Alpha | Pattern | Component |
| --- | --- | --- | --- | --- |
| 감쇠 모양 단추 | 보임 | | | |
| Brush Size(반경) | 보임 | 보임 | 보임 | |
| Brush Size(component 수), Include Border | | | | 보임 |
| Brush Falloff | 보임 | | 보임 | |
| Use Clay Brush(Sculpt) | 보임 | 보임 | 보임 | |
| Apply Without Moving | 보임 | 보임 | 보임 | 보임 |
| 그림 설정 줄 | | 위 테이블 | 위 테이블 | |

**키.** `]`와 `[`는 Component 붓에서 칸 수를 바꾼다. 감쇠 키와 끌기의 세로는 Circle과 Pattern에서만 듣는다. 보이지 않는 값을 바꾸지 않으려는 것이다(UE는 바꾼다). 명령 Increase와 Decrease Alpha Brush Rotation을 더한다: `rotation`을 10°씩, −180에서 180까지. UE처럼 기본 키가 없다. 따라 돌지 않는 Alpha와 지형에 붙인 Pattern에서만 듣는다. 따라 도는 Alpha는 포인터의 방향을, World 자리의 Pattern은 `worldRotation`을 쓰므로 듣지 않는다(UE는 듣는다).

**시험.** 세 붓의 식을 손으로 계산한 값과 견준다(회전, 가로와 세로가 다른 그림, 되풀이의 이음매, 음수 정점, World 원점과 돌린 지형, 지형 끝에서 자르기). 자리 식과 붓 값이 같은 texel을 읽음. Component 붓의 빈 칸과 경계 줄. 그림 없는 적용의 거부. 표시는 붓을 바꿀 때 텍스처를 한 번만 올리고 지우면 놓음. 모드는 도구마다의 붓 기억, 따라 돌기의 각도(시계를 정해서), 텍스처를 바꾸거나 비운 때, 붓마다 보이는 줄, 회전 명령의 끝 값.

### 8.9.5 TN7d — Erosion, Hydro Erosion, Ramp

| 단계 | 내용 |
| --- | --- |
| TN7d1 | 침식 두 도구의 계산(`TerrainTools`): 식, 설정 값, 칠 layer의 단단함, 적용 함수, 시험 |
| TN7d2 | Ramp의 계산(`TerrainTools`): 경사로의 식, World 적용, 시험 |
| TN7d3 | 편집 모드와 패널: 침식 도구의 연결, Ramp의 점 놓기와 gizmo와 그림, 설정 줄, 아이콘 |

`ER`은 UE `LE/Private/LandscapeEdModeErosionTools.cpp`, `RP`는 `LE/Private/LandscapeEdModeRampTool.cpp`다.

**두 침식의 공통 규칙.** 둘 다 붓 도구다. 붓은 Circle, Alpha, Pattern이다. 합성 높이를 읽는다(`combinesLayers`). 격자는 붓 사각형보다 사방 한 정점 넓다. 정점은 행 우선으로 돌며 제자리에서 고친다. 뒤의 정점이 앞 정점의 새 값을 보므로 순서가 식의 일부다. 그래서 여러 스레드로 나누지 않는다.

- 흙과 물은 붓 바로 바깥 한 정점까지 흘러갈 수 있다. 붓 값이 0인 정점은 그대로라는 8.9.2절 규칙의 하나뿐인 예외다(UE와 같다). 선택 영역으로 가린 정점도 가려지지 않은 정점과 맞닿은 줄은 흙을 받는다.
- UE는 `uint16`으로 빼고 더해서, 세기가 1보다 크거나 높이가 0과 65535에 가까우면 값이 한 바퀴 돈다(깊은 골이 가장 높은 봉우리가 된다). Rocks는 0과 65535에서 자른다(11.2절).

**Erosion**(`TerrainSculpt::Erode` — ER:66–308). 열 침식이다. 높은 정점의 흙을 이웃 넷 가운데 낮은 곳으로 옮긴다. `T`는 문턱(`erosionThreshold`), `b`는 붓 값, `s`는 세기다. `erosionIterations`번 되풀이하고, 한 번 도는 동안 아무것도 옮기지 않으면 끝낸다.

1. 이웃마다 낙차 `d`를 구한다. `d·b > T`인 이웃만 낙차의 합 `D`와 최대 `M`에 든다. 하나도 없으면 다음 정점이다.
2. `d > T`인 이웃마다 `(M − T)·무름·s·b·d / D`를 옮긴다. 이웃은 소수를 버린 값을 받고, 가운데는 버리기 전 값의 합에서 소수를 버린 만큼 준다.
3. 끝나면 잡음을 더한다: `AddNoise(붓, T·s·min(반경 / 10000, 1), erosionNoiseMode, erosionNoiseScale)`.

**칠 layer의 단단함.** `usesLayerHardness`면 정점마다 무름 = `1 − Σ weight / 255 · hardness`다(`TerrainLayerInfo::hardness`). 0 이하면 깎이지 않는다. 끄면 1이다. 붓 사각형 안에 weight가 있는 layer만 묻는다. 그 밖의 layer는 layer info를 읽지 못해도 침식을 막지 않는다.

- weight는 높이와 같은 곳에서 읽는다: `combinesLayers`면 모든 edit layer를 병합한 것, 아니면 고른 edit layer의 것이다. UE는 늘 고른 edit layer의 weight만 봐서, 칠을 다른 layer에 둔 지형에서는 이 설정이 듣지 않는다(11.2절).
- hardness 값은 `TerrainLayerHardnessSource`(id → 값)가 답한다. `TerrainLayerColorSource`와 같은 모양이다. 에디터는 layer info 에셋에서, 명령줄은 `TerrainPackageLayers`로, 시험은 테이블로 답한다. `TerrainSculptStroke::SetHardnessSource`로 준다. 켰는데 소스가 없으면 `InvalidArgument`이고, 답하지 못한 layer가 있으면 그 오류로 적용이 실패한다.
- weight가 없는 layer는 묻지 않는다.

**Surface Thickness는 두지 않는다.** UE의 `ErodeSurfaceThickness`는 침식이 칠 layer도 함께 옮길 때만 쓰는데, 그 길은 도구가 Heightmap만 지원해 켜지지 않는다(`GetTargetLayerActionType`의 "Only heightmaps are supported ATM"). 바꿔도 결과가 같은 값을 화면에 두지 않는다.

**Hydro Erosion**(`TerrainSculpt::ErodeByRain` — ER:329–545). 물 침식이다. 정점마다 물과 흙(물이 나르는 양)을 정수로 갖는다.

1. **비.** 붓 값이 1인 정점에만 온다. 양은 `rainAmount` 진폭의 잡음(무늬 `rainScale`)이고 0보다 큰 것만 쓴다. `TerrainRainMode::Everywhere`면 진폭을 더해 어디나 온다. 감쇠가 1인 붓에서는 가운데에만 온다(UE와 같다). 비는 적용마다 한 번이다.
2. `hydroIterations`번 되풀이한다. 붓 값이 0보다 큰 정점마다:
   - **녹이기.** `0.07·s·물·b`만큼 높이를 흙으로 옮긴다. 높이가 그보다 낮으면 하지 않는다.
   - **흐르기.** 수면(높이 + 물)이 더 낮은 이웃 여덟의 평균 수면 `A`를 구한다. 그 가운데 땅도 낮은 이웃이 있으면 `A`에 `1 − 0.1·s`를 곱한다(0보다 작으면 0). `min(물, 수면 − A)·b`를 수면의 낙차에 비례해 나누고, 흙은 물을 따라 간다. 나눌 때마다 소수를 버린다.
   - **마르기.** 남은 물을 반으로 줄인다. 물이 나를 수 있는 흙(`0.1·sedimentCapacity·물`)을 넘는 만큼 땅에 놓는다.
3. 한 번 도는 동안 물이 남은 정점이 없으면 끝낸다.
4. `smoothsHydro`면 `SmoothDetail(붓, 1, hydroDetailScale)`을 한다.

**침식의 설정 값.** `TerrainSculptValues`에 더한다. 이름, 범위, 설명은 UE와 같다(`LandscapeEditorObject.h:421–474`).

| 필드 | 이름 | 기본값과 범위 | 도구 |
| --- | --- | --- | --- |
| `erosionThreshold` | Threshold | 64(0–256, 끌기 0–128) | Erosion |
| `erosionIterations` | Iterations | 28(1–300, 끌기 1–150) | Erosion |
| `erosionNoiseMode` | Noise Mode | Sub(내리기만) | Erosion |
| `erosionNoiseScale` | Noise Scale | 60(1–512, 끌기 1.1–256) | Erosion |
| `usesLayerHardness` | Use Layer Hardness | 거짓 | Erosion |
| `rainAmount` | Rain Amount | 128(1–512, 끌기 1–256) | Hydro Erosion |
| `sedimentCapacity` | Sediment Capacity | 0.3(0.1–1) | Hydro Erosion |
| `hydroIterations` | Iterations | 75(1–300, 끌기 1–150) | Hydro Erosion |
| `rainMode` | Initial Rain Distribution | Both(잡음), Positive(`Everywhere` — 어디나) | Hydro Erosion |
| `rainScale` | Rain Distribution Scale | 60(1–512, 끌기 1.1–256) | Hydro Erosion |
| `smoothsHydro`, `hydroDetailScale` | Detail Smooth | 참, 0.01(0–0.99) | Hydro Erosion |
| `rampWidth` | Ramp Width | 2000 cm(1 이상, 끌기 1–8192, 지수 3) | Ramp |
| `rampSideFalloff` | Side Falloff | 0.4(0–1) | Ramp |

**Ramp의 식**(RP:27–75, 486–613). `TerrainRamp`는 두 끝점(지형 좌표의 정점 자리와 로컬 높이), 반폭(정점), 옆 감쇠다. UE는 사각형 셋을 삼각형으로 래스터하지만 값이 사각형마다 일차식이라 정점마다 바로 구할 수 있다. 끝점은 `P0`, `P1`이고 XY에서의 단위 방향은 `u`, 길이는 `L`이다.

- `t = (p − P0)·u / L`이 0–1이고 가운데 선까지의 거리 `q`가 반폭 `w` 이하인 정점만 고친다(양 끝과 가장자리를 넣는다). `q`는 1e-6 정점만큼 여유를 두고 비교한다. 여유가 없으면 가장자리 위의 정점이 반올림으로 한쪽만 빠진다.
- 안쪽 반폭은 `w·(1 − 감쇠)`다. 안쪽이면 `a = 1`, 바깥이면 `a = 0.5 − 0.5·cos(π·(w − q) / (w·감쇠))`다.
- 새 높이는 `lerp(지금, lerp(h0, h1, t), a)`이고 0–65535로 자른 뒤 소수를 버린다. 올리기도 하고 내리기도 한다.
- 반폭은 `rampWidth·0.5 / |scale X|`다. 두 점의 XY가 같으면 방향이 없어 아무것도 바꾸지 않는다. 화면은 이때 만들기 단추를 끈다. UE는 단추가 켜진 채 아무 일도 하지 않는다.

**Ramp의 적용.** `AddTerrainRamp(world, 지형, layer, ramp, combinesLayers, sink)`가 경사로를 덮는 사각형을 지형 크기로 자르고, `TerrainLayerHeights`로 읽어 식을 적용하고 쓴 뒤 바뀐 component의 병합을 예약한다. 붓도 선택 영역도 쓰지 않는다(UE `SupportsMask` 거짓). 오류와 되돌리기는 `TerrainSculptStroke::Apply`와 같다. 병합 예약은 두 곳이 같은 함수를 쓴다.

**편집 모드(TN7d3).** 침식 두 도구는 다른 붓 도구와 같은 길이다. 도구 막대의 차례는 UE와 같다(`SLandscapeEditor.cpp:249–262`): Sculpt, Erase, Smooth, Flatten, Ramp, Erosion, Hydro, Noise.

Ramp는 `TerrainRampTool`이 갖는다. 두 점은 지형 좌표로 갖고, 도구에 들어오거나 지형이 바뀌면 지운다. 적용한 뒤에는 남는다(폭을 바꿔 undo하고 다시 만들 수 있다 — UE와 같다). 점은 화면 상태라 undo에 남지 않는다.

| 입력 | 하는 일 |
| --- | --- |
| 왼쪽 누름 | 점이 둘보다 적으면 그 자리에 점을 더해 고른다. 둘이면 고른 점을 그 자리로 옮긴다. 누른 채 끌면 고른 점이 따라온다. 점이 하나일 때 끌면 두 번째 점이 생겨 따라온다. 4 pixel을 움직여야 끌기다(UE는 바로 끌기라 누름이 떨리면 점이 둘이 된다) |
| 점 위의 왼쪽 누름 | 그 점을 고르고 끈다. 자리는 끌 때만 바뀐다. 점이 하나면 끌기는 두 번째 점을 꺼낸다(UE) |
| gizmo | 고른 점에 이동 gizmo를 보인다. 사용자가 회전이나 크기를 골라 두었어도 이동이고(Strata 51.4절 `ModeFor`), Select면 숨긴다. 축은 World 좌표계면 World 축, Local이면 지형 회전을 따른다. 점의 높이는 이것으로만 땅에서 뗀다 |
| Enter | 적용한다 |
| Esc | 끌고 있으면 끌기 전 자리로, 아니면 점을 모두 지운다. gizmo로 끄는 동안의 Esc는 viewport가 받아 끌기를 되돌린다(Strata 51장 개정 8) |
| End | 고른 점을 그 자리의 지형 높이(병합 높이의 쌍선형 보간)로 내린다. 둘레 네 정점이 모두 있을 때만 한다 |
| `]`, `[` | 폭을 5 %씩, 적어도 1 cm. 정수로 맞추고 1에서 8192까지. 패널에 넣은 더 큰 값은 키우는 키로 줄지 않는다. 붓 크기 명령과 같은 키다 |

- 고칠 수 없는 layer와 칸이 모자란 적용은 다른 도구와 같은 창으로 알린다. 점이 둘이 아니면 단추가 꺼지고 Enter는 "Cannot apply ramp, make sure 2 control points are used."를 알린다. 점을 놓는 것은 layer를 고칠 수 없어도 된다(UE는 막지 않는다).
- 그림은 선이다. 점은 원 셋(세 축에 수직인 원)으로 된 공이고 반경은 `rampWidth / 4`를 10–500 cm와 두 점 거리의 절반으로 자른 값의 절반이다. 고른 점은 선택 색이다. 점이 둘이면 바깥 두 변은 점선, 안쪽 사각형은 앞에 점선과 장면에 가려지는 실선이다. 점선 한 칸은 50 cm이고, 긴 변에서는 한 변이 256칸을 넘지 않게 늘어난다. UE의 점은 텍스처를 붙인 sprite인데 편집 표시(`SceneViewElements`)에는 선과 삼각형만 있다.
- 누름이 점 위인지는 화면에서 본다: 점의 자리에서 그 반경(적어도 8 pixel) 안이고, 둘 다 해당하면 카메라에 가까운 점이다.
- Transaction은 하나, 제목은 "Terrain Editing: Add ramp"다.

**패널.** 침식의 줄은 위 테이블의 차례다. Tool Strength와 Combined Layers Operation은 침식 둘에, Combined Layers Operation은 Ramp에도 보인다. 침식 도구에는 붓 줄과 Select Mask 줄이 보이고 Ramp에는 보이지 않는다. Ramp는 안내("Click to add ramp points, then press "Add Ramp".")와 단추 둘(Reset, Add Ramp)을 더한다. 아이콘은 `Terrain/Ramp`, `Terrain/Erosion`, `Terrain/HydroErosion`이다.

**시험.** 침식: UE 식을 그대로 옮긴 참조 계산과 정점마다 비교(난수 높이, 세기와 문턱을 바꿔), 0과 65535에서 자르기, 문턱보다 완만하면 그대로, 반복을 일찍 끝냄, 붓 밖으로는 한 정점까지만, 단단함 1이면 그대로이고 0.5면 덜 깎임, 비 두 방식, 물이 마르면 끝남. World: 병합 weight와 고른 layer weight의 차이, 소스가 없거나 답하지 못한 때, undo. Ramp: 수평과 비스듬한 방향, 감쇠 0과 1, 끝과 가장자리 정점, 뒤집은 두 점이 같은 결과, 지형 밖으로 나간 경사로, 같은 XY, alpha 0.5 layer에서 병합 높이. 모드: 위 입력 테이블의 줄마다, 적용 뒤에 남는 점, 지형을 바꾸면 지워짐, 단추의 켜짐, 도구마다 보이는 줄.

### 8.9.6 TN7e — Visibility, Mask, 선택 영역의 undo

UE 식은 `LandscapeEdModeComponentTools.cpp:164–388`(CT), 칠할 수 있는지는 `LandscapeEdModeBrushes.cpp:111–164`(BR)다.

| 단계 | 내용 |
| --- | --- |
| TN7e1 | 계산: 구멍을 지나지 않는 ray, 구멍 칠하기, 영역 값, `TerrainSelection`의 타일 맞바꾸기, 머티리얼의 구멍 노드 찾기 |
| TN7e2 | 편집기: 두 도구, 영역 undo, 구멍을 낼 수 없는 자리의 막기, Delete가 지운 칸의 영역, 패널과 아이콘 |

**도구.** 둘 다 붓 도구이고 붓은 Circle, Alpha, Pattern이다.

| | Visibility | Mask(화면 이름 Region Selection) |
| --- | --- | --- |
| 고치는 것 | 고른 edit layer의 구멍 layer weight | `TerrainSelection`의 영역 |
| 식 | 붓 값(영역 mask를 곱한 뒤) > 0이면 255 | `값 + 붓 값 · 세기 · 펜 압력`, 1까지 |
| Shift | 0(메움) | 빼고 0까지. 1/512보다 작게 남으면 0이다 |
| 세기 | 쓰지 않음 | `sculpt.strength` |
| 영역을 mask로 | 쓴다. 다만 화면에 영역을 보이지 않는다 | 쓰지 않음(자기 값을 고친다) |
| edit layer | 고칠 수 있어야 한다 | 보지 않는다. 잠긴 layer에서도, 주인이 없어도 된다 |
| component가 없는 정점 | 쓰지 않음 | 쓰지 않음(UE `IsValidPosition`) |
| 멈춘 채 적용 | 하지 않음(같은 자리에 또 적용해도 같다) | `applyWithoutMovingSculpt` |

두 방향을 정하는 Shift는 모은 자리 가운데 마지막 자리의 것이다(UE). Visibility는 layer의 weight만 쓰고 다른 칠 layer를 줄이지 않는다(UE `FLandscapeVisCache`).

**구멍과 ray(TN7e1).** 붓의 ray는 구멍에 막히지 않아야 한다. 구멍을 지나가면 구멍 위에서 붓이 사라져 다시 메울 수 없다. UE의 편집 전용 형상에는 구멍이 없다(`LandscapeCollision.cpp:1026`). 지금까지 Rocks의 붓은 구멍을 지나갔다. `TerrainHeightQuery::RayCast`와 `TerrainWorldSubsystem::RayCast`에 `TerrainRayHoles { PassThrough, Solid }`를 더한다. 기본은 PassThrough이고 편집 도구의 `TerrainToolTarget::HitSurface`만 Solid를 쓴다. 도구 모두에 해당한다.

**계산(TN7e1, `TerrainTools/World`).**

- `TerrainHoleStroke(지형, layer)`: `Apply(world, values, brush, positions, sink)`가 붓 값을 만들고, 구멍 layer의 weight를 읽어 바꾸고, 바뀐 정점의 component에 weight 병합을 예약한다. 결과와 오류는 `TerrainSculptStroke::Apply`와 같은 약속이다. `FindComponents(world, values, brush, positions, out)`는 붓 값이 0보다 큰 정점을 가진 component다. 화면의 칠할 수 있음 표시와 적용이 같은 함수를 쓴다.
- `EvaluateTerrainRegion(world, 지형, values, brush, positions, change)`: 새 영역 값만 만든다(`TerrainRegionChange`: 정점 사각형과 값). 달라지는 정점이 없으면 비어 있다. 쓰기는 부르는 쪽이 undo 값을 잡은 뒤에 한다.
- 붓 값을 만드는 앞부분(설정 검사, 붓 자리, 원, 영역 mask)은 높이 도구와 함께 쓰는 함수 하나로 모은다.
- `TerrainSelection::SwapTile(key, values)`: 칸 하나(CSQ × CSQ 정점)의 값을 통째로 맞바꾼다. 빈 배열은 모두 0이라는 뜻이다. `RegionTiles(out)`는 0이 아닌 칸의 목록이고 `CopyTile(key, out)`는 사본이다.

**영역의 undo(TN7e2).** UE는 `LandscapeInfo->Modify()`로 영역 전체를 누름마다 복사한다. Rocks는 누름이 처음 건드리는 칸의 앞 값만 갖는다.

- `TerrainRegionRecord`가 칸마다 "반대쪽" 값을 갖는다. 누르는 동안은 앞 값이고, undo하면 맞바꾸어 뒤 값이 된다. 오래 끌어도 건드린 칸마다 한 벌이다.
- 정점이 든 칸은 `TerrainSelection::TileAt(정점)`이 답한다.
- `TerrainRegionStep`(`StructuralStep`)이 record를 함께 쥔다. 첫 적용이 단계를 기록하고, 그 뒤 적용은 쓰기 전에 새로 건드리는 칸을 같은 record에 더한다. 누름이 끝나면 도구는 record를 놓는다.
- `ChangesContent()`는 거짓이다. 레벨을 고친 것이 아니다(component 선택과 같다). 칸마다 지금 어느 쪽인지 적어, 도중에 실패한 적용을 다시 하면 남은 칸만 옮긴다.
- 지형이 없거나 component 크기가 달라졌으면 아무것도 하지 않는다.
- Transaction 제목은 도구가 "Terrain Editing: Mask", 단추가 "Clearing Region Selection"이다.

**Delete와 영역.** component를 지우면 그 칸의 영역도 비운다(UE `LandscapeEdMode.cpp:3616–3624`). 칸 하나는 `TerrainSelection`의 타일 하나다. 고른 것을 지우는 때와 붓으로 지우는 때가 같다. 지우기 전에 `TerrainRegionStep`을 기록하므로 undo하면 component가 먼저 돌아오고 영역도 돌아온다. 남은 component의 영역은 그대로다. 영역이 없는 칸은 기록하지 않는다.

**구멍을 낼 수 없는 자리(TN7e2).** UE는 붓 아래 component 하나라도 구멍 머티리얼이 맞지 않으면 붓을 빨갛게 하고 칠하지 않는다(BR:157).

- 맞는 머티리얼: component의 구멍 머티리얼, 없으면 proxy의 것, 없으면 지형 머티리얼(LOD마다의 덮어쓰기는 보지 않는다 — UE)이고, 그 그래프나 함수에 `Terrain.VisibilityMask` 노드가 있어야 한다(UE `IsLandscapeHoleMaterialValid`). null은 맞지 않는다. 노드가 연결되었는지는 보지 않는다(UE). 14.7.4절의 알림(`TerrainHoleMasking`)과는 다른 물음이다. 그쪽은 이미 칠한 구멍이 조합에서 뚫리는지를 본다.
- 답은 `TerrainMaterial`의 `HasTerrainVisibilityMask(packages, 머티리얼)`이다. 칠 layer 이름을 모으는 함수(7.9.6절)와 같은 길로 그래프를 연다. 편집기의 `TerrainEditorHoleMasks`가 머티리얼마다 답을 기억하고, 패키지가 바뀌었다는 알림이 오면 모두 버린다(함수만 바뀌어도 답이 달라진다). 읽지 못한 머티리얼은 맞지 않는 것이고 Warning을 한 번 남긴다. 패키지가 바뀌어도 다시 남기지 않고, 읽힌 뒤 또 읽지 못하면 다시 남긴다. 메모리 부족이나 바쁨처럼 지나가는 오류는 기억하지 않는다.
- 표시: 붓이 덮는 component(`FindComponents`)에 맞지 않는 것이 있으면 `canPaint`가 거짓이다.
- 누를 때 그 자리가 그러면 `TerrainEditBlock::NoHoleMaterial`이고 놓을 때 창으로 까닭을 보인다. UE는 아무 일도 하지 않는다. 누름이 조용히 듣지 않는 까닭을 알리는 규칙(7.9.4절)을 따른다.
- 끄는 동안에는 맞지 않는 component를 덮은 적용만 건너뛴다. 맞는 자리로 돌아오면 이어진다. Shift(메움)도 같다(UE).
- 패널: Visibility 도구이고 지형의 어느 component라도 맞지 않으면 Tool Settings에 주의 상자를 보인다. UE는 Target Layers 묶음에 보인다. 그 묶음을 만드는 TN8이 옮긴다. 문구는 UE와 같은 뜻이다: "Some areas cannot show holes because their component or terrain material has no Terrain Visibility Mask node."

칠 제한(`PaintingRestriction`)은 Visibility에도 듣는다(BR:140). 설정과 함께 TN8에서 더한다.

**편집 모드.** `TerrainBrushStroke`는 자리를 모으고, 시간을 재고, Transaction을 갖는다. 무엇을 고치는지는 `TerrainBrushEffect`가 안다: 제목과, 모은 자리를 한 번 적용하는 함수다. 높이(`TerrainSculptStroke`), 구멍, 영역이 하나씩이고 Paint(TN8)가 넷째다. 붓을 고르는 도구인지는 `TerrainBrushesOf(kind)`가 비었는지로 본다.

- 도구 막대의 차례는 … Hydro, Noise, Visibility, (Mirror, Copy/Paste — 8.9.7절), Mask다(`SLandscapeEditor.cpp`). `,`와 `.`도 이 차례다.
- 세기 명령은 세기를 쓰지 않는 Visibility에서 듣지 않는다.
- Mask 도구는 `usesRegion`을 꺼도 영역을 보인다. Visibility는 영역을 보이지 않는다(UE `SetEditRenderType`).

**패널.** 줄은 다음과 같다. 나머지 붓 줄은 다른 붓 도구와 같다.

| 줄 | Visibility | Mask | 영역을 mask로 쓰는 도구(Sculpt 등) |
| --- | --- | --- | --- |
| Tool Strength | | 보임 | 보임 |
| Apply Without Moving | | 보임 | 보임 |
| Clear Region Selection(단추) | | 보임 | 영역이 있을 때 |
| Use Region as Mask, Negative Mask | | 보임 | 영역이 있을 때 |

"영역을 mask로 쓰는 도구"는 UE `SupportsMask`다. Visibility의 `SupportsMask`는 거짓이라 줄은 없지만 붓은 영역을 곱한다. UE의 이 어긋남은 그대로 둔다: 영역을 만든 뒤 Visibility로 바꾸면 영역 안만 뚫린다. 단추는 영역이 비면 꺼진다. 아이콘은 `Terrain/Visibility`, `Terrain/Mask`다.

**시험.**

| 항목 | 단언 |
| --- | --- |
| ray | 구멍 칸에서 Solid는 맞고 PassThrough는 지나감, 구멍 없는 칸은 둘이 같음, 도구가 구멍을 맞힘 |
| 구멍 | 0보다 큰 붓 값 모두 255, Shift는 0, 영역 mask 안만, 다른 layer의 weight는 그대로, 바뀐 것이 없으면 기록과 예약이 없음, 빈 칸의 정점은 바뀐 것으로 세지 않음, 잠긴 layer는 거부, undo 뒤 평면까지 앞과 같음 |
| 영역 | 더하고 빼는 식(손으로 계산한 값), 0과 1에서 자름, 빈 칸 제외, mask 설정이 값을 바꾸지 않음, 그대로면 빈 결과 |
| 타일 | 맞바꾸기 두 번이면 처음과 같음, 빈 배열은 0, 번호가 오름, 할당 실패면 그대로 |
| 머티리얼 | 루트 그래프, 함수 안, instance, 없음, 연결하지 않은 노드, null |
| undo | 누름 하나가 하나, 여러 칸에 걸친 긴 끌기, undo와 redo를 되풀이, 레벨이 dirty가 되지 않음, 취소, 지형이 사라진 뒤의 undo, Delete 뒤 undo가 component와 영역을 함께 되돌림 |
| 모드 | 두 도구의 누름과 Shift, 잠긴 layer에서 Mask는 됨, 구멍 머티리얼이 없을 때 빨간 붓과 창, 끄는 동안 건너뜀, 세기 명령, 표시 |
| 패널 | 위 테이블의 줄, 단추가 영역을 비우고 undo 하나, 주의 상자 |
