# 지형 — 7.9 Manage 도구

[7장](07-EditorMode.ko.md)의 이어지는 절이다. 절 번호는 7.9 그대로다.

### 7.9 TN6b 세부 — 편집 모드, 패널, Manage 도구(2026-12-23, 개정 158)

지형 편집 모드를 켜고, 새 지형을 만들거나 높이 파일에서 가져오고, component를 고르고 더하고 지우는 데까지 만든다. 모드의 틀(`EditorMode`)은 [Strata 51장](../RocksStrata/51-EditorModes.ko.md)이 갖고 있다. 이 단계의 코드는 틀의 계약만 쓰므로 레벨 편집기 연결(TNR11b·c)과 따로 만들고 시험할 수 있다.

#### 7.9.1 UE 5.8 방식(확인한 사실)

경로는 `Engine/Source/Editor/LandscapeEditor/Private` 아래다. `L`은 `Engine/Source/Runtime/Landscape/Private`다.

| 사실 | 근거 |
| --- | --- |
| 모드를 켜면 고른 지형, 없으면 첫 지형을 대상으로 한다. 지형이 없으면 Manage의 New다. 마지막 도구가 New였거나 없으면 Sculpt의 Sculpt, 아니면 마지막 도구로 돌아간다. 도구 모드마다 마지막 도구를 기억한다 | `LandscapeEdMode.cpp` Enter |
| 대상 지형이 사라지면 목록의 첫 지형, 없으면 New다 | 같은 파일 `UpdateLandscapeList` |
| 켤 때 Actor 선택을 비우고 대상 지형만 고른다. 끝낼 때도 비운다 | 같은 파일 460–470, 762 |
| 켜져 있는 동안 지형, 복사 gizmo, blueprint brush만 고를 수 있다. 다른 지형을 고르면 대상이 바뀐다 | `IsSelectionAllowed`, `ActorSelectionChangeNotify` |
| 편집할 수 없는 상태(실행 중, 지형 없음 등)면 입력을 받지 않아 카메라가 움직인다. New는 지형이 없어도 된다. 놓을 때 창으로 알리는 것은 edit layer를 바꾸는 도구가 대상 layer를 고칠 수 없을 때뿐이다 | `InputKey` 1952–2146, `GetEditingState` 4051 |
| 왼쪽 누름이 지형을 맞히지 못하면 먹고 아무것도 하지 않는다. New만 넘겨서 카메라가 움직인다 | `InputKey` 1984–2071 |
| 누르면 바로 한 번 적용하고, 끄는 동안 모인 자리를 프레임마다 적용한다. 0.25초 멈추면 같은 자리에 계속 적용한다 | `LandscapeEdModeTools.h:1216–1420` |
| component 붓의 첫 칸은 `floor(위치 / CSQ − (크기 − 1) / 2)`이고 크기 × 크기 칸이다. 1–64다 | `LandscapeEdModeBrushes.cpp:459` |
| Select는 포인터 아래 칸(붓의 첫 칸이 아니다)이 이미 골라져 있으면 그 끌기 내내 빼고, 아니면 더한다. Shift 규칙은 없다 | `LandscapeEdModeComponentTools.cpp:32–155` |
| Add는 component에 이웃한 여덟 방향의 빈 칸만 가리킬 수 있다. 네 모서리 높이로 만든 삼각형 둘과 ray를 견준다. 가리킨 칸은 초록 (0, 255, 128), 더할 수 없으면 빨강 (255, 0, 64) 테두리다 | 같은 파일 `:556–900`, `L/LandscapeCollision.cpp:2197` |
| Add는 편집할 수 있는 edit layer마다 이웃 가장자리에서 높이를 이어 받는다. weight는 비어 있다. 충돌 component도 같은 Transaction에 만든다 | 같은 곳, `L/LandscapeEditInterface.cpp:857–1290` |
| Delete는 적용할 때마다 고른 component가 있으면 그것을, 없으면 붓 아래를 지운다. 끝나면 선택을 비우고, 지운 component 칸의 선택 영역도 비운다(`:3616–3624`) | `:905–965`, `LandscapeEdMode.cpp:3505–3700` |
| New의 미리보기는 테두리를 끌어 component 수를, gizmo로 자리, 회전(Z만), 크기를 바꾼다 | `LandscapeEdModeComponentTools.cpp:1879–2335` |
| 새 지형을 만들면 그 지형의 높이를 대상으로 하고 Sculpt로 간다 | `LandscapeEditorDetailCustomization_NewLandscape.cpp:1145–1293` |
| 편집 명령은 Cut만 막고, Delete와 Duplicate는 도구가 받지 않으면 넘긴다. Copy와 Paste는 복사 영역이 보일 때만 받는다 | `LandscapeEdMode.cpp:1494–1616` |
| 가져온 크기에 꼭 맞는 배치를 큰 subsection부터 찾는다. 없으면 32 × 32 칸 안에 들 때까지 subsection을 키우고, 그래도 없으면 255 quad × 2다. 이 수를 상한으로 자르지 않는다 | `LandscapeImportHelper.cpp:432–520` |

#### 7.9.2 구조와 나눔

| 단계 | 내용 | 자리 |
| --- | --- | --- |
| TN6b1 | component 더하기와 지우기, 빈 칸 높이, 붓 칸 계산, 더할 수 있는 칸 찾기. 화면이 없다 | `TerrainTools`, `TerrainEditor`(sink), `EditorBackend`(기록 함수) |
| TN6b2 | `TerrainToolSettings`, `TerrainEditMode`, 도구 넷(New, Select, Add, Delete), 선택 undo | `TerrainEditor` |
| TN6b3 | 높이 파일 형식, 타일, 크기 고르기, 채우기 | `TerrainTools` |
| TN6b4 | 패널: 도구 모드 탭, 도구 막대, 설정, 새 지형과 가져오기 화면, SVG 아이콘 | `TerrainEditor` |
| TN6b5 | viewport 메뉴 "Visualizers"와 모드 전용 보기. 칠 layer 목록과 썸네일은 TN8로 옮겼다(7.9.7절) | `TerrainEditor`, `EditorViewport`, `LevelEditor` |

- 도구 모드는 도구가 있는 것만 보인다. 이 단계에서는 Manage뿐이고 Sculpt와 Paint 탭은 TN7과 TN8이 첫 도구와 함께 더한다. 누를 수 없는 단추를 미리 두지 않는다. 그래서 새 지형을 만든 뒤와 지형이 있을 때의 기본 도구는 이 단계에서 Select이고, TN7이 UE처럼 Sculpt로 바꾼다.
- 설정 필드도 쓰는 도구와 함께 더한다. 7.5절 테이블의 기본값이 그때의 값이다.
- Resize는 Import/Export 화면, 가져오기 변환과 계산을 같이 쓰므로 TN7에서 만든다. Move to Region은 만들지 않는다(TND24).

#### 7.9.3 TN6b1 — component 더하기와 지우기

**함수**(`TerrainTools/World/TerrainComponentOps.h`).

| 함수 | 하는 일 |
| --- | --- |
| `AddTerrainComponents(world, terrainGuid, keys, sink, added)` | 빈 칸마다 `TerrainComponent`와 충돌 짝을 만든다. 이미 있는 칸은 건너뛴다. 만든 component를 만든 순서로 `added`에 담는다. 실패해도 그때까지 만든 것이 들어 있다 |
| `RemoveTerrainComponents(world, terrainGuid, components, sink)` | component와 충돌 짝을 지운다 |
| `TerrainComponentBrushKeys(position, componentSizeQuads, size)` | component 붓이 덮는 칸 사각형 |
| `TerrainAddCandidates` | 더할 수 있는 칸과 네 모서리 높이. `Rebuild(world, terrainGuid)`, `Find(key)`, `RayCast(원점, 방향)`(지형 좌표) |
| `TerrainMissingHeights` | 빈 칸 하나의 높이 (CSQ + 1)²개 |

**더하기.**

1. 입력 검사: 지형과 주인이 색인에 있고, 칸이 겹치지 않고, 새 칸이 기존 component나 함께 더하는 칸에 이어진다. 더한 뒤 한 변이 새 지형의 상한(8.5절 TN2d3, `TerrainSizing::MaxComponentCount`)을 넘지 않는다. 이미 상한을 넘은 지형은 그 범위 안에만 더할 수 있다. 어기면 `InvalidArgument`와 Warning이고 아무것도 바꾸지 않는다. UE 함수는 이어짐을 보지 않지만 가리킬 수 있는 칸만 도구가 넘긴다. 붓이 1보다 크면 떨어진 칸이 섞일 수 있어 여기서 본다.
2. 편집 소스를 모두 먼저 만든다. 주인의 edit layer마다 항목 하나를 넣는다. `supportsEditingTools`인 layer의 높이는 `TerrainMissingHeights`이고 나머지는 32768이다. `supportsEditingTools`인 layer의 weight와 alpha 평면은 이웃과 겹치는 정점만 이웃의 값을 이어 받고 안쪽은 비운다(`ContinueTerrainEdgeValues`, 개정 296). 겹치는 값이 모두 기본값이면 평면을 만들지 않는다. UE는 이어 받지 않아 칠한 곳에서 칠이 칸의 경계에 뚝 끊긴다. Rocks는 겹친 정점의 값이 같아야 하고(5.5절), 다르면 레벨을 열 때 작은 쪽 칸의 값으로 맞춘다. 이어 받지 않으면 칠한 지형의 왼쪽이나 위에 더한 칸이 다시 열 때 이웃의 칠을 지운다.
3. sink의 구조 함수 `AddComponents`에 모든 칸의 component와 충돌 짝을 한 목록으로 넘긴다(9.8.3절 "단계의 수"). prepare는 등록 전에 `sectionBase`, 크기, 상대 위치, 편집 소스를 넣는다. `TerrainCreate`의 같은 코드를 함께 쓴다.
4. 칸마다 색인의 두 칸 테이블(component, 충돌)에 들어왔는지 본다. 등록 실패는 로그로만 남고 더하기는 성공하기 때문이다(`TerrainCreateCheckRegistered`와 같은 까닭). 빠졌으면 `InvalidArgument`와 Error다.
5. 새 component의 높이와 weight 병합을 예약한다.

- 소속 Actor는 격자가 0이면 주인이고, 아니면 칸의 region이다(9.8.3절).
- 실패하면 그 오류를 돌려준다. 실패한 호출이 만든 것은 남지 않지만 앞 호출의 것은 남는다. 부르는 쪽이 Transaction을 취소한다(`CreateTerrain`의 병합 예약 실패와 같다).

**빈 칸 높이.** UE `GetHeightDataInternal`의 보간식 그대로다.

- 이웃한 변이 있으면 그 변의 높이다. 없으면 모서리 둘을 잇는 직선이다.
- 모서리는 대각선 이웃, 변 이웃 순으로 얻는다. 없는 모서리는 이웃 모서리에서 옮긴다(UE `FillCornerValues`).
- 안쪽은 가로로 이은 값과 세로로 이은 값을 가까운 변까지의 거리로 섞는다. float로 계산하고 버린다. 그래서 변의 값은 이웃과 똑같다.
- 이웃은 **실제로 있는 component와 같은 호출에서 앞에 만든 칸**이다. 만드는 순서는 행 우선이되 이웃이 있는 칸부터다. 이웃이 아직 없는 칸은 다음 차례로 미뤄, 뒤 칸을 거쳐서만 이어지는 칸도 높이를 이어 받는다. UE는 읽는 사각형 안의 빈 칸도 채운 값으로 이웃처럼 쓴다. 이웃한 빈 칸이 더 먼 component에서 받은 값까지 들어와, 읽는 사각형의 크기에 따라 결과가 달라진다. Rocks는 이것을 옮기지 않는다. 기존 component와 맞닿는 정점은 두 방식이 같다.

**지우기.**

1. 입력 검사: 모두 이 지형의 component이고 겹치지 않는다. 지형의 마지막 component까지 지울 수 있다(UE와 같다. 주인 Actor는 남는다).
2. sink의 새 구조 함수 `DestroyComponents(world, components)`로 component와 충돌 짝을 함께 지운다.
3. 남은 여덟 이웃의 높이 병합을 예약한다. 경계의 법선은 이웃 높이로 계산하기 때문이다. UE는 이웃을 다시 등록만 하고 법선은 그대로 둔다.

지울 편집 소스의 byte 합이 `sink.SnapshotBudgetBytes()`를 넘으면 지운 뒤 Warning이다. 그 Transaction은 다음 `Begin` 때 버려져 되돌릴 수 없다(5.7절, Clear와 같다).

지운 component의 heightmap과 weightmap 자리는 색인이 이미 돌려준다(3.10.3절). UE의 heightmap 나누기는 필요 없다.

**undo와 redo.** component는 편집 소스까지 같은 handle로 되살아나고, 되살아난 것의 병합은 병합 처리기가 이미 예약한다(5.7절). 생긴 칸의 병합은 이웃의 경계 법선까지 다시 쓴다. **없어진** 칸의 이웃은 아직 맞추는 곳이 없다. 그래서 `TerrainEditorMerge`가 가진 `TerrainEditorComponentWatch`가 지형마다 마지막에 본 색인 번호(`TerrainInfo::Serial`), `ComponentsRevision`, 칸 집합을 갖고, 없어진 칸의 남은 이웃에 높이 병합을 예약한다. 이러면 undo뿐 아니라 다른 길로 component가 없어져도 맞는다.

- 견주는 때는 처리 지점마다 예약이 있는지 보기 **전**이다: 기록부 알림, Transaction 닫기 직전, `Tick`(열린 Transaction이 없을 때), 저장 전, `ProcessPending` 시작.
- 기준은 `Attach`에서 적는다. 그 뒤에 처음 본 지형과 색인 번호가 달라진 지형은 새 지형이라 기준만 적는다. 레벨을 연 뒤(`CheckOpenedTerrains`)에도 견준다. 새로 들어온 지형은 기준만 적히고, 이미 있던 지형에서 없어진 칸은 놓치지 않는다. 색인에서 사라진 지형의 기록은 버린다.
- 편집 중에는 region이 스트리밍으로 드나들지 않는다(9.8.1절).

**sink와 기록.** `TerrainChangeSink`에 구조 함수 둘을 더한다. 기본 구현은 기록하지 않는다(`AddComponentDeferred` → prepare → `FinishAddingComponent`, `DestroyComponent` → `World::Settle`). `DestroyComponent`는 요청만 하므로 정리까지 해야 색인에서 빠지고, 이웃 병합과 같은 칸 다시 더하기가 맞는다. 정리할 수 없으면(`CheckSettle`) 바꾸기 전에 그 오류다. 에디터 sink는 Strata 함수를 쓴다. 지금 `AddComponentRecorded`에는 등록 전 준비 단계가 없어 이 세션이 더한다: `AddComponentRecorded(history, world, actor, type, ComponentPrepare{function, user})`. 뜻은 `SpawnActorRecorded`의 준비 단계와 같다(redo는 prepare를 다시 부르지 않고, 실패하면 파괴를 요청하고 기록 없이 바뀐 것으로 알린다).

**더할 수 있는 칸.** 어느 component의 여덟 이웃이고 비어 있는 칸이다. 모서리 높이는 병합 높이에서 얻고, 높이를 하나도 얻지 못한 칸은 넣지 않는다. UE는 충돌 높이를 읽지만 충돌은 낮은 해상도일 수 있다. `RayCast`는 칸마다 삼각형 둘을 보고 가장 가까운 칸을 고른다. UE는 처음 맞은 칸을 쓴다. 지형이 접혀 보이는 각도에서는 뒤의 칸이 잡힐 수 있어 가장 가까운 것으로 바꿨다. `ComponentsRevision`이나 병합 결과가 바뀌면 다시 만든다.

#### 7.9.4 TN6b2 — 설정과 모드

**설정은 둘로 나눈다.** UE의 `ULandscapeEditorObject`는 저장하는 값과 저장하지 않는 값을 한 객체에 섞고 `Load`·`Save`가 고른 것만 ini로 옮긴다. Rocks는 다음과 같이 나눈다.

- `TerrainToolSettings`: 패널이 보이고 도구가 읽는 객체다(`ROCKS_CLASS`, 필드는 `Edit`). 모드를 켤 때 만들고 끝낼 때 부순다.
- `TerrainEditorUserSettings`: 사용자 층에 저장하는 설정 struct다(`Settings(Branch = "Editor", Section = "TerrainEditor")`, 필드는 `UserConfig`). `material`과 `brushComponentSize`는 도구가 쓰는 값의 저장 자리라 설정 화면에 보이지 않고, `terrainEditorControlType`만 `Edit`다. 모드를 켤 때 읽어 도구 객체에 넣고, 끝낼 때 바뀐 값을 저장한다. 설정 문맥이 없으면(시험) 기본값으로 시작하고 저장하지 않는다.

`TerrainToolSettings`에서 이 단계가 넣는 필드:

| 묶음 | 필드 |
| --- | --- |
| New Terrain | `quadsPerSection` 63, `sectionsPerComponent` 1, `componentCount` 8 × 8, `location` 0, `rotation` 0(yaw만), `scale` 100, `material`(마지막에 쓴 것. 비었으면 `TerrainSettings`의 `defaultTerrainMaterial`) |
| Import | `heightmapFile`, `flipYAxis` 끔. 파일 경로는 저장하지 않는다 |
| Brush | `brushComponentSize` 1(1–64) |

자리, 회전, component 수, 크기는 UE처럼 저장하지 않는다. UE는 Section Size와 Sections Per Component도 저장하지 않는다(`LandscapeEditorObject.cpp:376–458`).

**편집 문서.** Inspector는 `EditDocument`의 객체를 보인다. `TerrainToolDocument`가 자기 Registry에 `TerrainToolSettings` 하나를 두고 편집 문서로 등록한다(설정 화면의 문서와 같은 꼴). 설정의 undo는 이 문서의 것이다. UE는 레벨 편집과 같은 undo 줄에 섞지만, Rocks의 undo는 문서마다 따로이고 레벨의 undo에 도구 설정이 끼면 레벨이 고쳐진 것으로 보인다. gizmo와 테두리 끌기가 바꾸는 값도 이 문서를 고쳐 패널이 함께 바뀐다. 끌기 하나가 이 문서의 Transaction 하나다. Ctrl+Z는 초점이 패널에 있으면 이 문서, viewport에 있으면 레벨로 간다.

**`TerrainEditMode`**(`EditorMode`). 이름 "Terrain", 순서 300. 갖는 것은 대상(지형 GUID), 지금 도구, 도구 모드마다 마지막 도구, 설정 문서, 붓 자리다.

- **대상.** 켤 때 고른 Actor가 지형이면 그것, 아니면 색인의 첫 지형이다. 켤 때 선택에는 고른 지형만 남기고, 끝낼 때 비운다. 그러지 않으면 모드 안에서 누른 Delete 키가 앞서 고른 다른 Actor를 지운다. 문서의 선택을 구독해 다른 지형을 고르면 바꾼다. 대상이 사라지면(삭제, undo) 첫 지형, 없으면 New다. New를 보던 중에 지형이 생기면(만들기, undo) 그 지형의 Select다. 색인의 변화는 `Tick`이 아니라 기록부 알림과 입력 앞에서 본다. 그래서 가만히 있을 때 프레임을 돌리지 않는다.
- **편집할 수 없는 까닭.** 어느 까닭이든 패널 위에 글로 보인다.
  - `EditorModeManager::Block()`(Tryout, 레벨 없음)과 지형 없음: 누름을 넘긴다. 카메라가 움직인다(UE와 같다). New는 지형 없음을 보지 않는다.
  - 주인 없음: Add와 Delete가 누름을 받되 바꾸지 않고, 놓을 때 창으로 까닭을 보인다. UE는 막지 않아 일부만 바뀐다. Select는 그대로 된다. region이 숨은 레벨에 있을 때도 같은 창으로 막아야 하지만, 지금 Strata에는 레벨을 숨기는 기능이 없다. 레벨을 숨기는 기능이 생길 때 더한다.
  - 대상 layer를 고칠 수 없음: TN7과 TN8이 같은 창으로 더한다.
- **누르기.** 왼쪽 단추이고 Alt가 없으면 모드가 받는다. Ctrl 규칙은 `terrainEditorControlType`(기본 IgnoreCtrl)이다. 오른쪽과 가운데 단추, Alt 누름은 카메라로 넘긴다. 누르면 자리를 구하고, 자리가 있으면 도구를 시작한다. 자리가 없으면 Select, Add, Delete는 누름을 먹고 뗄 때까지 아무것도 하지 않는다(UE와 같다. 넘기면 picking까지 가서 Actor 선택이 바뀐다). New는 테두리를 잡지 못한 누름을 넘긴다. 끄는 도중에 Tryout이 시작되면 셸이 열린 Transaction을 취소한다. 그 누름은 선택을 되돌리고 로그 없이 끝나며, 뗄 때까지의 입력은 버린다. `TransactionScope::Abandon()`으로 이미 닫힌 Transaction을 놓는다.
- **Transaction.** 누름 하나가 하나다. 도구가 처음 바꿀 때 열고, 놓거나 누름을 잃으면 닫는다. 바뀐 것이 없으면 취소한다. 제목은 "Terrain Editing: {도구 이름}"이다.
- **적용.** 누를 때 한 번, 끄는 동안은 `OnDrag`마다 모은 자리를 `Tick`이 적용한다. 놓을 때 남은 자리를 적용한다. 멈춘 채 계속 적용하는 것은 TN7이 더한다. 적용 하나의 순서는 sink `BeginOperation` → 7.9.3절 함수 → `EndOperation` → `TerrainEditorMerge::ProcessPending`이다(5.4절). 끝나면 새 칸의 높이가 병합돼 있어 다음 적용이 `TerrainAddCandidates`를 맞게 다시 만든다. Manage 도구는 같은 칸에 두 번 적용해도 결과가 같다. 붓이 칸을 건너뛰지 않도록 앞 자리와 지금 자리를 잇는 선분을 따라 붓이 덮는 칸을 모두 적용한다(`TerrainComponentStrokeKeys`). 간격을 두고 찍는 방법은 모서리를 스치는 칸을 놓치므로, 붓 칸이 바뀌는 자리를 계산해서 찾는다. 지형을 벗어난 자리는 건너뛰고, 다시 들어온 자리부터 새로 잇는다. ray의 자리는 앞에 모은 칸을 적용한 뒤에 찾는다. 한 프레임에 새 칸 둘을 지나도 둘째 칸이 첫째 칸의 이웃으로 더해지게 하기 위해서다. UE는 받은 자리만 적용해 빨리 끌면 칸이 빈다.
- **키.** `,`와 `.`는 앞과 뒤 도구다(끝에서 멈춘다). `[`와 `]`는 붓 크기다. 명령은 `TerrainEditor` 묶음이고 `Commands()`로 준다. Esc는 하던 누름을 취소하고 뗄 때까지의 입력을 버린다. UE에는 없지만 Rocks의 gizmo와 marquee가 그렇게 한다. 명령 셋은 모듈이 등록하므로 단축키 설정 화면에 늘 보인다.
- **gizmo와 선택.** Actor gizmo는 쓰지 않는다. New일 때만 자기 gizmo 대상을 준다. 이때는 gizmo가 테두리보다 먼저 누름을 받는다([51장](../RocksStrata/51-EditorModes.ko.md) STD335). `AllowsSelection`은 `TerrainProxy`만 허락한다.
- **표시.** 켜고 끌 때 `TerrainWorldDisplay::SetToolsActive`를 부른다. 도구마다 `TerrainToolDisplay`를 정한다. 카메라를 끄는 동안과 포인터가 viewport를 떠나면 붓을 지운다(7.8.7절). 휠처럼 누르지 않고 카메라를 움직이면 그리는 때에 알아채고 다음 `Tick`에 붓 자리를 다시 찾는다. 이 비교는 포인터가 있는 viewport만 한다. viewport 밖에서 놓으면 붓을 지운다.
- **편집 명령.** UE와 같다(`LandscapeEdMode.cpp:1494–1616`). Cut은 막고 나머지 넷은 넘긴다. 그래서 Delete 키는 고른 지형 Actor를 지운다. 도구가 먼저 받는 길(spline 점, 복사 영역)은 TN7과 TN10이 더한다.
- **끝낼 때.** 하던 누름은 이미 끝나 있다. 설정을 저장하고 표시를 걷는다. component 선택은 남는다(UE와 같다). Actor 선택은 비운다.

**선택 undo.** component 선택은 World 밖 값이라 필드 기록이 없다. `TerrainSelectionStep`(`StructuralStep`)이 앞과 뒤의 handle 목록을 갖고 되돌린다. `ChangesContent()`는 거짓이라 레벨을 고친 것으로 치지 않는다. 지워진 component의 handle은 적용할 때 건너뛴다. Delete 도구는 지우기 **전에** 이 단계를 기록한다. 그래서 undo하면 component가 먼저 되살아나고 선택도 돌아온다. 지운 칸의 선택 영역을 비우는 것과 그 기록은 8.9.6절이다.

**도구.**

| 도구 | 자리 | 하는 일 | 표시 |
| --- | --- | --- | --- |
| New | 지형 없이 미리보기 평면과 ray | 테두리(변에서 바깥 칸의 1/3 안)를 끌면 그쪽 component 수가 바뀌고 반대쪽 변은 제자리다. 누른 자리와 변의 차이를 끄는 내내 빼므로 누르기만 해서는 바뀌지 않는다. 상한은 8.5절. gizmo는 자리, yaw, 크기(X = Y) | 모서리 (1, 0.5, 0), 변 (1, 1, 0), component (0, 0.85, 0), section (0, 0.4, 0). quad 선은 한 칸이 화면에서 4픽셀보다 큰 곳에만 그리고 장면에 가려진다. 변 밖 8픽셀까지 잡힌다 |
| Select | `RayCast` | 포인터 아래 칸이 골라져 있었으면 빼고 아니면 더한다. 끄는 동안 그대로다 | 고른 component, 붓 |
| Add | `TerrainAddCandidates::RayCast`와 `RayCast` 가운데 가까운 쪽 | 붓 칸 가운데 빈 칸을 더한다. 붓이 1보다 크면 이어진 칸만 | 초록 테두리. 주인이 없으면 빨강 |
| Delete | `RayCast` | 누를 때 고른 것이 있으면 그것을 한 번 지우고 그 끌기에서는 더 지우지 않는다. 없으면 붓 아래를 지운다 | 고른 component, 붓 |

UE의 Delete는 적용할 때마다 다시 정한다. 고른 것을 지운 뒤 포인터가 조금만 움직여도 붓 아래가 더 지워지므로 누를 때 정하는 것으로 바꿨다. 마지막 component까지 지우면 더할 수 있는 칸이 없다. 이때는 지형 Actor를 지우고 새로 만든다(UE와 같다).

Add의 자리는 지형 표면도 함께 본다. 그러지 않으면 산에 가려 보이지 않는 뒤쪽 칸이 더해진다. 붓이 커서 후보 칸 너머까지 덮으면 그 칸의 테두리는 이어지는 칸의 모서리 높이를 물려받는다.

UE의 New 미리보기는 quad 선을 모두 그린다. 255 quad × 32 칸이면 선이 만 개를 넘어 화면이 한 색이 되므로 줄였다.

#### 7.9.5 TN6b3 — 높이 파일

- **`TerrainFileFormatRegistry`**(`TerrainTools/Files`). 형식 하나는 확장자들, 크기 후보 읽기, 값 읽기다. 이 단계의 형식은 PNG와 R16·RAW다. 내보내기와 칠 layer 형식은 TN7과 TN8이 같은 등록부에 더한다. 등록부는 `TerrainEditorWorldService::FileFormats()`이고 다른 모듈도 형식을 더할 수 있다. 찾은 형식(`TerrainHeightFormatRef`)은 그 모듈의 lease를 함께 쥔다. 읽는 도중에 등록부에서 뺀 형식은 읽기가 끝날 때까지 살고 모듈도 내려가지 않는다. 남겨 두는 결과는 형식을 놓는다.
- **PNG.** 16 bit 회색이 기준이다. 8 bit와 색이 있는 그림도 받되 Warning을 패널에 보인다(UE와 같다. 8 bit는 257을 곱해 16 bit로 바꾸고, 색은 빨강 채널을 쓴다). 회색으로 섞으면 채널에 다른 값을 담은 그림의 높이가 달라진다.
- **RAW 크기.** 같은 이름의 `.json`(`width`, `height`, `bpp`)이 있으면 그 값이다. `bpp`가 16이 아니거나 byte 수와 맞지 않으면 오류다. 없으면 `.r16`은 정사각형일 때만 받고, `.raw`는 byte 크기를 알 수 없어 오류다(UE `LandscapeFileFormatRaw.cpp:41–92`). 그래서 크기 후보는 늘 하나다. UE의 해상도 콤보는 형식 확장이 여럿을 낼 때를 위한 것이다. Rocks도 등록부는 목록을 돌려주고 화면은 콤보로 보인다.
- **타일.** 파일 이름에 `<x>`와 `<y>`(0부터) 또는 `<u>`와 `<v>`(1부터)가 있으면 맞는 파일을 모두 찾아 하나로 붙인다. 정규식 대신 이름을 앞에서부터 견주는 자체 코드다. 음수 자리는 뺀다(UE와 같다). 이름에는 두 축이 모두 있어야 한다. 같은 세로줄의 타일은 너비가, 같은 가로줄의 타일은 높이가 같아야 한다(TN12b4에서 넓혔다. 9.8.6절). UE는 첫 타일과 너비와 높이가 둘 다 다를 때만 거부해(`LandscapeTiledImage.cpp:143`) 붙일 수 없는 묶음도 받는다. 빠진 자리는 오류다. 0으로 채우면 256 m 구덩이가 된다. 고른 파일 이름이 `x0_y0` 꼴이고 이웃 타일이 있으면 자리 표시가 든 이름으로 바꾼다(UE `CheckTiledNamePath`). 축마다 가장 작은 수가 0이면 `<x>`와 `<y>`, 아니면 `<u>`와 `<v>`다. UE는 `x1_y1`부터 센 파일도 `<x>`로 바꾸어 첫 줄과 첫 칸이 빈다. `flipYAxis`는 타일의 세로 순서를 뒤집는다.
- **배치 고르기** `TerrainImportSizing::Choose(크기, 지금 값)`: 7.9.1절의 규칙으로 고른 뒤 component 수를 새 지형의 상한(8.5절)으로 자른다. 자르지 않으면 `CreateTerrain`이 거부하는 배치가 나온다. 예를 들어 8192 × 8192 파일은 255 quad × 2의 17칸이 되는데 상한은 16칸이다. 잘린 만큼은 파일의 가운데를 쓰고 패널에 알린다.
- **채우기.** 배치의 정점 수가 파일보다 크면 파일을 가운데 두고 가장자리 값을 늘인다(UE `ExpandCentered`). 작으면 가운데를 자른다. `TerrainImportSizing::Fit`이 한다.
- 파일은 `ReadWholeFile`로 읽는다. 한 변의 상한은 16384(`TerrainFileSize::MaxSide`)이고 붙인 전체에도 같다. 손상된 파일은 `CorruptData`다.
- **읽기.** 큰 파일을 읽는 동안 화면이 멈추지 않도록 `TerrainHeightReader`가 작업 스레드에서 읽고 결과를 다음 `Tick`에 받는다. 읽는 동안 `NeedsTick`은 참이다. 새로 고르면 앞의 읽기를 버리고, 모드가 끝나도 버린다.
- **고르기.** 파일을 고르면 읽기가 끝난 때에 경로, 뒤집기, 배치가 설정 문서의 undo 하나로 바뀐다. 읽지 못한 파일은 경로만 바뀌고 까닭이 보인다. undo와 redo로 경로가 바뀌면 다시 읽기만 하고 배치는 건드리지 않는다. 설정 문서에서 끌기(테두리, gizmo, 패널의 값)가 열려 있으면 끝날 때까지 받지 않는다. 끌기 안에서 바꾸면 그 undo에 섞이고, 끌기의 다음 걸음이 새 배치를 덮어쓴다.
- **바뀐 파일.** 연 때의 파일마다 있는지, 크기, 고친 시각을 적어 둔다. 타일뿐 아니라 형식이 함께 읽는 파일(RAW의 `.json`)도 본다. 열지 못한 파일은 늘 바뀐 것으로 본다. Import를 누를 때 `HasChanged`가 참이면 다시 읽는다. 보인 배치와 다른 값으로 지형을 만들지 않기 위해서다.

#### 7.9.6 TN6b4 — 패널

둘로 나눈다. **b4a**는 화면이 없는 부분이다: 크기 계산, 설정 문서의 새 함수, 머티리얼의 칠 layer 이름, 겹치지 않는 label, 지형 만들기와 가져오기. **b4b**는 패널과 아이콘이다.

위에서 아래로 UE 순서다.

1. 편집할 수 없는 까닭(있을 때만, `NoticeBox`).
2. 도구 모드 탭(`SegmentedControl`. 하나뿐이면 보이지 않는다).
3. 도구 막대: 아이콘과 이름. New, Select, Add, Delete. New 말고는 대상 지형이 없으면 꺼진다.
4. 도구 설명 한 줄.
5. 대상 지형 콤보(지형이 둘 이상이고 New가 아닐 때).
6. 설정(`InspectorView`, 자기 배치). 도구나 만드는 방식이 바뀌면 `RefreshRequest`로 묶음을 다시 정한다.

**New의 묶음 "New Terrain"**(UE 순서):

| 줄 | 내용 |
| --- | --- |
| 방식 | Create New / Import from File 전환. 모드의 상태이고 undo에 남지 않는다. 모드를 다시 켜도 남고 저장하지 않는다(UE `NewLandscapePreviewMode`) |
| Heightmap File | 가져오기만. 오류 표시, 글 칸(빈 때의 글 "(Please specify a heightmap)", 툴팁은 전체 경로), "..." 단추 |
| Heightmap Resolution | 가져오기만. 파일의 크기 후보 콤보 "너비×높이". 읽지 못했으면 "(invalid)". 다른 크기를 고르면 그 크기로 다시 읽고 배치를 다시 고른다(`ChooseImportSize`) |
| Flip Y Axis | 가져오기이고 타일 파일일 때만 |
| Material | 경로 줄 |
| Location, Rotation, Scale | Rotation은 yaw 하나다 |
| Section Size | 콤보 "63×63 Quads" |
| Sections Per Component | 콤보 "1×1 Section", "2×2 Sections" |
| Number of Components | 수 칸 둘. 상한은 지금 section 크기가 정한다 |
| Overall Resolution | 수 칸 둘(1–8192) |
| Total Components | 읽기만 하는 글 |
| 단추 | 오른쪽 맞춤. 새로 만들기: Fill World, Create. 가져오기: Fit To Data, Import |
| 알림 | 만들지 못한 까닭, 파일의 Warning(8 bit, 색), 파일이 배치보다 커서 가운데만 쓴다는 것. 있을 때만 보인다 |

- **section 크기**가 바뀌면 component 수를 새 상한으로 자른다. undo 하나다.
- **Overall Resolution**은 component 수를 바꾼다: 해상도 ÷ component의 quad 수(버림)를 1과 상한 사이로 자른 값이다. 수가 그대로면 기록하지 않는다. 끄는 동안은 undo 하나다.
- **Scale**은 0을 받지 않는다. 0을 넣으면 앞 값이 음수일 때 −1, 아니면 1이다. X와 Y는 함께 바뀐다. undo 하나다.
- **Fill World**는 자리를 원점으로 하고, 월드 한 변(2 × `HalfWorldMax`)을 덮는 component 수를 상한으로 잘라 넣는다. UE는 int32로 바꾼 뒤 자르므로 작은 section에서 값이 넘친다. Rocks는 실수로 자르고, 음수 scale은 크기만 본다.
- **Fit To Data**는 파일에 맞는 배치를 다시 고른다(`TerrainImportSizing::Choose`).
- 칠 layer 목록과 Auto-Fill, Layer Alphamap Type은 8.10.6절의 TN8e3이다. region 격자 크기의 줄은 9.8.5절의 TN12b3이고, 영역 크기는 두지 않는다(TND24). 다시 가져올 파일 경로는 두지 않는다(8.10.6절).

**만들기.** `TerrainEditMode::CreateNewTerrain()` 하나가 두 단추를 받는다.

1. 도구가 New이고 편집할 수 있을 때만이다. 도구 문서에서 끌기가 열려 있으면 하지 않는다.
2. 가져오기면 읽은 파일이 있어야 한다. 읽은 뒤에 파일이 바뀌었으면 다시 읽고, 끝나면 이어서 만든다. 다시 읽은 크기가 다르면 만들지 않는다: 배치를 다시 고르고(undo 하나) 까닭을 알린다. 다시 읽지 못했으면 줄의 오류가 까닭이다.
3. 높이를 지금 배치에 맞춘다(`TerrainImportSizing::Fit`).
4. 머티리얼의 칠 layer 이름을 모아 `targetLayers`를 채운다. layer info는 비어 있다. 머티리얼을 읽지 못하면 Warning을 남기고 layer 없이 만든다. 머티리얼 참조는 그대로 넣는다.
5. label은 겹치지 않는 "Terrain"이다. 두 번째는 "Terrain2"다.
6. 레벨의 Transaction 하나로 만들고 병합까지 끝낸다. 제목은 "Creating New Terrain", 가져오면 "Creating and Importing New Terrain"이다. 만들기가 실패하면 모두 되돌리고 까닭을 알린다. 병합 실패는 되돌리지 않는다: 병합 처리기가 로그로 알리고, 남은 예약을 다음 조작이나 저장 전에 다시 처리한다.
7. 만든 Actor를 고르고, 그 지형을 대상으로 Sculpt 탭의 Sculpt 도구가 된다(8.9.3절). Manage 탭은 Select를 기억한다. undo하면 지형이 사라져 다시 New다. redo하면 다시 Select다.

알림은 다음 만들기, 방식 바꾸기, 파일 고르기에서 지워진다. 알림은 단추와 같은 줄의 아래에 있고, 알릴 것이 없으면 접힌다. 알림 때문에 줄을 다시 짓지 않으므로, 크기를 끄는 동안 알림이 나타나도 끌기가 이어진다.

**머티리얼의 칠 layer 이름**은 `CollectTerrainMaterialLayers`(TerrainMaterial)가 모은다. UE `GetLayersFromMaterial`처럼 연결하지 않은 노드도 센다. 루트 그래프와, 그 그래프가 쓰는 함수와 머티리얼 layer 함수를 모두 본다. LayerBlend의 layer와 LayerWeight, LayerSample, LayerSwitch의 이름이다. 빈 이름은 건너뛰고, 대소문자만 다른 이름은 하나다. 순서는 처음 나온 차례다.

**겹치지 않는 label**은 Outliner가 쓰던 함수를 EditorBackend로 옮겨 함께 쓴다(`MakeUniqueActorLabel`). `TerrainCreateParams::label`이 생성 기록 안에서 label을 쓰므로 redo한 지형도 같은 이름이다.

**파일 고르기.** "..." 단추는 OS 파일 창을 연다. 형식 목록은 등록된 높이 형식이고, 마지막에 고른 폴더에서 시작한다. 이름이 타일 꼴이면 "Use '{이름}' Tiled Image?"를 묻는다(Yes는 타일 전체, No는 그 파일 하나).

`NoticeBox`는 조합한 문구를 보일 수 있도록 `Text`를 받는다. 파일 창은 모달이고, 타일을 묻는 창을 닫으면 아무 파일도 고르지 않은 것이다.

**Inspector 배치.** 설정 객체의 모든 필드를 숨기고 위의 줄을 차례로 더한다. Material, Location, Rotation, Flip Y Axis는 경로 줄이라 값 편집기, 되돌리기, 복사가 그대로 붙는다. 나머지는 자기 줄이고 설정 문서의 함수로 바꾼다. Scale, Section Size, Sections Per Component, Number of Components의 줄에도 되돌리기 화살표가 있다. 기본값과 다를 때만 보인다.

**패널의 수명.** 모드는 만든 패널을 쥐지 않는다. 패널이 모드 관리자를 듣다가 모드가 끝나기 직전(`OnActiveModeLeaving`)에 Inspector의 대상을 떼고 모드를 놓는다. 그 뒤에 모드가 문서를 부순다. 화면이 패널을 더 오래 쥐고 있어도 빈 채로 남을 뿐이다. 모드의 상태가 바뀌면 패널은 다음 프레임에 한 번 고친다. 도구 문서의 revision이 오르면 viewport를 다시 그린다. 패널에서 값을 끄는 동안 미리보기가 따라온다.

**Select와 Delete의 묶음**: Brush Size, 고른 component 수, Clear Component Selection(고른 것이 있을 때만 켜진다). UE는 고른 component의 필드(`forcedLod`, 머티리얼 등)를 Details 탭에 보인다. Rocks도 레벨 문서의 객체로 Inspector에 보인다(`EditorLevelSession::RequestInspect` — Strata 51.7절).

- Select의 누름이 끝날 때 한 번 보낸다. 끄는 동안은 보내지 않는다. 그 사이 사용자가 다른 Actor를 골라 Inspector가 바뀌었을 수 있으므로 앞과 같은 목록이어도 보낸다.
- undo, redo, Clear, Delete로 고른 것이 달라지면 다시 보낸다. 다 풀리면 Inspector는 레벨 선택으로 돌아간다. UE는 undo를 따르지 않아 사라진 component의 속성이 남을 수 있다.
- 대상 지형을 바꾸면 앞 지형의 것을 거둔다. 옮긴 지형에 이미 고른 것은 보내지 않는다.
- 모드를 켤 때는 보내지 않는다. 끝낼 때 보인 것이 있으면 거둔다.

**아이콘.** `Engine/Content/Editor/Icons/Terrain/`에 SVG로 둔다: `Mode`, `New`, `Select`, `Add`, `Delete`. 한 색 16 × 16이고 테마 색을 받는다.

#### 7.9.7 TN6b5 — 보기 메뉴

칠 layer 목록과 썸네일은 이 단계에서 뺀다. UE의 Manage 모드는 대상 종류가 None이라 칠 layer 목록을 보이지 않는다(`LandscapeEdMode.cpp:216`, `LandscapeEditorDetailCustomization_TargetLayers.cpp:286–303`). 목록은 칠하기 모드의 것이므로 TN8이 만든다. 썸네일도 거기서 넣는다: 그 layer의 weight만 1인 조합 머티리얼(14.2절)을 그린 그림이고, 그리기는 Strata 52장의 썸네일 World를 쓴다. 지형만의 그리기 길을 따로 만들지 않는다.

- **메뉴.** 레벨 viewport의 View Modes 메뉴 끝에 하위 메뉴 "Visualizers"를 더한다. 머리글은 "Terrain Visualizers"이고 라디오 항목은 차례로 Normal, LOD, Layer Density, Layer Usage, Layer Debug, Layer Contribution, Wireframe on Top이다. Layer Debug와 Layer Contribution은 지형 모드일 때만 보인다(`LandscapeEditorModule.cpp:239–254`).
- **자리.** 레벨 편집기가 이름 붙은 메뉴 `LevelEditor.Viewport.ViewModes`를 등록하고 View Modes 콤보가 자기 항목 뒤에 그 메뉴를 채운다. 어느 모듈이나 여기에 항목을 더할 수 있다. UE는 모든 viewport가 같은 메뉴를 쓰지만, 에셋 미리보기에는 지형이 없으므로 레벨 viewport에만 더한다.
- **값.** 항목은 콘솔 변수 `terrain.debug_view_mode`를 콘솔 층에 쓴다(`terrain::SetConsoleViewMode`). 마커도 콘솔 입력과 같은 `console`이라 서로 앞의 값을 바꾼다. 그래서 콘솔에 친 값과 메뉴 가운데 나중 것이 이긴다. UE도 두 길이 같은 변수를 쓴다. 쓴 값은 다음 프레임에 적용된다.
- **다시 그리기.** Realtime이 꺼진 viewport는 스스로 다시 그리지 않는다. 표시가 새 보기를 받으면 `TerrainEditorWorldService`가 `SetOnViewModeChanged`로 알리고, 모듈이 모드 관리자의 `RequestUpdate`를 불러 viewport를 다시 그린다. 콘솔로 바꾼 보기도 이 길로 바로 보인다.
- **모드 전용 보기.** 모드가 끝날 때 보기를 기억한다. 그 보기가 Layer Debug나 Layer Contribution이면 Normal로 돌린다. 다음에 모드를 켜면 기억한 전용 보기를 되살린다(`LandscapeEdMode.cpp:647–651`, `749–756`). 에디터를 다시 시작하면 잊는다. 렌더 화면에 이어지지 않은 World(명령줄 도구, 시험)에서는 보기를 바꾸지 않는다(`TerrainEditorWorldService::FollowsViewMode`). 되살린 값이 적용되기 전에 모드가 끝나도 전용 보기가 남지 않고, 기억은 다음에 켤 때까지 그대로다. 적용됐는지는 콘솔 변수의 감시자(`terrain::WatchConsoleViewMode`)로 가린다.
- **아이콘.** 하위 메뉴의 아이콘은 `Terrain/Visualizers`다(산등성이 위의 눈).
- 모드가 켜져 있는지는 레벨 편집기의 모드 관리자가 안다. 그래서 메뉴는 모드를 레벨 편집기에 등록하는 TNR11b와 함께 넣는다.

#### 7.9.8 시험

| 시험 | 볼 것 |
| --- | --- |
| `TerrainMissingHeights_*` | 이웃 하나(변 넷, 대각선 넷), 둘(마주 봄, 이웃한 변), 넷 모두. UE 식으로 따로 옮긴 참조와 모든 정점 비교, 맞닿은 정점은 이웃과 같음, CSQ 7과 126 |
| `TerrainComponentOps_Add*` | 등록 실패, 하나, 여러 칸(앞에 만든 칸을 이어 받음), 있는 칸 건너뜀, 떨어진 칸과 상한 거부, 이미 상한을 넘은 지형의 안쪽, 정점 좌표가 int32를 넘는 칸, 편집 소스 없는 이웃, 음수 칸, edit layer 여럿(도구를 쓸 수 없는 layer는 32768), 충돌 짝, 병합 뒤 높이와 법선 |
| `TerrainComponentOps_Remove*` | 가운데, 끝, 전부, 다른 지형의 component 거부, 이웃 법선이 처음부터 없던 지형과 같음, 지운 칸을 바로 다시 더함, 예산을 넘는 지우기의 Warning |
| `TerrainEditorComponents_Undo*` | 더하기와 지우기의 undo, redo, 취소. handle과 편집 소스 byte(여러 layer와 칠한 weight 포함), 이웃 법선, 로그 없음. 수정됨 마커는 Strata의 기록 단계 시험이 본다. prepare 실패 때 남는 것 없음. undo 바로 뒤 저장, 도구 없이 지운 component의 이웃(프레임, 저장 전, 레벨 열기), 지형 삭제 → undo → 더하기 undo, 끌기 하나에서 두 번 더하기(뒤 칸이 앞 칸의 높이를 이어 받고, 한 번에 더한 것과 같음) |
| `ComponentPrepare_*` | Strata 함수: 준비 순서, 실패, Transaction 밖, redo가 prepare를 다시 부르지 않음 |
| `TerrainAddCandidates_*` | 칸 집합(구멍 난 배치 포함), 모서리 높이, ray가 가장 가까운 칸, 빗나감 |
| `TerrainBrush_ComponentKeys` | 크기 1, 2, 3과 음수 자리, 칸 경계 |
| `TerrainBrush_StrokeKeys*` | 가로, 세로, 대각선, 거꾸로 끌기, 칸 모서리를 스치는 선분, 짝수 크기, 움직이지 않음, 유한하지 않은 자리. 촘촘히 찍은 결과를 모두 포함하고 선분이 지나지 않는 칸은 없음 |
| `TerrainEditMode_*` | 가짜 viewport로 켜기(지형 없음, 하나, 고른 것), 도구 바꾸기, 누르기와 끌기(크기 3 붓의 뒤집기, 구멍 지나기, 고른 것 지운 뒤 끌기), 허공 누름, 지형 없이 New, 누름 잃음, Esc, 막힌 까닭, 대상 삭제와 undo, 레벨 닫기, Transaction 수와 제목, 가만히 있을 때 `NeedsTick` 거짓. Tryout의 취소, 켜고 끌 때의 선택, Ctrl 규칙, viewport 둘, 밖에서 놓기, 파일 고르기(undo 하나, 오류, 다시 읽기, 끝낼 때 버림, gizmo를 끄는 동안 미룸), 고른 component를 Inspector에 보내는 때와 수, 두 기록부의 같은 Transaction id |
| `TerrainHeightReader_*` | gate로 멈춘 읽기: 새 읽기가 이김, 버리기, 읽는 중 소멸, 모르는 형식과 없는 파일, 앞 결과의 경로로 다시 읽기, 결과가 형식을 쥐지 않음 |
| `TerrainSelectionStep_*` | undo와 redo, 지운 component 건너뜀, Delete undo 뒤 선택 복원, 레벨이 수정됨으로 바뀌지 않음 |
| `TerrainNewTool_*` | 네 변과 네 모서리 끌기(회전, 음수이고 서로 다른 크기, 원근 카메라), 반대쪽 변이 제자리, 멀리서 누르기만 하면 그대로, 상한, gizmo |
| `TerrainFiles_*` | PNG(16 bit, 8 bit, 색), R16과 json(bpp와 크기 틀림), 정사각형이 아닌 R16, json 없는 RAW, 타일(0부터와 1부터, 음수, 빠짐, 너비만 다름, 세로 뒤집기, 이름 바꾸기), 손상된 파일, 바뀐 파일(크기 파일이 생기고 바뀌고 사라짐 포함), 형식과 모듈 lease를 놓는 순서 |
| `TerrainImportSizing_*` | 모든 경계의 배치 고르기(8192 포함), 채우기와 자르기 |
| `TerrainToolSettings_*` | 저장과 읽기(저장하지 않는 필드 포함), 범위 밖 값 |
| `TerrainMaterialLayers_*` | 네 노드의 이름, 연결하지 않은 노드, 함수 안의 노드, instance와 덮은 머티리얼 layer, 빈 이름과 겹치는 이름, 머티리얼이 아닌 객체 |
| `TerrainNewSizing_*` | 자르기, 해상도와 component 수의 왕복, Fill World(작은 section과 음수 scale), scale 0과 X = Y |
| `TerrainNewCreate_*` | 설정대로 만든 지형, label과 redo 뒤의 label, 칠 layer, 가져온 높이, 바뀐 파일(크기 그대로와 다름, 사라짐), 만들 수 없는 때, undo와 redo 뒤의 도구, 실패했을 때 남는 것 없음 |
| `ActorLabels_*` | Outliner에서 옮긴 이름 규칙 |
| `TerrainViewMenu_*` | 메뉴의 자리와 항목, 지형 모드에서만 나오는 항목, 라디오 표시, 메뉴와 콘솔 가운데 나중 것이 이김, 전용 보기의 기억과 되살리기, 바뀐 보기의 알림 |
| `TerrainEditorPanel_*` | 도구와 방식마다 보이는 줄, 콤보와 수 칸이 바꾸는 값과 undo 수, 오류 글, 단추가 켜지는 때, 모드가 끝난 뒤의 패널 |
| 화면 | `--snapshot`으로 도구마다 패널을, TNR11c 뒤 실제 편집기에서 새 지형 → 끌기 → 만들기 → Add → Select → Delete → undo 전체를 내가 눌러 확인한다 |

#### 7.9.9 이 단계에 없는 것

- Sculpt와 Paint 도구, 원형 붓, 붓 크기 끌기 조작, 멈춘 채 적용, 펜 압력, 영역 선택: TN7과 TN8.
- 기존 지형에 가져오기, 내보내기, Resize: TN7. 칠 layer 가져오기: TN8.
- region에 더하기: TN12b1(9.8.3절).
- edit layer 목록: TN9. spline: TN10.
