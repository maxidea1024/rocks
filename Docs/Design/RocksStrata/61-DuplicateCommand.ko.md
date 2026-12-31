# Rocks Strata — 61. 레벨의 복제 명령(상세 설계)

[목차](README.ko.md)

## 61. 레벨의 복제 명령(DC 상세 설계)

레벨에서 고른 Actor를 복제하는 화면 쪽 설계다. 복제하고 기록하는 일은 [59장](59-ActorDuplicate.ko.md) `DuplicateActorsRecorded`가 한다. 편집 명령을 편집 모드에 먼저 묻는 규칙은 [51장](51-EditorModes.ko.md) STD336, gizmo 끌기는 [42장](42-LevelViewportEditing.ko.md) 42.8절이다.

상태: 개정 5(2026-12-29 — DC1, DC2, DC3 구현과 리뷰 반영, 빌드 전). 검증에서 바뀐 것은 61.9절에 있다.

### 61.1 확인한 UE 5.8 사실

경로는 `Engine/Source/Editor` 아래다. "새 gizmo"는 `Experimental/EditorInteractiveToolsFramework`의 `EditorTRSGizmo.cpp`이고 5.8의 기본이다(`EditorInteractiveToolsFrameworkModule.cpp:124`). `LevelEditorViewport.cpp`의 복제 끌기는 옛 gizmo를 고른 때만 쓴다.

| 사실 | 근거 |
|---|---|
| Duplicate는 고른 것을 복제하고 선택을 사본으로 바꾼다. 제목은 "Duplicate Elements"다. 성공은 알리지 않는다 | `UnrealEdSrv.cpp:2902–2935` |
| 사본을 옮기는 양은 격자 크기다. 격자 스냅이 꺼졌으면 0이다. 원근은 X와 Y, `LVT_OrthoXZ`는 X와 Z, `LVT_OrthoYZ`는 Y와 Z다. 반대쪽에서 보는 직교는 따로 다루지 않아 X와 Y로 옮긴다. Front(NegativeYZ)와 Right(NegativeXZ)가 여기에 든다. 지금 viewport가 없으면 세 축 모두다 | `EditorConstraints.cpp:211–234`, `UnrealEdTypes.h:133–141` |
| 격자의 기본값은 켜짐, 10 cm다 | `BaseEditorPerProjectUserSettings.ini:377–379`, `435`, `449` |
| Actor를 하나라도 골랐거나, 마지막에 쓴 Outliner에서 폴더를 골랐으면 켜진다. 편집 모드에 먼저 묻는다 | `LevelEditorActions.cpp:2073–2107` |
| 부착 자식은 저절로 더하지 않는다(`bFollowAttachment`와 `bExpandGroups`의 기본값이 거짓) | `TypedElementSelectionSet.h:53–56` |
| 복제할 수 없는 클래스와 World Settings는 알리지 않고 뺀다 | `EditorActor.cpp:391–408`, `EditorExporters.cpp:715` |
| 메뉴 자리: 주 메뉴 Edit의 "Edit" 묶음(History 다음)에 Cut, Copy, Paste, Duplicate, Delete. 문맥 메뉴의 "Edit" 하위 메뉴는 여기에 Rename이 더 있다 | `LevelEditorMenu.cpp:252–268`, `LevelEditorContextMenu.cpp:501–505`, `1592–1611` |
| 폴더를 함께 골랐으면 폴더도 복제한다. 새 폴더는 같은 부모 아래 겹치지 않는 이름을 받고, 고른 폴더끼리의 부모 관계를 지킨다. 원래 폴더에 새로 생긴 항목을 새 폴더로 옮긴다. 새 폴더와 사본을 함께 고른다. 열린 Outliner가 모두 듣고 있어 viewport에서 복제해도 같다 | `SSceneOutliner.cpp:1674–1794`, `ActorBrowsingMode.cpp:85–86`, `1913–1942` |
| 폴더 메뉴의 "Duplicate Hierarchy"는 안의 것을 모두 고른 뒤 복제한다. 제목은 "Duplicate Folders Hierarchy"다 | `FolderTreeItem.cpp:109`, `SSceneOutliner.cpp:1796–1829` |
| 새 gizmo의 Alt 끌기는 옮기기에서만 복제한다. 회전은 설정(`bDragDuplicateOnRotation`, 기본 꺼짐)을 켜야 하고 크기는 하지 않는다. 복제하지 않는 부위에서는 Alt 누름을 받지 않는다 | `EditorTRSGizmo.cpp:1451–1457`, `4049–4133`, `TransformGizmo.h:349` |
| 새 gizmo는 누르는 순간 복제한다. 움직이지 않고 떼도 겹친 사본이 남는다. 제목은 "Duplicate and Transform"이고 옮기는 양은 0이다 | `EditorTRSGizmo.cpp:4010–4040`, `5343–5346` |
| 끄는 중에 Alt를 누르면 그 자리에 사본을 하나 남기고 선택은 바꾸지 않는다. 하던 기록을 닫고 "Drop Duplicate"를 새로 연다 | `EditorTRSGizmo.cpp:3999–4006`, `5248–5259` |
| 컴포넌트를 골랐으면 컴포넌트를 복제한다 | `ComponentElementEditorWorldInterface.cpp:72–87` |

### 61.2 결정

| 번호 | 결정 | 까닭 |
|---|---|---|
| STD435 | 고른 것 가운데 복제할 수 없는 Actor는 빼고 나머지를 복제한 뒤 알림으로 까닭을 말한다. 모두 뺐으면 알림만 낸다 | UE도 빼고 진행한다. UE는 말하지 않아 빠진 것을 알 수 없다 |
| STD436 | 레벨 스크립트가 섞였거나 컴포넌트를 골랐으면 명령을 끈다 | 레벨 스크립트는 Delete의 규칙과 같다. 컴포넌트 복제는 [62장](62-ComponentDuplicate.ko.md)이 더한다. 그때 이 규칙의 컴포넌트 쪽이 바뀐다. 컴포넌트를 고르면 그 Actor도 선택에 들어 있으므로 따로 막지 않으면 Actor가 복제된다 |
| STD437 | 옮기는 양은 10 cm이고 지금 viewport에서 보이는 두 축을 쓴다. 반대쪽 직교도 같은 두 축이다 | 격자 스냅 설정이 아직 없어 UE의 기본값을 쓴다. 설정이 생기면 그 값을 읽는다. UE의 Front와 Right는 보이지 않는 축으로 옮기는 결함이 있다 |
| STD438 | 선택 바꾸기는 복제와 같은 Transaction이다. 고르는 차례는 원래 선택의 차례다. 사본을 고르지 못하면 복제도 되돌린다 | undo 한 번에 원래 선택으로 돌아간다. gizmo의 자리는 마지막으로 고른 것이라 그대로 이어진다. 고르지 못한 사본을 남기면 다시 시도할 때마다 쌓인다 |
| STD439 | 폴더는 Outliner에서 부른 명령만 함께 복제한다. 주 메뉴와 viewport는 레벨의 선택만 복제한다 | 폴더는 문서의 선택이 아니라 Outliner의 것이다. Delete와 같은 규칙이다. UE는 어디서 불러도 폴더를 함께 복제한다 |
| STD440 | Alt를 누르고(Ctrl은 누르지 않고) gizmo의 옮기기 부위를 누르면 복제 끌기다. 그 밖의 부위이거나 복제할 수 없으면 누름을 받지 않고 viewport의 원래 조작(궤도, 사각형 선택)에 넘긴다 | UE와 같다. Ctrl+Alt는 원근에서 사각형 선택이라 그대로 둔다 |
| STD441 | 복제는 누른 자리에서 끌기 문턱(`EditorViewportDragThreshold`)을 넘을 때 한다. 그 전에는 원래 것도 움직이지 않는다 | UE는 누를 때 복제해 Alt+클릭만 해도 보이지 않는 사본이 남는다 |
| STD442 | 복제 끌기는 고른 것 모두를 복제할 수 있을 때만 시작한다. 시작한 뒤 복제가 실패하면 끌기를 되돌린다 | 일부만 사본이면 원래 것과 섞여 움직인다. UE도 하나라도 복제할 수 없으면 Alt 누름을 받지 않는다 |

### 61.3 명령 층(EditorBackend)

```cpp
// WorldEditing/ActorDuplicatePlan.h
// 복제하지 못하는 Actor 하나다.
struct ActorDuplicateRefused {
    ObjectHandle actor{};
    ActorDuplicateRefusal reason = ActorDuplicateRefusal::None;
};

// 고른 Actor를 복제할 것과 못 할 것으로 나눈 것이다. 둘 다 고른 차례다.
struct ActorDuplicatePlan {
    Array<ObjectHandle> actors;
    Array<ActorDuplicateRefused> refused;
};

Result<void> PlanActorDuplicate(World& world, Span<const ObjectHandle> actors,
                                ActorDuplicatePlan& out) noexcept;

// WorldCommands
// actors를 복제하고 사본을 copies에 같은 차례로 쓴다. select면 사본을 고른다.
CommandResult DuplicateActors(const CommandHeader& header, Span<const ObjectHandle> actors,
                              const ActorDuplicateOptions& options, bool select,
                              Array<ObjectHandle>& copies) noexcept;
```

`PlanActorDuplicate`:

- 같은 Actor는 처음 것만 쓴다.
- `ClassRefuses`인 것은 함께 고른 다른 Actor의 일부이면 복제할 것에 남는다. 일부인지는 `AppendDuplicateParts`를 끝까지 따라가 정한다. `OutlinerParent`는 보이는 자리일 뿐이라 쓰지 않는다. 지형과 region을 함께 고르면 region의 사본도 `copies`에 들어 골라진다.
- 일부에 prefab 인스턴스나 저장하지 않는 Actor가 있으면 그 주인을 그 까닭으로 거부한다.
- 두 Actor가 같은 것을 일부라고 하는 등 잘못된 데이터는 보지 않는다. 복제 함수가 전체를 거부한다.

`DuplicateActors`:

- 순서는 다른 구조 명령과 같다: 문서, 대상, 구조 진입, revision, 범위 "Duplicate Actors", `DuplicateActorsRecorded`, 고르기, 범위 닫기. 대상이 비면 `Rejected`·`NoTargets`다.
- 거부된 Actor가 섞였으면 `Failed`(`Unsupported`)이고 아무것도 바꾸지 않는다. 부르는 쪽이 `PlanActorDuplicate`로 먼저 거른다.
- 만들지 못하거나 고르지 못하면 `Failed`이고 `copies`는 비어 있다. 맨 바깥 범위면 범위를 취소한다. 중첩된 범위면 사본이 남은 채 돌아가고 바깥이 취소한다(`DestroyObjects`와 같다).
- gizmo가 연 Transaction처럼 이미 값을 쓴 범위 안에서도 부를 수 있다.

전체가 실패하는 경우가 둘 남는다: 크기가 0인 부모에 붙은 Actor(옮긴 자리를 나타낼 수 없음), 등록 hook의 실패다. 아무것도 만들지 않고 실패 알림을 낸다.

### 61.4 화면 쪽(LevelEditor)

`LevelDuplication`(`Selection/LevelDuplication.h`).

```cpp
class LevelDuplication final {
public:
    // 고른 Actor를 복제할 수 있는 상태인지다.
    static bool CanRun(const OutlinerEditTarget& target) noexcept;
    // 문서에서 고른 Actor다.
    static Result<void> SelectedActors(const OutlinerEditTarget& target,
                                       Array<ObjectHandle>& out) noexcept;
    // actors를 거른 뒤 복제하고 고른다.
    static CommandResult Run(const OutlinerEditTarget& target, Span<const ObjectHandle> actors,
                             const Vec3d& offset, LevelDuplicationOutcome& out) noexcept;
};
```

- `CanRun`: 구조를 바꿀 수 있고(`AllowsStructure`), 컴포넌트를 고르지 않았고, 레벨 스크립트가 없고, Actor를 하나 이상 골랐다. 복제할 수 없는 Actor만 골라도 참이다. 눌렀을 때 까닭을 말하기 위해서다.
- `Run`: `PlanActorDuplicate`로 거르고 남은 것을 복제한다. 남은 것이 없으면 `Rejected`·`NoTargets`다. `LevelDuplicationOutcome`은 원본, 사본(같은 차례), 거부된 것이다.
- 알림 `NotifyDuplication`은 실패 모양의 알림 하나다. 거부된 것이 하나면 아래의 글, 여럿이면 `{Count} actors were not duplicated`와 Show Log다. 하나마다 Warning을 남긴다. 거부가 없으면 알리지 않는다.

| 까닭 | 글 |
|---|---|
| `ClassRefuses`, `OutlinerParent()`가 있음 | `{Actor} cannot be duplicated on its own. Duplicate {Owner} instead.` |
| `ClassRefuses`, 없음 | `{Actor} cannot be duplicated.` |
| `PrefabInstance` | `{Actor} belongs to a prefab instance and cannot be duplicated.` |
| `Transient` | `{Actor} is not saved with the level and cannot be duplicated.` |

- 복제 자체가 실패하면(`Failed`) `The selection could not be duplicated.`와 Show Log다.
- 옮기는 양 `LevelDuplicateOffset(tracker)`는 지금 viewport의 `EditorViewportType`으로 정한다. Outliner에서 불러도 같다. Perspective, Top, Bottom은 (10, 10, 0), Left와 Right는 (10, 0, 10), Front와 Back은 (0, 10, 10), viewport가 없으면 (10, 10, 10)이다.
- viewport, Modes 패널, 주 메뉴는 `LevelSelectionDuplicate.h`의 `CanDuplicateLevelSelection`과 `DuplicateLevelSelection`을 함께 쓴다. 지우기의 `LevelSelectionDelete.h`와 짝이다.
- `LevelEditCommands`: 모드의 답이 `Skip`이면 Delete는 삭제, Duplicate는 복제이고 나머지는 꺼진다. 지금 `Run`은 `Skip`을 모두 삭제로 보내므로 명령마다 나눈다. viewport, Outliner, Modes 패널이 같은 것을 건다.
- 사본이 생긴 뒤 Outliner는 마지막으로 고른 사본까지 스크롤한다. 선택이 바뀔 때의 동작이 이미 한다.

### 61.5 메뉴

- 주 메뉴 Edit(`Shell.MainMenu.Edit`)의 History 다음에 "Edit" 묶음을 LevelEditor가 더한다: Duplicate, Delete. Cut, Copy, Paste는 클립보드가 생길 때 더한다(59.8절 AD4). `LevelEditMenu`가 동적 묶음을 채우며 `LevelEditorMenuContext`의 레벨, Tryout, 창으로 자기 `LevelEditCommands`를 초기화한다. 등록할 때는 창이 없다. 창이 없으면 묶음을 비운다. 묶음 이름은 UE와 같은 `EditMain`이다.
- 셸의 창 명령 목록에는 넣지 않는다. 넣으면 다른 패널의 Ctrl+D가 레벨을 고친다.
- Outliner 문맥 메뉴의 편집 묶음은 UE의 차례로 Duplicate, Delete, Rename이다.

### 61.6 폴더와 끌기

**폴더(DC2).** `ActorFolders::Duplicate(target, revision, folders, copies, created)`가 새 폴더를 만들고 사본을 옮긴다.

- 새 이름은 폴더 이름의 번호 규칙(`UniqueFolderName`)이다. 길이 상한에 닿은 이름은 앞부분을 줄인다. 고른 폴더의 부모도 골랐으면 새 부모 아래에 같은 이름으로 둔다.
- 옮기는 사본은 `target.level`에 있고, 폴더가 고른 폴더이고, 붙어 있지 않은 것이다. 붙어 있는 사본은 부모를 따른다(STD291). 다른 레벨의 사본은 그대로 둔다. 폴더 id는 레벨 안에서만 뜻이 있다.
- 폴더 수 상한은 쓰기 전에 본다.
- Outliner의 Duplicate는 `CanRun`이거나, 폴더를 골랐고 레벨 스크립트도 컴포넌트도 고르지 않았을 때 켜진다. 고른 Actor가 없거나 모두 복제할 수 없으면 빈 폴더만 만들고 문서의 선택을 비운다. 제목은 Actor를 골랐으면 "Duplicate Actors", 폴더만 골랐으면 "Duplicate Folders"다.
- 범위 하나 안에서 Actor를 복제한 뒤 폴더를 만든다. 줄을 다시 만든 뒤 원래 폴더의 고름을 풀고 새 폴더의 줄을 사본의 줄과 함께 고른다. 검색에 빠진 새 폴더는 고르지 않는다. 빈 폴더를 감추고 있어도 새 폴더는 보이고(`OutlinerModel::KeepFolders`), 검색을 지운 뒤에도 펼쳐져 있다. 사본이 없으면 첫 새 폴더로 스크롤한다. 폴더 하나를 고르고 이름 편집을 여는 지금의 길(`RunPendingFolder`)과 따로 둔다.
- 폴더 메뉴에 "Duplicate Hierarchy"를 더한다. 고른 폴더의 하위 폴더와 안의 Actor(부착 자손 포함)를 모두 모아 복제한다. 범위의 제목은 "Duplicate Folders Hierarchy"다. 검색이나 접힘과 관계없이 World와 폴더 트리에서 모은다. 그래서 선택을 먼저 바꾸지 않는다.

**Alt 끌기(DC3).** `LevelViewportGizmo`가 한다.

- 시작 조건: STD440의 누름이고, Tryout이 돌지 않고, 편집 모드의 대상이 없고, 모드의 `EditCommandState(Duplicate)`가 `Skip`이고, `CanRun`이고, `PlanActorDuplicate`가 거부한 것이 없다. 하나라도 아니면 누름을 받지 않는다. 기록의 제목은 "Duplicate and Transform"이다.
- 문턱을 넘은 첫 걸음에서 `DuplicateActors(offset 0, select)`를 이미 열린 Transaction 안에서 부르고, 사본으로 끌기 대상을 다시 모은 뒤 그 걸음을 쓴다. 복제할 목록은 끌기 대상이 아니라 문서의 선택이다. 끌기 대상에는 함께 고른 부착 자식이 없다. 끌기의 중심과 시작 틀은 그대로다.
- 복제한 뒤에는 제자리로 돌아와 놓아도 사본을 남긴다. 실패하면 끌기를 되돌리고 실패 알림을 낸다.
- 끄는 중에 Alt를 새로 누르면 그 걸음을 쓰기 전의 자리에 사본을 하나 남기고 선택은 그대로 둔다. 앞의 기록을 닫고 "Drop Duplicate"를 새로 열어, 그 뒤의 움직임까지 담는다(UE). 처음 움직인 뒤에만 한다. 조건은 시작 조건과 같고, 맞지 않으면 아무 일도 하지 않고 끌기를 이어 간다. 움직이기 전에 누른 Alt는 떼었다가 다시 눌러야 한다. 사본을 만들지 못하면 알림을 내고 끌기를 이어 간다. 마우스가 멈춰 있어도 누른 자리에서 바로 남긴다(UE). viewport에 초점이 있으면 키가 오고, 없으면 다음 움직임에서 본다.
- UE와 다른 점: 모드의 답이 `Process`이면 UE는 Alt 누름을 받아 복제하지 않고 끈다. 여기서는 받지 않고 viewport의 원래 조작에 넘긴다. Alt 끌기가 원래 것을 옮기는 일이 없게 한다.

### 61.7 단계

| 단계 | 내용 |
|---|---|
| DC1 | `WorldCommands::DuplicateActors`, `LevelDuplication`, 알림, 세 패널의 Ctrl+D, 메뉴 |
| DC2 | 폴더 복제, Duplicate Hierarchy |
| DC3 | Alt 끌기와 자리에 남기기 |
| DC4 | 컴포넌트 복제([62장](62-ComponentDuplicate.ko.md)) |

UE는 복제를 편집 모드에 알린다(`ActorsDuplicatedNotify`). 듣는 모드가 아직 없어 넣지 않는다.

### 61.8 시험

| 시험 | 보는 것 |
|---|---|
| `ActorDuplicatePlan_*` | 까닭마다의 거부, 주인과 함께 고른 일부와 일부의 일부, 일부가 prefab이거나 저장하지 않는 것, 같은 Actor 둘, 차례 |
| `WorldCommands_Duplicate*` | 차례, 선택 바꾸기, undo 한 번에 사본과 선택이 함께 돌아옴, redo 뒤 같은 handle, 거부, revision 다름, 처리 중, 중첩된 범위에서 바깥 취소, 고르기 실패(맨 바깥과 중첩), 할당 실패 |
| `LevelDuplication_*` | 켜짐(빈 선택, 컴포넌트, 레벨 스크립트, Tryout), 거부된 것을 빼고 진행, 모두 거부, 까닭마다의 글, 여럿의 글 |
| `LevelDuplicateOffset_*` | 보기 종류 일곱과 viewport 없음 |
| `LevelEditCommands_*` | Duplicate가 지우지 않음, 모드가 `Skip`, `Process`, `Halt`일 때, gizmo를 끄는 동안, Tryout 중 |
| `ActorFolders_Duplicate*` | 빈 폴더, 이름 번호, 부모와 하위 폴더를 함께, 부모만, 부착 자식, 다른 레벨의 사본, 부모가 다른 같은 이름, undo. 폴더 수 상한(65,536)은 Debug에서 폴더를 채우는 데 오래 걸려 시험하지 않는다 |
| `OutlinerFolderActions_Duplicate*` | Actor와 폴더가 기록 하나, 사본의 폴더와 선택, 폴더만, 모두 거부, 실패하면 아무것도 남지 않음 |
| `LevelViewportGizmo_AltDrag*` | 문턱 전에는 아무것도 바뀌지 않고 기록도 없음, 원래 것은 제자리, undo 하나로 사본이 사라지고 redo가 옮긴 자리로 되살림, 제자리로 돌아와도 사본이 남음, 부착 자식을 함께 고름, 회전과 크기 부위와 Ctrl+Alt는 받지 않음, Tryout 중, 컴포넌트를 골랐을 때, 복제 실패와 그 뒤의 쓰기 실패, 끄는 중의 Alt(기록 둘), 움직이기 전의 Alt, capture를 잃음 |
| `LevelViewportMode_AltKeyDropsDuplicate` | 마우스가 멈춰 있을 때의 Alt, 누름 하나에 사본 하나, 되풀이와 Ctrl+Alt는 남기지 않음, 모드에 키가 가지 않음 |
| self-test | Outliner의 Ctrl+D, 주 메뉴 Edit(`MainMenuEdit`)와 문맥 메뉴의 화면, 거부 알림의 화면(`OutlinerDuplicateRefused`), 폴더와 함께 복제한 Outliner(`OutlinerFolderDuplicate`), 검색 중의 Duplicate Hierarchy, Alt 끌기(`LevelViewportAltDrag`) |
| 실제 에디터 | Asset Browser에 초점이 있을 때 Ctrl+D는 에셋만 복제하고 레벨을 바꾸지 않음. 패널마다 명령 목록이 달라 한 패널의 self-test로는 보지 못한다 |

### 61.9 교차 검증에서 바뀐 것

독립 설계, 반례, UE 사실 확인을 따로 받아 코드로 확인했다.

| 초안 | 바뀐 것 |
|---|---|
| Alt 끌기는 옮기기와 돌리기에서 처음 움직일 때 | 5.8의 기본은 새 gizmo다. 옮기기에서만 한다(STD440) |
| 끄는 중의 Alt도 기록 하나 | 새 기록을 연다(UE) |
| 끄는 중의 Alt에 조건이 없음 | 시작 조건과 같은 것을 본다. 컴포넌트를 끄는 중이거나 도는 게임이면 하지 않는다 |
| 함께 복제되는지를 `OutlinerParent`로 봄 | `AppendDuplicateParts`로 본다. 둘은 서로 다른 데이터에서 온다 |
| 지형과 region을 함께 고른 Alt 끌기 | 거르지 않아 늘 실패했다. 같은 함수로 거른다 |
| 고르지 못하면 사본을 남김 | 되돌린다(STD438) |
| 폴더가 같은 사본은 모두 옮김 | 같은 레벨의, 붙어 있지 않은 것만 옮긴다 |
| 주 메뉴의 명령을 등록할 때 초기화 | 창을 아는 때, 메뉴를 채울 때 한다 |
| 복제할 수 없으면 궤도 | viewport의 원래 조작이다. 직교와 Ctrl+Alt는 사각형 선택이다 |
