# 지형 — 8.9.8 Resize, 가져오기, 내보내기(TN7g)

[목차](README.ko.md) · [8장 편집 도구](08-EditorTools.ko.md) · [8.9 Sculpt 도구](08-SculptTools.ko.md)

## 8.9.8 TN7g — Resize, 가져오기, 내보내기(2026-12-24, 개정 188)

`CT`는 UE `LE/Private/LandscapeEdModeComponentTools.cpp`, `EM`은 `LE/Private/LandscapeEdMode.cpp`, `EO`는 `LE/Public/LandscapeEditorObject.h`, `IH`는 `LE/Private/LandscapeImportHelper.cpp`, `IX`는 `LE/Private/LandscapeEditorDetailCustomization_ImportExport.cpp`, `CP`는 `LE/Private/LandscapeEditorDetailCustomization_CopyPaste.cpp`, `CH`는 `L/Public/LandscapeConfigHelper.h`, `GA`는 `L/Private/LandscapeGizmoActor.cpp`다. 높이 파일을 찾고 읽는 규칙은 7.9.5절이다.

| 단계 | 내용 |
| --- | --- |
| TN7g1 | Resize: 계산(`ResizeTerrain`), 도구와 패널 |
| TN7g2 | 높이 파일 쓰기, 기존 지형에 가져오기와 내보내기의 계산 |
| TN7g3 | Import/Export 도구: 자리를 옮기는 gizmo와 그림, 패널 |
| TN7g4 | Copy/Paste 상자의 파일 읽기와 쓰기 |
| TN7g5 | 명령줄 `terrain-import`, `terrain-export` |

다른 단계로 가는 것:

- 칠 layer 파일의 형식, 가져오기, 내보내기와 그 목록 줄: 8.10.6절(TN8e). UE의 다시 가져올 경로는 읽는 화면이 없어 두지 않는다(같은 절).
- region마다 파일을 나누는 내보내기(`exportSingleFile`, 내보낼 때의 `flipYAxis`): 9.8.6절(TN12b4)에서 구현했다. UE도 region이 없는 지형에서는 두 줄을 감추거나 끈다. 로드하지 않은 region(`importExportMode`)은 두지 않는다(TND24).
- spline 옮기기: spline이 생기는 TN10. 식생을 옮기는 것은 이 문서 밖이다.

### 빈 칸의 값

지형은 사각형이 아닐 수 있다. 크기를 바꾸거나 전체를 파일로 쓰면 component가 없는 정점에도 값이 필요하다. 규칙은 하나다(`TerrainVertexSource`).

1. 정점을 지형의 정점 범위로 자른다.
2. 그 정점을 가진 component가 없으면 가장 가까운 component를 찾아, 그 component의 정점 범위로 다시 자른다. 거리는 칸 단위의 유클리드 거리이고, 같으면 행 우선으로 앞선 칸이다.

높이, height alpha, weight에 모두 쓴다. 사각형인 지형에서는 UE의 가장자리 늘이기와 같다. UE는 빈 칸의 높이를 이웃에서 섞어 만들고(`GetHeightData`), weight는 빈 칸에서 0에 가까워져 새 component의 일부에 아무 layer도 없게 된다.

### Resize(TN7g1)

component의 크기(section의 quad 수, section 수)를 바꾼 새 지형을 만들어 자료를 옮기고 옛 지형을 지운다(CT:2342, EM:3702).

**새 크기**(EO:854). `C`는 component 한 변의 quad 수, `N`은 component 수, 0은 옛 값이다. `N0`은 옛 지형의 칸 범위(빈 칸 포함)다.

| 방식 | component 수 | 정점의 대응 | Actor |
| --- | --- | --- | --- |
| Expand(기본) | `ceil(N0 · C0 / C)` | 새 정점 `v` ↔ 옛 정점 `min0 + floor((V0 − V) / 2) + v` | 새 정점 0의 옛 자리로 옮김 |
| Clip | `max(1, floor(N0 · C0 / C))` | 같음 | 같음 |
| Resample | `N0` | 옛 칸과 새 칸이 하나씩 짝. 칸 안의 비율이 같은 자리의 bilinear 값 | 자리 그대로, X와 Y scale에 `C0 / C`를 곱함 |

`V`는 정점 수(`N · C + 1`)다. UE의 `/ 2`는 0 쪽으로 버려서 Expand와 Clip의 치우침이 다르다. Rocks는 늘 내림이다. Resample의 값은 반올림한다. 섞인 height alpha는 알파만 비율로 섞고, 마커는 비중이 가장 큰 샘플의 것이다. UE는 높이를 버려서 평평한 곳이 1씩 내려갈 수 있다. 옛 지형보다 새 component 하나가 더 크면 Clip도 지형이 커진다(UE).

**만드는 것** `ResizeTerrain(World&, terrainGuid, TerrainResize{subsectionSizeQuads, numSubsections, mode}, sink) → 새 지형의 handle`:

1. 새 배치를 본다(`CheckTerrainResize`). 한 변의 상한(8.5절)을 넘거나, 지금 배치와 같거나, component가 없거나, 가운데가 빈 지형을 Clip으로 줄여 남는 component가 없으면 거부한다.
2. 새 component마다 옛 편집 소스에서 바로 샘플해 새 편집 소스를 만든다. 지형 전체의 값을 따로 펼치지 않는다. 칠한 정점이 하나도 없는 칠 layer의 칸은 만들지 않는다.
3. 주인 Actor를 같은 레벨에 만든다. 지형 GUID는 새 값이고 공유 속성(2.5절)과 표시 이름을 옮긴다. `sectionBase`는 (0, 0)이고, Actor를 새 정점 0에 대응하는 옛 정점의 자리에 놓는다. component마다의 덮어쓰기 값(`forcedLod`, 머티리얼)은 옮기지 않는다(UE). 칸이 짝을 이루지 않기 때문이다.
4. edit layer를 같은 종류로 만들고 속성을 모두 베낀다. GUID만 새 값이다(UE `DuplicateLayerAndMoveBrushes`). 잠긴 layer와 숨은 layer도 그대로 옮긴다.
5. 옛 component가 있던 곳에만 component를 만든다. Resample은 같은 칸이고, 나머지는 옛 component와 넓이가 겹치는 칸이다. UE는 모두 만든 뒤 지운다.
6. 옛 지형을 지우고 전체 병합을 예약한다.
7. 지형이 바뀌었다고 알린다(`OnTerrainReplaced` — 6.7절). 땅 위에 놓은 식생이 새 지형에 이어진다.

undo 하나다. 제목은 "Changing Terrain Component Size"다. 실패하면 모두 되돌린다. 옛 지형을 지우지 못해도 새 지형을 없앤다. region이 있는 지형은 새 격자의 region으로 만든다(9.8.3절).

**도구와 패널.** Manage 탭의 Resize다. 켤 때와 대상 지형이 바뀔 때 새 값을 지금 값으로 되돌린다(UE `EnterTool`). 되돌리기는 undo에 남지 않는다. viewport에는 아무것도 그리지 않고, 누름은 선택으로 넘긴다(UE).

| 줄 | 내용 |
| --- | --- |
| (헤더) | "Original"과 "New" 두 칸 |
| Section Size | 지금 값, 콤보 "63×63 Quads" |
| Sections Per Component | 지금 값, 콤보 |
| Resize Mode | 콤보 Expand, Clip, Resample. 마지막 값을 사용자 설정에 둔다(UE) |
| Number of Components, Overall Resolution, Total Components | 둘 다 읽기만 하는 글 |
| Apply | 크기가 그대로거나, 상한을 넘거나, 편집할 수 없거나, 도구 문서에서 끌기가 열려 있으면 꺼진다. UE는 크기가 같아도 새로 만든다 |
| 알림 | 상한을 넘은 까닭, 실패한 까닭 |

끝나면 새 지형을 고르고 대상으로 삼으며 도구는 Resize 그대로다(UE). 새 값은 새 지형의 값이 된다. undo하면 옛 지형이, redo하면 새 지형이 대상이 된다: 대상이 사라진 때에 함께 나타난 지형이 있으면 그것이 목록의 첫 지형보다 먼저다. 선택 영역과 고른 component는 옛 지형의 것이라 사라지고, 복사본은 남는다.

### 높이 파일 쓰기(TN7g2)

`TerrainHeightFileFormat`에 쓰기를 더한다: `Encode(path, size, values, Array<TerrainEncodedFile>&)`. 결과는 파일마다의 경로, byte, 있을 때만 쓰는지다. 형식은 파일을 만지지 않고 `TerrainHeightFile::Write`가 쓴다. 쓰지 못하는 형식은 `CanWrite()`가 거짓이고(기본) 저장 창에 나오지 않는다.

- PNG는 16 bit 회색이다.
- `.raw`는 little endian 값과, 크기를 적은 같은 이름의 `.json`이다(UE `WriteMetaData`). `.r16`은 정사각형이면 값만 쓴다(UE). 정사각형이 아니면 `.json`도 쓴다. 없으면 Rocks와 UE 모두 다시 읽지 못한다. 정사각형인데 옛 `.json`이 있으면 새 크기로 고쳐 쓴다. 두면 다시 읽을 때 크기가 어긋난다.
- 두 파일을 모두 임시 파일에 다 쓴 뒤에 이름을 바꾼다(Core `AtomicFileReplacement`). 값 파일이 먼저다. 쓰다가 실패하거나 값 파일을 바꾸지 못하면(다른 프로그램이 연 파일 등) 원래 있던 두 파일이 그대로다. 없는 폴더는 만든다.
- `.json`은 이름이 같은 `.raw`와 `.r16`이 함께 쓴다(UE의 규칙). 그래서 `Foo.raw`가 있는 폴더에 크기가 다른 `Foo.r16`을 쓰면 `Foo.raw`의 크기 정보도 바뀐다.
- 결과는 읽기와 같은 `TerrainFileReport`다. UE는 쓰지 못해도 알리지 않는다.

### 가져오기와 내보내기의 계산(TN7g2)

**가져오기** `ImportTerrainHeights(World&, terrainGuid, layer, TerrainHeightImage{size, heights}, TerrainImportPlacement{transform, position}, sink)`. 고른 edit layer에 쓴다. `position`은 정점 좌표다(IH:475–520, EM:3360–3440).

| `TerrainImportTransform` | 바꾸는 정점 | 값 |
| --- | --- | --- |
| `Original` | `position`부터 파일 크기만큼 | 파일의 값 |
| `Expand` | 지형 전체 | `position`에 파일을 놓고 가장자리 값을 늘인다 |
| `Resample` | 지형 전체 | 파일을 지형 크기로 늘이거나 줄인 bilinear 값(반올림). `position`은 보지 않는다 |
| `Subregion` | 지형 전체 | 파일이 덮는 곳은 파일의 값, 나머지는 높이 0(32768) |

- UE의 Subregion은 나머지를 0, 곧 가장 낮은 높이로 채워 지형이 256 m(scale 100) 내려간다. edit layer에서 "값 없음"은 32768이므로 그 값을 쓴다.
- component가 없는 정점은 건너뛴다. 바뀐 정점의 사각형만 쓰고 높이 병합을 예약한다. 하나도 바뀌지 않으면 undo도 없다.
- 칠 제한은 보지 않는다(UE `None`). 고칠 수 없는 layer는 다른 도구와 같은 까닭으로 거부한다.
- 파일의 크기와 값의 수가 다르면 `InvalidArgument`다. Original이 아닌데 지형의 한 변이 파일의 상한(16384)보다 길면 `CapacityExceeded`다.
- Resample은 정수로 계산한다. 크기가 같으면 값이 그대로다.

**내보내기** `ReadTerrainLayerHeights(World&, terrainGuid, layer, TerrainHeightImage&)`는 edit layer 하나의 값, `ReadTerrainMergedHeights(World&, terrainGuid, TerrainHeightImage&)`는 병합된 높이다. 지형의 정점 범위 전체이고 빈 칸은 위의 규칙이다. 아직 병합하지 않은 예약이 있으면 부르는 쪽이 먼저 병합한다.

### Import/Export 도구(TN7g3)

Manage 탭의 도구다. UE의 이름은 "Import Export"이고, 화면의 줄은 하나의 묶음 "Import / Export"다.

| 줄 | 내용 |
| --- | --- |
| 방식 | Import / Export 전환. 모드의 상태이고 undo에 남지 않는다 |
| Heightmap File | 가져오기: 오류 표시, 글 칸, "..." 단추. New의 가져오기와 같은 줄이고 같은 값이다(UE도 하나를 쓴다) |
| Heightmap Export File | 내보내기: 글 칸과 저장 창을 여는 "..." 단추 |
| Import Type | 콤보 Original, Expand(기본), Resample, Subregion. 툴팁은 UE 문구 |
| Import Position | 정점 수 칸 둘. Resample이면 꺼진다. UE에는 없고 gizmo로만 옮긴다. 정확한 자리에 놓으려면 수가 필요하다 |
| Heightmap Resolution | 파일의 크기 후보 콤보 |
| Flip Y Axis | 가져오기이고, 쓰는 파일(높이와 칠 layer) 가운데 타일 파일이 있을 때만. 하나가 모두에 듣는다 |
| Export Edit Layer | 내보내기: 켜면(기본) 고른 edit layer, 끄면 병합된 높이 |
| 단추 | Import 또는 Export |
| 알림 | 쓰는 중, 지금 할 수 없는 까닭(닿는 component가 없음, 쓸 수 없는 확장자), 마지막 결과나 실패한 까닭, 파일의 Warning 가운데 앞의 것 하나 |

파일 줄 앞의 체크 상자와 칠 layer마다의 줄은 8.10.6절의 TN8e2가 더한다.

**가져오기.** 파일을 읽었고, 편집할 수 있고, 파일이 닿는 component가 있을 때 켜진다. 누르면:

1. 읽은 뒤에 파일이 바뀌었으면 다시 읽고 이어서 한다. 크기가 달라졌으면 멈추고 알린다(7.9.6절의 규칙).
2. 파일의 크기가 지형과 다르면 창으로 묻는다: "The import size (W×H) does not match the current Terrain extent (W×H), if you continue it will be padded/clipped to fit". Cancel이면 아무 일도 없다. Subregion은 묻지 않는다(UE). Original은 늘이거나 자르지 않으므로 묻지 않는다. UE는 같은 문구로 묻는다.
3. Transaction "Importing Terrain Heightmap" 하나로 쓰고 병합까지 끝낸다. 병합이 끝나지 않으면 주의로 알린다. 높이는 들어가 있다. 다시 읽는 동안 편집할 수 없게 되었으면 넣지 않고 실패를 알린다.

**자리.** 도구 문서의 값 `importPosition`이다. 지형의 최소 모서리에서 센 정점 수라서 지형이 바뀌면 (0, 0)이고, 도구를 바꿨다 돌아오면 그대로다. 내보낸 뒤에는 (0, 0)으로 돌린다(UE). 내보낸 파일을 다시 넣으면 제자리에 들어간다. gizmo는 X와 Y 이동만이고 정점에 맞춘다. 끌기 하나가 도구 문서의 undo 하나다. Resample이면 gizmo가 없다. UE는 자리가 최소 모서리에 고정된 gizmo를 보인다. gizmo의 높이는 그 자리의 지형 높이다.

**그림**(CT의 `DrawHUD`·`Render`, New와 같은 색). 파일이 덮는 사각형의 테두리와 모서리, 그 안의 component 격자를 그리고, 파일 밖에 있는 지형의 component는 파란 테두리로 그린다. Resample이면 지형 전체가 파일의 사각형이다. 내보내기에서는 그리지 않는다.

**내보내기.** 파일 이름이 있고 확장자가 쓸 수 있는 형식이면 켜진다. 확장자가 없으면 `.png`를 붙인다(IX:530). 저장 창의 형식 목록은 쓸 수 있는 형식이고 마지막 폴더에서 연다. 높이는 게임 스레드에서 읽고, 압축하고 쓰는 일은 작업 스레드가 한다(`TerrainFileWriter`). 쓰는 동안 단추가 꺼지고 알림이 "Exporting…"이다. 쓰는 중에 모드를 끝내면 다 쓸 때까지 기다린다. 읽기와 달리 버리지 않는다. 병합된 높이를 내보낼 때는 남은 병합을 먼저 하고, 그래도 남으면 옛 값을 쓰지 않고 실패를 알린다.

`TerrainHeightReader`는 New와 함께 쓴다. 파일을 고를 때 New의 배치까지 바꾸는 것은 New에서만이다.

### 상자의 파일(TN7g4)

Copy/Paste 도구의 "Tool Settings"에서 단추 넷 다음에 오는 묶음 "Gizmo Import / Export"다(CP:90–330). UE처럼 고급 줄이다. 줄은 파일 칸, Import, Export이고 단추 아래에 알림이 있다. 여기는 높이의 규칙이고, 칠 layer의 줄과 파일은 8.10.6절(TN8e4)이다.

- **Import**: 파일 칸의 높이 파일을 복사본으로 읽는다. 상자는 자리, 회전, 크기가 모두 그대로고, 파일을 거기에 맞춘다(UE는 `Width`를 파일의 크기로 바꾸면서 배율을 그만큼 되돌려 크기를 지킨다). 샘플 수는 파일의 크기다. 값 0–65535가 상자의 바닥과 천장이다(GA:977). 높이 맞춤은 0과 1로 되돌린다. 복사 명령과 같이 클립보드에도 넣는다. 상자를 아직 놓지 않았으면 처음 자리에 놓는다.
- 읽기는 작업 스레드에서 한다. 읽는 동안 새로 복사하거나, 복사본을 비우거나, 도구나 대상 지형을 바꾸면 그 읽기를 버린다. 도구 설정을 끄는 중이거나 붓을 누르고 있으면 끝날 때까지 미룬다. 다 읽었는데 편집할 수 없으면(Tryout) 넣지 않고 까닭을 알린다. 복사와 같이 undo에 남지 않는다.
- **Export**: 저장 창을 열고(처음 이름 `Heightmap.png`, 쓸 수 있는 형식만), 고르면 복사본의 높이를 같은 규칙으로 쓴다. 쓰기도 작업 스레드에서 한다. 확장자를 적지 않으면 `.png`다. 복사되지 않은 샘플(비율 0)은 0이다(UE). 복사본이 없으면 단추가 꺼진다. UE는 눌러야 창으로 알린다.
- 알림은 읽는 중, 쓰는 중, 마지막 결과다. 읽지 못한 까닭도 여기에 보인다. 새로 복사하거나 비우면 앞의 결과를 지운다. 도구를 바꾼 뒤에 끝난 쓰기는 알리지 않고, 실패만 로그에 남는다. 두 단추는 읽거나 쓰는 동안 꺼진다. 모드를 끝내면 쓰던 파일은 다 쓰고, 읽던 것은 버린다.
- 형식은 등록된 것 모두다. UE는 크기를 손으로 넣은 RAW만 받고, 파일의 byte 수를 나눈 크기 후보를 보인다. Rocks의 RAW는 `.json`이나 정사각형으로 크기를 알므로 그 두 줄이 없다. 크기를 알 수 없으면 읽기가 까닭을 알린다.
- 파일 칸은 Import/Export 도구의 것과 따로다(UE `GizmoHeightmapFilenameString`). 저장하지 않는다. 여는 창은 New와 같고(타일 물음 포함) 마지막 폴더를 함께 쓴다. 필드는 `TerrainToolSettings::regionHeightmapFile`이고 바꾸면 도구 설정의 undo 하나다.
- 복사본의 상한은 한 변 16384, 모두 2^26 샘플이다. 넘는 파일은 까닭을 로그에 남기고 넣지 않는다.
- UE는 Export에서 읽을 때 `Y`의 시작을 빼지 않아 회전한 복사본의 첫 줄이 어긋난다(GA:1080). Rocks의 복사본은 늘 0부터라 해당하지 않는다.

### 명령줄(TN7g5)

UE에는 없다. 큰 높이 파일을 자동으로 넣고 꺼내는 데와 시험에 쓴다. 레벨을 열어 편집하고 저장하려면 편집기 모듈이 필요하므로 `RocksStrata`의 명령이다(RocksStrata 40.14절의 `--run=`). `RocksCommandlet`은 편집기 모듈을 싣지 않는다.

```text
RocksStrata <프로젝트> --run=terrain-import --level=/Game/Maps/Alps --file=Alps.png
    [--weight=<칠 layer>=<파일>]... [--terrain=<이름>] [--layer=<이름>]
    [--type=original|expand|resample|subregion] [--position=X,Y] [--flip-y]
RocksStrata <프로젝트> --run=terrain-export --level=/Game/Maps/Alps --file=Alps.png
    [--weight=<칠 layer>=<파일>]... [--terrain=<이름>] [--layer=<이름>|--merged]
    [--per-region [--flip-y]]
```

- `--per-region`은 region의 격자 칸마다 파일을 나눈다(9.8.6절). `Alps.png`는 `Alps_x0_y0.png`부터다. 다시 넣을 때는 `--file=Alps_x<x>_y<y>.png`이고, `--flip-y`로 썼으면 넣을 때도 준다.

- `--weight`의 규칙은 8.10.6절(TN8e4)이다. 하나라도 주면 `--file`을 생략할 수 있다.

- 지형이 하나면 `--terrain`을 생략한다. 이름은 Outliner의 이름이고 대소문자를 가린다. 둘 이상인데 없거나 이름이 겹치면 후보를 적고 실패한다. layer를 생략하면 맨 아래 layer다. layer 이름은 대소문자를 가리지 않는다(지형 안에서 그렇게 유일하다).
- 종료 코드는 사용법 오류 2, 실행 실패 1, 성공 0이다. 진단은 표준 오류에 한 줄씩이다.
- `--type`의 기본은 expand, `--position`의 기본은 0,0이다. 자리는 편집기의 도구처럼 지형의 최소 모서리에서 센 정점 수이고 범위도 같다(±1048576). resample은 자리를 보지 않으므로 `--position`과 함께 주면 사용법 오류다. `--merged`와 `--layer`도 함께 줄 수 없다. 모르는 인자, 두 번 준 인자(`--weight`는 여러 번 줄 수 있다), 빈 값도 사용법 오류다.
- 편집기와 같은 함수를 부른다. 크기가 달라도 묻지 않고 출력에 적는다. 크기 후보가 여럿인 파일은 편집기처럼 지형과 같은 크기로 읽고, 같은 것이 없으면 첫 후보로 읽는다.
- 가져오기는 병합하고 레벨을 저장한다. 파일이 지형에 닿지 않거나, layer를 고칠 수 없거나, 병합이 끝나지 않거나, 레벨이 읽기 전용이면 저장하지 않고 실패한다. 바뀐 정점이 없으면 저장하지 않고 성공한다.
- 내보내기는 레벨을 저장하지 않는다. 확장자를 적지 않으면 편집기처럼 png다. `--merged`는 남은 병합을 먼저 끝낸다.
- 명령을 등록하고 세션을 여는 길은 [RocksStrata 55장](../RocksStrata/55-ShellCommandlets.ko.md)이다. TerrainEditor가 두 명령을 등록한다.
- 레벨은 셸의 `SaveCommandletLevel`로 저장한다. 편집 뒤에 미룬 World의 일을 먼저 처리한다.
- 편집 모드와 명령이 함께 쓰는 두 함수를 `Private/Import/`에 둔다: `ApplyTerrainImport`(높이와 weight를 Transaction 하나로 가져오고 하나라도 실패하면 모두 되돌림)와 `ReadTerrainExportHeights`(layer나 병합의 높이, 병합이 남았으면 NotReady).

### 시험

| 항목 | 단언 |
| --- | --- |
| 빈 칸의 값 | 사각형 지형은 자르기와 같음, 떨어진 칸, 같은 거리의 순서 |
| Resize 크기 | 세 방식의 component 수, 홀수 차이의 내림, 음수에서 시작하는 지형, 상한, 같은 크기 거부 |
| Resize 자료 | 정점마다의 참조 계산과 비교(높이, height alpha, weight, 구멍), layer가 여럿일 때, Expand 뒤 월드 높이가 옛 범위에서 같음, Resample 뒤 월드 크기가 같고 평평한 지형은 그대로, 빈 칸이 있는 지형의 component |
| Resize 구조 | 공유 속성, 이름, layer 속성과 새 GUID, 참조 대상 레벨, undo와 redo 뒤의 값, 실패하면 옛 지형이 그대로 |
| 파일 쓰기 | 형식마다 쓰고 읽은 값이 byte까지 같음, 정사각형이 아닌 `.raw`와 `.r16`, 옛 `.json`, 쓰지 못할 때 원래 파일 유지(값 파일을 바꾸지 못하면 `.json`도 그대로) |
| 가져오기 | 네 방식의 참조 계산, 지형 밖으로 걸친 자리, 닿지 않는 자리, 잠긴 layer, 다른 layer와 weight는 그대로, undo |
| 내보내기 | edit layer와 병합의 값, 빈 칸, 내보낸 파일을 (0, 0)에 다시 넣으면 바뀌는 정점이 없음 |
| 도구 | gizmo의 축과 정점 맞춤, 자리의 undo와 초기화, 묻는 창의 두 답, 묻지 않는 두 방식, 바뀐 파일, 쓰는 중에 모드 끝내기 |
| 상자의 파일 | 왕복, 비율이 0인 샘플, 상한, 상자의 자리와 크기가 그대로, 높이 맞춤, 클립보드, 읽는 동안의 새 복사와 도구 바꾸기, 읽지 못한 파일, 복사본이 없을 때 |
| 패널 | 도구와 방식마다의 줄, 단추가 꺼지는 때, 알림 |
| 명령줄 | 종료 코드 0, 1, 2, 저장한 레벨을 다시 열어 읽은 값, 최소 모서리가 (0, 0)이 아닌 지형의 자리, 범위를 벗어난 자리 |
