# Rocks Strata — 46. Actor 폴더(PA7c 상세 설계)

[목차](README.ko.md)

## 46. Actor 폴더(PA7c 상세 설계)

[24장](24-LevelOutliner.ko.md) 24.7절과 [36장](36-PlacementAndMenus/README.ko.md) PA7c의 기준이다. Outliner에서 폴더를 만들고, 이름을 바꾸고, Actor와 폴더를 끌어 넣는다. 상태: 개정 5(2026-12-23 — 개정 4: PA7c4 구현 결정, 개정 5: PA7c4 리뷰 반영). 개정 1(2026-12-22 — 초안, 사용자 요청 "아웃라이너에 폴더 추가하는 기능도 없군"). 구현은 UD2(44장 — 눈 열) 뒤다.

### 46.1 확인한 UE 5.8 사실

경로는 `Engine/Source` 아래다.

| 사실 | 근거 |
|---|---|
| 저장 방식이 둘이다. 옛 방식은 Actor마다 경로 글(`FolderPath`)을 저장한다. 새 방식은 레벨이 폴더 객체(`UActorFolder` — guid·이름·부모 guid)를 갖고 Actor는 guid만 갖는다 | `Runtime/Engine/Classes/Engine/Level.h` 892–904행, `Public/ActorFolder.h`, `Private/ActorEditor.cpp` `AActor::SetFolderPath` |
| 새 방식에서는 폴더의 이름·부모를 바꿔도 Actor를 고치지 않는다 | `Editor/SceneOutliner/Private/ActorFolderTreeItem.cpp` `Delete`의 `IsUsingActorFolders` 갈래 |
| 새 이름은 `NewFolder1`부터 겹치지 않는 번호다. 옮길 때 이름이 겹치면 끝 번호를 올린다 | `Editor/UnrealEd/Private/EditorActorFolders.cpp` `GetDefaultFolderName`·`GetFolderName` |
| Create Folder는 고른 것의 공통 폴더 안에 만든다(폴더가 서로 다르면 뿌리). 고른 Actor와 폴더를 그 안으로 옮기고, 새 폴더를 골라 이름 편집을 연다. 부모도 고른 Actor는 건너뛴다 | 같은 파일 `GetDefaultFolderForSelection`·`SetSelectedFolderPath`, `SSceneOutliner::CreateFolder` |
| 폴더를 지워도 안의 Actor와 하위 폴더는 남는다. 부모 폴더로 옮긴다 | `FActorFolderTreeItem::Delete` |
| 폴더를 정하면 부착 자손에도 같은 폴더를 준다. 부착·떼기 뒤에는 맨 위 부모의 폴더를 따른다 | `SetFolderPath_Recursively`, `Editor/UnrealEd/Private/EditorEngine.cpp` 4233–4262행 |
| 이름 검사 문구: "Names cannot be left blank", "Names must be less than {CharCount} characters long.", "Folder names cannot contain / or \\.", "A folder with this name already exists at this level" | `SceneOutlinerHelpers.cpp` `ValidateFolderName` |
| 끌어 놓기 문구: "Move into \"{DestPath}\"", "Move to root", "{SourceName} is already assigned to {DestPath}", "{SourceName} is already assigned to root", "A folder called \"{DragName}\" already exists at this level", "Cannot move \"{FolderPath}\" to be a child of itself", "Cannot attach folders to actors" | `ActorMode.cpp` `FActorMode::ValidateDrop` |
| 부착된 Actor를 폴더에 놓으면 월드 변환을 지키며 떼고 폴더를 정한다 | `ActorMode.cpp` `FActorMode::OnDrop` |
| 폴더 행 아이콘은 펼쳤고 자식이 있으면 열린 폴더, 아니면 닫힌 폴더다 | `ActorFolderTreeItem.cpp` `GetIcon` |
| "Make Current Folder"를 하면 새 Actor가 그 폴더에 생긴다. 행에 " (Current)"가 붙고 색은 AccentGreen이다 | `ActorBrowsingMode.cpp` 826–888행, `ActorFolderTreeItem.cpp` |
| "Hide Empty Folders" 보기 설정이 있다 | `ActorBrowsingMode.cpp` 234–250행 |
| Transaction 제목은 "Create Folder"·"Rename Folder"·"Delete Folder"다 | `EditorActorFolders.cpp` |

### 46.2 결정

| ID | 결정 | 버린 안 | 상태 |
|---|---|---|---|
| STD288 | **폴더는 레벨이 갖는다(UE 새 방식).** `Level`의 EditorOnly 필드 `folders`(`Array<LevelFolder>` — `id` Guid, `label`, `parent` Guid)와 `Actor`의 EditorOnly 필드 `folderId`(Guid, 0이면 뿌리)다. 빈 폴더가 저장되고, 이름 바꾸기와 폴더 옮기기가 Actor를 고치지 않는다 | Actor마다 경로 글(빈 폴더가 레벨을 다시 열면 사라지고, 이름 하나를 바꾸면 안의 Actor를 모두 고친다) | 확정(권장안) |
| STD289 | **되돌리기와 저장은 보통 필드 편집이다.** 폴더 조작은 Transaction 하나이고 레벨을 dirty로 만든다. 펼침은 내용이 아니다. 사용자별 Outliner 상태로 남는다 | 폴더 전용 구조 단계 | 확정(권장안) |
| STD290 | **폴더를 지우면 안의 것은 부모 폴더로 간다.** Actor는 지우지 않으므로 확인을 묻지 않는다(UE와 같다) | 안의 Actor까지 지움 | 확정(권장안) |
| STD291 | **부착이 폴더보다 먼저다.** 부착된 Actor는 부모 Actor 아래에 보이고, 폴더 값은 맨 위 부모와 같게 유지한다 | 자식이 자기 폴더를 따로 가짐 | 확정(권장안) |

### 46.3 데이터(PA7c1)

- `LevelFolder`는 World 모듈의 반사 struct다(자기 헤더 하나). `Level::folders_`와 `Actor::folderId_`는 `#if ROCKS_WITH_EDITOR_DATA` 바로 안에 둔다. 쿠킹 본문에는 없다.
- 상한: 폴더 65536개, 이름은 `Actor::MaxLabelBytes`와 같다.
- 두 필드는 편집 명령이 쓰도록 `Edit`를 달고, Details에는 보이지 않게 클래스 배치로 숨긴다(UE도 Details에 보이지 않는다).
- 잘못된 데이터: 부모가 없거나 부모 고리가 있으면 그 폴더를 뿌리에 보이고, Actor의 폴더가 없으면 Actor를 뿌리에 보인다. 레벨을 열 때 Warning을 하나 남긴다(개수와 첫 이름). 저장된 값은 사용자가 고칠 때까지 바꾸지 않는다.
- Actor 복제·붙여넣기는 `folderId`를 그대로 옮긴다. 다른 레벨에 붙여넣어 폴더가 없으면 뿌리로 바꾼다.
- 레벨 복제는 폴더 id를 그대로 둔다(id는 레벨 안에서만 뜻이 있다).

### 46.4 명령(PA7c1)

EditorBackend `WorldEditing/ActorFolders.h`의 `ActorFolders`가 한다. `EditCommands`의 Transaction 범위 안에서 필드를 고친다. 화면 없이 시험할 수 있다.

| 함수 | 하는 일 | 제목 |
|---|---|---|
| `Create(parent, actors, folders)` | `NewFolder{N}`을 만들고 받은 Actor와 폴더를 넣는다. 새 id를 돌려준다 | Create Folder |
| `Rename(folder, text)` | 앞뒤 공백을 자르고 검사한 뒤 바꾼다. 같으면 아무것도 하지 않는다 | Rename Folder |
| `Delete(folders)` | 안의 것을 지우지 않는 가장 가까운 조상으로 옮기고 지운다 | Delete Folder |
| `MoveTo(parent, actors, folders)` | Actor는 필요하면 떼고(월드 변환 유지) 폴더를 정한다. 폴더는 부모를 바꾸고, 이름이 겹치면 번호를 올린다 | Move to Folder |
| `CheckName`·`CheckMove` | 쓰기 전 판정이다. 까닭 enum을 돌려주고 화면이 46.1의 문구로 바꾼다 | |

- 이름 비교는 대소문자를 무시한다(UE FName과 같다). 자기 이름의 대소문자만 바꾸는 것은 된다.
- 부모와 자손을 함께 받으면 맨 위 것만 옮긴다(폴더와 부착 모두).
- `WorldCommands::Attach`·`Detach`는 같은 Transaction에서 자손까지 폴더를 맞춘다(STD291).
- 중간에 실패하면 범위를 취소해 처음 상태로 돌린다.
- `Create`는 다른 Actor에 붙은 Actor를 옮기지 않는다. 그 Actor는 부모의 폴더를 따르기 때문이다(STD291). `MoveTo`는 떼고 옮긴다.
- 새 폴더 자리(`CommonFolder`)는 고른 Actor의 폴더와 고른 폴더의 부모가 모두 같으면 그 폴더, 아니면 뿌리다. UE는 고른 폴더 자신을 공통 폴더로 치지만, 고른 폴더를 새 폴더에 넣는 규칙과 맞지 않아 부모를 쓴다.
- 읽기는 `ActorFolderTree`가 한다. 저장된 목록의 사본을 만들고 영 id·겹친 id를 빼며, 없는 부모와 고리를 뿌리로 돌린다. Outliner도 이것을 쓴다.
- 지우기에서 이름이 겹치는지 볼 때 함께 지우는 폴더의 이름은 빈 것으로 본다.

### 46.5 Outliner(PA7c2·PA7c3)

**모델.** `OutlinerItem`에 종류(`Actor`·`Folder`)와 `folderId`를 더한다. 폴더 키는 폴더 id의 해시다. 정렬은 폴더가 Actor보다 먼저이고(오름·내림 모두), 그 안에서 지금 열을 따른다. Type 열은 "Folder"다. 검색에 맞는 폴더와 맞는 항목의 조상을 보인다. 바닥 줄 수는 Actor만 센다.

**행.** 아이콘은 SVG `FolderOpen`·`FolderClosed`다. 이름 편집은 Actor 행과 같은 `InlineEditableText`다.

**선택.** 문서 선택 집합은 Actor만 담는다. 폴더 선택은 Outliner가 갖고, 되돌리기 기록을 만들지 않는다. 폴더만 고르면 문서 선택은 빈다(viewport·Details도 빈다).

**조작.**

| 조작 | 자리 |
|---|---|
| Create Folder | 도구 줄 오른쪽 아이콘 단추, 빈 자리·Actor·폴더 문맥 메뉴. 만든 뒤 바로 이름 편집을 연다 |
| Create Subfolder | 폴더 하나의 문맥 메뉴 |
| 복제 | Ctrl+D, 문맥 메뉴 Duplicate(고른 폴더와 Actor), 폴더 하나의 문맥 메뉴 Duplicate Hierarchy(안의 것까지) — [61장](61-DuplicateCommand.ko.md) 61.6절 |
| 이름 바꾸기 | F2, 고른 행 다시 누름, 문맥 메뉴 Rename |
| 지우기 | Delete, 문맥 메뉴. Actor와 폴더를 함께 고르면 Actor는 지우고 폴더는 STD290을 따른다(기록 하나) |
| Move To | 하위 메뉴: Create New Folder, 뿌리, 폴더 목록(검색 칸) |
| Select | 폴더 문맥 메뉴의 Immediate Children·All Descendants |
| 끌어 놓기 | Actor·폴더·섞인 것을 폴더 행이나 World 줄에 놓는다. 판정 글은 46.1의 문구다. 폴더 행 위에 잠시 머물면 펼친다 |
| 두 번 누르기 | 폴더는 펼치고 접는다(UE 기본). Actor는 지금처럼 viewport를 맞춘다 |

**눈 열(44.4.2).** 폴더의 눈은 안의 Actor 중 하나라도 보이면 보임이다. 누르면 하위 폴더까지 모든 Actor에 준다. 빈 폴더는 칸이 비어 있다.

**Tryout.** 실행 World에서는 폴더 구조를 읽기 전용으로 보이고 빈 폴더는 숨긴다. 지금 Outliner는 Tryout 동안에도 편집 World를 보이므로, 이 규칙은 Outliner가 실행 World를 보이게 될 때 함께 구현한다.

**구현 결정(개정 3).**

- 폴더와 선택·Actor 명령을 묶는 일은 `OutlinerFolderActions`가 한다. 화면 없이 시험할 수 있다. 폴더를 만드는 기록에 문서 선택 비우기가 함께 들어가므로, 되돌리면 앞의 선택도 돌아온다.
- 끌어 놓기에서 일부만 이미 그 자리에 있으면 나머지를 옮긴다. 모두 이미 그 자리일 때만 거부한다.
- 폴더에 들지 않은 부착 Actor만 맨 위로 옮기면 기록 제목은 전처럼 "Detach actors"다.
- 새 폴더가 검색에 걸러지면 검색을 지운다. 그러지 않으면 이름을 편집할 행이 보이지 않는다.
- 너무 긴 폴더 이름의 문구는 Actor 이름과 같다("The name is too long").
- Move To의 폴더 목록은 전체 경로("Props/Small")를 보이고 경로로 찾는다. 옮기는 폴더와 그 하위 폴더는 빼고, 이미 모두 맨 위면 Root를 끈다. 같은 이름의 폴더가 있는 곳으로 옮기면 번호를 올린다(Root와 목록이 같다). 끌어 놓기는 UE처럼 거부한다.
- 부모와 함께 고른 자손(부착·하위 폴더)은 판정과 옮기기 모두에서 뺀다. 둘이 같은 `ActorFolderSources`를 쓴다. 폴더와 그 안의 Actor를 함께 골라 옮기면 Actor는 폴더에서 나온다(UE와 같다).
- Create Folder와 Move To의 Actor는 문서 선택에서 얻는다. 접힌 부모 아래라 행이 없는 Actor도 함께 옮긴다.
- 폴더와 World 줄의 고름은 문서에서 고른 Actor가 밖에서 바뀔 때만 풀린다. 다시 만들기, 검색, 접기로는 풀리지 않는다. 행이 없는 동안은 본체가 키를 기억했다가 다시 보이면 고른다. 레벨을 바꾸면 잊는다.
- 새 폴더는 펼친 상태로 시작한다(UE와 같다).
- 폴더 눈은 폴더에 바로 든 Actor(하위 폴더 포함)만 센다. 숨긴 부모에 붙은 보이는 자식은 세지 않는다(UE `FSceneOutlinerVisibilityCache`와 같다).
- 끄는 것을 접힌 폴더 위에 0.7초 두면 펼친다.
- Actor 선택기(Attach To)와 폴더 선택기는 같은 바탕(`OutlinerPicker`)을 쓴다.

### 46.6 현재 폴더와 보기 설정(PA7c4)

- "Make Current Folder"·"Clear Current Folder": 배치·끌어 넣기로 만든 새 Actor가 그 폴더에 들어간다(Actor 생성과 같은 Transaction). 행에 " (Current)"와 강조색을 쓴다. 레벨을 닫거나 폴더를 지우면 풀린다.
- Outliner 설정 메뉴에 "Hide Empty Folders"를 둔다(기본 꺼짐, 사용자별 저장).

구현 결정:

- 현재 폴더는 `WorldDocument::CurrentFolder`가 id로 갖는다. 레벨에 저장하지 않고 문서와 함께 사라진다.
- 바꾸기는 되돌릴 수 있다(UE와 같다). 내용이 아니므로 revision과 dirty는 그대로다. 숨김 기록과 같은 구조 기록(`CurrentFolderStep`)을 쓰고, 구독자는 `DocumentListener::OnCurrentFolderChanged`를 받는다.
- 현재 폴더를 지우면 현재 폴더가 없는 것으로 읽는다. 지우기를 되돌리면 다시 현재 폴더다.
- 새 Actor를 폴더에 넣는 자리는 `OutlinerActions::PlaceActorWith` 하나다. 배치 메뉴, 끌어 넣기, viewport 배치가 모두 이 길을 쓴다.
- 강조색은 이름과 그 뒤의 "(Current)"에 쓴다(UE `SActorFolderTreeLabel::GetForegroundColorInternal`). 이름을 편집하는 동안은 표시를 숨긴다.
- 칸이 좁으면 UE처럼 뒤에서부터 줄인다. 이름이 먼저 자리를 갖고 "(Current)"는 남은 폭만 쓴다. 표시가 들어가지 않아도 이름 색으로 현재 폴더를 알아본다. 이름에 올리면 이름과 현재 폴더 설명을 보인다.
- 문맥 메뉴의 맨 끝에 "Current Folder" 묶음을 둔다. "Make Current Folder"는 폴더 하나를 골랐을 때만 나온다.
- 설정 단추는 Create Folder 오른쪽에 있다. Expand All, Collapse All, Hide Empty Folders를 둔다.
- 빈 폴더는 하위 폴더까지 Actor가 하나도 없는 폴더다. 방금 만든 폴더 하나는 비어 있어도 보인다. 설정을 바꾸거나 레벨을 바꾸면 이 예외가 끝난다.
- 설정은 `OutlinerUserSettings`(Editor branch의 Outliner 절)에 저장한다. 저장하지 못해도 이번 실행에는 적용한다. 까닭은 로그에 남는다.

### 46.7 시험

- EngineTests: `LevelFolder` 저장·다시 읽기, 쿠킹 본문에 두 필드가 없음, 옛 레벨(필드 없음) 읽기.
- EditorTests(`ActorFolders`): 이름 번호, 이름 거부 넷, 대소문자만 바꾸기, 고른 것을 넣어 만들기, 자기·자손으로 옮기기 거부, 겹친 이름 옮기기, 지우면 부모로, 부모와 자손 함께, 부착·떼기 뒤 폴더, 부착된 Actor를 폴더로 옮기면 월드 변환 유지, 각각 되돌리기 하나와 다시 하기, 중간 실패 취소, 고리·없는 부모 Warning.
- EditorTests(`OutlinerModel`·`OutlinerView`): 폴더 먼저 정렬, 검색 조상, 키 안정, Actor 수, 폴더 선택이 문서 선택을 비움, 섞인 지우기 기록 하나, 끌어 놓기 판정 글, 폴더 눈.
- self-test: 실제 단추로 만들기 → 이름 바꾸기 → Actor 끌어 넣기 → 저장 → 다시 열기 → 같은 구조, 되돌리기. 화면을 캡처해 UE와 비교한다.

### 46.8 단계

| 단계 | 내용 | 완료 조건 |
|---|---|---|
| PA7c1 | 데이터와 명령(46.3·46.4). Components 세션에 Actor·Level 필드를 알린다 | EngineTests, EditorTests |
| PA7c2 | 모델·행·만들기·이름 바꾸기·지우기·문맥 메뉴·폴더 눈 | EditorTests, self-test 캡처 |
| PA7c3 | 끌어 놓기, Move To, Select | EditorTests, 실제 에디터 캡처 |
| PA7c4 | 현재 폴더, Hide Empty Folders | EditorTests, 실제 에디터 캡처 |

폴더 색(Set Color)은 PA7a와 함께 한다.

### 46.9 개정 이력

| 개정 | 날짜 | 내용 |
|---|---|---|
| 5 | 2027-01-02 | 현재 폴더 표시를 UE에 맞춤(46.6절): 좁은 칸에서 "(Current)"가 폴더 이름을 가리던 것을 이름 먼저로, 이름도 강조색, 이름의 툴팁에 설명 |
| 4 | 2026-12-23 | PA7c1–PA7c3 리뷰 반영: 함께 고른 자손, 문서 선택 기준, 고름 유지, 새 폴더 펼침, 폴더 눈의 범위. PA7c4 구현 결정: 현재 폴더 기록, 넣는 자리, 표시, 설정 단추, 빈 폴더의 뜻 |
| 3 | 2026-12-23 | PA7c2·PA7c3 구현 결정: 만들기 기록에 선택 비우기, 일부만 옮기기, 떼기 제목, 검색 지우기, Move To 경로, 끌기 중 펼치기, Tryout 규칙의 시점 |
| 2 | 2026-12-23 | PA7c1 구현 결정: 붙은 Actor의 `Create`·`MoveTo` 차이, 새 폴더 자리, `ActorFolderTree`, 지우는 이름 |
| 1 | 2026-12-22 | 초안: UE 5.8 확인 사실, 결정 STD288–STD291, 데이터·명령·Outliner·현재 폴더, 단계 PA7c1–PA7c4 |
