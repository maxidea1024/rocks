# 지형 — 8.9.7 Mirror와 영역 복사(TN7f)

[목차](README.ko.md) · [8장 편집 도구](08-EditorTools.ko.md) · [8.9 Sculpt 도구](08-SculptTools.ko.md)

## 8.9.7 TN7f — Mirror, 영역 gizmo, Copy/Paste(2026-12-23, 개정 182)

`CT`는 UE `LE/Private/LandscapeEdModeComponentTools.cpp`, `MT`는 `LE/Private/LandscapeEdModeMirrorTool.cpp`, `GA`는 `L/Private/LandscapeGizmoActor.cpp`, `BR`은 `LE/Private/LandscapeEdModeBrushes.cpp`, `EM`은 `LE/Private/LandscapeEdMode.cpp`다. 구조와 설정, 붓의 공통 규칙은 8.9.2–8.9.6절이다.

| 단계 | 내용 |
| --- | --- |
| TN7f1 | Mirror: 계산, 도구와 이동 gizmo, 패널 |
| TN7f2 | 영역 복사의 계산: 상자, 복사본, 복사, 붙이기, 클립보드 글자 |
| TN7f3 | 편집기: 영역 gizmo와 미리보기, 복사 명령, 붙이는 붓, 패널 |

상자에 파일을 읽어 넣거나 상자의 내용을 파일로 내보내는 것(UE "Gizmo Import / Export")은 높이 파일 코드를 함께 쓰는 TN7g다.

### Mirror(TN7f1)

지형을 X나 Y에 수직인 선으로 나누어, 한쪽을 다른 쪽에 뒤집어(또는 180도 돌려) 옮긴다. 고른 edit layer의 값만 읽고 쓴다(UE). 선택 영역은 보지 않는다(`SupportsMask` 거짓).

**식**(MT:366–514, 562–640). 선의 자리 `m`은 점을 반올림한 정점이고, 지형 정점 범위의 안쪽이어야 한다(양 끝은 안 된다). 소스 쪽을 음수로 잰 거리를 `s`라 하면(−X → +X면 `s = x − m`, +X → −X면 `s = m − x`):

| 자리 | 값 |
| --- | --- |
| `s < −b` | 그대로 |
| `−b ≤ s ≤ b` | `lerp(H(s, t), H(−s, t′), 0.5 − 0.5 · cos(π · (s + b + 1) / (2b + 2)))` |
| `s > b` | `H(−s, t′)` |

`t`는 선을 따라간 좌표다. 뒤집기면 `t′ = t`, 돌리기(Rotate)면 `t′ = min + max − t`다. `b`는 `mirrorSmoothingWidth`이고 선에서 먼 쪽 끝까지의 거리로 자른다. 0이면 선 위의 정점만 두 값의 평균이고, 뒤집기에서는 같은 값이다.

- 값은 가장 가까운 정수로 반올림한다. UE는 버린다. 버리면 이미 대칭인 지형도 섞는 자리에서 1씩 낮아진다.
- 높이와, layer가 가진 모든 칠 layer의 weight와 구멍을 옮긴다(UE는 `Layers` 전부이고 Visibility도 든다). height alpha와 weight alpha는 다른 도구처럼 건드리지 않는다.
- 소스 쪽에 component가 없는 정점: 높이는 이웃에서 이어 받은 값이다(UE, 8.9.2절의 격자). weight는 그대로 둔다. 0으로 지우면 칠이 없는 땅이 된다. 이어 받을 이웃 component도 없으면 높이도 그대로 둔다.
- 선이 가운데가 아니면 소스 자리가 지형의 정점 범위를 벗어날 수 있다. 그때 높이는 가장 가까운 끝 정점의 값이고 weight는 그대로다.
- 도착 쪽에 component가 없는 정점은 쓰지 않는다.

**계산의 자리**(`TerrainTools`). `Sculpt/TerrainMirror`(`operation`, `line`, `blendWidth`, 정점 범위)가 높이와 weight에 같은 식을 쓴다. `World/TerrainMirrorOps`의 `MirrorTerrain(world, 지형, layer, values, point, sink)`가 읽고, 바뀐 정점만 쓰고, 병합을 예약한다. 결과는 바뀐 정점의 사각형이다. 칠 layer는 하나씩 읽고 써서 평면 하나만큼의 메모리만 쓴다. 고칠 수 없는 layer와 오류의 약속은 `AddTerrainRamp`와 같다.

**설정.** `TerrainMirrorValues`(`operation`, `smoothingWidth`)는 사용자 설정에 저장한다. 점(`mirrorPoint`, 정점 좌표)은 도구 문서에만 있다(UE `Transient`). 도구를 켤 때 점이 (0, 0)이거나, 대상 지형이 바뀌면 지형 가운데가 된다. 앞은 UE와 같고, 뒤는 다르다. UE는 앞 지형의 점을 그대로 쓴다. 이 자동 맞추기는 undo에 남지 않는다. Mirror가 아닌 도구에서 지형이 바뀌면 점을 (0, 0)으로 돌려 두고, 다음에 Mirror를 켤 때 가운데가 된다. 지형을 바꾼 뒤 앞의 점 옮기기를 undo하면 그때의 점이 돌아온다.

**도구.** `TerrainMirrorTool`이 도구 문서의 점을 gizmo로 옮긴다.

| 조작 | 하는 일 |
| --- | --- |
| gizmo | 이동만, 선에 수직인 축 하나만 보인다. 축은 늘 지형의 회전을 따르고, +에서 −로 옮기는 방식이면 반대로 향한다. 자리는 선의 가운데에서 땅보다 10 m 위다. 끌기 하나가 도구 문서의 undo 하나다 |
| Enter, Apply | 적용한다. Transaction "Terrain Editing: Mirror Terrain" 하나다. 고칠 수 없는 layer면 창으로 까닭을 보인다 |
| Recenter | 점을 지형 가운데로 옮긴다(도구 문서의 undo 하나) |
| Esc | 끌던 gizmo를 처음 자리로 되돌린다 |
| 누르기 | 아무 일도 하지 않는다. 다른 Actor도 고르지 않는다(UE `IsSelectionAllowed` 거짓) |

점이 지형 밖이거나 끝이면 Apply가 꺼지고, Enter는 `TerrainEditBlock::NoMirrorLine` 창을 띄운다. UE는 아무 말 없이 끝낸다.

**그림.** 선 위에 선 평면을 초록 테두리와 격자 선으로 그린다. 격자 한 칸은 20 quad이고 평면의 높이는 그 자리 땅에서 위아래로 로컬 100이다(MT:153–187). UE는 면에 격자 머티리얼을 쓴다.

**패널**(Tool Settings, UE 차례). Mirror Point, Operation, 단추 Recenter와 Apply, Smoothing Width다. Operation의 문구는 UE와 같다: "-X to +X", "+X to -X", "-Y to +Y", "+Y to -Y"와 그 "Rotate …" 넷이다.

### 영역 상자와 복사본(TN7f2)

UE의 상자는 레벨에 놓이는 임시 Actor(`ALandscapeGizmoActiveActor`)다. Rocks는 Actor를 두지 않는다. 상자는 새 지형의 자리(7.9.4절)처럼 도구 문서의 값이고, 복사한 자료는 편집 모드가 갖는다. 저장하지 않는 Actor가 레벨의 선택, Outliner, undo에 끼지 않는다.

**상자** `TerrainRegionBox`: `location`(World, 바닥의 가운데), `yaw`(지형에 대한 각도), `size`(cm). `size.x`나 `size.y`가 음수면 그 축으로 뒤집어 붙인다. UE는 Actor의 scale 부호로 뒤집는다. `size.z`는 0보다 크다. 0에 가까운 크기는 한 정점 간격으로 막는다.

`TerrainRegionFrame`이 상자를 지형의 정점 좌표로 옮긴다. 복사, 붙이기, Region 붓, 그림이 같은 계산을 쓴다. 각도와 크기는 지형의 로컬 공간에서 재므로 scale이 음수인 지형에서도 맞다. `TerrainRegionPlacement`가 상자를 놓는 규칙이다(처음 자리, 고른 곳, 맞추기, snap).

**복사본** `TerrainRegionClip`: 샘플 수, 복사한 상자의 크기(cm, 높이도), 샘플마다 비율(0–1)과 높이(상자 바닥이 0, 천장이 1), 칠 layer마다 weight(없으면 높이만), 그리고 자기 id다. weight는 한 byte로 반올림한다. 모두 1인 비율과 모두 0인 weight는 빈 배열이다. 한 번 만들면 바뀌지 않는다.

**복사** `CopyTerrainRegion(world, 지형, layer, box, options)`(CT:1010–1260):

- 상자를 지형의 정점 간격으로 나눈 자리마다 네 정점을 섞어 읽는다. 샘플 수는 `ceil(크기 / 간격)`이고, 샘플은 상자를 그 수로 고르게 나눈 칸의 가운데다. UE는 간격을 1정점으로 두어 나누어떨어지지 않는 상자에서 한쪽으로 치우친다.
- 상자의 음수 크기는 보지 않는다. 뒤집기는 붙일 때만 듣는다(UE). 잠긴 layer도 복사할 수 있다.
- 비율은 선택 영역의 mask를 섞은 값이다. `usesRegion`이 꺼졌거나 영역이 비었으면 1이다. 여기서는 mask를 뒤집지 않는다(UE).
- 높이는 상자 안으로 자른다(UE). 상자 위아래로 벗어난 봉우리는 상자의 천장과 바닥에서 잘린다.
- component가 없는 정점의 비율은 0이고, 섞을 때 값도 세지 않는다. UE는 가장자리 값을 이어 쓴다. 지형 밖이 복사되면 붙인 곳에 없던 땅이 생긴다.
- 비율이 0보다 큰 샘플이 하나도 없으면 복사본이 없다(오류가 아니다).
- 전부 복사(`copiesAllLayers`)면 지형의 칠 layer 목록과 구멍 전부다. 이 layer에 칠이 없는 것도 0으로 담는다. 그래야 붙인 곳의 앞 칠이 지워진다(UE).
- 샘플이 한 변 16384, 모두 2^26개를 넘으면 `CapacityExceeded`다. UE는 끝없이 할당한다.

**붙이기** `PasteTerrainRegion(world, 지형, layer, clip, options, values, brush, positions, sink)`(CT:1360–1610). `options`는 상자, 높이 맞추기, 방식이고 나머지는 다른 붓 도구와 같다:

- 정점의 자리를 상자 좌표로 옮겨 복사본의 샘플 자리를 구하고, 네 샘플을 섞는다. 샘플마다 `lerp(지금 값, 복사한 값, 비율)`이고 없는 샘플은 지금 값이다.
- 샘플 자리는 `(g / 크기 + 0.5) · 샘플 수 − 0.5`다. 크기를 바꾸지 않으면 UE와 같다. UE의 식은 크기를 바꾸면 한쪽 끝만 반 칸 넘게 벗어난다(CT:1457–1477).
- 정점마다의 양은 붓 값이다. Region 붓이면 상자 자체이고 세기를 보지 않는다. 다른 붓이면 붓 값 × 세기이고 1까지다. UE는 1을 넘으면 값이 목표를 지나친다.
- 붙이는 방식은 높이에 듣는다: Both, Raise(높아지는 곳만), Lower(낮아지는 곳만). 높이가 막힌 정점은 weight도 그대로다(UE). 높이가 같은 정점도 막힌다(UE).
- weight는 복사본에 든 layer만 쓴다. 이 지형의 목록에 없는 layer는 건너뛴다. 도구가 붙이기를 시작할 때 `CountMissingTerrainRegionLayers`로 수를 세어 Warning 하나로 알린다. UE는 말없이 건너뛴다.
- 빈 칠 layer 채우기(개정 258, UE CT:1375–1394): 이 지형에 이름만 있고 layer info가 없는 칠 layer가 있고, 복사본의 layer info 가운데 이름이 같은 것이 있으면 붙이기 전에 그 layer info를 넣는다. 그래서 새로 만든 지형에 붙여도 칠이 함께 붙는다. 이미 layer info가 있는 layer와 목록에 없는 이름은 그대로다. 이름은 에셋 태그에서 읽으므로 편집기(`TerrainEditMode::CollectPasteFills`)가 모으고 `TerrainPasteEffect`가 붙이기와 같은 Transaction에서 넣는다. UE는 이 변경을 undo에 남기지 않지만 여기서는 붙이기와 함께 되돌아간다.
- 칠 제한과 다른 layer 맞춤은 하지 않는다(UE `None`).
- 값은 반올림한다.

**Region 붓의 값**(BR:838–937). `TerrainStrokeBrush`의 종류 하나(`TerrainBrushKind::Region`)이고 자리는 보지 않는다. 상자 안의 정점이 1이다. 변에 딱 닿은 정점은 들지 않는다(UE). `smoothsRegionEdge`면 `brushFalloff`로 가장자리를 줄인다. `T = (|gx|, |gy| · W / H)`, `F = W/2 · falloff`, `S = W/2 − F`일 때 `|T| > S`인 곳은 축마다 `1 − clamp((|Tᵢ| − S · |Tᵢ| / |T|) / F)`를 곱한 `r`의 `r²(3 − 2r)`이다. 끝으로 선택 영역의 mask를 곱한다. UE의 식은 상자의 가운데가 반 칸 어긋난다(BR:888). Rocks는 가운데를 맞춘다.

**클립보드.** 복사하면 한 줄 헤더와 압축한 자료(Zstd, Base64)를 글자로 클립보드에 넣는다(`TerrainRegionText`). 헤더에는 형식 이름, 판, id가 있고 크기와 layer id는 압축한 자료에 있다. 자료의 checksum이 손상을 찾는다. 압축하기 전 256 MiB까지, 칠 layer는 1024개까지다. 다른 편집기 창에 붙일 수 있다(UE `ExportToClipboard`). 편집 모드를 켤 때, Paste 전, Copy/Paste 도구의 붓을 누르기 전에 헤더의 id만 보고, 가진 것과 다르면 읽어들인다. 읽어들이면 상자의 크기를 복사한 상자의 크기로 하고(자리와 회전은 그대로) 높이 맞춤을 0과 1로 되돌린다. 이 맞추기는 undo에 남지 않는다. 상자를 고칠 수 없는 동안(패널의 값을 끄는 중)에는 받지 않고 Warning을 남기며, 다음 때에 다시 받는다. UE는 상자 Actor를 만들 때만 읽어서, 켜 둔 편집기는 다른 창의 복사를 받지 못한다. 손상된 글자는 `CorruptData`이고 Warning을 남기며 가진 복사본은 그대로다. 클립보드에 쓰지 못해도 복사본은 남고 Warning을 남긴다. 그때 클립보드에 남은 옛 복사본은 새 것으로 보지 않는다. 그러지 않으면 바로 뒤의 Paste가 방금 복사한 것 대신 옛 것을 붙인다. 비우지 못했을 때도 같다.

### 편집기(TN7f3)

**상자의 자리.** 대상 지형이 바뀌고 복사본이 없으면 지형 가운데에 component 하나 크기로 놓는다(GA:708–745). 복사본이 있으면 그대로 둔다. 높이는 그 자리 정점의 최소와 최대에 로컬 3씩 더한 것이다. 최소와 최대는 고른 edit layer의 값이다. UE는 병합된 충돌 높이를 써서, 아래 layer 위에 더하는 layer를 복사하면 값이 상자 밖으로 잘린다.

- 가운데에 component가 없으면 첫 component에 놓는다. component가 하나도 없으면 상자가 없다.
- 도구가 Copy/Paste가 아닐 때 지형이 바뀌면 상자를 "아직 놓지 않음"(크기 0)으로 돌려 두고, 그 도구를 켜거나 복사할 때 놓는다. 놓는 것은 undo에 남지 않는다.
- 편집 모드를 껐다 켜면 복사본과 함께 상자의 자리도 돌아온다. 복사본이 없거나, 돌아온 상자가 대상 지형에 닿지 않으면(다른 레벨을 열었을 때) 다시 놓는다.

**gizmo** `TerrainRegionGizmo`(도구가 CopyPaste일 때만). 자리는 상자 천장의 가운데다. 이동 XYZ, 회전 Z, 크기 XYZ이고 viewport에서 고른 gizmo의 모드를 그대로 쓴다. 축은 늘 상자의 축이다. 크기를 바꾸면 바닥의 가운데가 제자리이고, X나 Y를 0 너머로 끌면 뒤집힌다. 높이는 뒤집히지 않고 1 cm에서 멈춘다. Esc는 끌기를 되돌린다. 끌기 하나가 도구 문서의 undo 하나다. `regionSnap`이 Component나 Vertex면 상자의 첫 샘플을 지형의 그 간격에 맞추고 회전을 90도에 맞춘다. UE는 상자의 가운데를 맞춘다. 그러면 짝수 크기 상자의 샘플이 정점에서 반 칸 어긋나 복사가 흐려지고, component를 덮은 상자가 component의 경계에서 벗어난다. UE는 로컬 Z도 같은 간격에 맞춘다. 높이를 component 크기로 뛰게 할 까닭이 없어 따르지 않는다. 설정을 바꾸는 순간에도 맞춘다(UE). 설정과 상자가 undo 하나로 바뀐다.

**명령.**

| 명령 | 듣는 때 | 하는 일 |
| --- | --- | --- |
| Copy(Ctrl+C) | Select, Mask, Copy/Paste 도구 | 상자를 영역(없으면 고른 component)에 맞추고, 복사하고, Copy/Paste 도구가 된다(EM:1700–1725). 고른 것이 없으면 상자는 그대로다. 레벨의 undo는 없다 |
| Paste(Ctrl+V) | 같음 | 상자 전체를 붙이고 Copy/Paste 도구가 된다. Transaction "Terrain Editing: Region Copy/Paste" 하나다. 고칠 수 없는 layer거나 복사본이 없으면 창으로 까닭을 보인다(`NoCopiedRegion`) |
| 붓 누름 | Copy/Paste 도구 | 붓이 지나간 곳에만 붙인다. Region 붓이면 누름 하나가 상자 전체이고, 끌어도 되풀이하지 않는다. 복사본이 없으면 붓을 붙일 수 없는 색으로 그리고, 누르면 까닭을 창으로 보인다 |

다른 도구에서는 두 명령을 레벨에 넘긴다(UE). Cut은 지금처럼 막는다.

창은 명령을 낸 화면 위에 떠야 하므로 `EditorMode::RunEditCommand`가 그 요소를 함께 받는다(RocksStrata 51장). 복사할 것이 상자 안에 없으면 Warning을 남기고 가진 복사본을 지키며 도구도 그대로다. 상자를 놓을 수 없을 때(edit layer가 없을 때 등)도 같다.

**단추**(Tool Settings, UE 차례와 문구): "Copy Data to Gizmo"(상자를 그대로 두고 복사), "Fit Gizmo to Selected Regions", "Fit Height Values to Gizmo Size", "Clear Gizmo Data". 셋째는 복사본 높이의 최소와 최대가 상자의 바닥과 천장이 되게 하는 값(`regionHeightBase`, `regionHeightScale`)을 도구 문서에 쓴다. 새로 복사하면 0과 1로 돌아간다. UE는 앞 값이 남아 새 복사본이 어긋난다. 넷째는 복사본을 버리고, 클립보드에 있는 것이 지형 영역이면 함께 비운다. 복사본이 없으면 셋째와 넷째 단추는 꺼지고, 고른 영역과 component가 없으면 둘째 단추가 꺼진다. 단추 다음은 묶음 "Gizmo Import / Export"(8.9.8절 "상자의 파일")이고 그다음이 설정 줄이다.

**설정 줄.** Tool Strength, Paste Mode, "Gizmo copy/paste all layers", Gizmo Location, Gizmo Rotation, Gizmo Size, "Snap Gizmo to Terrain grid", "Use Smooth Gizmo Brush", 그리고 다른 붓 도구와 같은 붓 줄과 Select Mask 줄이다. Region 붓이면 붓 크기와 모양 줄, Tool Strength, 움직이지 않아도 적용이 없고 감쇠는 있다. 크기와 세기 단축키도 없다. UE는 상자의 회전과 크기를 Actor의 Details에서 보인다. Paste Mode, 전부 복사, snap, 부드러운 가장자리는 사용자 설정에 저장하고 상자는 저장하지 않는다.

**붓.** Circle, Alpha, Pattern, Region이다(UE `BrushSet_Gizmo`). `TerrainBrushKind::Region`을 더한다. 이 붓은 이 도구에만 있다.

**그림.** 상자의 모서리 열둘은 흰 선이고, 천장의 가운데에서 X는 빨간 선, Y는 초록 선이다. 복사본이 있으면 붙일 높이를 선 격자로 그린다. 한 변은 64칸까지이고 비율이 0인 칸은 그리지 않으며, 비율이 작을수록 어둡다. UE는 반투명 면과 높이 메시, 땅 위의 덧칠을 쓴다. 단순 도형의 면은 불투명이라 땅과 겹치면 깜빡이고 아래를 가린다. 선택 영역이 있으면 영역을, 없으면 고른 component를 함께 보인다(UE).

### 시험

| 항목 | 단언 |
| --- | --- |
| Mirror 식 | 여덟 방식 모두 정점마다의 참조 계산과 비교, 폭 0과 큰 폭, 가운데가 아닌 선, 이미 대칭인 지형은 그대로, 두 번 하면 한 번과 같음(폭 0) |
| Mirror 적용 | 높이, weight, 구멍이 함께 옮겨짐, 빈 칸의 규칙, 잠긴 layer 거부, 선이 끝이나 밖, undo 뒤 처음과 같음 |
| 상자 | World와 정점 자리의 왕복(회전, 음수 크기, 음수 scale 지형), 맞추기, snap |
| 복사 | 회전하지 않은 상자는 정점 값 그대로, 회전한 상자는 참조 계산과 같음, 영역의 비율, 빈 칸은 0, 상한 |
| 붙이기 | 같은 자리에 붙이면 그대로, 옮긴 자리, 뒤집기, 두 배 크기, 방식 셋, 높이가 막힌 곳의 weight, 없는 layer의 Warning, 이름만 있는 layer 채우기, 붓 세기, undo |
| Region 붓 | 참조 계산과 비교, 가운데 대칭, mask |
| 글자 | 왕복, 손상(자름, 바꾼 byte, 틀린 크기와 판)은 모두 `CorruptData`, 다른 앱의 글자는 무시 |
| 모드 | Mirror의 gizmo 축과 방향, Enter와 단추, 막힌 까닭, 점의 undo. 복사 명령이 듣는 도구, 복사와 붙이기의 undo 수, 모드를 껐다 켜도 남는 복사본, 다른 창의 복사 받기 |
| 패널 | 도구마다의 줄, 단추의 켜짐, Region 붓의 줄 |
