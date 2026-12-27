# Rocks 지형(Terrain) — 8.11 edit layer 목록

[지형 README](README.ko.md)의 일부다. edit layer의 데이터와 조작 함수, 거부 규칙은 [5.5절](05-EditLayers.ko.md), 편집 모드의 바탕은 [8.9.3절](08-SculptTools.ko.md), 같은 모양의 Target Layers 목록은 [8.10.5절](08-PaintTools.ko.md)이다.

### 8.11 TN9 — edit layer 목록(2026-12-24, 개정 197)

줄임말: ES = `LE/Private/LandscapeEditorDetailCustomization_EditLayersStack.cpp`, EC = `LE/Private/LandscapeEditorDetailCustomization_EditLayers.cpp`, LD = `LE/Private/SLandscapeLayerListDialog.cpp`.

지형을 이루는 edit layer를 만들고, 고르고, 섞는 차례와 세기를 바꾸고, 합치고 지운다. 지금까지 도구는 늘 맨 아래 layer를 고쳤다. 이 단계부터 고른 layer를 고친다.

#### 8.11.1 단계

| 단계 | 내용 | 모듈 |
| --- | --- | --- |
| TN9a | 목록의 값과 명령: 줄의 값, 할 수 없는 까닭의 글, 명령, 알파 끌기, 도구가 고치는 대상 | `TerrainEditor` |
| TN9b | 화면: "Edit Layers" 묶음, 줄, 메뉴, 끌어 옮기기, 종류를 고르는 창, 묻는 창 | `TerrainEditor`, `EditorFramework` |
| TN9c | 도구가 스스로 만드는 layer: 넣을 자리를 고르는 창과 "이름으로 찾거나 만들기" 함수 | `TerrainEditor` |

#### 8.11.2 TN9a — 값과 명령

**고른 layer.** `TerrainToolTarget::EditLayer()`가 GUID로 갖는다(8.9.3절). 고르는 것은 undo에 남지 않는다(UE `Modify(false)`). 고른 layer가 없어지면 맨 아래 layer이고, undo로 돌아오면 다시 그 layer다. UE는 번호를 지형 Actor에 저장한다. Rocks는 편집 모드가 갖고 저장하지 않는다: 고른 것은 지형의 내용이 아니고, 번호는 차례를 바꾸면 다른 layer를 가리킨다. UE처럼 지형마다 따로 기억한다(`TerrainEditLayerChoices`): 다른 지형에 갔다 오거나 모드를 껐다 켜도 그 지형에서 고른 layer다.

**도구가 고치는 대상**(`TerrainEditMode::LayerTargetType()` — `TerrainToolTargetType`). 알파 칸이 다루는 값과 Clear가 지우는 데이터를 정한다.

| 도구 | 대상 |
| --- | --- |
| Sculpt 탭(Visibility와 Mask를 뺀 것) | Heightmap |
| Visibility | Visibility |
| Paint 탭(Mask를 뺀 것) | Weightmap |
| Manage 탭, Mask | 바로 앞 도구의 대상. 처음에는 Heightmap |

UE의 Paint 도구는 칠 layer가 없으면 대상이 Invalid다. Rocks의 대상은 도구에서 정해지므로 그때도 Weightmap이고, 지울 칠이 없는 Clear는 아무것도 바꾸지 않는다.

**edit layer를 고치는 도구인지**(`TerrainEditMode::AffectsEditLayers()` — UE `DoesCurrentToolAffectEditLayers`). Sculpt와 Paint 탭에서 Mask를 뺀 것, Manage 탭의 Import/Export다. New, Select, Add, Delete, Resize, Mask는 아니다. Import/Export는 고른 edit layer에 쓰므로(7.9.5절) UE처럼 고치는 도구다.

**줄의 값** `TerrainEditLayerList`(`Private/EditLayers/`). `Refresh(type)`이 대상 지형의 주인에서 읽는다. `type`은 알파를 읽을 대상이다. `Entries()`는 위 layer부터다(화면 차례. 주인의 목록은 아래부터다).

| `TerrainEditLayerEntry` | 뜻 |
| --- | --- |
| `layer`, `object` | GUID와 `TerrainEditLayer` 객체 |
| `name`, `nameText` | 이름과 그 글자 |
| `kind`, `kindName` | 종류(`TypeId`)와 표시 이름 |
| `isVisible`, `isLocked` | 보임, 잠금 |
| `storesData` | 높이와 칠을 저장하는 종류인지(`NeedsPersistentTextures`). 아니면 지울 자료가 없다 |
| `alpha` | 지금 대상의 알파. 대상이 Visibility면 비어 있다 |

주인이 없거나 읽지 못하면 빈 목록이다. 읽지 못한 까닭은 Error 로그로 남긴다.

**까닭.** `TerrainEditLayerEditing::Check(action, layer)`가 `{isAllowed, toolTip}`을 준다. `action`은 Create, Delete, Rename, Show, Alpha, Collapse, CollapseAll, Clear, Reorder다. 할 수 있으면 하는 일의 글, 없으면 5.5절 테이블의 까닭 글이다. Clear의 까닭은 그 layer에 도구를 쓸 수 없는 까닭의 글(`TerrainEditBlockText`)과 같다. 단추와 메뉴의 툴팁이 이것을 그대로 보인다.

| action | 할 수 있을 때의 글(UE) |
| --- | --- |
| Create | "Creates a new edit layer" |
| Delete | "Delete the edit layer" |
| Rename | "Rename the edit layer" |
| Show | "Toggle the visibility of the edit layer" |
| Alpha | "Set the edit layer's alpha" |
| Collapse | "Collapse layer '{0}' onto layer '{1}'" |
| CollapseAll | "Collapse all layers into '{0}', preserving data while removing all script brushes and hidden edit layer data." |
| Clear | 대상마다: "Clears all sculpting heightmap data for this edit layer.", "Removes all holes painted in visibility for this edit layer.", "Clears all target layer weightmap data for this edit layer." |
| Reorder | 글이 없다(끌기는 툴팁을 보이지 않는다) |

- 편집할 수 없는 때(`ModeBlock()`: Tryout, 주인 없음)는 모든 action이 그 까닭(`TerrainEditBlockText`)이다.
- Create의 `Check`는 상한만 본다. 하나만 둘 수 있는 종류인지는 종류를 고른 뒤에 본다.
- 종류의 이름은 타입의 표시 이름(`TypeDisplayName`)이다. `TerrainStandardLayer`는 "Standard", `TerrainSplineLayer`는 "Splines"로 표시 이름을 정한다.

**명령** `TerrainEditLayerEditing`. 모양은 `TerrainPaintLayerEditing`과 같고, 두 클래스가 순서를 맡는 `TerrainEditRunner`(`Private/Mode/`)를 함께 쓴다: 시작할 때 하던 누름을 끝내고, Transaction 하나로 하고, 실패하면 되돌리고 까닭을 `Notice()`에 남긴다. 묻는 일은 화면(TN9b)이 하고 명령은 묻지 않는다.

| 명령 | undo 이름 | 끝난 뒤 고르는 layer |
| --- | --- | --- |
| `Create(kind)` | Create Layer | 새 layer(맨 위) |
| `Delete(layer)` | Delete Layer | 지운 것이 고른 것이면 바로 아래 layer, 맨 아래였으면 새 맨 아래 |
| `MoveTo(layer, target)` | Reorder Layer | 옮긴 layer |
| `Rename(layer, text)` | Rename Edit Layer | 그 layer |
| `SetVisible(layer, visible)` | Set Layer Visibility | 보이게 하면 그 layer. 숨기면 그대로 |
| `SetLocked(layer, locked)` | Set Layer Locked | 그대로 |
| `SetAlpha(layer, alpha)` | Set Layer Alpha | 그대로 |
| `ShowOnly(layer)` | Show Only Selected Layer | 그 layer |
| `ShowAll()` | Show All Layers | 그대로 |
| `Clear(layer)` | Clear Edit Layer {Heightmap, Weightmap, Visibility} Data | 그 layer |
| `Collapse(layer)` | Collapse Layer | 합쳐진 아래 layer |
| `CollapseAll()` | Collapse All Layers | 맨 아래 layer |

- 명령이 되면 바뀐 것이 없어도 위 테이블의 layer를 고른다(UE). 이미 혼자 보이는 layer의 `ShowOnly`와 지울 자료가 없는 layer의 `Clear`가 그렇다. 하지 못한 명령은 고른 layer를 바꾸지 않는다.
- `Create`의 이름은 종류의 `DefaultName()`이다. `CreateTerrainEditLayer`에 이름을 주지 않으면(`NullOpt`) 만든 객체에 묻는다. 같은 이름이 있으면 번호가 붙는다(5.5절).
- `Rename`은 앞뒤 빈칸을 뺀 글이다. 지금 이름과 같으면(대소문자까지) 아무 일도 없고 undo도 남지 않는다. UE는 자기 이름도 "이미 있다"로 거부한다. 대소문자만 바꾸는 것은 된다. 빈 글과 이름으로 쓸 수 없는 글은 거부한다. 쓸 수 없는 글은 이름 pool이 받지 않는 것(잘못된 UTF-8)과 이름이 없다는 뜻인 "None"이다. 빈칸과 점은 쓸 수 있다. `NameProblem(text, layer)`가 그 까닭의 글이고 고치는 칸이 글자를 칠 때마다 묻는다.
- `Name`은 대소문자를 가리지 않으므로 대소문자만 바꾸는 이름은 5.5절의 `RenameTerrainEditLayer`가 자기 자신을 겹침으로 본다. 그 함수의 겹침 검사에서 자기 자신을 뺀다(조작 함수의 규칙을 바꾼다. 자기 이름으로 바꾸기는 변화 없음이다). 편집의 값 비교도 `Name`의 대소문자를 보지 않아 쓰기를 건너뛰었다. Core를 고쳤다(변경 통지 개정 29).
- 지우고 난 뒤 고르는 layer는 UE가 정하지 않는다(번호가 그대로 남아 위의 layer를 가리키거나 범위를 벗어난다). Collapse와 같게 아래 layer로 정한다.

**알파 끌기.** 끄는 동안의 값은 편집 상호작용 하나이고 놓으면 undo 하나다.

- `BeginAlpha(layer)` → `DragAlpha(value)`… → `EndAlpha()`. Inspector의 끌기와 같이 레벨 세션의 편집 명령(`EditCommands::BeginInteractive`)을 쓴다. 끄는 동안 병합하는지는 설정(`updateEditLayersDuringInteractiveChanges`)과 병합 처리기가 정한다(5.4절).
- 놓으면 마지막 값으로 확정한다. 끌기를 시작한 값과 같으면 취소로 끝내서 undo가 남지 않는다. Esc는 시작한 값으로 되돌린다.
- 끄는 중에 다른 명령을 부르거나, 도구나 대상 지형이나 레벨이 바뀌거나, 모드가 끝나면 먼저 확정한다. undo 단축키는 기록부가 끝날 때까지 받지 않는다.
- 값은 대상의 알파 범위(`TerrainEditLayer::AlphaRange`)로 자른다. 유한하지 않은 값은 버린다.
- 끌기를 시작하지 못하면(잠김, 다른 편집이 열려 있음) 까닭을 남기고, 그 끌기의 나머지 값은 버린다.
- viewport의 누름도 먼저 확정한다. 놓임을 받지 못한 끌기가 누름을 막지 않는다.

#### 8.11.3 TN9b — 화면

**어디에 보이나.** New와 Mask를 뺀 모든 도구에서 대상 지형의 주인이 있을 때다(ES:70–73. New는 대상 지형이 있어도 새 지형을 만드는 도구라 뺀다). 묶음 이름은 "Edit Layers"이고 도구 설정의 다음, "Target Layers"의 앞이다.

**헤더 줄.** 이름 칸 "Layers", 값 칸은 수("1 Edit Layer", "{Count} Edit Layers")와 더하기 단추다.

**더하기.** 단추를 누르면 종류를 고르는 창이 열린다. 고르면 `Create`다. 만들지 못하면 까닭을 창으로 알린다(ES:591–594). 하나만 둘 수 있는 종류가 이미 있을 때와 창이 열린 동안 만들 수 없게 된 때다.

- 종류를 고르는 창은 재사용하는 것으로 만든다: `editor::ClassPickerDialog`(`EditorFramework/ClassPicker` — RocksStrata 56장). 지금 편집기에 클래스를 고르는 창이 없다(Inspector의 클래스 칸과 컴포넌트 더하기는 메뉴다). 다른 편집기도 새 에셋이나 새 객체의 종류를 고를 때 쓴다.
- 제목, 바탕 타입, 거르는 함수(없어도 된다)를 받는다. 검색 상자, 표시 이름 순서의 목록, "Select"와 "Cancel" 단추다. 줄은 아이콘과 표시 이름이고 툴팁은 타입의 설명이다. 추상, 폐기, `HiddenInPicker`인 타입은 빠진다.
- 두 번 누르거나 Enter면 고른 것이다. 아무것도 고르지 않았으면 Select가 꺼진다. 후보가 하나뿐이어도 창을 연다(UE).
- 제목은 "Pick Terrain Edit Layer Class"다.

**줄.** 위 layer부터다. 왼쪽부터:

| 칸 | 동작 |
| --- | --- |
| 끌 손잡이 | 그림. 줄 어디를 끌어도 된다 |
| 종류 아이콘 | 툴팁은 종류의 설명 |
| 잠금 단추 | 잠금을 바꾼다. 툴팁 "Locks the current layer" |
| 눈 단추 | 보임을 바꾼다. 잠겼으면 꺼진다 |
| 이름 | 그 자리에서 고친다. 잠겼으면 고칠 수 없다 |
| "Alpha"와 숫자 칸 | 대상의 알파. 범위는 높이 −1–1, 칠 0–1, 걸음 0.01. 알파가 없는 종류이거나 잠겼으면 꺼진다. 대상이 Visibility면 자리는 두고 숨긴다. 칸은 내용의 너비고 남는 너비는 이름이 갖는다 |
| 보기 단추 | layer 객체를 Inspector에 보인다. 툴팁 "Inspect the edit layer in the Inspector panel" |
| 지우기 단추 | 묻고 지운다 |

- 줄을 누르면 그 layer를 고른다. 고른 줄의 표시는 Target Layers의 줄과 같다. 두 번 눌러 Splines 도구로 가는 것은 TN10이다.
- 줄은 layer의 GUID로 다시 쓴다. 값만 바뀐 때 새로 만들지 않는다(고치던 이름과 끌던 알파가 사라지지 않는다).
- 이름과 알파 숫자 칸의 툴팁은 할 수 없을 때 까닭, 할 수 있을 때 무엇을 하는 칸인지다.
- 이름을 고치는 동안이나 알파를 끄는 동안 목록이 다시 읽혀도 그 칸은 덮지 않는다.
- 보기 단추는 `EditorLevelSession::RequestInspect`다. UE는 지형 패널 안에 따로 보인다. Rocks는 있는 Inspector를 쓴다. layer를 지우면 Inspector가 스스로 비운다.

**끌어 옮기기.** 도구가 edit layer를 고치는 것이고 잠기지 않은 줄에서 시작한다. 놓을 자리의 줄은 위나 아래 선으로 보인다. 놓은 줄의 자리로 간다(UE: 위와 아래를 가리지 않고 놓은 줄의 번호로 간다). 그래서 표시는 실제로 갈 쪽이다: 위로 끌면 위, 아래로 끌면 아래. 같은 지형의 줄만 받는다.

**메뉴**(오른쪽 누르기).

| 묶음 | 항목 |
| --- | --- |
| Edit Layers | Rename, Delete, Collapse, Collapse All Layers |
| Visibility | Hide Selected 또는 Show Selected, Show Only Selected, Show All Layers |
| Data | Clear Sculpt Layer, Clear Visibility Layer, Clear All Target Layers 가운데 대상의 것 하나 |

- Data 묶음은 도구가 edit layer를 고치는 것이고 layer가 데이터를 저장하는 종류(`NeedsPersistentTextures`)일 때만 있다.
- Splines 묶음은 TN10, Brushes 묶음은 TN15가 더한다.
- 할 수 없는 항목은 꺼지고 툴팁이 까닭이다.
- 메뉴를 열어도 고른 layer는 그대로다(UE).

**묻는 창.** `TerrainEditPrompter`에 `AskEditLayer(from, shaper, message, accept)`(예라고 답할 때만 한다), `AskEditLayerKind`(종류 고르기), `ShowRefusal`(만들지 못한 까닭)을 더한다.

| 명령 | 글 |
| --- | --- |
| Delete | "The layer {Layer} will be deleted. Continue?" |
| Collapse | "The layer '{Layer}' will be collapsed into layer '{Base}'. Continue?" |
| Collapse All | "All edit layer data will be collapsed into layer '{Base}'. Script brushes and hidden edit layer data will be removed. Continue?" |
| Clear | "Edit layer {Layer}'s {Target} data will be completely cleared. Continue?" |

창이 열린 동안 layer가 바뀔 수 있다(다른 창의 undo). 답한 뒤 명령이 다시 검사하고, 할 수 없으면 까닭을 남긴다.

**안내.** 목록 아래에 상자 둘이다: 고른 layer를 지금 도구로 고칠 수 없는 까닭(Warning. 도구가 edit layer를 고치는 것일 때만)과 마지막 명령을 하지 못한 까닭(`Notice()`). 패널 위의 안내(7.9.4절)는 도구를 쓸 수 없는 까닭 전부를 보인다. edit layer의 까닭은 이제 목록 아래에 보이므로 위의 안내에서 뺀다.

**코드**(`Private/Panel/EditLayers/`). Target Layers 화면과 같은 나눔이다.

| 클래스 | 맡는 것 |
| --- | --- |
| `TerrainEditLayerSection` | 묶음의 줄을 더하고 살아 있는 칸을 맞춘다 |
| `TerrainEditLayerCommands` | 화면이 부르는 명령: 묻는 창, 종류 고르기, 이름 고치기의 예약, Inspector |
| `TerrainEditLayerListView`, `TerrainEditLayerRow` | 목록과 줄 |
| `MakeTerrainEditLayerMenu` | 메뉴 |
| `TerrainEditLayerDragOperation` | 끌기 |

끌어 놓는 줄의 표시와 누름 처리는 Target Layers의 줄과 같다. 두 줄이 함께 쓰는 바탕 `TerrainLayerRowFrame`(`Private/Panel/Layers/`)으로 뽑아 고른 표시, 올린 표시, 놓을 자리의 선, 누름과 끌기의 시작을 맡긴다. 메뉴를 열고 이름 고치기를 시작하는 목록의 바탕은 `TerrainLayerListFrame`이다.

새 아이콘은 종류 둘(표준, spline)의 SVG다. 잠금, 눈, 돋보기는 있는 것을 쓴다.

#### 8.11.4 TN9c — 도구가 만드는 layer

spline처럼 자기 layer가 있어야 하는 도구가 부른다(TN10, TN15).

- `TerrainEditMode::FindOrCreateEditLayer(name, kind, from, done)`(UE `GetOrCreateEditLayer`). 이름이 같은 layer가 있으면 그것이다. 없으면 만들고, 설정 `showDialogForAutomaticLayerCreation`이 켜져 있으면 넣을 자리를 묻는 창을 연다. `done`은 layer의 GUID를 받는다. 쓸 수 없거나 만들지 못했으면 null이다. 창을 열었으면 닫힌 뒤, 아니면 함수 안에서 온다.
- `done`은 한 번 온다. 창이 열린 동안 모드가 끝나면 오지 않는다(layer는 남는다. undo로 지운다). 창이 열린 동안 다시 부르면 앞의 물음은 자리를 바꾸지 않은 것으로 끝난다. 앞의 `done`은 새 요청을 마친 뒤에 온다. `done`은 다시 부르거나 모드를 끝낼 수 있다. 그동안 layer가 없어졌으면(undo) null이다.
- 이름이 같은데 종류가 다르면 만들지 않고 까닭을 창으로 알린다(`ShowRefusal`). 만들지 못했을 때도 그렇다. UE는 종류를 보지 않는다. 그러면 spline 도구가 표준 layer에 쓴다.
- 창의 제목은 "Insert New Terrain Edit Layer", 글은 `Drag/drop the "{Layer}" layer in the list to choose where in the edit layer stack it should be inserted.`, 목록과 "Complete" 단추 하나다. 새 layer의 줄만 끌 수 있고 나머지는 흐리다. 창을 닫는 단추와 Esc는 Complete와 같다: layer는 이미 있다.
- 목록은 위 layer부터다. 손잡이는 끌 수 있는 줄에 포인터를 올렸을 때 보인다. 다른 줄에 놓으면 그 줄의 자리로 간다(8.11.3절의 끌기와 같다). 목록의 높이는 125까지고 넘으면 스크롤한다. 끄는 동안에도 휠로 스크롤한다.
- 창은 창 안의 차례만 바꾼다. layer는 닫을 때 한 번 옮긴다(UE도 창이 닫힌 뒤 한 번 옮긴다).
- 창을 열지 못하면 로그를 남기고 맨 위에 둔다. `TerrainEditPrompter::AskEditLayerPlace`가 거짓을 준다.
- 만들기와 옮기기는 undo 둘이다(UE. 창이 열린 동안 Transaction을 열어 두지 않는다).
- 도구가 쓸 layer로 고르는 것은 부르는 쪽이 정한다. 이 함수는 고른 layer를 바꾸지 않는다. 고른 것이 없어 맨 아래 layer를 쓰고 있었으면 새 layer가 그 아래로 가도 쓰던 layer를 그대로 쓴다.

#### 8.11.5 시험

| 단계 | 시험 |
| --- | --- |
| TN9a | 명령마다 결과, undo 수와 이름, undo와 redo, 고른 layer. 까닭 전부(5.5절 테이블의 행마다)와 할 수 있을 때의 글. 이름: 같은 이름, 대소문자만, 빈 글, 쓸 수 없는 글자. 알파: 끌기 하나가 undo 하나, 그대로면 undo 없음, 범위 밖과 NaN, 끄는 중 도구 바꾸기와 모드 끝내기와 다른 명령, 잠긴 layer. 대상 테이블의 도구 23개. 고른 layer에 Sculpt와 Paint가 쓰이는지. Tryout과 주인 없는 지형 |
| TN9b | 묶음이 보이는 도구, 헤더의 수와 더하기, 줄의 차례와 칸, 눈과 잠금과 이름과 알파와 보기와 지우기를 실제 입력으로, 메뉴 항목과 꺼짐, 묻는 창에서 아니오, 끌기(위, 아래, 잠긴 줄, 다른 지형, 고치지 않는 도구), 안내 상자. `ClassPickerDialog`: 후보, 검색, 거르기, 키보드, 취소 |
| TN9c | 있는 이름, 다른 종류, 만들지 못함, 설정 끔, 창에서 옮기기, 그대로 Complete, 창이 열린 동안 모드가 끝남, 다시 부름, layer가 없어짐. 창: 줄과 차례, 실제 포인터로 끌기, Esc |
