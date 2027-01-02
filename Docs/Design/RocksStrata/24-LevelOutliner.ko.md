## 24. 레벨 열기·저장과 Outliner(ST9a 상세 설계)

ST9a(09장)의 기준이다. 셸이 편집 World 하나를 갖고 레벨 패키지를 열어 편입하며, 새 기능 모듈 `LevelEditor`의 Outliner 패널이 그 World의 Actor를 트리로 보여 주고 고르기·이름 바꾸기·지우기·부모 바꾸기를 backend 명령으로 한다. 저장은 File 메뉴와 Ctrl+S, 되돌리기는 Edit 메뉴와 Ctrl+Z·Ctrl+Y다. viewport·gizmo는 ST9b·c다. 상태: 개정 13(2026-12-25 — 편집 World의 작업 스레드). 개정 12(2026-12-25 — Actor가 정하는 숨김). 개정 11(2026-12-25 — Actor가 정하는 Outliner 부모). 개정 10(2026-12-20 — 끌기 시작 때 고르지 않은 행 고르기, 놓아 부착한 뒤 새 부모 펼치기·옮긴 항목 보이기 — UE와 같다). 개정 8(2026-12-12 — ST9a 교차검증 반영: 숨은 선택 유지·오른쪽 누름 Select 하나·범위 취소 실패 Error·Mobility 부착 판정·label 필드 이름 상수, 낡은 서술 정정, UE와 같은 주의). 개정 7(2026-12-09 — ST9a5 self-test 세부 12, UiDemo 견본 삭제). 개정 6(ST9a4b 화면 세부). 개정 5(ST9a4 세부 11, 단계 ST9a4a·ST9a4b). 개정 4(ST9a3 세부 10). 개정 3(ST9a2 세부 9와 단계 ST9a2a·ST9a2b, STD62 레벨 여는 쪽은 셸). 개정 2(ST9a1 구현: `EditorLevelSession`·`CheckAttachActor`·세션 `CreateLevel`).

### 24.1 확인한 사실

설계 시점(52092a553) 코드 기준이다.

| 사실 | 근거 | 설계에 주는 영향 |
|---|---|---|
| 편집 World는 `World(allocator, types, WorldDesc{kind = Editor, context, timeStep})` + `Initialize`로 만든다. `OpenLevel(allocator, set, world, asset, failure)`가 레벨 패키지를 열어 편입하고 `LevelOpenResult{level, actors, skipped…, readOnly}`를 준다. `SaveLevel(allocator, set, lock, world, level, asset, failure)`가 저장한다(안전 지점 밖 Busy, 검증 위반 InvalidArgument). `NewLevelAsset(allocator, set, types, path, id)`가 빈 레벨 패키지를 만든다 | `LevelAssetsEditor/LevelEditing.h`, `EditorBackend/Tests/WorldDocumentLevelTests.cpp` 60–135행 | 새 backend 세션이 이 셋을 묶는다 |
| `WorldDocument(allocator, world)`는 `TrackLevels(set)`(Start 전 한 번)로 레벨 패키지 dirty를 기록부에 맡기고 `SaveLevel(level, lock, failure)`로 저장한다. 자동 저장 참여자(`Autosave()`)다 | `EditorBackend/WorldEditing/WorldDocument.h` | 문서가 dirty·저장의 기준이다 |
| 구조 명령 `WorldCommands`: `SpawnActor`·`AddComponent`·`DestroyObjects`·`Attach(child, parent)`·`Detach(child)`. 값·선택·되돌리기는 `EditCommands`: `SetProperty(targets, path, value)`·`Select(SelectionEdit)`·`Undo`·`Redo`·`BeginTransaction`·`EndTransaction`. 명령은 `CommandHeader{document, expectedRevision}`를 받는다 | `WorldCommands.h`, `EditCommands.h`, 18장 | Outliner 동작은 모두 명령으로 한다(18.6절 — 화면과 자동화가 같은 함수) |
| Actor 표시 이름은 EditorOnly 리플렉션 필드 `label`(`ROCKS_PROPERTY(EditorOnly, Name = "label")`, 상한 `Actor::MaxLabelBytes` 256 byte)이다. 비면 Outliner는 타입 도구 이름을 보인다(LP-W2) | `World/Actor.h` 486–498행, LevelPackage 6.1절 | 이름 바꾸기 = `SetProperty(label)` |
| Actor의 부모 Actor는 따로 없다 — 루트 SceneComponent(`Actor::RootComponent`)의 부착 부모(`SceneComponent::Parent`)를 가진 Actor다(UE `AActor::GetAttachParentActor`) | `Actor.h` 271행, `SceneComponent.h` 195행 | Outliner 계층 = 루트 부착 |
| Actor 폴더 필드(UE `FolderPath`)가 없다 | `Actor.h` | 폴더는 후속(24.7절) |
| 셸 File 메뉴는 Exit뿐, Edit 메뉴 Undo·Redo는 늘 꺼짐이다 | `EditorFramework/Private/Shell/ShellContent.cpp` 248–272행 | Save·Undo·Redo를 붙인다 |
| 주 루프는 `while (!primary.NativeWindow().IsCloseRequested())`이고 `Window::ClearCloseRequest`가 있다 | `EditorFrameworkModule.cpp` 116행, `PlatformWindow/Window.h` 232–233행 | 저장 물음이 닫기를 되돌릴 수 있다 |
| Asset Browser 두 번 누르기는 폴더만 연다(에셋 편집기는 ST8d) | `AssetBrowserView.cpp` 608–615행 | 레벨 에셋을 여는 길을 연다 |
| 에셋 세션은 삭제·이름 바꾸기 전에 `AssetPackageCloser::ClosePackage(id, discard)`로 열린 패키지를 닫는다(셸이 건다, 안에서 세션 조작 금지) | `AssetPackageCloser.h`, `EditorAssetSession.h` 154–172행 | 열린 레벨 패키지가 지워질 때 레벨 세션이 닫는다 |
| UiDemo 견본 Outliner(`Programs/UiDemo/Private/Gallery/Outliner/` 약 2.1천 줄 — 폴더·보이기 눈·Item Label·Type 열·검색·정렬·이름 바꾸기·지우기·폴더 만들기·문맥 메뉴) | UiToolkit 26.11절 | 실제 World로 옮기고 견본을 지운다(ST8a6과 같은 방식) |

### 24.2 UE 대응

| UE 5.8 | Rocks | 비고 |
|---|---|---|
| `UEditorEngine` 편집 World·`FEditorFileUtils::LoadMap`·`SaveCurrentLevel` | `EditorLevelSession`(EditorBackend) | 열린 레벨 하나(스트리밍 하위 레벨은 후속) |
| `SSceneOutliner` + `FActorMode`·`FActorHierarchy`(`FindOrCreateParentItem` — 부착 부모 Actor) | `LevelEditor` 모듈 `OutlinerView`·`OutlinerModel` | 계층 = 루트 부착 |
| `FActorTreeItem` 이름 편집 — `FScopedTransaction("Rename Actor")` + `SetActorLabel`(`SceneOutliner/Private/ActorTreeItem.cpp` 279행) | `SetProperty(label)`, 범위 "Rename Actor" | |
| `FActorMode::OnDrop` — "Attach actors"(`GEditor->ParentActors`)·"Detach actors"(`ActorMode.cpp` 846·904행) | `WorldCommands::Attach`·`Detach`를 한 Transaction으로 | 소켓은 후속 |
| 편집기 선택(`USelection`)과 Outliner 선택 동기 | `SelectionSet` ↔ 트리 선택 | 18장 선택 집합 |
| Content Browser 맵 두 번 누르기 → 맵 열기(더러우면 저장 물음 — `FEditorFileUtils::SaveDirtyPackages`) | Asset Browser 두 번 누르기 → 셸 에셋 여는 쪽 → 레벨 세션 | 저장 물음 STD67 |
| 창 닫기 저장 물음(`UEditorEngine::CanCloseEditor` → `SaveDirtyPackages`) | 주 루프 닫기 요청에서 물음 | STD67 |

### 24.3 결정

| ID | 결정 | 버린 안 | 상태 |
|---|---|---|---|
| STD60 | **편집 레벨 세션 `EditorLevelSession`(EditorBackend `WorldEditing/`).** 셸이 하나 소유한다. 레벨을 열면 편집 World(`WorldKind::Editor`)를 만들고 `OpenLevel`로 편입한 뒤 `WorldDocument`(TrackLevels = 에셋 세션 `Packages()`)를 `EditDocuments`에 등록한다. `EditCommands`·`WorldCommands`를 함께 소유해 화면에 빌려 준다. API: `Open(AssetId)`·`Close()`·`Save(failure)`·`IsOpen`·`LevelId`·`LevelPath`·`IsDirty`(레벨 패키지 dirty)·`Document()`·`Commands()`·`StructureCommands()`(멤버 이름이 타입 `WorldCommands`를 가리지 않게)·`Generation()`(열기·닫기마다 오름)·관찰자 `EditorLevelSessionListener::OnLevelChanged`. 한 번에 레벨 하나다(다른 레벨을 열면 앞 것을 닫는다). 저장 잠금은 에셋 세션 쓰기 구간이다. EditorTests가 창 없이 시험한다 | 셸 안 private 묶음(시험이 어렵다), 레벨 여러 개 동시(스트리밍 — 후속) | 확정(권장안) |
| STD61 | **열린 레벨 패키지 닫기.** 레벨 세션이 `AssetPackageCloser`를 겸한다(셸이 세션에 건다 — 에셋 문서 닫기가 생기면 셸 closer가 둘을 나눈다): 닫는 id가 열린 레벨이면 dirty·discard 거짓은 Busy(삭제 거부 — 22장 열린 패키지 규칙), 아니면 레벨을 닫는다(문서 → World 순, 관찰자 알림). 다른 id는 집합 상태로 닫는다(지금 셸 동작과 같다) | 열린 레벨 삭제를 막기만 함 | 확정(권장안) |
| STD62 | **에셋 여는 쪽 등록부 `AssetOpenRegistry`(EditorFramework 공개, `EditorShell::AssetOpeners()`).** (33장 STD146이 종류 등록부 `AssetKindRegistry`·`EditorShell::AssetKinds()`로 대체했다 — ST8d1, 2026-12-12.) 기능 모듈이 대표 에셋 타입(`TypeId` — 색인 항목 `type`)마다 여는 함수 `Delegate<Result<void>(AssetId)>`를 등록한다(토큰). Asset Browser 두 번 누르기는 폴더면 그 폴더, 에셋이면 그 타입의 여는 함수를 부른다(없으면 Info "no editor" — ST8d 종류별 동작의 최소판, UE `UAssetDefinition::OpenAssets`). `LevelAsset`은 셸(`ShellLevels`)이 등록한다(개정 3 — 레벨 세션을 셸이 소유하므로 레벨 열기는 셸 일이다, UE `UEditorEngine` 맵 열기. LevelEditor 모듈은 Outliner만 둔다) | Asset Browser가 레벨 세션을 직접 앎(모듈 방향 위반 — 기능 모듈끼리 의존) | 확정(권장안) |
| STD63 | **Outliner = 새 기능 모듈 `Engine/Source/Editor/LevelEditor`.** 패널 id `Outliner`, 기본 배치는(20.9절 STD157로 바뀜 — 지금은 독 영역 오른쪽 가장자리) 주 영역(Tool Parts) 오른쪽(`DockSide::Right`, 몫 0.22 — UE 기본 오른쪽 위). 기본 배치가 바뀌므로 셸 배치 판을 올린다(20장 STD32). 레벨이 없으면 안내 글 "No level is open"이다. 견본처럼 위 줄(검색 상자), 열 머리(Item Label·Type — 보이기 눈은 viewport 뒤), 트리, 바닥 줄(`{Count} actors` · 고르면 `({Selected} selected)`)이다 | Strata 셸에 고정 패널(확장 아님) | 확정(권장안) |
| STD64 | **모델은 레벨 세션 세대·문서 revision이 바뀌면 통째로 다시 만든다.** 항목 키는 Actor `entityGuid`의 해시(UE 항목 id = 객체 — 다시 만들어도 펼침·선택·스크롤이 이어진다, 22장 키 되찾기와 같다). 자식은 루트 부착 자식 Actor, 정렬은 Item Label 이름 순 오름(대소문자 무시, 숫자는 값, `_`는 건너뜀 — Localization 5.11절 "이름 순서", 열 머리로 Label·Type 오름·내림). 검색은 label 부분 일치(대소문자 무시) — 맞는 항목의 조상은 보인다(UE 텍스트 필터). 다시 만들기는 문서 revision 관찰(`DocumentListener`)과 레벨 바뀜 알림에서 한 번 미뤄 배치 앞에 한다(같은 프레임 여러 변경을 합친다) | 변경마다 부분 갱신(변경 통지가 구조·값을 다 주지 않는다 — 후속 측정 뒤) | 확정(권장안) |
| STD65 | **고르기는 문서 선택 집합과 같다.** 트리 선택이 바뀌면 `EditCommands::Select(Replace, 고른 Actor들)`(18장 — 선택도 되돌린다, UE 선택 Transaction과 같다), 선택 집합 관찰(`SelectionListener`)이 트리를 맞춘다(되부름 막는 표지). 명령이 거부되면 트리를 집합으로 되돌린다(Warning) | 트리 선택만(viewport·Inspector와 어긋남) | 확정(권장안) |
| STD66 | **동작.** 이름 바꾸기(F2·문맥 메뉴 — 줄 이름 편집, 확정하면 `BeginTransaction("Rename Actor")` + `SetProperty(label)` + `End` — 빈 이름·`MaxLabelBytes` 넘음은 편집 중 오류 글, UE `FActorEditorUtils::ValidateActorLabel`(`ActorEditorUtils.cpp` 130행 — UE 문구는 "Actor names cannot be empty"·"Names must be less than {0} characters long.")), 지우기(Delete·메뉴 — 고른 Actor를 `DestroyObjects` 한 번), 부모 바꾸기(행 끌기 — Actor 행에 놓으면 `Attach actors` 범위 안 child마다 `Attach(child 루트, parent 루트)`, 빈 자리면 `Detach actors` 범위 안 `Detach` — 자기·자손·루트 없음·같은 부모는 거부 표시, 끌기 장식 "N actors"), 문맥 메뉴(Rename·Delete·구분선·Undo·Redo). 모든 동작은 문서 revision을 `expectedRevision`으로 보낸다(그 사이 바뀌면 Conflict — 다시 만들기 뒤 사용자가 다시 한다) | 화면이 World를 직접 바꿈(18장 위반) | 확정(권장안) |
| STD67 | **저장·되돌리기·물음.** File 메뉴 "Save Current Level"(Ctrl+S, 레벨이 없거나 읽기 전용이면 꺼짐 — 깨끗해도 켜져 있고 파일을 다시 쓴다, 세부 9) → `EditorLevelSession::Save`(실패는 오류 대화상자 — 진단 코드 이름). Edit 메뉴 Undo·Redo(Ctrl+Z·Ctrl+Y)는 레벨 문서 `EditCommands::Undo`·`Redo`(레벨 없으면 꺼짐 — 메뉴 글은 다음 기록 이름 "Undo Rename Actor"). Asset Browser 안 초점의 Ctrl+Z는 지금처럼 에셋 조작 기록이다(초점 요소가 먼저 받는다). 창 제목은 `Rocks Strata - <레벨 이름>`이고 dirty면 끝에 `*`다. dirty인 레벨에서 다른 레벨을 열거나 창을 닫으면 "Save changes to '<레벨>'?" Save·Don't Save·Cancel 물음이다(UE `SaveDirtyPackages`). 닫기는 `ClearCloseRequest`로 되돌린 뒤 물음 결과로 다시 요청한다 | 물음 없이 닫기(자동 저장만 믿음) | 확정(권장안) |
| STD68 | **새 레벨은 Asset Browser 빈 자리 메뉴 "New Level"**(UE Content Browser Add → Level): 지금 `/Game` 폴더에 `NewLevel`(겹치면 `NewLevel1`… — 복제 이름 규칙)로 `NewLevelAsset`을 만들고 이름 편집을 시작한다. 에셋 조작 기록에 새 단계 `Create`(되돌리기 = 휴지통, 다시 하기 = 되살리기 — Import 단계와 같은 처리)를 더한다 | File > New Level(저장 안 한 무제 레벨 — 경로를 나중에 묻는다, 파일 대화상자·asset picker가 필요). File › New Level은 38장 STD206(경로를 먼저 묻는 길)으로 더한다 | 확정(권장안) |
| STD69 | **UiDemo 견본 Outliner는 옮긴 뒤 지운다**(ST8a6과 같은 방식 — UI 세션에 알리고 갤러리 탭·배치 판·self-test 검사를 정리). 견본의 폴더·보이기 눈은 Strata에서 후속이다(24.7절) | 견본을 남김(같은 기능 두 벌) | 확정(권장안) |
| STD70 | **self-test.** self-test 프로젝트(23장 STD58)에서 `/Game/Maps/SelfTestLevel`을 만들고(STD68 경로) 열어 `WorldCommands::SpawnActor` 둘(빈 `Actor`, 열린 레벨) + 각각 `AddComponent`(SceneComponent — 루트가 된다, 17장 개정 20) → Outliner 행 둘, `Attach` → 자식 행, 이름 바꾸기 확정 → label, 고르기 ↔ 선택 집합, Delete → 행 하나, Undo → 둘, 저장 → 깨끗, 닫고 다시 열기 → 같은 label·부착이다. 사용자 프로젝트면 건너뛴다(STD58과 같다) | 검사 없음 | 확정(권장안) |

### 24.4 구조

- EditorBackend `WorldEditing/EditorLevelSession.h`(STD60·STD61), `EditorLevelSessionListener.h`.
  - 설정 `EditorLevelSessionConfig{assets(EditorAssetSession*), types(TypeRegistry*), worldContext}`.
  - `Open(AssetId)`: 열린 레벨이 있으면 먼저 닫는다(dirty면 Busy — 물음은 셸 몫, `Close(discard)`로 버린 뒤 부른다). World 만들기 → `OpenLevel` → `WorldDocument` + `TrackLevels` + `Start` → `EditDocuments` 등록 → 세대 오름 → 관찰자. 실패하면 만든 것을 거꾸로 정리하고 오류(진단은 failure).
  - `Close(discard)`: dirty·discard 거짓이면 Busy. 문서 등록 해제 → 문서 → World → 집합에서 레벨 패키지 닫기(`EditorPackageSet::Close` — 버리기면 버림) → 세대 오름 → 관찰자.
  - `Save(failure)`: 쓰기 구간 → `WorldDocument::SaveLevel`.
  - `ClosePackage(id, discard)`(AssetPackageCloser).
- EditorFramework
  - 공개 `Shell/AssetOpenRegistry.h`(STD62)와 `EditorShell::AssetOpeners()` — ST8d1이 지우고 33장 `AssetKindRegistry`·`EditorShell::AssetKinds()`로 대체했다.
  - private `Shell/ShellLevels`(레벨 세션 소유, 창 제목 갱신, 저장 물음, 메뉴 Save·Undo·Redo 연결), `PanelServices::levels`(레벨 세션 포인터 — 패널이 빌린다).
- LevelEditor 모듈(새 — `Engine/Source/Editor/LevelEditor`, 그룹 Editor, 기능 모듈 목록 `StrataFeatureModules`에 더함)
  - `LevelEditorModule.cpp`(패널 확장·self-check — 레벨 여는 쪽은 셸 `ShellLevels`가 등록한다, STD62 개정 3).
  - `Outliner/OutlinerModel`(STD64 — World에서 항목·자식·정렬·거르기), `OutlinerRow`·`OutlinerRowSource`(트리 줄 — 견본 이전), `OutlinerView`(본체 — 위 줄·열 머리·트리·바닥 줄, 키·문맥 메뉴·끌기), `OutlinerDragOperation`(끄는 Actor들 — 장식 "N actors". 다른 패널도 받으므로 EditorFramework 공개 `DragDrop/`에 둔다).
- AssetBrowser: 두 번 누르기 → 종류 등록부의 여는 함수(33장 — 처음은 `AssetOpeners()`), New Level은 Add 메뉴·`AssetCreator`(33장 ST8d4c — 처음 STD68은 빈 자리 문맥 메뉴), 세션 `CreateLevel`(EditorBackend — 단계 Create).

### 24.5 세부

1. **Outliner 항목.** 열린 레벨(`World::ForEachActor` 중 `Actor::GetLevel() == 세션 level`)의 파괴 대기 아닌 Actor다. 부모 = `Actor::OutlinerParent`가 주는 Actor, 없으면 루트 부착 부모의 소유 Actor(같은 레벨 안이 아니면 뿌리 — 세부 13). 순환은 없다(부착 규칙). 표시: label(비면 타입 도구 이름 — 기울임 없음), Type 열 = 타입 표시 이름(`TypeRegistry` — 없으면 도구 이름).
2. **키 되찾기.** 다시 만들 때 펼침(키 집합)·선택(선택 집합이 기준)·스크롤 위치를 유지한다. 새로 생긴 Actor가 명령 결과(`created`)면 보이게 한다(UE 새 항목 스크롤).
3. **이름 검사.** 빈 이름 "The name cannot be empty", 256 byte 넘음 "The name is too long". 같은 이름은 허용한다(UE label은 유일하지 않다 — 생성 명령만 겹치지 않게 짓는다).
4. **끌기 판정.** 끄는 Actor들(고른 것 — 누른 행이 선택에 없으면 끌기 시작 때 그것만 고른다), 놓을 곳 Actor 행: 대상이 끄는 것 자신·그 자손이거나 루트 SceneComponent가 없으면 거부(장식 금지 표시 — 이유 글 "Cannot attach to itself"·"Cannot attach to a child"·"The actor has no root component"), 이미 그 부모면 거부("Already attached"). 빈 자리: 끄는 것 중 부착된 것이 있을 때만 받는다("Detach"). 판정은 `CheckAttachActor`·`CheckDetachActor`(EditorBackend `WorldEditing/ActorAttachCheck.h` — 결과 `ActorAttachCheck{Allowed, NotActor, Self, Descendant, NoRootComponent, AlreadyAttached, NotAttached}`, World를 바꾸지 않는 순수 조회 — 시험한다)와 부모 Actor 조회 `AttachParentActor`다.
5. **메뉴 켜짐.** Save Current Level: 열림·읽기 전용 아님(dirty는 보지 않는다, 세부 9). Undo·Redo: 열림·기록 있음. Rename: 고른 것 하나. Delete: 하나 이상.
6. **저장 물음 흐름.** `ShellLevels::ConfirmDiscard(then)`: 깨끗하면 바로 then. dirty면 모달 대화상자(Save·Don't Save·Cancel). Save → `Save` 성공이면 then, 실패면 오류 대화상자 후 멈춤. Don't Save → `Close(true)` 뒤 then. Cancel → 멈춤. 창 닫기는 then = 닫기 표지를 켜고 `RequestClose`(두 번째 닫기 요청은 묻지 않는다).
7. **self-test(STD70)** 는 LevelEditor 모듈 self-check가 `scratchProject`일 때 한다. Outliner 행 확인은 모델과 트리 보이는 줄(배치 뒤)로 본다.
8. **ST9a1 구현 세부.**
   - `Open`: 열린 레벨과 같은 id면 아무것도 하지 않는다. 실패하면 호출 전에 열려 있던 패키지 목록으로 `EditorPackageSet::DiscardOpened`를 불러 이 호출이 연 레벨·의존 패키지를 닫는다(닫기 실패는 Warning). 읽기 전용으로 열리면(`LevelOpenResult::readOnly`) 건너뛴 수와 함께 Warning이다.
   - `Close`·closer: 문서 끌기 취소(`EditCommands::CancelDocumentDrags`) → 문서 표 해제 → 문서 → World → 집합 `Close`(저장하지 않은 편집은 버린다). `Close`의 패키지 닫기 실패는 Warning(레벨은 닫힌다), closer는 그 오류를 돌려준다(성공하면 id가 집합에 없다는 계약). 다른 id는 dirty·버리기 아님 Busy, 그 밖은 집합 `Close`다. 소멸자는 열린 레벨을 버리고 닫는다(dirty면 Warning, 관찰자는 부르지 않는다).
   - `CreateLevel(path, report)`(`EditorAssetSession`): `/Game` 아래만, 경로가 차 있으면 복제 이름 규칙(`DuplicateNameSequence`)의 첫 빈 경로, `NewLevelAsset` → 저장 → 집합에서 닫기(복제 사본과 같다 — 여는 쪽이 `OpenLevel`로 연다). 저장이 실패하면 만든 새 패키지를 닫는다. 단계는 `AssetOperationKind::Create`(before = after = 만든 경로)이고 `CreatesPackage`에 든다(되돌리기 휴지통·다시 하기 되살리기 — 복제와 같은 갈래, 로그 이름 "create", Asset Browser 메뉴 글 "Create" — `Undo Create 'NewLevel'`). 세션은 설정의 `types`를 쥔다(새 레벨 본문 인코딩).
   - 저장 잠금: `LevelEditing::SaveLevel`·`WorldDocument::SaveLevel`이 `const AssetDatabaseLock&`를 받는다(쓰기 구간 `AssetWriteScope::Lock()`이 const다 — 집합 `Save`와 같다).
9. **ST9a2 구현 세부.**
   - 창 호스트 보강(UI 툴킷 33장 개정 6 33.15절): `UiWindowSet::SetTitle(window, text)`(제목 막대 레이블을 새로 만들고 OS 제목은 다음 Step이 푼다)와 `UiWindowSet::SetCloseGuard(Delegate<bool()>)`(Run이 주 창 닫기 요청을 보면 묻는다 — 거짓이면 요청을 지우고 계속 돈다, UE `SWindow::SetRequestDestroyWindowOverride` — `FMainFrameHandler::CloseRootWindowOverride`).
   - `AssetOpenRegistry`(EditorFramework 공개 `Shell/AssetOpenRegistry.h`, 토큰 `AssetOpenToken.h`): `Register(TypeId, AssetOpener, lease)` — 같은 타입 AlreadyExists, `Find`·`Open(type, id)`(없으면 NotFound). `EditorShell::AssetOpeners()`(셸 모듈 수명)와 `PanelContext::openers`(패널이 빌린다). (ST8d1이 파일을 지우고 `AssetKindRegistry`로 대체했다 — 개정 8.)
   - `ShellLevels`(private): `EditorLevelSession`을 소유하고(설정 = 셸 에셋 세션·타입 Registry) 에셋 세션 closer로 건다. `LevelAsset` 여는 쪽을 등록한다 — 열기는 `ConfirmDiscard` 뒤 `Close(true)`(물음에서 버리기를 골랐을 때)·`Open`이고 실패는 오류 대화상자("The level could not be opened" + 진단 코드 이름). 창 제목은 프레임마다(백그라운드 갱신) `Rocks Strata - <이름>`·dirty면 `*`로 맞춘다(바뀔 때만 SetTitle). `PanelServices::levels`·`PanelContext::levels`로 패널에 레벨 세션을 빌려 준다.
   - 물음 대화상자는 `CustomDialog` 단추 셋(Save — primary·Confirm, Don't Save, Cancel — Cancel 역할)이고 제목 "Save Changes", 본문 "Save changes to '<이름>'?"이다. 2027-01-03부터 이 작은 물음은 읽기 전용 레벨(Save가 꺼진다)에만 쓴다. 저장할 수 있는 레벨은 Save Content 창(33.10절 5)에 맨 앞 행으로 나온다. 레벨 열기는 dirty 에셋도 함께 내고, 새 레벨은 레벨만 낸다(UE FileHelpers.cpp 3115행, LevelEditorActions.cpp 364행). 저장 실패는 `MessageDialog`(Error·Ok) "The level could not be saved" + 진단 코드 이름이다. 물음이 열린 동안 다시 묻지 않는다(두 번째 요청은 무시 — Info).
   - 창 닫기: close guard가 `ShellLevels::RequestExit`를 부른다(ST8d2c부터 `ShellExitPrompts::RequestExit` — 레벨·에셋 저장 물음 사슬) — 깨끗하거나 이미 확인했으면 참(닫는다), 아니면 물음을 열고 거짓. 물음이 Save 성공·Don't Save면 확인 표지를 켜고 `RequestClose`를 다시 부른다.
   - 메뉴: File "Save Current Level"(Ctrl+S, 켜짐 = 열림·읽기 전용 아님. dirty를 보지 않는 까닭: 저장 안내가 "빠진 에셋이 돌아온 뒤 레벨을 다시 저장하라"고 하는데 그때 레벨은 깨끗하다. UE도 명령의 켜짐(`CanSaveWorld`)에서 dirty를 보지 않지만 `FEditorFileUtils::SaveCurrentLevel`은 깨끗한 패키지를 쓰지 않는다. 우리는 그 안내가 통하도록 깨끗해도 쓴다. 창 제목의 `*`와 닫기 물음은 dirty를 본다) · 구분선 · Exit. Edit "Undo"·"Redo"(Ctrl+Z·Ctrl+Y, 켜짐 = 열림·기록부 `CanUndo`·`CanRedo`, 글은 `TransactionHistory::NextUndoTitle`이 있으면 "Undo <제목>"). 메뉴 가속키는 창 단위 명령이라 초점 경로(Asset Browser 등)가 먼저 받는다.
   - Asset Browser(ST9a2b): 두 번 누르기 — 폴더는 그 폴더, 에셋은 `openers->Open(type, id)`(NotFound면 Info "No editor is registered for '<타입>'", 그 밖 실패는 여는 쪽이 알린다). 빈 자리·폴더 문맥 메뉴 "New Level"(`/Game` 아래 쓸 수 있는 폴더 — 켜짐 규칙은 Import와 같다) → 흐름 `AssetBrowserActions::CreateLevel`(종류 `CreateLevel`) → 세션 `CreateLevel(<폴더>/NewLevel)` → 고르고 이름 편집 시작(복제와 같은 보이기 대기).
   - self-test: 셸 self-test가 레벨 없는 메뉴 상태(Save·Undo·Redo 꺼짐)와 제목 `Rocks Strata`를 본다. 레벨 열기·물음 흐름은 ST9a5 self-test(STD70)가 본다.

10. **ST9a3 구현 세부.**
   - 모델 `OutlinerModel`(LevelEditor private `Outliner/`): `Rebuild(world, level)`이 `ForEachActor` 중 파괴 대기 아니고 `GetLevel() == level`인 Actor를 항목으로 모은다(label·타입 이름 `toolName`, 없으면 `name`·Spawn 순번). 키 = `HashCombine(MixHash(guid.high), MixHash(guid.low))`(guid가 비면 handle 해시)에서 0·이미 쓴 키를 비킨 값, 부모 = `AttachParentActor`가 같은 레벨 항목일 때만. 뿌리·자식 목록은 거르기·정렬을 할 때마다 다시 만든다(같은 값은 Spawn 순번 오름 — 방향과 무관). 바닥 줄 수 `CountActors{total, shown}`.
   - 본체 `OutlinerView`: 위 줄 검색 상자("Search..."), 열 머리 Item Label(늘어남)·Type(고정 120), 트리(행 22, 여러 개 고르기, 계층 선), 바닥 줄(UE `ActorBrowsingMode` 문구 — "{Count} actors"·"({Selected} selected)"·"No matching actors ({Total} total)"·"Showing {Shown} of {Total} actors"). 레벨이 없으면 위 묶음을 접고 가운데 안내 글이다.
   - 다시 만들기: `EditorWorldSourceListener::OnWorldChanged`(문서 다시 구독 — 앞 문서의 구독은 `OnWorldReleasing`에서 푼다, 54장 STD370)와 `DocumentListener::OnRevisionChanged`가 마커를 켜고 프레임 타이머 하나를 건다(같은 프레임 여러 변경을 합친다). 화면 트리에 붙지 않았으면(탭 숨김) 바로 다시 만든다. 레벨이 바뀌면 모두 펼치고 선택·스크롤을 비우며, 검색 중이면 모두 펼친다. 키가 안정이라 그 밖의 펼침·선택은 트리가 잇는다.
   - 셸 수명: 패널 내용은 독 영역이 쥐므로 `ShellLevels`를 독 영역(`BuildShellContent`)보다 먼저 만들어 나중에 부순다(Outliner가 소멸자에서 구독을 푼다). 셸 배치 판 4(STD32 — Outliner 기본 배치).
   - self-check: 레벨이 없으면 안내 글만 보이고 항목이 없는지, 모델 뿌리가 모두 트리에 있는지, 바닥 줄 전체 수가 항목 수와 같은지(레벨 열린 검사는 ST9a5 STD70).

11. **ST9a4 구현 세부.**
   - 공용 끌기 부품(EditorFramework 공개 `DragDrop/` — Asset Browser가 먼저 만든 것을 옮긴다, 같은 것 두 벌 금지): `EditorDragOperation`(장식 글자 + 판정 아이콘 — 받음 확인·거부 금지·없음, UE `FDecoratedDragDropOp`. 끄는 내용은 파생이 쥔다 — `AssetDragOperation`은 에셋과 경로, `OutlinerDragOperation`은 Actor handle)과 `EditorDropHint`(놓을 곳 행의 활성·거부 표시 — 테마 "DropTarget").
   - 흐름 `OutlinerActions`(LevelEditor private, 창 없음 — EditorTests): 대상 `OutlinerEditTarget{allocator, world, document, commands, structure}`(레벨 세션에서 만든다). `ValidateLabel(text)` → `OutlinerLabelIssue{None, Empty, TooLong}`(앞뒤 공백을 자른 뒤 — UE `FActorEditorUtils::ValidateActorLabel`(`ActorEditorUtils.cpp` 130행 — UE 문구는 "Actor names cannot be empty"·"Names must be less than {0} characters long.")·`FText::TrimPrecedingAndTrailing`). `Rename(actor, text)`: 자른 이름이 지금 label과 같으면 아무것도 하지 않는다(성공), 아니면 `BeginTransaction("Rename Actor")` → `SetProperty(label)` → `EndTransaction`(실패면 `CancelTransaction`). `Delete(actors)` = `DestroyObjects` 한 번. `Select(actors)` = `Select(Replace)`. `CheckAttach(dragged, target)`: 끄는 것마다 `CheckAttachActor`의 첫 거부(모두 Allowed면 Allowed). `CheckDetach(dragged)`: 하나라도 붙어 있으면 Allowed, 아니면 NotAttached. `Attach(dragged, target)`·`Detach(dragged)`: 범위 "Attach actors"·"Detach actors" 안에서 child 루트마다 `Attach(child 루트, target 루트)`(월드 위치 유지 — UE `ParentActors`)·붙은 것만 `Detach`. 명령마다 앞 결과의 revision을 다음 `expectedRevision`으로 잇는다(첫 명령은 동작 시점의 문서 revision이다 — UE도 동작 시점 값에 쓴다, 24.7절 주의). 중간 실패는 범위를 취소하고, 취소가 안 되면(진행 중 끌기·적용 중 — Busy) Error 뒤 범위를 닫는다(앞 대상의 바뀜은 남는다 — 개정 8).
   - label 편집: Actor `label` 필드(EditorOnly)에 `Edit`·Category "Actor"를 단다(편집 명령이 쓰려면 편집 가능 필드여야 한다 — 없으면 NotEditable). `MaxLabelBytes` 상한은 `WorldDocument::CheckEdit`이 모든 편집 경로(Outliner·Inspector·자동화)에 건다 — 최상위 `label` 경로에 상한을 넘는 문자열은 InvalidArgument(명령은 Rejected·DocumentRule).
   - 화면(ST9a4b): 행 이름은 `InlineEditableText`(고른 행 하나를 다시 누름·F2·메뉴 Rename — 편집 중 오류 글 "The name cannot be empty"·"The name is too long"), 확정은 Enter·초점 잃음(취소는 Esc — 바꾸지 않는다). 트리 선택이 바뀌면(사용자 — 알림 까닭 Pointer·Navigation·Key) `Select`(되부름 막는 표지). 까닭 Direct(프로그램 선택과 다시 채움 정리 — 접기·검색으로 숨은 행을 트리 선택에서 뺌, UiToolkit 26.10절 `SelectionCause`, UE `SSceneOutliner`가 `ESelectInfo::Direct`를 무시하는 것과 같다)는 문서 선택을 바꾸지 않고, 펼치면 트리가 문서 선택을 다시 보인다. 오른쪽 누름 고르기는 `SelectOnlyRow`로 Select 기록 하나다(개정 8), 선택 집합 관찰이 트리를 맞추고 다시 만들기 뒤에도 집합으로 맞춘다. 끌기는 고른 Actor들이다. 누른 행이 선택에 없으면 끌기 시작 때 그 행만 고른다(`SelectOnlyRow` — UE `STableRow::OnMouseButtonDown`은 누르는 순간 고르지 않은 행을 고른다, 그래서 놓은 뒤에도 선택이 남는다, 개정 10). 장식 "{Count} actors"·하나면 그 이름, 행에 놓으면 `CheckAttach`·`Attach`, 트리 빈 자리면 `CheckDetach`·`Detach`. 판정 글은 장식 글자 자리에 보인다(UE `FActorMode::ValidateDrop` — 5.8 `ActorMode.cpp` 520–590·700–740행): 붙일 수 있으면 대상 Actor 이름, 거부는 이유("Cannot attach to itself"·"Cannot attach to a child"·"The actor has no root component"·"Already attached" — 여럿을 끌면 "<대상 이름>. <이유>", UE "DropOntoText"), 빈 자리는 "Move to root", 뗄 것이 없으면 "<첫 Actor 이름> is already assigned to root". 판정은 놓을 때 다시 한다. 행에 놓아 부착에 성공하면 다시 만든 뒤 새 부모를 펼치고(UE `SSceneOutliner` Moved 처리 — 5.8 `SSceneOutliner.cpp` 935–957행 `SetItemExpansion(Parent, true)`, 검색으로 걸러진 부모는 건너뜀) 옮긴 첫 Actor 행이 보이게 굴린다(개정 10). 문맥 메뉴(트리 행·빈 자리 오른쪽 버튼 — 고르지 않은 행이면 그것만 고른다): Rename·Delete·구분선·Undo·Redo(레벨 문서 기록부 `session.Commands().Undo·Redo` — 글은 셸 메뉴와 같은 "Undo <제목>", 할 것이 없으면 흐림). 메뉴 Rename은 메뉴가 닫혀 초점이 돌아온 다음 프레임에 편집을 연다(다시 만들기와 같은 프레임 타이머). 키: F2 이름 바꾸기, Delete 지우기. 이름 확정이 실패하면(Conflict·거부) Warning을 남기고 다시 만들어 행을 모델 이름으로 되돌린다. 선택 명령이 거부되면 Warning과 함께 트리를 집합으로 되돌린다. 트리에 보이지 않는 선택(접힌 부모 아래·검색 밖)은 트리에 표시하지 않는다(트리 선택이 바뀌면 문서 선택은 트리 선택으로 바뀐다 — UE와 같다).
12. **ST9a5 구현 세부.**
   - self-test `OutlinerView::CheckLevelFlow`(LevelEditor private `Outliner/OutlinerViewSelfTest.cpp`): 패널 self-check가 `scratchProject`일 때 부른다(아니면 Info 로그 뒤 건너뜀). 레벨 없는 상태에서 시작해 `EditorAssetSession::CreateLevel` → 세션 `Open` → 빈 목록 → Spawn 둘 → `OutlinerActions::Attach`·부모 펼침 → `CommitRename`(Enter) → 트리 고르기 → 문서 선택, 문서 선택 → 트리 → `DeleteSelection` → `Step(true)`(메뉴 Undo 경로) → 저장 → 닫기·다시 열기(label로 찾아 부착 확인) → 닫기(셸 self-test가 레벨 없는 상태를 다시 본다). 레벨 모듈은 `LevelEditorModule`이 패널에 `EditorAssetSession`을 넘긴다.
   - Actor 형식: 셸 World 형식 등록에는 WorldIntegration 형식(`StaticMeshActor` 등)이 없다 — 형식을 늘리지 않고 빈 `Actor` + SceneComponent로 루트를 둔다(UE 에디터에서 빈 Actor에 Component를 더하면 루트가 되는 것과 같다 — 17장 17.11절 c3 개정 20 `RootRecord`). Spawn은 `SpawnParams::level = 세션 Level()`이다(null이면 영구 Level이라 Outliner에 없다).
   - UiDemo 견본 삭제: `Programs/UiDemo/Private/Gallery/Outliner/`·`SampleNames`·`Content/Icons/UiDemo/Outliner/`, 갤러리 탭·접근자·행 불투명도 상수, self-test 190–193·204·255·283(UiToolkit 16.8절·26.11절 기록). Layout 탭의 "Outliner" 자리 표시는 도킹 견본이라 남는다.

13. **Actor가 정하는 부모(개정 11 — UE `AActor::GetSceneOutlinerParent`).** 부착하지 않았지만 다른 Actor의 일부인 Actor가 그 아래에 보이게 한다. 처음 쓰는 곳은 지형의 region이다([Terrain 9.8.5절](../Terrain/09-Regions.ko.md)).
   - World: `virtual ObjectHandle Actor::OutlinerParent() const noexcept`(에디터 데이터 빌드). 기본은 null이고, null이면 부착 부모를 쓴다. 읽는 쪽은 `OutlinerActions::ParentActor(world, actor)` 하나다. 준 Actor가 이미 없으면 부착 부모를 쓴다.
   - 쓰는 곳: 모델의 계층, 자식 고르기(Select 메뉴와 Outliner 메뉴 — UE도 트리의 자식을 고른다).
   - 끌기: 그 부모에 놓으면 이미 붙어 있는 것처럼 거절한다(`AlreadyAttached`). 빈 자리에 놓으면 부착이 없으므로 거절하고 까닭은 "{Name} always stays under {Parent}"다. UE는 둘 다 받고 아무 일도 하지 않는다. 다른 Actor에 붙이는 것은 보통 규칙이고, 붙여도 Outliner의 자리는 그대로다(UE).
   - 두 Actor가 서로를 부모로 두면(지형을 자기 region에 부착) 트리에 뿌리가 없어진다. 그때는 `OutlinerParent`를 준 쪽이 부착 부모로 돌아간다. UE에는 이 처리가 없다. 고리는 모델만 푼다. 자식 고르기와 놓기의 판정은 이 드문 경우에 `OutlinerParent`를 그대로 따른다.
   - Actor 폴더(46.5절)와 함께: Actor가 정한 부모도 부착 부모처럼 폴더보다 먼저다. 그런 Actor를 폴더나 맨 위로 옮겨도 보이는 자리가 그대로이므로, 붙어 있지 않으면 놓기를 거절하고 "always stays under"로 알린다. UE는 받고 폴더 값만 바꾼다.
   - 시험: 부모가 트리에 보임, null이면 부착 부모, 부모가 다른 레벨이거나 지워졌으면 뿌리, 고리, 자식 고르기, 놓기의 거절.
14. **보이지 않는 Actor(개정 12 — UE `AActor::IsListedInSceneOutliner`).** 사용자가 놓지 않은 Actor는 Outliner에 나오지 않고 어떤 길로도 선택되지 않는다. 앞에서는 WorldSettings 형만 검사했다.
   - World: `virtual bool Actor::IsListedInOutliner() const noexcept`(에디터 데이터 빌드, 기본 참). `WorldSettings`와 지형의 grass Actor([Terrain 6.8.4절](../Terrain/06-Grass.ko.md))가 거짓이다.
   - 판정은 `EditorBackend`의 `IsListedInEditor(world, object)` 하나다. Component는 소유 Actor를 따른다. 쓰는 곳: `OutlinerActions::IsHiddenActor`(행, 선택 명령, 부착 후보), `WorldDocument::IsSelectable`, Inspector의 객체 후보.
   - 삭제와 만들기의 거부 문구는 WorldSettings의 것이라 `IsWorldSettingsActor`를 그대로 쓴다. 다른 보이지 않는 Actor는 선택되지 않으므로 편집 명령이 닿지 않는다.
   - 시험: 행 없음, Select All 제외, 선택 관문, Component의 판정, 빈 handle.
   - Actor 하나만 빼기(개정 16): 클래스가 아니라 놓인 방법 때문에 빠지는 Actor가 있다. 식생으로 놓은 Actor는 사용자의 클래스다([Foliage 9.9절](../Foliage/09-Fl2Details.ko.md)). `Actor::SetListedInOutliner(bool)`이 기본 답을 바꾼다. 클래스가 함수를 재정의했으면 그 답이 먼저다. 저장, 복제, 되돌리기에 들지 않으므로 주인이 Actor가 생길 때마다 다시 부른다. 주인(플러그인)이 없으면 보통 Actor로 보인다. UE의 `bListedInSceneOutliner`는 저장하는 값이라 이 성질이 없다.
   - 바뀜 알림: 값이 바뀌면 `World::OutlinerListRevision()`이 오른다. 편집 World를 한 프레임 돌린 레벨 세션이 `WorldDocument::SyncActorList()`로 견주어, 바뀌었으면 빠진 Actor와 그 Component를 선택에서 기록 없이 빼고 `DocumentListener::OnActorListChanged`로 알린다. Outliner는 다음 프레임에 다시 만든다. 도는 게임의 World에서는 구조가 바뀔 때 다시 만들므로 따로 듣지 않는다.

15. **편집 World의 작업 스레드(개정 13).** `ShellLevels`가 `WorkerScheduler` 하나를 만들어 `EditorLevelSessionConfig::scheduler`로 넘긴다. GC 마킹, navmesh, 지형 grass 배치가 쓴다. 수는 게임 World와 같다(논리 프로세서 − 1, 많아도 `EngineConfig::MaxAutoGcWorkers`). 시작하지 못하면 Warning을 남기고 UI 스레드에서 일한다. 창 없는 명령은 만들지 않는다.

### 24.6 시험

- EditorTests(EditorBackend): `EditorLevelSession` — 열기(세대·관찰자·문서 등록), 다른 레벨 열기는 앞 것 닫음, dirty 닫기 Busy·discard 닫기, 저장 뒤 깨끗·저장 수, ClosePackage(열린 레벨 dirty Busy·깨끗하면 닫힘·다른 id), 실패 정리(없는 id·레벨 아님 TypeMismatch 뒤 열린 것 없음), `CheckAttachActor` 규칙마다(Static 자식 → 움직이는 부모 `MobilityMismatch` 포함 — UE `CanParentActors`) 양성·음성, `CreateLevel` 단계(undo 휴지통·redo 되살림).
- EditorTests(LevelEditor): `OutlinerModel` — 계층·정렬·거르기(조상 보임)·키 안정·빈 label 표시.
- EditorTests(EditorFramework): `AssetOpenRegistry` 등록·찾기·토큰 해제(ST8d1 뒤 33장 `AssetKindRegistry` 시험이 대신한다).
- `RocksStrata --self-test`: STD70.
- 화면: `--snapshot`(레벨 없음 — Outliner 안내 글·배치), 레벨 열린 화면은 self-test 프로젝트로 사람 확인.

### 24.7 한계와 후속

- Actor 폴더([46장](46-ActorFolders.ko.md)), 보이기 눈([44장](44-ToolBarOutlinerFinish.ko.md) 44.4.2절), 소켓 부착, 여러 레벨(스트리밍)·World Partition, Save As·Save All, 레벨 이름 바꾸기·이동 중 열린 레벨 따라가기(지금은 닫는다), Outliner 부분 갱신(측정 뒤), 자동 저장 서비스 연결(셸 `AutosaveService` — 19장, 레벨 세션이 참여자를 건다)은 후속이다.

- 교차검증(개정 8)에서 고치지 않고 적어 두는 것:
  - 부모와 그 자손을 함께 끌어 다른 Actor에 놓으면 자손도 그 Actor에 직접 붙어 계층이 평탄해진다(UE `FActorMode::OnDrop`도 Actor마다 `ParentActors` — UE와 같다).
  - 열린 레벨을 다른 레벨로 바꾸다 새 열기가 실패하면 앞 레벨은 이미 닫혀 있다(UE `LoadMap` 실패와 같다).
  - 명령 header의 `expectedRevision`은 동작 시점 revision이라 다시 만들기 전 같은 프레임의 다른 쓰기(Inspector·자동화)를 덮을 수 있다(UE도 확정 시점 값에 쓴다).
  - 이름 자르기는 ASCII 공백만이다(`TrimAscii` — UE `TrimStartAndEndInline`은 유니코드 공백도 자른다, 영향 작음).
  - 다른 레벨 사이 부착 검사(UE "Actors need to be in the same level!")는 없다 — 편집 World가 레벨 하나라서다(여러 레벨 때 더한다).
  - 세션 소멸자는 관찰자를 부르지 않는다 — 관찰자가 세션보다 오래 살면 안 된다(지금은 셸 생성 순서로 지킨다).
  - 아직 없는 시험: 읽기 전용 레벨의 Save 거부·물음 Save 단추 꺼짐, `Close` 패키지 닫기 실패 Warning, 세션 소멸자의 dirty 버림, 화면 끌기 판정·놓기(`DragOverRow`·`DropOnRow`), 선택·이름 거부 뒤 되돌리기, 여러 Actor 부착 중간 실패의 범위 취소(Mobility를 미리 거부해 지금은 만들 방법이 없다).

### 24.8 단계

| 단계 | 내용 | 완료 기준 |
|---|---|---|
| ST9a1 | `EditorLevelSession`·관찰자·`CheckAttachActor`·세션 `CreateLevel`(단계 Create — 22장 기록 자리 모두) | EditorTests — 완료 |
| ST9a2a | 창 호스트 `SetTitle`·`SetCloseGuard`, 셸 `AssetOpenRegistry`·`ShellLevels`(소유·제목·물음·메뉴 Save·Undo·Redo) | EditorTests(등록부), UiDemo 창 시험, self-test, snapshot |
| ST9a2b | Asset Browser 두 번 누르기 → 여는 쪽, "New Level"(흐름 `CreateLevel`) | EditorTests, self-test |
| ST9a3 | LevelEditor 모듈: Outliner 모델·행·본체(검색·정렬·바닥 줄)·패널·배치 판 | EditorTests, snapshot |
| ST9a4a | 공용 끌기 부품 이전(`EditorDragOperation`·`EditorDropHint` — Asset Browser가 쓴다), 흐름 `OutlinerActions` | EditorTests, Asset Browser self-check |
| ST9a4b | Outliner 화면 동작: 선택 동기·이름 바꾸기·지우기·끌어 부모 바꾸기·문맥 메뉴·키 | self-test, snapshot |
| ST9a5 | UiDemo 견본 Outliner 삭제(UI 세션 알림), self-test(STD70), 문서 정리 | UiDemo 빌드·self-test |

### 24.9 개정 이력

| 개정 | 날짜 | 내용 |
|---|---|---|
| 1 | 2026-12-09 | 설계: 확인한 사실, UE 대응, STD60–STD70, 구조·세부·시험·한계, 단계 ST9a1–ST9a5 |
| 2 | 2026-12-09 | ST9a1 구현: 세부 4 판정 이름(`CheckAttachActor`·`ActorAttachCheck`), STD60 `StructureCommands()`, 세부 8(열기 실패 정리·closer·`CreateLevel`·저장 잠금 const) |
| 3 | 2026-12-09 | ST9a2 세부 9(창 호스트 SetTitle·SetCloseGuard, 등록부 TypeId 키, ShellLevels, 물음·메뉴, Asset Browser), STD62 `LevelAsset` 여는 쪽은 셸, 단계 ST9a2a·ST9a2b |
| 4 | 2026-12-09 | ST9a3 세부 10(모델 키·부모·정렬, 본체 구성·문구, 미룬 다시 만들기, 셸 레벨 재료를 독 영역보다 먼저, 배치 판 4, self-check) |
| 5 | 2026-12-09 | ST9a4 세부 11(공용 끌기 부품 EditorFramework 이전, 흐름 `OutlinerActions` — 이름 검사·Rename·Delete·Select·부착 판정·Attach·Detach, 화면 동작), 단계 ST9a4a·ST9a4b |
| 6 | 2026-12-09 | ST9a4b 세부 11 화면: 놓기 판정 글(UE `ValidateDrop` 대조), 메뉴 Undo·Redo 경로·미룬 Rename, 이름·선택 실패 되돌리기, 보이지 않는 선택 |
| 7 | 2026-12-09 | ST9a5 세부 12(self-test 흐름, 빈 Actor + SceneComponent 루트 — 17장 개정 20, Spawn 레벨 지정), STD70 서술, UiDemo 견본 삭제 |
| 8 | 2026-12-12 | 교차검증 반영: `ListView::IsSelectionPruning`으로 접기·검색이 문서 선택을 지우지 않음(펼치면 다시 보임), 오른쪽 누름 `SelectOnlyRow` Select 하나, 범위 취소 실패 Error 뒤 닫기, `ActorAttachCheck::MobilityMismatch`·거부 글, `Actor::LabelFieldName` 하나로·없으면 Error, Outliner 형 이름 실패 Warning, self-test 접기·선택 기록 수 검사, 낡은 서술(AssetOpenRegistry·RequestExit·New Level 자리·Open Level 후속·UE ValidateActorLabel·CanAttach 이름·expectedRevision) 정정, 24.7절 주의 |
| 10 | 2026-12-20 | 끌기 시작 때 고르지 않은 행 고르기(UE 누름 선택), 놓아 부착한 뒤 새 부모 펼치기·옮긴 첫 Actor 보이기(UE Moved 처리) — self-test(41장 World 줄 검사 끝)에 접힌 부모에 놓기 검사 |
| 9 | 2026-12-12 | 선택 알림 까닭(UI 세션): `ListView::IsSelectionPruning`을 지우고 트리 선택 알림의 `SelectionCause`로 바꿈 — Direct면 문서 선택 명령을 보내지 않는다(UE와 같다), 오른쪽 누름 `SelectOnlyRow`는 Pointer |
| 11 | 2026-12-25 | 세부 13: `Actor::OutlinerParent`로 부착이 아닌 부모를 보임(Terrain TN12b3의 region) |
| 12 | 2026-12-25 | 세부 14: `Actor::IsListedInOutliner`와 공용 판정 `IsListedInEditor`(Terrain TN11c의 grass Actor) |
| 13 | 2026-12-25 | 세부 15: 편집 World의 작업 스레드(Terrain TN11c 리뷰) |
| 14 | 2026-12-25 | 세부 13: Actor가 정한 부모와 Actor 폴더의 순서, 놓기의 거절(지형 세션, 46장 병합) |
| 15 | 2027-01-01 | Item Label과 Type 열은 남은 폭을 5:2로 나누고 끌어 바꾼다(UE와 같다). Type이 120으로 고정돼 있어서 패널이 좁으면 이름의 폭이 0이 되고 아이콘이 Type 위에 겹쳤다 |
| 16 | 2026-12-31 | 세부 14: Actor 하나만 목록에서 빼는 `Actor::SetListedInOutliner`와 바뀜 알림(Foliage FL2e의 식생 액터) |
| 17 | 2027-01-01 | Save Current Level은 레벨이 없거나 읽기 전용일 때만 꺼진다(STD67, 세부 5·9). 깨끗해도 저장해 파일을 다시 쓴다 |
| 18 | 2027-01-02 | 여백과 색을 UE와 맞춤(`SSceneOutliner::Construct`): 도구 줄 둘레 (8, 8, 8, 4), 검색 상자와 Create Folder 사이 4, 설정 단추 앞 0. 상태 줄은 Header 바탕에 여백 (14, 9)이고, 글은 전경색, 거르는 중에는 초록, 맞는 것이 없으면 빨강이다. 단추 그림은 단추의 전경색을 따라 올리면 밝아진다 |
| 19 | 2027-01-02 | 이름 검사와 이름 바꾸기 명령을 EditorBackend `WorldEditing/ActorRename`으로 옮김(Inspector의 이름 줄과 함께 쓴다 — 47.4절). `OutlinerActions::Rename`은 그것을 부른다 |
| 20 | 2027-01-03 | 세부 6·9: 저장할 수 있는 레벨의 물음을 Save Content 창으로 옮김 |
