## 36. 폴더 트리 메뉴·Actor 배치·Outliner 메뉴(PA 상세 설계)

이 장은 Asset Browser 왼쪽 폴더 트리와 Outliner를 UE 5.8 Content Browser·Level Editor 수준으로 채운다.

- 폴더 트리: 문맥 메뉴와 "새 폴더 = 이름 편집 상태" 흐름을 둔다.
- Actor 배치: 주 툴바 Add, 메뉴 Place Actor, Place Actors 패널을 둔다.
- Outliner Actor 메뉴: UE 구성대로 갖춘다.

출발점은 사용자가 실제 화면에서 지적한 빈틈이다(2026-12-13).

- 폴더 트리를 우클릭해도 메뉴가 없다.
- 새 폴더가 이름 편집 없이 만들어진다.
- Outliner 우클릭이나 추가 단추로 Actor를 더할 길이 없다.
- 에셋을 폴더로 끌어 놓으면 묻지 않고 옮긴다(UE는 Move Here·Copy Here를 묻는다 — 2026-12-14 사용자 지시 "언리얼 방식대로"). 기본 조작(옮기기·복사·이름 바꾸기·복제·삭제·되돌리기)을 실제 UI 경로로 확인하는 검사가 없다.

상태: 개정 23(2026-12-15 — PA4c 리뷰 반영: 닫힌 에셋 세션, 형식 필터는 그 폴더 항목 전부로, 경로 단계별 EditorOnly, 찾아가기 실패 전달, 36.6절 33–35). 개정 22(2026-12-15 — PA4c 구현 중 보강: 찾아가기가 숨긴 엔진 콘텐츠를 켬, self-check 참조 쓰기 경로). 개정 21(2026-12-15 — PA4c Asset Options 세부: 참조 에셋 훑기, Browse to Asset(s)·Edit 명령 셋, 여러 에셋 보이기). 개정 20(2026-12-15 — PA4b 리뷰 반영: 검색 늦춤·힌트 Outliner와 같음, Detach 아이콘, self-check 붙이는 길 셋·빈 자리 메뉴). 개정 19(2026-12-15 — PA4b 구현 세부: 검색 상자 Enter, 레벨 Actor 거름 공용, 선택기 초점·크기·아이콘). 개정 18(2026-12-15 — PA1e 리뷰 반영: 휴지통·고른 것·정리 조건 확인). 개정 17(2026-12-15 — PA4b Actor Options 세부: 묶음 자리·Select Immediate Children·Attach To 선택기·Detach 명령). 개정 16(2026-12-15 — PA1e 구현 세부: 이름 편집기 키 경로, 휴지통 확인, 정리 범위). 개정 15(2026-12-14 — PA1d 리뷰 반영: 폴더 복사에 저장 안 한 새 패키지, 있는 대상 폴더 철자, 거르기 함수·시험, 36.6절 24–27). 개정 14(2026-12-14 — 끌어 놓기 Move/Copy 메뉴 PA1d, 에셋 기본 조작 self-check PA1e, Advanced Copy PA1f). 개정 13(2026-12-14 — PA4a 리뷰 반영). 개정 12(2026-12-14 — PA4 세부, PA4a·PA4b·PA4c로 나눔). 개정 11(2026-12-14 — PA3b 리뷰 반영). 개정 10(2026-12-14 — PA3b 구현 세부). 개정 9(2026-12-14 — PA3a 리뷰 반영). 개정 8(2026-12-14 — PA3 세부, PA3a·PA3b로 나눔). 개정 7(2026-12-14 — PA2b 리뷰 반영: 빈 label은 타입 이름, label 한 번 훑기, Recent 전용 층 태그). 개정 6(2026-12-14 — PA2b 범위 제목 "Create Actor"·label 세부). 개정 5(2026-12-14 — PA2 모양, PA2a·PA2b로 나눔). 개정 4(2026-12-14 — 폴더 삭제 확인 문구를 UE에 맞춤). 개정 3(2026-12-14 — 폴더 지우기 백엔드·폴더 삭제 흐름·Save All 세부). 개정 2(2026-12-13 — 설계 리뷰 반영).

### 36.1 확인한 사실

| 사실 | 근거 | 설계에 주는 영향 |
|---|---|---|
| UE 폴더 트리(`SPathView`)를 오른쪽 누르면 `ContentBrowser.FolderContextMenu`가 열린다. 자산 보기에서 폴더 카드만 골랐을 때도 같은 메뉴다. 동적 묶음은 `FPathContextMenu::MakePathViewContextMenu`를 부른다 | UE 5.8 `ContentBrowser/Private/Menus/ContentBrowserMenus.cpp` 66–83행, `SContentBrowser.cpp` 5170–5350행 | 폴더 전용 메뉴 이름을 하나 두고 트리와 폴더 카드가 같이 쓴다 |
| 폴더 메뉴의 묶음 순서는 다음과 같다.<br>(1) 이름 없는 맨 위 묶음: New Folder(`OnCreateNewFolder` — 직접 항목), Show in New Content Browser.<br>(2) Folder Options(`PathViewFolderOptions`): Add/Import Content 하위 메뉴(쓸 수 있는 폴더일 때만. 트리에서 열면 New Folder가 없다), Show in Explorer, Copy Path, Rename, Set Color, Add To / Remove From Favorites, Private Content 편집.<br>(3) Bulk Operations(`PathContextBulkOperations`): Save All, Resave All, Delete("Removes this folder and all assets it contains."), Reference Viewer, Update Redirector References, Migrate | `SContentBrowser.cpp` 3008–3013·5295–5350행, `PathContextMenu.cpp` 117–305·571행, `AssetManagerEditorModule.cpp` 1412–1424행, `AssetFolderContextMenu.cpp` 44–63행 | 같은 순서로 채운다. Private Content·Resave·Redirector·Migrate·Show in New Content Browser는 지금 대응 기능이 없어 두지 않는다 |
| 메뉴 문맥의 `OnCreateNewFolder`는 연 곳에 따라 다른 함수로 간다.<br>폴더 트리에서 열면 `SPathView::NewFolderItemRequested`다. 임시 폴더 항목을 트리에 더하고, 부모를 펼쳐 그것을 고르고, 이름 편집(`SetNamingFolder(true)`)을 연 뒤 보이게 굴린다.<br>자산 보기에서 열면 `SAssetView::NewFolderItemRequested`다.<br>어느 쪽이든 디스크 폴더는 이름을 확정할 때 만든다(취소하면 남지 않는다) | `SContentBrowser.cpp` 5231–5234행, `SPathView.cpp` 2124–2144행 | 두 보기 모두 새 폴더는 임시 항목이고, 확정할 때 만든다 |
| 이름 확정 규칙은 둘이다.<br>Enter일 때 이름이 잘못됐으면 오류 글을 띄우고 편집을 이어 간다.<br>초점을 잃을 때 이름이 잘못됐으면 원래 글("NewFolder")로 확정해 폴더를 만든다 | `SInlineEditableTextBlock.cpp` 432–451행, `SPathView.cpp` 2494–2518행 | Enter 규칙은 같게 한다. 초점 잃음은 다르게 한다(36.6절 1) |
| 비어 있지 않은 폴더를 지우기 전에 "Delete folder '{0}'?"(YesNo)를 묻는다. 빈 폴더는 묻지 않는다. 폴더는 그 안 에셋이 모두 지워졌을 때만 지운다 | `AssetViewUtils.cpp` 453–480·511–519행 | 폴더 삭제(STD185)에 같은 확인과 규칙을 둔다 |
| Add 콤보("Quickly add to the project.")는 툴바 `AssetsToolBar`의 Content 묶음에 있다. 묶음에는 Blueprints·Cinematics가 같이 있고, 앞에 EditorModes 툴바가 온다. 콤보는 `LevelEditor.LevelEditorToolBar.AddQuickMenu`를 연다.<br>메뉴 순서:<br>(1) Get Content(Import Content — 먼저 "Choose a location to import the content into" 경로 고르기 대화상자)<br>(2) Place Actors 묶음 — Basic을 포함한 모든 분류가 하위 메뉴다<br>(3) Place Actors Panel 열기<br>(4) Recent — 항목을 메뉴에 바로, 5개 | `LevelEditor/Private/LevelEditorToolBar.cpp` 1466–1510·2014–2064행, `LevelEditorActions.cpp` 2921–2939행, `PlacementMode/Private/PlacementModeModule.cpp` 355–394행 | 셸 주 툴바에 Add 콤보를 두고, 같은 순서로 채운다 |
| 배치 분류의 표시 이름과 순서는 다음과 같다.<br>Favorites, Recent, Basic(Empty Actor, Empty Character, Empty Pawn, Point Light, Player Start, Box Trigger, Sphere Trigger), Lights(Directional, Point, Spot, Rect, Sky Light), Shapes(Cube, Sphere, Cylinder, Cone, Plane — `/Engine/BasicShapes` 메시), Visual Effects(Post Process Volume, Sky Atmosphere, Volumetric Cloud, Exponential Height Fog, Local Fog Volume, Sphere·Box Reflection Capture, Planar Reflection, Decal), Volumes(`IsChildOf(AVolume)`), All(Deprecated가 아닌 배치 가능 클래스).<br>항목이 없는 분류는 하위 메뉴를 만들지 않는다. Recent는 20개까지 `[PlacementMode] RecentlyPlaced`(프로젝트별 사용자 ini)에 기억한다 | `PlacementModeModule.cpp` 128–296·323·484·785–808행 | 같은 분류·이름을 둔다. 우리에게 없는 타입의 항목은 빠진다(36.2절 STD184) |
| 배치한 Actor의 label은 `Class->GetName()`(`PointLight`)이다. 겹치면 끝 숫자를 올린다. 끝에 숫자가 없으면 2부터 붙이고(`PointLight2`), 이미 있으면 그 숫자부터 올린다(`Light5` → `Light6`). 고유성 범위는 World 전체다 | `ActorEditor.cpp` 1236–1249행, `ActorFactory.cpp` 504–520행, `UnrealEd/Private/EditorEngine.cpp` 6579–6616행 `SetActorLabelUnique` | 타입 이름으로 같은 규칙을 쓴다 |
| UE Outliner 빈 자리 메뉴는 `LevelEditor.SceneOutlinerContextMenu`다. 내용은 Edit 하위 메뉴(Cut·Copy·Paste·Duplicate·Delete·Rename)와 `SceneOutliner.DefaultContextMenuBase`(Hierarchy 묶음의 Create Folder)다. `EmptySelectionContextMenu`(General·Place Actor)는 viewport 전용이다 | `LevelEditorContextMenu.cpp` 777–855·910–913행, `ActorBrowsingMode.cpp` 715–770행 | 우리는 viewport가 없으므로(ST9b 대기) Outliner 빈 자리에 Place Actor를 둔다 — UE와 다른 점(36.6절 2) |
| UE Actor 메뉴의 묶음은 다음과 같다.<br>Asset Options: Browse to Asset, Edit {Asset}.<br>View Options.<br>Actor Options: Edit, Visibility, Transform, Snapping, Pivot, Select Immediate Children(붙은 자식이 있을 때만), Attach To 하위 메뉴, Detach.<br>Level.<br>Preview: Play From Here.<br>Select All·Select None·Invert·Hierarchy(Immediate Children·All Descendants)·All of Same Class는 Actor 메뉴가 아니라 주 메뉴 `LevelEditor.MainMenu.Select`에 있다 | `LevelEditorContextMenu.cpp` 280–625·1843–1867행, `LevelEditorMenu.cpp` 828–869행 | viewport가 없어도 되는 것(Asset Options·Edit·Attach·Detach·Select Immediate Children)부터 채운다. 선택 명령은 주 메뉴 Select에 둔다 |
| Rocks 폴더 트리 행 `AssetBrowserFolderRow`의 이름은 읽기 전용 `TextLabel`이다. 오른쪽 누름은 자산 보기(`AssetView()`) 안에서만 받는다. New Folder는 `/Game/NewFolder`를 바로 만든 뒤 자산 보기 카드에서 이름 편집을 연다 | `AssetBrowserFolderRow.h`, `AssetBrowserViewActions.cpp` 714–750행, `AssetBrowserViewOpen.cpp` 79–94행 | 트리 행에 이름 편집을 붙이고, 트리 오른쪽 누름을 받는다 |
| Rocks `EditorAssetSession::AddFolder`는 되돌리기 기록에 넣지 않는다(UE와 같다). 폴더 지우기는 세션·색인(`AssetIndex`) 어디에도 없다. `AssetOperationKind`는 Move·Duplicate·Delete·Import·Create뿐이다 | `EditorAssetSession.h` 216–225행, `AssetDatabase/AssetIndex.h`, `AssetOperationKind.h`, 33.12절 3 | 폴더 삭제(PA1c)는 백엔드 단계(PA1c0)가 먼저다 |
| Rocks `WorldCommands::SpawnActor(header, type, params, select)`가 있다.<br>배치할 수 있는 타입: `PointLight`·`SpotLight`·`DirectionalLight`·`RectLight`·`SkyLight`, `PlayerStart`, `TriggerBox`·`TriggerSphere`·`TriggerCapsule`, `Pawn`·`Character`, `SkyAtmosphere`, `HeightFog`, `DecalActor`, `SphereReflectionCapture`·`BoxReflectionCapture`·`PlaneReflectionCapture`, `PhysicsVolume`, `NavMeshBoundsVolume`·`NavModifierVolume`, `NavLinkProxy`, `StaticMeshActor`·`SkeletalMeshActor`.<br>`PhysicsVolume`·`NavMeshBoundsVolume`·`NavModifierVolume`은 모두 `Actor`를 바로 상속한다(공통 Volume 기반이 없다).<br>클래스 지정자 `NotPlaceable`(상속, WorldOnly만)·`HiddenInPicker`가 `TypeEditFlags`에 있다. Abstract 타입은 `Light`·`ReflectionCapture`·`TriggerBase`다 | `EditorBackend/WorldEditing/WorldCommands.h`, 각 `World`·`Gameplay`·`Navigation`·`WorldIntegration` 헤더, `PhysicsVolume.h` 28행, `NavMeshBoundsVolume.h` 24행, EditorMetadata 2장 | 분류 표는 타입 이름으로 찾는다. All은 등록부에서 모은다. Volumes에는 공통 기반이 필요하다(STD184) |
| Rocks에 없는 것: Actor 복제·복사·붙여넣기 명령, Actor 폴더 필드, `/Engine/BasicShapes` 메시, 폴더 색·즐겨찾기, 경로 고르기 대화상자 | `WorldCommands.h`, `Actor.h`, `Engine/Content`, Asset Browser | 후속 단계(36.5절) |
| Rocks `PanelContext`에 에셋 편집 저장 길이 없다(`levels`만 있다). 셸 `ShellSaveContent::SaveSelected`가 저장을 맡는다 | `EditorFramework/Shell/PanelContext.h`, `ShellSaveContent` | 폴더 Save All은 셸 확장이 먼저다(PA1c) |
| Rocks Outliner 메뉴는 `LevelEditor.Outliner.ContextMenu` 하나다(ActorEdit·History). 셸 메뉴 이름 규칙은 `Shell.MainToolBar.*`다 | `LevelEditor/Private/Outliner/OutlinerMenus.h`, `ShellMenuNames.h` 41–43행, `ShellToolBar.cpp` 91행 | Add 메뉴 이름은 셸 규칙을 따른다. Outliner는 메뉴 하나에 동적 묶음 조건을 둔다 |

### 36.2 결정

| ID | 결정 | 대안 | 상태 |
|---|---|---|---|
| STD182 | **폴더 문맥 메뉴 `AssetBrowser.FolderContextMenu`.**<br>여는 곳: 트리 행 오른쪽 누름(누른 행으로 간다 — 트리 선택이 곧 지금 폴더다), 그리고 자산 보기에서 폴더 카드만 골랐을 때(UE와 같다).<br>대상: 트리에서 열면 그 행 폴더, 자산 보기에서 열면 고른 폴더 카드들이다.<br>묶음 순서:<br>(1) `AssetFolderNew`(제목 없음): New Folder(대상 하나, 쓸 수 있을 때만 켜짐).<br>(2) `AssetFolderOptions`("Folder Options"): Add/Import Content 하위 메뉴(Add 메뉴 `AssetBrowser.AddNewContextMenu`를 그 폴더 대상으로 연다 — Folder 묶음은 빼고 Import·Basic·Advanced만. 쓸 수 없으면 항목 자체를 두지 않는다 — UE `bCanBeModified`), Show in Explorer(디스크 폴더를 OS 파일 관리자로 — `platform::RevealInFileManager`, 디스크에 없으면 꺼짐), Copy Path(고른 폴더 경로를 줄마다), Rename(F2 — 하나일 때, 마운트 뿌리·All은 꺼짐).<br>(3) `AssetFolderBulk`("Bulk Operations"): Save All(PA1c2), Delete(STD185 — PA1c1), Reference Viewer(폴더 아래 에셋 전부를 뿌리로).<br>All 행은 New Folder·Add/Import·Rename·Delete가 없다. 폴더 카드가 쓰던 항목 메뉴의 Folder 묶음은 없앤다 | 자산 보기 항목 메뉴를 그대로 씀 — 폴더 전용 묶음(Save All·폴더 삭제)과 UE 묶음 이름이 맞지 않는다 | 확정(권장안) |
| STD183 | **새 폴더는 임시 항목.**<br>New Folder는 디스크를 건드리지 않는다. 화면 모델에 임시 폴더 항목(`<부모>/NewFolder` — 겹치면 22.3절 복제 이름 규칙 `NewFolder1`…)을 더한다.<br>두는 곳: 트리에서 연 메뉴면 트리에 둔다(부모 펼침·고름·이름 편집·보이게 굴림). 자산 보기 메뉴·Add 단추면 자산 보기에 둔다(카드 이름 편집). 부모가 지금 폴더가 아니면 자산 보기에 카드가 없으므로 트리에 둔다.<br>확정 규칙:<br>- Enter + 맞는 이름: 그 경로로 세션 `AddFolder`를 부른다(되돌리기 기록 없음 — UE와 같다). 만든 폴더를 고른다. 트리면 그 폴더로 간다.<br>- Enter + 잘못된 이름(빈 이름·겹침·금지 글자): 검사 글을 띄우고 편집을 이어 간다(UE와 같다).<br>- Esc: 버린다(UE와 같다).<br>- 초점 잃음: 버린다. 새 에셋 임시 항목(33.12절 5)과 같은 규칙이다. UE는 초점 잃음에 확정한다(36.6절 1) | 지금처럼 바로 만들고 이름 바꾸기 — 취소해도 `NewFolder`가 남고, 이름 바꾸기 기록이 하나 생긴다 | 확정(권장안) |
| STD184 | **배치 목록 `PlacementCatalog`(LevelEditor 비공개).**<br>분류(UE 순서·표시 이름): Recent, Basic, Lights, Shapes, Visual Effects, Volumes, All. Favorites는 PA7a다.<br>각 분류는 UE 항목 순서대로 Rocks 타입 이름 표를 갖는다(예: Basic = `Actor`·`Character`·`Pawn`·`PointLight`·`PlayerStart`·`TriggerBox`·`TriggerSphere`). 열 때 세션 타입 등록부에서 찾는다. 없는 타입은 그 항목을 빼고, 처음 한 번 Info 로그를 남긴다(조용한 대체 금지). 항목이 없는 분류는 하위 메뉴를 두지 않는다(UE와 같다).<br>Volumes는 추상 기반 `Volume`(UE `AVolume` 대응)의 파생이다. `Volume`은 PA2가 World 모듈에 두고, `PhysicsVolume`·`NavMeshBoundsVolume`·`NavModifierVolume`을 그 아래로 옮긴다(타입 ID는 유지 — 부모만 바뀐다).<br>All은 Actor 파생 중 Abstract·Deprecated·`NotPlaceable`·`HiddenInPicker`가 아닌 모든 타입이다(표시 이름 순). UE는 HiddenInPicker를 거르지 않지만 Rocks는 거른다.<br>표시 이름은 타입 편집 메타데이터(DisplayName — 없으면 1.4절 규칙)이고, 아이콘은 클래스 아이콘(36.3절 4)이다.<br>Recent는 사용자 설정(`Settings(Branch="Editor", Section="Placement")`, UserConfig — 31.12절 12 `InspectorPreferences`와 같은 방식, Edit 아님)에 타입 이름 20개까지 둔다. 메뉴에는 5개를 보인다 | 고정 목록만 — 새 Actor 타입이 메뉴에 나오지 않는다. 이름 끝이 `Volume`인지로 판정 — 우회다. 모든 타입을 한 목록 — UE 분류와 다르다 | 확정(권장안) |
| STD185 | **폴더 삭제.**<br>폴더 메뉴 Delete는 고른 폴더들 아래 에셋 전부를 22.5절 삭제 흐름(참조자 확인·Force·편집 버리기 한 번)으로 지운 뒤, 빈 논리 디렉터리를 지운다.<br>확인: 에셋이 있으면 먼저 "Delete folder '{Path}'?"(여럿이면 "Delete {Count} folders?" — YesNo, 제목 "Delete")를 묻고, 이어 22.5절 에셋 삭제 확인을 묻는다(UE와 같다 — 물음 둘). 빈 폴더는 묻지 않는다(UE와 같다).<br>폴더는 그 안 에셋이 모두 지워졌을 때만 지운다(UE와 같다). 일부만 지워졌으면 폴더를 남기고 Warning을 남긴다.<br>기록은 묶음 하나("Delete Folder")다. undo는 휴지통에서 에셋을 되살리고 디렉터리를 다시 만든다.<br>지운 폴더가 지금 폴더(또는 그 조상)면 남은 가장 가까운 조상으로 간다.<br>꺼짐: `/Engine`·마운트 뿌리·All.<br>백엔드는 PA1c0이 먼저 한다: 세션·색인 `RemoveFolder`, 단계 종류 `RemoveFolder`와 그 undo·redo 순서, 하위 빈 폴더 여럿, 패키지가 아닌 파일이 남은 디렉터리(지우지 않고 Warning), 중간 실패. 세부는 PA1c0 전에 22.5절 ST8a5a·33.12절에 적는다.<br>22장 STD48의 "폴더 삭제는 ST8a에 없다"를 이 결정이 바꾼다 | 폴더 삭제를 계속 미룸 — UE Bulk Operations의 주 항목이 빠진다 | 확정(권장안) |
| STD186 | **배치 동작 `PlaceActor(type)`.**<br>조건: 열린 레벨이 있어야 한다(없으면 메뉴 항목 꺼짐 — 툴팁 "Open a level to place actors."). Tryout 실행 중에는 꺼짐이다(툴팁 "Stop the tryout to place actors." — 36.6절 5).<br>위치: viewport가 없는 동안 World 원점(0,0,0)·회전 0이다. ST9b 뒤에는 UE처럼 viewport 앞이다(36.6절 3).<br>흐름: `BeginTransaction("Create Actor")`(UE `SPlacementModeTools.cpp` 603행) 안에서 `SpawnActor(type, select = true)`를 부르고, 이어서 label을 쓴다. undo는 하나다.<br>label: UE `SetActorLabelUnique`와 같은 규칙이다. 타입 이름을 쓰고, World 전체에서 겹치면 끝 숫자를 올린다(없으면 2부터, 있으면 그 숫자 다음부터).<br>`Actor`(Empty Actor)는 루트 `SceneComponent`를 하나 붙여 만든다(UE EmptyActor 팩토리와 같다 — 루트가 없으면 원점에 놓을 수 없고 Attach도 거부된다, 24장 4).<br>끝나면 Recent 맨 앞에 넣고(같은 타입은 앞으로 옮긴다), Outliner가 새 Actor를 보이게 굴린다. 이름 편집은 열지 않는다(UE와 같다) | 각 진입점이 따로 Spawn — 이름 규칙·기록이 갈린다 | 확정(권장안) |
| STD187 | **진입점 셋.**<br>(1) 주 툴바 Add 콤보. 자리는 Browse Level 뒤 묶음 `Content`다(Rocks에는 EditorModes 툴바가 아직 없다). 메뉴 `Shell.MainToolBar.AddQuickMenu`의 순서는 다음과 같다.<br>- Get Content: Import Content — 경로 고르기 대화상자(UE "Choose a location to import the content into" — `/Game` 폴더 트리) 뒤 그 폴더로 임포트 대화상자를 연다.<br>- Place Actors: Basic을 포함한 모든 분류를 하위 메뉴로 둔다.<br>- Place Actors Panel.<br>- Recent: 5개, 없으면 묶음이 보이지 않는다.<br>(2) Outliner 문맥 메뉴의 Place Actor 하위 메뉴. 빈 자리와 Actor 위 모두에 있고, 분류별 하위 메뉴다.<br>(3) Place Actors 패널(PA5): 분류 탭·검색·목록. 항목을 누르면 배치한다. viewport로 끌어 놓기는 ST9b 뒤다.<br>메뉴 항목은 모두 같은 `PlacementCatalog`의 분류 항목이다 | Outliner 위 줄에 단추 — UE Outliner에는 배치 단추가 없다(주 툴바가 맡는다) | 확정(권장안) |
| STD188 | **Outliner 메뉴와 주 메뉴 Select.**<br>메뉴는 하나다(`LevelEditor.Outliner.ContextMenu`). 동적 묶음이 선택에 따라 채운다.<br>Actor 위 묶음 순서:<br>- `ActorAsset`("Asset Options"): Browse to Asset(s)(Ctrl+B — Actor가 참조하는 에셋을 Asset Browser에서 고름), Edit {Asset}·Edit Multiple Assets(그 에셋을 종류 등록부 `AssetKindRegistry`로 연다 — 36.3절 20). 참조가 없으면 묶음이 없다.<br>- `ActorEdit`: Rename·Delete — 지금 있다.<br>- `ActorOptions`("Actor Options"): Select Immediate Children(붙은 자식이 있을 때만), Attach To 하위 메뉴(판정은 `CheckAttach` 글), Detach(부모가 있을 때).<br>- `PlaceActors`: Place Actor 하위 메뉴.<br>- `History`: Undo·Redo — 지금 있다.<br>빈 자리 묶음: `PlaceActors`, `History`. UE 빈 자리 메뉴의 Edit 하위 메뉴(Cut·Copy·Paste)는 PA6, Create Folder는 PA7c에서 더한다.<br>주 메뉴 `Select`(UE `LevelEditor.MainMenu.Select` — LevelEditor 모듈이 셸 주 메뉴에 더한다): Select All(Generic `GenericSelectAllCommand`, Ctrl+A), Select None, Invert Selection, Hierarchy 하위 메뉴(Immediate Children·All Descendants), Select All of Same Class | UE 메뉴 전체를 한 번에 — Visibility·Transform·Pivot·Snapping은 viewport(ST9b·c)가 있어야 뜻이 있다. 선택 명령을 Actor 메뉴에 — UE 구조와 다르다 | 확정(권장안) |
| STD189 | **끌어 놓기 Move/Copy 메뉴 `AssetBrowser.DragDropContextMenu`(UE `DragDropHandler::HandleDragDropOnItem`).**<br>Asset Browser 항목(에셋·폴더 카드)을 폴더(트리 행·폴더 카드)에 놓으면 바로 옮기지 않고 놓은 자리에 메뉴를 연다. 묶음 `MoveCopy`(머리 "Move/Copy to {Folder}"): Move Here(옮길 수 있는 항목이 하나라도 있을 때), Copy Here(복사할 수 있는 항목이 하나라도 있을 때). Advanced Copy Here는 PA1f다.<br>Copy Here는 다른 폴더로의 복제다(세션 `Copy` — 사본은 새 id, 같은 이름이 있으면 22.3절 복제 이름 규칙). 폴더는 대상 아래 같은 이름 폴더로 하위 구조째 복사한다(UE `AssetViewUtils::CopyFolders`). `/Engine` 에셋을 `/Game`으로 복사할 수 있다.<br>22장 "끌어 놓기는 이동만"을 이 결정이 바꾼다 | 끌어 놓기는 이동, Ctrl을 누르면 복사(Windows 탐색기 방식) — UE와 다르고 실수로 옮겨도 알기 어렵다 | 확정(사용자 지시) |

### 36.3 세부

1. **폴더 트리 행 이름 편집(PA1a).**
   - `AssetBrowserFolderRow`의 이름을 `InlineEditableText`로 바꾼다. 평소에는 읽기 전용이다(자산 카드와 같은 규칙, 22.5절 ST8a5b 2).
   - 이름 편집을 여는 곳: F2(포인터가 마지막으로 트리를 눌렀으면 지금 폴더), 메뉴 Rename, 임시 새 폴더.
   - 검사는 자산 보기와 같은 `AssetBrowserActions::ValidateName`이다.
   - 확정하면 폴더 이름 바꾸기(논리 디렉터리 `Move` — 기록 하나) 또는 임시 폴더 만들기다.
   - 트리를 다시 지을 때(revision 변경) 편집 중인 행이 회수되면, 자산 보기와 같이 배치 끝에 편집을 다시 연다. 트리 몫의 표지는 따로 둔다.
2. **트리 오른쪽 누름.**
   - 본체 `OnPointerEvent`가 폴더 트리 영역의 오른쪽 놓음을 받는다. 누른 행으로 가고(Navigate) 폴더 메뉴를 연다.
   - 행이 아닌 빈 자리면 지금 폴더 대상 메뉴다. All이면 All 메뉴다(Show·Copy·Reference만 꺼진 채).
   - 메뉴를 연 곳(트리·자산 보기)을 기억해, New Folder 임시 항목을 어디에 둘지 정한다.
3. **임시 새 폴더 모델.**
   - `AssetBrowserModel::AddPendingFolder(parent, name)`가 표지 `pending`이 켜진 빈 폴더를 넣는다. 다음 Rebuild는 그것을 지운다.
   - 보기가 부모 비교 키와 이름을 들고, 다시 지은 뒤에 다시 넣는다(33.12절 8과 같다). 부모가 사라졌으면 Info를 남기고 버린다.
   - 꺼짐: 임시 폴더 안으로의 Navigate, 끌어 놓기, Import, 그리고 임시 폴더 끌기.
4. **클래스 아이콘(PA2).**
   - 배치 항목·Outliner 행·Place Actors 패널이 같은 아이콘을 쓴다.
   - 파일은 `Engine/Content/Editor/Icons/ClassIcons/<타입 이름>.svg`다. 기존 에디터 아이콘(`Icons/AssetBrowser`)과 같은 규칙이다: 16×16 viewBox, 채움 없음, 흰 선(`stroke="#fff"`, 굵기 1.3, 둥근 끝·이음). 그릴 때 테마 색으로 물든다.
   - 처음 묶음: Actor·Character·Pawn·PointLight·SpotLight·DirectionalLight·RectLight·SkyLight·PlayerStart·TriggerBox·TriggerSphere·TriggerCapsule·SkyAtmosphere·HeightFog·DecalActor·SphereReflectionCapture·BoxReflectionCapture·PlaneReflectionCapture·Volume·StaticMeshActor·SkeletalMeshActor.
   - 아이콘이 없는 타입은 부모 사슬을 올라 Actor까지 간 첫 아이콘을 쓴다(UE `FSlateIconFinder::FindIconForClass`와 같다).
   - 화면 확인(snapshot)은 PA3에서 한다.
5. **Add 콤보(PA3).**
   - 셸 주 툴바(`ShellToolBar`)의 묶음 `Content`에 콤보 항목 `AddContent`를 둔다. 아이콘은 `Editor/Icons/Toolbar/AddContent.svg`(정육면체와 +)이고, 글은 "Add", 툴팁은 "Quickly add to the project."다.
   - 메뉴 `Shell.MainToolBar.AddQuickMenu`는 셸이 등록한다(묶음 `GetContent`의 Import Content).
   - LevelEditor 모듈이 묶음 `PlaceActors`·`PlacementPanel`·`Recent`를 동적 묶음으로 더한다(25장 STD82와 같은 모듈 소유 방식 — 모듈이 내려가면 빠진다).
   - 경로 고르기 대화상자는 38장 SL2의 `ShellAssetPathDialog`(폴더 모드 — Asset Browser 모듈이 셸 서비스로 내준다, STD208)다. PA3은 SL1–SL3 뒤다(배치는 열린 레벨이 있어야 한다).
6. **Recent 저장(PA2).**
   - 사용자 설정 `Settings(Branch="Editor", Section="Placement")` 필드 `recentlyPlaced` = 타입 이름 목록이다(UE 키 `RecentlyPlaced` — 필드 이름은 Rocks 규칙).
   - 등록부에 없는 이름은 읽을 때 빼고 Info 로그를 남긴다.
7. **주 메뉴 Select(PA4).**
   - Select All: 열린 레벨의 Actor 전부(Outliner 검색과 상관없음 — UE와 같다).
   - Select None: 비운다.
   - Invert Selection: 고르지 않은 것만 남긴다.
   - Immediate Children: 고른 Actor들의 루트에 붙은 자식 Actor다.
   - All Descendants: 자손 전부다.
   - All of Same Class: 고른 Actor들의 타입과 같은 타입 Actor 전부다(UE `SelectAllActorsOfClass` — 하위 타입은 넣지 않는다).
   - 모두 `Select` 명령 하나(기록 "Select")다.
8. **Attach To 하위 메뉴(PA4).**
   - 열린 레벨 Actor를 이름 순으로 나열한다. 고른 것과 그 자손은 뺀다.
   - 맨 위에 검색 상자를 둔다(UE `SceneOutliner` 선택기).
   - 고르면 Outliner 끌어 놓기와 같은 `Attach` 흐름이다.
9. **Browse to Asset(s)·Edit {Asset}(PA4).**
   - 대상은 Actor와 그 Component의 에셋 참조 값(리플렉션 `AssetId`·Soft 참조)이다. 루트 컴포넌트를 먼저 본다.
   - Browse to Asset(s)는 그 참조 전부를 Asset Browser에서 고른다(셸 `ShellAssetBrowsing` — 29장 ST6b3d3 경로). 폴더가 여럿이면 첫 참조의 폴더로 간다.
   - Edit는 참조가 하나면 그것을, 여럿이면 모두 연다(UE `EditAsset_Clicked` — 세부는 36.3절 20).
10. **폴더 카드 메뉴(PA1a).**
    - 자산 보기에서 오른쪽 누른 항목이 폴더 카드이고, 고른 것이 모두 폴더 카드면 폴더 메뉴를 연다.
    - 에셋이 섞였으면 항목 메뉴다(폴더는 대상에서 빠진다 — UE와 같다).
11. **폴더 지우기 백엔드(PA1c0 — UE `AssetViewUtils::DeleteEmptyFolderFromDisk`·`RemovePath`).**
    - `AssetIndex::RemoveFolder(files, path)`: 빈 폴더 하나를 디스크와 폴더 표에서 지운다.
      - 조건: 폴더 기록이 있다(없으면 NotFound). 그 아래 색인 항목이 없고 하위 폴더 기록도 없다(있으면 AlreadyExists — 파일 오류 `DirectoryNotEmpty`의 대응과 같다). 마운트 뿌리·배치에 없는 마운트는 InvalidArgument다.
      - 디스크는 `DeleteDirectory`(비어 있어야 지운다 — 패키지가 아닌 파일이 남았으면 `DirectoryNotEmpty` → AlreadyExists, 기록은 남긴다)다. 디스크에 이미 없으면 기록만 지운다.
      - 성공하면 Revision이 오른다. 준비한 게시와 그 확정 사이에 부르지 않는다(AddFolder와 같다).
      - 이름 대조는 비교 키(대소문자 무시)이고, 디스크 이름과 단계에 남는 이름은 폴더 기록의 이름이다(`removedPath` — 대소문자만 다른 path로 지워도 undo가 원래 이름으로 다시 만든다).
    - `EditorAssetSession::RemoveFolder(path, report)`: 쓰기 구간 안에서 색인 `RemoveFolder`를 부르고 단계 하나(`AssetOperationKind::RemoveFolder`, before = 지운 폴더 기록의 경로)를 남긴다. 묶음 안이면 묶음 기록에 붙는다.
      - 색인에 없는 열린 패키지(저장하지 않은 새 패키지·missing — `FindPathOwner(path, {}, true)`)가 그 아래에 있으면 AlreadyExists(report.id = 그 id)다. 디렉터리 이동의 점유 검사와 같다.
      - 되돌리기는 `AssetIndex::AddFolder`(디스크 폴더와 기록을 다시 만든다)다. AlreadyExists는 그 자리가 디스크 디렉터리일 때만 성공이다. 파일이 그 이름이나 조상 자리를 차지했으면 Warning과 AlreadyExists다(폴더가 되살아나지 않았다).
      - 다시 하기는 같은 `RemoveFolder`다(기록을 새로 남기지 않는다). 기록이 이미 없으면(NotFound — 밖에서 지워 감시가 뺐다) 목표가 이뤄졌으므로 Info와 성공이다(되돌리기의 AlreadyExists와 대칭).
      - 단계 본체는 스스로 쓰기 구간을 연다(묶음 되돌리기 `RevertGroupStep`도 부른다 — 구간은 겹쳐도 된다).
      - 폴더 하나만 지운다. 하위 폴더는 부르는 쪽이 깊은 것부터 하나씩 지운다 — 단계가 폴더마다 하나라 undo가 거꾸로(얕은 것부터) 다시 만든다.
      - 마운트 제한은 부르는 쪽 몫이다(Asset Browser는 `/Game`만 — 12).
      - 오류: 열리지 않음 InvalidArgument, 경로 규칙 InvalidPath(마운트뿐인 "/Game"도), 열린 패키지 점유 AlreadyExists, BeginWrite·색인의 오류.
    - 기록 제목: 폴더 단계가 하나라도 있으면 "Delete Folder"다. 수는 대상 폴더(다른 폴더 단계 아래가 아닌 것) 수다 — 안의 에셋·하위 폴더 단계는 세지 않는다. 대상이 하나면 그 이름("Undo Delete Folder 'Box'"), 여럿이면 "Undo Delete Folder 2 Items"다.
    - 주의(UE와 같은 한계): 탐색기가 만든 숨은 파일(desktop.ini·Thumbs.db)이나 이름 규칙에 어긋난 빈 하위 디렉터리가 있으면 화면에는 비어 보여도 AlreadyExists로 남는다. 12의 Warning이 알린다.
12. **폴더 삭제 흐름(PA1c — UE `AssetViewUtils::DeleteFolders`).**
    - 대상: 폴더 메뉴의 대상 폴더들(STD182). 한 폴더가 다른 대상의 자손이면 조상만 남긴다.
    - 모으기: 대상 아래(하위 폴더 포함) 에셋 전부와 폴더 전부(대상 포함 — 깊은 것부터)를 모은다.
    - 대상 폴더 기록이 색인에 없으면 실패 알림(NotFound)과 Warning("The folder '{Path}' is not in the asset index")이다(조용히 끝내지 않는다).
    - 확인: 에셋이 있으면 YesNo 대화상자(제목 "Delete")를 묻는다. 대상이 하나면 "Delete folder '{Path}'?"(전체 논리 경로 — UE `PathsToDelete[0]`), 여럿이면 "Delete {Count} folders?"다. No면 아무것도 하지 않는다. 빈 폴더만이면 묻지 않고 바로 지운다(UE와 같다).
    - 이어 22.5절 삭제 흐름의 물음을 그대로 묻는다: dirty 편집 버리기(ConfirmDiscard), 에셋 삭제 확인(참조자·Force). 어느 물음이든 취소하면 아무것도 지우지 않는다(UE `ObjectTools::DeleteObjects`의 두 번째 대화상자와 같다).
    - 지우기: 묶음 하나 안에서 에셋을 22.5절 삭제 흐름으로 지운다(peers = 모은 에셋 전부 — 서로 참조는 막지 않는다, 바깥 참조자면 그 흐름의 확인·Force를 쓴다). 모두 지워졌을 때만 폴더를 깊은 것부터 `RemoveFolder`로 지운다. 에셋 지우기가 실패하면 그 흐름의 실패 처리(오류 대화상자·이미 지운 것은 기록에 남음)를 따르고 폴더는 그대로 둔다(UE와 같다 — 모두 지웠을 때만 성공).
    - 폴더 단계가 AlreadyExists면 그 폴더와 조상은 남기고 Warning이다. 이미 지운 것은 기록에 남는다. 문구는 원인마다 다르다:
      - 열린 저장 안 한 패키지(report.id 있음): "The folder '{Path}' holds an unsaved new asset; it was kept".
      - 그 밖(패키지가 아닌 파일·하위 디렉터리): "The folder '{Path}' still has files that are not assets; it was kept".
      - 다른 오류는 삭제 흐름의 실패 처리(오류 대화상자)와 같다.
    - 끝나면 모델을 다시 만든다. 지운 폴더가 지금 폴더(또는 조상)면 남은 가장 가까운 조상으로 간다(지금 Rebuild 규칙 — 22.5절 ST8a4 10).
    - 켜짐: 동작이 쉬고, 대상이 모두 `/Game` 아래이며 마운트 뿌리가 아니다. 단축키는 Generic Delete(트리를 마지막으로 눌렀으면 지금 폴더 — F2와 같은 규칙).
13. **폴더 Save All(PA1c — UE `FPathContextMenu::ExecuteSaveFolder`).**
    - 셸이 공개 서비스 `ShellContentSaving`(EditorFramework 공개, `PanelContext::saving`)을 준다. `SaveUnder(Span<StringView> folders)`는 그 폴더들 아래 dirty 에셋 패키지(ShellAssetEditing)와 dirty 레벨(EditorLevelSession — 레벨 패키지 경로가 그 아래)을 저장한다. 첫 실패에서 멈추고 오류 대화상자를 띄운다(Save Content 물음의 실패 표시와 같다).
    - 켜짐: 대상 아래 dirty 패키지가 하나라도 있을 때다(`HasDirtyUnder`). 없으면 꺼짐 — UE는 늘 켜 두지만 할 일이 없는 항목을 끈다(36.6절 8).
    - 모양(PA1c2): 공개 머리 `EditorFramework/Shell/ShellContentSaving.h`는 추상 클래스다(셸 비공개 `ShellFolderSaving`이 Save Content 물음 `ShellSaveContent`, 편집 레벨 세션, 레벨 저장 콜백 `ShellLevels::SaveLevel`로 구현한다 — 시험은 레벨 세션 `Save`를 콜백으로 준다). `SaveUnder`는 모두 저장하면 참이고, 실패는 대화상자를 띄우고 거짓이다(`ShellLevels::SaveLevel`과 같은 꼴).
    - 순서: 에셋 패키지(Save Content 행 순서) 다음 레벨이다. 에셋 저장이 실패하면 레벨은 저장하지 않는다. 아래인지는 논리 경로가 `<폴더>/`로 시작하는지다(대소문자 무시 — 폴더 자신과 같은 경로는 아래가 아니다). 에셋 편집이 시작되지 않았으면 에셋 패키지는 없다(레벨만).
    - 읽기 전용 레벨(`EditorLevelSession::IsReadOnly`)은 대상이 아니다(주 메뉴 Save가 꺼지는 `ShellLevels::CanSave`와 같다). 켜짐에 들지 않고, 저장하면 Warning을 남기고 건너뛴다.
    - 목록을 얻지 못하면 HasDirtyUnder는 참이다(Warning — 눌러서 오류를 보게 한다). SaveUnder는 Error와 거짓이다. 열린 레벨의 경로를 찾지 못하면 NotFound다. Asset Browser가 폴더 경로 목록을 만들지 못하면 Save All은 꺼진다(Warning).
    - 메뉴: Bulk Operations 맨 앞 "Save All"(툴팁 UE "Saves all modified assets in this folder."), 폴더 메뉴 대상 전부(All 행에는 없다). 셸 서비스가 없으면(셸 밖 시험) 항목이 없다. 동작(이동·이름 바꾸기·삭제)이 도는 동안은 꺼진다(Delete와 같다).
    - 쓸 수 없는 폴더(`/Engine` 아래 — UE `bCanBeModified`가 거짓)에는 Save All·Delete 항목이 없다. UE는 Bulk Operations 묶음을 만들지 않고, Reference Viewer는 `FindOrAddSection`으로 그 묶음을 다시 만들어 남는다(`PathContextMenu.cpp` 282행, `AssetManagerEditorModule.cpp` 1412–1424행). Rocks도 Reference Viewer만 남긴다.
14. **배치 목록 모양(PA2a — STD184).**
    - `Volume`: World 공개 `World/Volume.h`, `ROCKS_CLASS(Abstract)`, `Actor` 파생이다. UE `AVolume`은 `ABrush` 파생이지만 Rocks에는 brush가 없다(36.6절 12). `PhysicsVolume`(World)·`NavMeshBoundsVolume`·`NavModifierVolume`(Navigation)의 부모를 `Volume`으로 바꾼다. 타입 ID와 필드는 그대로다.
    - `PlacementCatalog`(LevelEditor 비공개 `Placement/PlacementCatalog.h`): 생성 인자는 allocator와 `TypeRegistry`다. `Collect(PlacementCategory, Span<StringView> recent, Array<PlacementItem>& out)`가 한 분류의 항목을 채운다. 항목은 `type`(TypeId), `typeName`(도구 이름), `displayName`(`TypeDisplayName`), `icon`(아래)이다.
    - 분류 `PlacementCategory`: Recent, Basic, Lights, Shapes, VisualEffects, Volumes, All(UE 순서 — Favorites는 PA7a).
    - 표(UE `PlacementModeModule.cpp` 항목 순서, Rocks 타입 이름):
      - Basic: `Actor`·`Character`·`Pawn`·`PointLight`·`PlayerStart`·`TriggerBox`·`TriggerSphere`.
      - Lights: `DirectionalLight`·`PointLight`·`SpotLight`·`RectLight`·`SkyLight`.
      - Shapes: 비어 있다(PA7b까지 하위 메뉴가 없다).
      - VisualEffects: `PostProcessVolume`·`SkyAtmosphere`·`VolumetricCloud`·`HeightFog`(UE `AExponentialHeightFog`)·`LocalFogVolume`·`SphereReflectionCapture`·`BoxReflectionCapture`·`PlanarReflection`·`DecalActor`. 지금 없는 넷(`PostProcessVolume`·`VolumetricCloud`·`LocalFogVolume`·`PlanarReflection`)은 아래 규칙으로 빠지고 Info다. 생기면 표를 고치지 않아도 나온다.
      - Volumes: `Volume` 파생 가운데 고를 수 있는 것, All: `Actor` 파생 가운데 고를 수 있는 것. 둘 다 표시 이름 byte 순(같으면 TypeId 순 — 결정적)이다.
      - Recent: 주어진 이름 순서다(PA2b가 설정에서 읽는다).
    - 게임 틀 Actor는 NotPlaceable이다(UE와 같다): `Controller`(파생 `PlayerController`·`AiController` 상속 — UE `AController`), `GameDirector`(UE `AGameModeBase`), `GameState`(UE `AGameStateBase`), `PlayerState`(UE `APlayerState`), `CameraDirector`(UE `APlayerCameraManager`). PA2a가 Gameplay 클래스에 지정자를 붙인다.
    - 고를 수 있는 타입: 등록된 클래스이고 `Actor` 파생이며 Abstract·Deprecated·NotPlaceable이 아니다. 표·Recent 항목은 HiddenInPicker도 받고(이름으로 고른 것이다), Volumes·All은 HiddenInPicker를 거른다(STD184).
    - 표·Recent 항목이 고를 수 없으면(없는 이름·빈 이름 포함) 빼고, catalog 수명 동안 이름마다 한 번 Info "The placement entry '{Type}' is not a registered placeable actor type; it is left out"을 남긴다.
    - 아이콘: 클래스 아이콘 표(코드 상수 — 36.3절 4의 처음 묶음 이름)에서 자신부터 부모(`TypeSchema::baseType`) 사슬을 올라 처음 만나는 이름의 `ClassIcons/<이름>`이다. `Actor`는 표에 늘 있다.
15. **배치 동작·Recent 모양(PA2b — STD186·36.3절 6).**
    - `OutlinerActions::PlaceActor(target, revision, type, typeName, tryoutRunning)`: 결과의 `created`가 새 Actor다.
      - 거부: 대상이 유효하지 않으면(열린 레벨 없음) Rejected·UnknownDocument, `tryoutRunning`이면 Rejected·NotPermitted다. Tryout 상태는 부르는 쪽이 준다(PA3 메뉴가 셸 Tryout 상태를 본다 — LevelEditor에는 Tryout 길이 없다).
      - 흐름: 범위 "Create Actor"(`BeginTransaction` — UE 배치 패널 항목 클릭과 같다) 안에서 `SpawnActor(type, select = true)`, type이 `Actor`이면 `AddComponent(SceneComponent)`(루트 없는 Actor의 첫 SceneComponent는 루트가 된다 — `AddComponentRecorded`), 이어 label `SetProperty`, 그리고 `EndTransaction`이다. 중간 실패는 범위를 취소한다. undo는 하나다.
      - label은 `MakeUniqueLabel(world, typeName, ignore, out)`이다(Spawn 전에 정한다 — 새 Actor는 아직 없으므로 ignore는 빈 handle, 파괴 대기 Actor는 비교에서 뺀다. label이 빈 Actor는 Outliner가 보이는 이름과 같이 타입 도구 이름으로 비교한다 — UE `GetActorLabel(true)`가 빈 label을 클래스 기본 label로 채우는 것과 같다. base는 out을 가리키면 안 된다)(UE `FActorLabelUtilities::SetActorLabelUnique`·`SplitActorLabel` — `EditorEngine.cpp` 6558–6614행). 겹치지 않으면 그대로다. 겹치면 끝 숫자를 나눠(없으면 1) 하나씩 올리며 처음 비는 이름이다. 비교는 World 전체 Actor label(새 Actor 제외)과 ASCII 대소문자 무시다(UE `FString` 비교와 같다). 끝 숫자는 `LabelMaxIndexDigits` = 9자리까지 읽는다(36.6절 13). 빈 이름·상한(`Actor::MaxLabelBytes`)을 넘는 결과는 InvalidArgument다.
      - 비용: Actor를 한 번 훑는다(O(n) — 1M Actor 레벨에서도 배치 한 번이 멈추지 않아야 한다). 훑는 동안 label은 Actor를 빌린 안에서만 본다(StringView를 밖으로 들고 나오지 않는다). 모으는 것은 base와 같은 label이 있는지와, `<앞부분><숫자>` 꼴(앞부분 대소문자 무시, 숫자는 앞 0 없음)인 label의 숫자 가운데 시작 숫자보다 큰 것이다. 그 숫자들로 시작 숫자 다음의 처음 비는 숫자를 고른다(UE가 하나씩 올리며 처음 비는 것을 찾는 결과와 같다).
      - Spawn 뒤 label 필드 경로를 찾지 못하면 계약 위반이라 Error를 남기고 범위를 취소한다(Rejected·UnknownField).
    - `PlacementRecent`(비공개): 이름 목록(상한 `PlacementRecentMax` = 20). `Push(name)`는 맨 앞에 넣고, 같은 이름(대소문자 무시)이 있으면 그 항목을 `name` 철자로 바꿔 앞으로 옮기고(UE `AddToRecentlyPlaced`는 같은 항목을 지우고 새 항목을 앞에 넣는다), 넘치면 끝을 버린다. 할당 실패면 목록은 그대로다. 메뉴는 앞 `PlacementRecentVisible` = 5개를 보인다(PA3). `Assign`(설정에서 읽기)이 빈 이름·겹치는 이름·상한 뒤 이름을 빼면 뺀 수로 Info 한 번을 남긴다(36.3절 6 — 손으로 고친 사용자 파일이 조용히 줄지 않게).
    - 설정 `PlacementUserSettings`(LevelEditor 공개 `LevelEditor/PlacementUserSettings.h`, `Settings(Branch="Editor", Section="Placement")`, 필드 `recentlyPlaced` — `Array<String>`, UserConfig, Edit 아님): LevelEditor 모듈이 `RegisterSettings`로 등록한다.
    - `PlacementPreferences`(비공개 — `InspectorPreferences`와 같은 꼴): Attach·Release·`Values`, `SetRecent(names)`는 사용자 층 입력 `{"Placement":{"recentlyPlaced":[...]}}`(JsonWriter로 쓴다)을 전용 태그 `"placement"`로 `ReplaceLayerText`해(앞 입력을 빼고 새 입력 하나 — 배치마다 입력이 쌓이지 않는다. Inspector 토글과 달리 배치는 자주 일어난다) Sync한 뒤 사용자 파일을 저장한다(저장은 사용자 층을 합친 값을 쓰므로 태그와 무관하다). 사용자 층 폴더가 없으면(Unsupported) 메모리 값만 두고 Info 한 번이다. 마지막 Release는 config 값을 자기 값으로 복사한다. 할당 실패면 자기 값은 비고 Warning이다.

16. **Add 콤보·Import Content(PA3a — STD187 (1)의 Get Content, 36.3절 5).**
    - Tryout 상태 공개: `ShellTryoutState`(EditorFramework 공개 `Shell/ShellTryoutState.h`, UE `UEditorEngine::IsPlaySessionInProgress` 대응) — `virtual bool IsTryoutInProgress() const noexcept`. 셸 `ShellTryout`이 구현한다(`NeedsFrames` — 세션이나 시작 요청이 있음). `PanelContext::tryout`·`PanelServices::tryout`(`const ShellTryoutState*`, 셸 수명 — 없을 수 있다)으로 준다.
    - 메뉴 문맥: `LevelEditorMenuContext`(EditorFramework 공개 `Menus/LevelEditorMenuContext.h`, UE `ULevelEditorMenuContext`) — `MenuContextName` "LevelEditorMenuContext", 칸 `levels`(`EditorLevelSession*`)·`types`(`TypeRegistry*`)·`settings`(`config::ConfigContext*`)·`tryout`(`const ShellTryoutState*`). 모두 없을 수 있다. 셸 주 툴바가 채우기 문맥에 넣는다(셸 수명). 배치 묶음(PA3b)이 찾는다.
    - Add 콤보: `ShellToolBar`가 묶음 `Content`에 하위 메뉴 항목 `AddContent`(글 "Add", 툴팁 "Quickly add to the project.", 아이콘 `Toolbar/AddContent` — `Engine/Content/Editor/Icons/Toolbar/AddContent.svg`, 정육면체와 +, 36.3절 4 아이콘 규칙)를 둔다. 하위 메뉴는 `Shell.MainToolBar.AddQuickMenu`(셸 등록)다. 왼쪽 툴바는 글자를 보이지 않으므로 아이콘과 펼침 표시만 보인다(36.6절 14).
    - Get Content: 셸이 묶음 `GetContent`(제목 "Get Content")에 동작 항목 `ImportContent`(글 "Import Content...", 툴팁 "Import Content into a specified location" — UE 문구)를 둔다. 켜짐은 `ShellAssetBrowsing::CanOpenPathDialog()`다. 누르면 경로 대화상자(폴더 모드, 제목 "Choose a location to import the content into", 기본 폴더 `/Game`)를 열고, OK면 `ShellAssetBrowsing::ImportInto(folder)`다. 실패는 Error 로그와 셸 오류 대화상자 "The content could not be imported into '{Path}' ({Error})."다.
    - `ShellAssetBrowsing::ImportInto(folder)`: `ShowAsset`과 같은 보이기 흐름(걸린 provider가 없으면 대체 보이기 — Content Drawer, 주 provider 자리를 앞에 냄)을 거쳐 주 provider의 `AssetBrowsingProvider::ImportInto(folder)`를 부른다. 오류: 그래도 걸린 것이 없으면 NotReady, provider 오류.
    - `AssetBrowsingProvider::ImportInto(folder)`(새 순수 가상): Asset Browser 보기가 검색·형식 필터를 풀고 그 폴더로 가서(Navigate) 그 폴더 대상의 파일 열기 대화상자(Import — 22.5절과 같은 흐름)를 연다. 오류: 색인에 없는 폴더 NotFound, 임포트할 수 없는 폴더(`/Engine`·임시 폴더) InvalidArgument, 임포트할 수 없는 세션(임포터 없음·엔진 전용 — Warning) NotReady, 임포트가 이미 도는 중 Busy. 임포트 파일 대화상자 실패는 보기가 자기 오류 대화상자로 알린다(22.5절과 같다).
    - 메뉴 이름·묶음·항목 이름은 `ShellMenuNames.h`의 상수다(`ShellAddQuickMenuName`·`ShellAddGetContentSection`·`ShellAddImportContentEntry`). LevelEditor가 더하는 묶음 이름(`PlaceActors`·`Recent`)도 같은 파일의 `ShellAddPlaceActorsSection`·`ShellAddRecentSection`이다(셸 self-test가 순서를 본다 — 개정 11).
    - `ShellAssetBrowsing::OpenPathDialog` 헤더 주석의 "폴더 두 번 누르기는 OK"를 지운다(38장 개정 5 — 두 번 누르기는 펼침).
17. **배치 메뉴(PA3b — STD187 (1)의 Place Actors·Recent, (2) Outliner Place Actor).**
    - LevelEditor 모듈이 `Shell.MainToolBar.AddQuickMenu`에 동적 묶음 둘을 더한다(모듈 소유 토큰 — 내려가면 빠진다):
      - `PlaceActors`(제목 "Place Actors"): 분류 Basic·Lights·Shapes·Visual Effects·Volumes·All을 차례로 하위 메뉴로 둔다(항목이 없는 분류는 두지 않는다). 하위 메뉴 항목은 표시 이름·클래스 아이콘이다.
      - `Recent`(제목 "Recent"): 앞 `PlacementRecentVisible` = 5개를 메뉴에 바로 둔다. 없으면 묶음이 보이지 않는다.
      - Place Actors Panel 항목은 PA5에서 Recent 앞에 더한다.
    - 묶음은 채우기 문맥의 `LevelEditorMenuContext`를 찾는다. 없거나 `types`가 없으면 Warning 뒤 묶음이 비고, `levels`가 없으면 항목이 꺼진다.
    - 목록은 채울 때마다 `PlacementCatalog(allocator, *types)`를 새로 만든다(메뉴를 열 때 한 번 — 타입 등록부가 바뀌어도 낡지 않는다). 빠진 이름 Info는 모듈 수명의 "남긴 이름" 집합으로 이름마다 한 번이다(메뉴를 열 때마다 되풀이하지 않는다).
    - 항목 켜짐: 열린 레벨이 있고 Tryout 중이 아님(`tryout->IsTryoutInProgress()`가 거짓)이다. 꺼진 항목 툴팁은 "Open a level to place actors."·"Stop the tryout to place actors."(STD186), 켜진 항목 툴팁은 타입 설명(편집 블록 Help — `TypeHelpText`, 없으면 표시 이름)이다.
    - 누르면 `OutlinerActions::PlaceActor`(열린 레벨 대상·지금 revision·Tryout 상태)다. 성공하면 Recent 앞에 넣는다(`PlacementPreferences::SetRecent` — 모듈이 하나를 쥐고 쓸 때마다 `settings`에 Attach·Release). 거부·실패는 Warning(상태·이유)이고 대화상자는 없다(UE도 로그만).
    - Outliner는 문서 선택이 Outliner 밖에서 바뀌면(트리 선택이 아닌 원인) 다시 만든 뒤 마지막으로 고른 항목을 보이게 굴린다(UE `SSceneOutliner::OnLevelSelectionChanged` → `ScrollItemIntoView`). 새 Actor 배치가 그 경우다.
    - Outliner 문맥 메뉴(`LevelEditor.Outliner.ContextMenu`)에 동적 묶음 `PlaceActors`(제목 없음)를 `History` 앞에 더한다: 하위 메뉴 "Place Actor"(같은 분류 하위 메뉴). 빈 자리·Actor 위 모두 보인다. Outliner는 PanelContext로 `LevelEditorMenuContext`를 만들어 채우기 문맥에 넣는다(`PanelContext::tryout`).
    - 묶음 채우기 코드는 `Placement/PlacementMenus.cpp`(툴바·Outliner 공용)다.
    - 구현 세부(개정 10):
      - `PlacementMenus`(LevelEditor Private `Placement/PlacementMenus.h`): 모듈이 하나를 쥔다(남긴 이름 집합·`PlacementPreferences`). `Register(registry, owner)`가 Outliner 메뉴와 같은 모듈 소유 토큰으로 세 동적 묶음(Add 메뉴 `PlaceActors`·`Recent`, Outliner `PlaceActors`)을 더한다.
      - `PlacementCatalog`는 남긴 이름 집합을 밖에서 받는 생성자를 더한다(`PlacementCatalog(allocator, types, leftOut)` — 메뉴를 열 때마다 새로 만든 목록이 같은 이름 Info를 되풀이하지 않는다). 받지 않는 생성자는 자기 집합을 쓴다(시험).
      - `PlacementItem::help`: 타입 도움말(`TypeHelpText` — 편집 블록 Help, 없으면 빈 값). 켜진 항목 툴팁은 help, 비었으면 표시 이름이다.
      - 툴팁은 메뉴를 채울 때 정한다(열린 메뉴의 툴팁은 그대로 — 켜짐은 `canExecute`가 그때그때 본다). 이유 우선순위는 레벨 없음 → Tryout 중이다.
      - `OutlinerEditTarget::level`(새 Actor를 둘 편집 레벨 — 비면 영구 Level): PA2b `PlaceActor`가 빈 `SpawnParams`로 영구 Level에 놓아 열린 레벨(Outliner)에 보이지 않던 것을 바로잡는다. `MakeOutlinerLevelTarget`이 세션의 `Level()`을 넣는다.
      - `PlacementMenus::PlaceActor(allocator, context, type)`(정적 — 메뉴 동작과 Outliner self-check가 같은 길): 문맥의 레벨 세션으로 Outliner 대상(`MakeOutlinerLevelTarget` — `Outliner/OutlinerLevelTarget.h`, `OutlinerView::Target`과 공용)과 지금 revision을 만들고, `types->Acquire(type)`의 도구 이름을 label 바탕으로 `OutlinerActions::PlaceActor`를 부른다. 타입을 읽지 못하면 Warning 뒤 빈 이름(Rejected·InvalidValue)이다.
      - 메뉴 동작은 성공하면 Recent를 갱신한다(`settings`가 있으면 Attach → `PlacementRecent` Assign·Push → `SetRecent` → Release, 없으면 메모리 값만 — Info 한 번). Recent 갱신 실패는 Warning이다(배치는 그대로).
      - 문맥이 없거나(`LevelEditorMenuContext` 못 찾음) `types`가 없으면 묶음은 Warning 뒤 비고 성공으로 끝난다(그 묶음만 빠지는 실패가 아니라 빈 묶음 — 같은 메뉴를 열 때마다 같은 Warning).
      - 하위 메뉴(분류)는 열 때 목록을 다시 모은다(UE `GenerateCategorySubMenu`와 같다). 위 메뉴는 분류가 비었는지 보려고 한 번 모은다.
      - 항목 동작 delegate는 (모듈 객체·문맥 값·타입 id)를 쥐어 inline 한도를 넘으므로 `TryCreateLambda(allocator)`로 만든다. 만들지 못하면 채우기 오류(그 묶음만 Warning 뒤 빠짐)다.
      - Outliner: `OutlinerView::SetMenuContext(LevelEditorMenuContext)`(Outliner 패널 공장이 `PanelContext`의 levels·types·settings·tryout으로 준다). 문맥 메뉴를 채울 때 `MenuFillContext`에 OutlinerView와 함께 넣는다.
      - 밖에서 바뀐 선택: Outliner가 자기 트리 선택을 문서로 보내는 동안(`applyingSelection_` 표지)이 아닌 문서 선택 바뀜이면 다음 프레임 일(다시 만들기 뒤)로 마지막 고른 항목을 보이게 굴린다. 접힌 조상은 펼친다(UE `ScrollItemIntoView`). 탭이 숨어 프레임 일을 걸 수 없으면 요청을 남긴다(다음 프레임 일·`FlushRebuild`가 한다 — UE도 요청으로 남긴다). 미룬 다시 만들기를 지금 하는 `FlushRebuild`도 이 일을 한다(self-check).
      - 설정에 붙지 못하면(설정 struct 미등록·다른 문맥) 붙이기 Warning은 한 번이고 그 뒤로는 메모리 값만 쓴다(Info 한 번 — 메뉴를 열 때마다 되풀이하지 않는다).

18. **선택 명령·주 메뉴 Select(PA4a — STD188 주 메뉴, 36.3절 7).**
    - 선택 계산 `LevelSelection`(LevelEditor `Private/Selection`): 대상 레벨(`OutlinerEditTarget::level`)의 Actor만 본다(Outliner 행과 같은 거름 — 파괴 대기 제외, `Actor::GetLevel()`이 그 레벨). 결과는 새 선택 목록이고 `OutlinerActions::Select`(Replace) 한 번으로 적용한다(기록 "Select" 하나, 선택이 같으면 기록 없음 — `EditCommands::Select`).
      - All: 레벨 Actor 전부(UE `edactSelectAll`).
      - None: 빈 목록.
      - Invert: 레벨 Actor 가운데 고르지 않은 것(UE `edactSelectInvert`).
      - Children(recurse): 지금 선택 + 고른 Actor들에 붙은 자식(recurse면 자손 전부 — UE `edactSelectAllChildren`, 지금 선택을 남기고 더한다).
      - SameClass: 지금 선택 + 고른 Actor들의 타입과 정확히 같은 타입 Actor(UE `edactSelectOfClass` — 하위 타입은 넣지 않는다, 더한다).
      - 순서: 지금 선택 순서를 먼저 두고 새로 더한 것은 레벨 훑기 순서(`World::ForEachActor`)다.
      - 적용 거부: 고른 Actor가 필요한 종류(Children·Descendants·SameClass)인데 지금 선택에 대상 레벨의 살아 있는 Actor가 없으면(모두 다른 레벨·파괴 대기) Rejected·NoTargets이고 선택을 바꾸지 않는다(UE는 고른 Actor가 없으면 아무것도 하지 않는다).
    - 명령 셋 `LevelEditor`(UE binding context `LevelEditor`): LevelEditor 모듈이 Startup에 셋을 만들어 셸 명령 등록부에 등록한다(부모 `Strata.Generic` — 충돌 범위, 범주 "Level Editor"). id 도메인은 `LevelEditorIds.h`의 `LevelEditorCommandDomain`이다.
      | 명령 | 글 | 설명 | 기본 단축키 |
      |---|---|---|---|
      | `LevelEditorSelectNoneCommand` | Unselect All | Unselects all actors | Escape |
      | `LevelEditorInvertSelectionCommand` | Invert Selection | Inverts the current selection | 없음 |
      | `LevelEditorSelectImmediateChildrenCommand` | Select Immediate Children | Selects immediate children of the current selection | Ctrl+Alt+D |
      | `LevelEditorSelectAllDescendantsCommand` | Select All Descendants | Selects all descendants of the current selection | Ctrl+Shift+D |
      | `LevelEditorSelectAllOfSameClassCommand` | Select All Actors of Same Class | Selects all the actors that have the same class | Ctrl+Shift+A |
      글·설명·단축키는 UE `FLevelEditorCommands`(LevelEditorActions.cpp 4597–4602행)와 같다. Select All은 Generic `GenericSelectAllCommand`(Ctrl+A)다.
    - 켜짐: 열린 레벨이 있어야 한다(전부). Children·Descendants·Same Class는 고른 Actor가 있어야 한다(UE `CanSelectAllActorsOfClass`). Tryout 중에도 켜진다(고르기는 레벨을 바꾸지 않는다 — UE도 PIE 중 편집 월드 선택이 된다). 판정은 `LevelSelection::CanApply(document, kind)` 하나다(주 메뉴와 Outliner 명령이 같이 쓴다 — 문서가 없으면 거짓).
    - 주 메뉴 `Select`: LevelEditor 모듈이 메뉴 `LevelEditor.MainMenu.Select`를 등록하고 `Shell.MainMenu`에 하위 메뉴 항목 "Select"를 Before `Help`로 더한다(UE `ExtendMenuBar` — Build·Select는 Help 앞). 막대는 File·Edit·Window·Select·Help다.
      - 한 동적 묶음(이름 `Select`, 머리 없음 — UE 이름 없는 묶음)이 채운다: Select All, Unselect All, Invert Selection, Hierarchy 하위 메뉴(머리 "Hierarchy": Select Immediate Children·Select All Descendants), 구분선, All of Same Class(UE 메뉴 글 "All of Same Class").
      - 항목은 메뉴 동작(채우기 문맥의 `LevelEditorMenuContext` — 레벨 세션으로 대상을 만든다)이고 단축키 칸은 명령 바인딩에서 읽는다(재지정을 따른다). 문맥이 없으면 묶음이 비고 Warning은 없다(셸 밖 시험 메뉴).
      - 셸 주 메뉴 막대 채우기 문맥에 `LevelEditorMenuContext`를 넣는다(`ShellMenuBar::AddMenuContext` — 툴바와 같은 값).
    - 단축키: Outliner가 `LevelEditor` 셋의 명령 목록을 하나 더 쥐고(Generic 목록 다음으로 키를 넘긴다) 다섯 명령을 자기 대상으로 매핑한다. Outliner의 Ctrl+A는 트리 자체의 모두 고르기(보이는 행 — UE `STreeView`와 같다)이고, 레벨 전부는 주 메뉴 Select All이다. 문맥 메뉴 채우기 문맥에도 넣는다(PA4b 명령 항목). 셋이 없으면 Warning 뒤 그 키만 빠진다.
      - Tryout 키 양보: Tryout이 도는 동안(`ShellTryoutState::IsTryoutInProgress`) `Strata.PlayWorld` 셋에 지금 묶인 chord(`BindingManager::FindByChord`의 결과 셋이 PlayWorld)는 `LevelEditor` 목록이 보지 않고 위로 넘긴다 — 창 단위 Tryout 목록이 받는다(Escape는 Stop). UE는 PlayWorld 목록을 레벨 편집 목록 앞에 둔다(`SLevelViewport.cpp` 809행, `SLevelEditor.cpp` 154행). 셋이 없거나 Tryout이 아니면 양보하지 않는다.
      - 셋이 없을 때 Warning은 주 메뉴 Select 채우기에서 모듈 수명 동안 한 번이다(메뉴를 열 때마다 되풀이하지 않는다). Generic 셋이 없을 때 모듈 Startup Error는 한 번이다.
19. **Actor Options 묶음(PA4b — STD188 `ActorOptions`).** Outliner 문맥 메뉴 동적 묶음 `ActorOptions`(머리 "Actor Options", ActorEdit 뒤·PlaceActors 앞): Select Immediate Children(고른 Actor에 붙은 자식이 있을 때만 — `LevelEditor` 명령 항목), Attach To 하위 메뉴(36.3절 8), Detach(고른 것 가운데 붙은 것이 있을 때 — `LevelEditorDetachCommand` "Detach", UE `DetachFromParent`). 세부(개정 17 — UE `LevelEditorContextMenu.cpp` 497–556·1353–1440·1843–1867행, `LevelEditorActions.cpp` 820–880·1755–1815·4539행):
    - 묶음 자리: Outliner 메뉴 동적 묶음 `ActorOptions`(`OutlinerMenuSection::ActorOptions`, 머리 "Actor Options")를 `ActorEdit` 뒤에 넣는다(`MenuInsertPosition::After` — 그 뒤 `PlaceActors`·`History`). 문서 선택에 대상 레벨 Actor가 하나라도 있을 때만 채운다(빈 자리 메뉴에는 없다 — STD188). 대상은 지금 문서 선택(대상 레벨 Actor만 — 36.6절 20과 같다)이다.
    - Select Immediate Children: `LevelEditor` 셋 `LevelEditorSelectImmediateChildrenCommand` 명령 항목(글·단축키는 범위 목록 — PA4a). 고른 Actor 가운데 붙은 자식 Actor(루트에 붙은 Actor — `AttachParentActor`가 그것인 Actor)가 있을 때만 둔다(UE `AddSelectChildrenEntry` — 메뉴가 붐비지 않게).
    - Attach To 하위 메뉴(글 "Attach To" — 36.3절 8): 늘 둔다(UE와 같다).
      - 고른 것 가운데 붙은 Actor가 있으면 맨 위에 "None" 행(Detach 명령 — UE `FillActorMenu`의 `DetachFromParent` "None")을 둔다.
      - 그 아래 Actor 선택기(`OutlinerActorPicker` — UE `SceneOutlinerModule::CreateActorPicker`, 메뉴 위젯 항목 `MenuBuilder::AddWidget`): 맨 위 검색 상자(열릴 때 초점 — UE `bFocusSearchBoxWhenOpened`), 아래 후보 목록(클래스 아이콘 + 보이는 이름 — Outliner 행과 같은 이름 규칙, 높이 상한 400 — UE `MaxHeight(400)`, 넘으면 굴림). 너비는 내용에 맞추되 줄지 않는다(UE `SOnlyExpandsBox` — 처음 400).
      - 후보: 대상 레벨의 살아 있는 Actor 가운데 고른 Actor 모두에 대해 `CheckAttachActor(world, 고른 것, 후보)`가 Allowed인 것(UE `IsAttachableActor` — 자기·자손·루트 없음·이미 그 부모·Mobility 거부가 빠진다)이다. 보이는 이름 순(ASCII 대소문자 무시, 같으면 handle 순)이다. 검색은 보이는 이름의 대소문자 무시 부분 글이다(빈 검색은 전부). 계산은 `OutlinerActions::AttachCandidates(world, level, selected, filter, out)`(시험할 수 있게 화면 밖 정적 함수)다.
      - 후보를 누르면(또는 목록에서 키보드로 고르고 Enter, 또는 글이 있는 검색 상자에서 Enter를 눌렀는데 맞는 후보가 하나뿐이면 그것 — UE `SSceneOutliner::OnFilterTextCommitted`·`FActorPickingMode::OnFilterTextCommited`) 메뉴 전체를 닫고 `OutlinerActions::Attach(고른 것, 후보)`(범위 "Attach actors" — UE `AttachToSocketSelection`)를 한다. 실패는 Warning 로그다(Outliner 끌어 놓기와 같다). 후보가 없으면 목록이 빈다(UE와 같다 — 빈 글 없음).
    - 구현 세부(개정 19):
      - 레벨 Actor 거름은 `OutlinerActions::IsLevelActor(world, level, actor)`(빈 level은 영구 Level — 빈 handle·파괴 대기·다른 레벨 거짓) 하나를 `AttachCandidates`·`LevelSelection`·Outliner 메뉴가 같이 쓴다.
      - 선택기 검색 상자는 Outliner 검색 상자와 같다(개정 20): 힌트 "Search..."(`OutlinerSearchHintText` — 키 `Outliner.SearchHint`, UE `SSceneOutliner` "Search..."), 글자 바뀜은 늦춰 알린다(UE `DelayChangeNotificationsWhileTyping` 0.2초 — Rocks `SearchBox` 기본 0.25초, Enter 확정은 늦춘 바뀜을 먼저 알린다). 화면 트리에 붙은 다음 프레임에 한 번 검색 상자에 초점을 준다(프레임 타이머 — self-check는 `RunPendingFocus`로 그 일을 바로 한다).
      - 높이는 검색 줄 + 행 수 × Outliner 행 높이(22)를 400으로 자른다. 너비는 검색 줄·그려진 행의 바라는 너비 가운데 가장 큰 것과 지금까지의 너비 중 큰 것(처음 400)이다.
      - 행 아이콘은 배치 목록과 같은 클래스 아이콘 표다(`PlacementCatalog::ClassIconName` → `ClassIconKey` — 표에 없는 이름은 계약 위반 Error 뒤 Actor 아이콘). 타입 등록부가 없으면 Warning 뒤 모두 Actor 아이콘이다.
      - 고르면 선택기가 자신을 쥔 채 onPicked를 부른다(메뉴를 닫아 트리에서 떨어져도 부르는 동안 산다). 열린 레벨이 없어 붙이지 못하면 Warning이다.
      - Detach 행과 Attach To "None" 행 아이콘은 `Engine/Content/Editor/Icons/Actors/Detach.svg`(끊긴 고리 — UE `Actors.Detach`)다(개정 20).
    - Detach: `LevelEditor` 셋 명령 `LevelEditorDetachCommand`({`LevelEditorCommandDomain`, 6}, 글 "Detach", 설명 "Detach the actor from its parent", 단축키 없음 — UE 4539행). 묶음에 늘 두고 켜짐은 고른 것 가운데 붙은 것이 있을 때다(`OutlinerActions::CheckDetach` Allowed — UE `DetachActor_CanExecute`). 실행은 `OutlinerActions::Detach`(범위 "Detach actors")다. 명령은 Outliner 레벨 명령 목록(`levelCommands_`)에 매핑한다.
20. **Asset Options 묶음(PA4c — STD188 `ActorAsset`, UE `LevelEditorContextMenu.cpp` 284–333행).**
    - 참조 에셋 모으기(UE `GetReferencedAssetsForEditorSelection` — Actor 클래스마다 `GetReferencedContentObjects`): `OutlinerActions::ReferencedAssets(world, level, selected, out)`.
      - 고른 것 가운데 대상 레벨 Actor(`IsLevelActor`)를 고른 차례로 본다.
      - Actor마다 루트 Component → 나머지 Component(`Actor::Components()` 차례) → Actor 자신의 리플렉션 값을 훑는다(`reflection_text::VisitValues` — 쓰임 Report라 Transient는 빠짐, 텍스트 꼴이 없는 필드는 건너뜀 — 에셋 bundle 태그 수집과 같은 순회).
      - null이 아닌 `AssetId` 값과 `SoftObjectReference`의 asset을 모은다. 유효 플래그가 EditorOnly인 필드와 EditorOnly 타입 객체(편집기 표시용 Component)는 뺀다 — UE도 편집기 전용 billboard 등은 참조 콘텐츠가 아니다.
      - 처음 본 차례로 중복을 뺀다. 실패하면 out을 비운다.
    - Outliner는 그 가운데 에셋 색인에 있는 것만 쓴다(색인에 없는 참조는 찾아가거나 열 수 없다 — Reference Viewer의 Missing 몫). 참조는 메뉴를 채울 때와 명령을 실행·판정할 때마다 다시 모은다(UE 콜백도 그때 모은다).
    - 묶음: `OutlinerActorAssetSection`("ActorAsset", 머리 "Asset Options" — 키 `LevelEditor.Outliner.AssetOptions`, UE `AssetOptionsHeading`). 메뉴 첫 묶음(ActorEdit 앞)이고 색인에 있는 참조가 하나 이상일 때만 채운다(UE 오른쪽 누름 메뉴 조건 — 주 메뉴 문맥과 `bHaveBrowseOverride`는 Rocks에 없다).
    - Browse to Asset(s): `LevelEditor` 셋 명령 `LevelEditorBrowseToAssetCommand`({`LevelEditorCommandDomain`, 7}, 글 "Browse to Asset(s)", 설명 "Browses and selects the associated asset(s) in the most recently used Asset Browser (summoning one if necessary)", Ctrl+B — UE `FGlobalEditorCommonCommands::FindInContentBrowser` 글에서 Content Browser만 바꿈). 행 아이콘 `ui::icons::BrowseContent`(UE `SystemWideCommands.FindInContentBrowser`). 켜짐: 참조가 있고 셸 브라우징이 있음(UE `CanSyncToContentBrowser`). 실행: `ShellAssetBrowsing::ShowAssets(참조)` — 실패는 Warning.
    - Edit(UE `EditAsset`·`EditAssetNoConfirmMultiple`):
      - 참조가 하나: 명령 `LevelEditorEditAssetCommand`({domain, 8}, 글 "Edit Asset", 설명 "Edits the asset associated with the selected actor", Ctrl+E). 행 글은 "Edit {Name}"(키 `LevelEditor.Outliner.EditAssociatedAsset` — Name은 색인 경로의 끝 이름, UE `EditAssociatedAsset`), 아이콘은 그 에셋 종류의 아이콘(종류 등록부 `Find(type)->icon` — 종류가 없으면 아이콘 없음).
      - 참조가 여럿: 명령 `LevelEditorEditAssetsCommand`({domain, 9}, 글 "Edit Multiple Assets", 설명 "Edits multiple assets associated with the selected actor without a confirmation prompt", Ctrl+Shift+E). 행 글은 명령 글과 같다(UE `EditAssociatedAssetsMultiple`). 아이콘 없음(UE `ClassIcon.Default`는 스타일에 정의되지 않은 이름이라 빈 그림이다).
      - 켜짐: 참조가 있고 종류 등록부가 열 수 있는 것(`CanOpen`)이 하나 이상(UE `EditAsset_CanExecute`).
      - 실행: 참조 차례로 `AssetKindRegistry::Open(type, id)`. 열 수 없는 종류는 Info 뒤 건너뛰고 실패는 Warning이다(여는 쪽이 이미 대화상자로 알린다).
      - Ctrl+E(`EditAsset`)로 참조가 여럿이면 먼저 묻는다(UE `bConfirmMultiple`): Yes·No 대화상자(범주 Warning), 글 "There is more than one referenced asset in the selection. Do you want to open them all for editing?"(키 `LevelEditor.Outliner.OpenAllAssetEditors`). Yes면 모두 열고 No·Cancel이면 열지 않는다. 대답 때 다시 모은 참조를 쓴다. 대화상자는 Outliner가 쥐고(self-check는 그 대화상자를 직접 본다) 새로 열면 앞 것을 닫는다. Ctrl+Shift+E와 메뉴의 Edit Multiple Assets 행은 묻지 않는다.
    - 명령은 Outliner 레벨 명령 목록(`levelCommands_`)에 매핑한다(키는 Outliner 초점 — 36.6절 20과 같다).
    - 재료: 프로젝트 에셋 세션이 열리지 않았거나 닫히는 중이면(`EditorAssetSession::IsOpen` 거짓) 색인이 없어 묶음을 숨긴다(정상 상태 — 로그 없음). 같은 문서 revision에서 참조 모으기가 실패하면 Warning은 한 번이다(메뉴 하나에 채우기·canExecute가 여러 번 모은다). `LevelEditorMenuContext`에 `assets`(에셋 세션 — 색인)·`browsing`(`ShellAssetBrowsing`)·`kinds`(`AssetKindRegistry`)를 더하고 모듈이 PanelContext에서 채운다. 셋 가운데 없는 것이 있으면 Asset Options를 채우지 않고 Warning을 한 번 남긴다. 셸 검사 문맥 `PanelSelfCheckContext`에 `assetEditorOpen`(id의 에셋 편집 창이 열렸는지)·`closeAssetEditor`(그 창을 닫고 프레임을 그림)를 더한다(셸 `ShellAssetWindows` — 패널 검사가 연 창을 뒤 검사 전에 닫는다).
    - 여러 에셋 보이기: `AssetBrowsingProvider::ShowAssets(Span<const AssetId>)`가 `ShowAsset`을 대신한다(`ShellAssetBrowsing::ShowAsset(id)`는 하나짜리 `ShowAssets`). `ShellAssetBrowsing::ShowAssets`는 빈 목록이면 InvalidArgument다. Asset Browser 보기는 색인·목록에 있는 에셋만 본다(없는 것은 건너뜀, 모두 없으면 NotFound). 첫 에셋의 폴더로 가고(검색을 비우고, 그 폴더의 주어진 항목 중 하나라도 형식 필터에 가려졌으면 필터를 푼다 — UE `DisableFiltersThatHideItems`가 항목 전부를 보는 것과 같다) 그 폴더에 든 주어진 에셋을 모두 고른 뒤(이전 선택은 지운다) 첫 것을 보이게 한다. 한 항목을 고르지 못하면 Warning을 남기고 나머지를 고른 뒤 꼬리말·보이기는 늘 하고, 실패를 돌려준다(필터를 풀어도 목록에 없으면 NotFound — 부르는 쪽이 Warning). 다른 폴더의 에셋은 고르지 않는다(36.6절 31). 첫 에셋의 폴더가 엔진 콘텐츠인데 Show Engine Content가 꺼져 있으면 켜고 알림을 띄운다(글 "To show this asset/these assets, the following setting has been changed for the active Asset Browser:\nShow Engine Content", 키 `AssetBrowser.Sync.EngineContentShownOne`·`Many`, 알림 서비스가 없으면 Info — UE `SContentBrowser::PrepareToSyncItems` 1540–1628행 `OverrideShowEngineContent`·`AssetRequiresFilterChanges`). Inspector의 찾아가기도 같은 길이다.
21. **끌어 놓기 Move/Copy 메뉴(PA1d — STD189).**
    - 놓을 곳: 폴더 트리 행·자산 보기 폴더 카드(이름 짓는 중인 임시 폴더는 아니다 — 36.3절 3). 자산 판 빈 자리는 지금처럼 OS 파일만 받는다.
    - 항목별 판정(UE `CanMoveItem`·`CanCopyItem`): 끄는 경로마다 따로 본다.
      - 옮김(`AssetBrowserActions::CanMoveItem`): 지금 규칙 그대로다 — 같은 마운트, 부모가 대상이 아님, 자기 자신이 아님, 폴더를 자기 아래로 옮기지 않음, 마운트 뿌리가 아님.
      - 복사(`CanCopyItem`): 대상이 `/Game` 아래(쓸 수 있는 폴더 — 임포트·New Folder와 같다), 마운트 뿌리가 아님, 폴더면 대상이 그 폴더 자신·자손·부모가 아님. 에셋은 지금 폴더로도 복사된다(고유 이름).
    - 끄는 동안 판정(UE `ValidateGenericDragEvent` 글): 끄는 항목이 하나이고 그 경로가 대상이면 거부 "Cannot move or copy a folder onto itself". 옮기거나 복사할 수 있는 항목이 없으면 거부 "Cannot move or copy to this folder". 아니면 받음이고 이유 글은 "Move or copy '{Name}'"·"Copy '{Name}'"·"Move '{Name}'"(여럿이면 "… '{Name}' and {Count} other(s)"), 일부만 되면 뒤에 빈 줄과 "{Count} item(s) will be ignored as they cannot be moved or copied"를 붙인다. 글은 `EditorDragOperation::SetVerdict`의 이유 글이다.
    - 놓기: 받음이면 놓은 자리(포인터 위치)에 메뉴를 연다. 메뉴는 경로들과 대상 폴더 경로를 복사해 쥔다(모델이 다시 만들어져도 된다). 항목은 UE 글·툴팁이다.
      | 항목 | 툴팁 | 보이는 조건 |
      |---|---|---|
      | Move Here | Move the dragged items to this folder, preserving the structure of any copied folders. | 옮길 수 있는 항목이 하나라도 |
      | Copy Here | Copy the dragged items to this folder, preserving the structure of any copied folders. | 복사할 수 있는 항목이 하나라도 |
      메뉴를 그냥 닫으면 아무것도 하지 않는다. 동작 중(`IsBusy`)이면 놓기를 받지 않는다.
    - 실행: 고를 때 지금 모델로 항목별 판정을 다시 한다. 안 되는 항목은 건너뛰고 항목마다 Warning 로그와 실패 알림(UE `ShowErrorNotifcation`)을 남긴다. 건너뛴 항목 알림 글은 "Cannot move '{Name}' to '{Folder}'"·"Cannot copy '{Name}' to '{Folder}'"다(36.6절 27). 대상 폴더가 그 사이 사라졌으면 Warning 하나와 실패 알림 하나로 끝낸다(항목마다 되풀이하지 않는다). 거르기는 `AssetBrowserDropVerdict::Filter(model, paths, folder, copy, allowed, skipped)`다(시험할 수 있게 화면 밖 정적 함수). 되는 항목은 한 묶음(기록 하나)으로 옮기거나 복사한다. 끝나면 결과 알림 "{Count} item(s) moved to '.../{Folder}'" 또는 "copied to"(하나 이상이면 성공 상태, 없으면 정보 상태 — UE `DisplayMessage`)를 띄우고, 결과 항목이 지금 보기에 있으면 고른다(지금과 같은 `OnActionDone`).
    - 복사(`AssetBrowserActions::CopyTo` → 세션 `Copy`):
      - 세션 `EditorAssetSession::Copy(source, targetDirectory, report)`: `Duplicate`와 같은 흐름(원본 메모리 상태 — 열려 있으면 편집 포함, 새 id, 원본을 이 호출이 열었으면 닫음)으로 `targetDirectory` 안에 쓴다. 이름은 원래 이름부터 22.3절 복제 이름 규칙으로 첫 빈 이름이다. 기록 종류는 `Duplicate`다(undo는 사본을 휴지통으로, redo는 같은 id로 되살림). `Duplicate(source)`는 `Copy(source, 원본 디렉터리)`와 같다. 오류는 `Duplicate`와 같고 대상 디렉터리 경로 규칙 InvalidPath가 더해진다.
      - 폴더: 대상 아래 `<대상>/<폴더 이름>`을 만들고(있으면 그대로 쓴다) 하위 폴더를 빈 것까지 같은 상대 경로로 만든 뒤(세션 `AddFolder` — 기록 없음, STD183과 같다) 그 아래 에셋마다 같은 상대 디렉터리로 `Copy`한다. 폴더 순서는 얕은 것부터, 에셋은 색인 경로 순서 뒤에 색인에 없는 저장 안 한 새 패키지(열린 패키지 표 — 원본 폴더 아래 논리 경로) 순서다. 새 패키지는 메모리 상태로 복사된다(UE `CopyFolders`가 메모리 에셋도 복사하는 것과 같다).
      - 대상 폴더(뿌리·하위)가 이미 있으면(비교 키가 같음) 그 기록의 철자를 쓴다 — 에셋도 그 철자 아래로 복사한다(대소문자만 다른 폴더가 둘로 갈리지 않는다). 확인과 만들기 사이에 바깥에서 생긴 폴더(`AddFolder`의 AlreadyExists)는 다시 본 기록이 있으면 그것을 쓰고, 없으면 그 오류로 멈춘다. 에셋 디렉터리는 원본 폴더 기록 가운데 가장 깊은 같거나 조상인 것의 대상 철자에 나머지 상대 경로를 붙인다(원본 폴더 앞부분이 아니면 Warning과 InvalidArgument).
      - 뿌리 폴더는 정하자마자 결과 고르기에 넣는다(중간에 실패해도 결과 알림 수에 든다).
      - 참조는 고치지 않는다: 사본끼리의 참조도 원본을 가리킨다(UE `ObjectTools::DuplicateObjects`와 같다 — 참조를 사본으로 고치는 것은 Advanced Copy, PA1f).
      - 중간 실패는 그 자리에서 멈추고 22.5절 실패 대화상자로 알린다. 앞서 된 사본은 남고 묶음 기록에 들어 있다(undo로 지운다).
    - 옮김은 지금 `MoveTo`(묶음 하나)에 걸러진 경로를 넘긴다.
22. **에셋 기본 조작 self-check(PA1e — 2026-12-14 사용자 지시: 기본 조작은 지시 없이도 빠짐없이).** 만든 프로젝트(`scratchProject`)에서만 돈다. 조작은 사람이 쓰는 길로 부른다: 끌기는 `BeginAssetDrag` → `DragOverFolder` → `DropOnFolder` → 열린 메뉴 행 누름, 이름 바꾸기는 Rename chord → 이름 편집기 글 → Enter, 복제·삭제·되돌리기·다시 하기는 각 chord를 명령 목록에 `Process`, 삭제 확인은 대화상자 단추다. 조작마다 셋을 함께 본다.
    - 디스크: 그 경로의 `.rasset` 파일이 있는지·없는지(휴지통 포함).
    - 색인: `FindByPath`가 그 id를 돌려주는지, 옛 경로가 없는지.
    - 화면: 지금 폴더 보기 원본 줄과 폴더 트리에 그 항목이 있는지·없는지, 고른 것.
    - 차례: 새 에셋 하나(`SelfTestRock` — 33.12절 검사가 만든 것)와 폴더 둘(`A`·`B`)로 시작한다.
      1. 에셋을 `A`에 끌어 놓음 → 메뉴 머리 "Move/Copy to A"·Move Here·Copy Here 행 → Move Here: 옛 자리 없음·`A`에 있음·같은 id·옛 경로 별칭. Undo → 제자리, Redo → 다시 `A`.
      2. `A`의 에셋을 `B`에 끌어 Copy Here: 둘 다 있음·다른 id. Undo → 사본만 없음.
      3. 지금 폴더에 끌어 놓기: 받음(Copy만) — 메뉴에 Move Here가 없고 Copy Here가 고유 이름 사본을 만든다. Undo.
      4. 폴더 `A`를 `B`에 끌어 Move Here → `B/A` 아래 에셋, Undo.
      5. 이름 바꾸기(F2·글·Enter): 새 이름 파일·옛 이름 별칭, Undo.
      6. 복제(Ctrl+D): `<이름>1`이 생기고 이름 편집 중, Esc → 이름 그대로 남음, Undo → 없음.
      7. 삭제(Delete → 확인 Yes): 파일이 휴지통으로, 보기에서 사라짐, Undo → 되살아남.
    - 정리: 검사가 만든 폴더·에셋(`SelfTestFolder`·`SelfTestTreeFolder`·`NewFolder`·`A`·`B`·사본)은 Asset Browser 검사 끝에 폴더 Delete 흐름으로 지운다(디스크에 남지 않는지 본다). 만든 프로젝트를 사람이 다시 열어도 검사 흔적이 없다.
    - 구현 세부(개정 16 — `AssetBrowserViewBasicChecks.cpp`):
      - 폴더 `A`·`B`는 세션 `AddFolder`로 준비한다(폴더 만들기 UI는 33.12절·36.4절 검사가 본다).
      - 끌기는 고른 행의 `BeginAssetDrag`가 만든 끌기로 `DragOverFolder`가 Accept인지 본 뒤 `DropOnFolder`로 메뉴를 연다. 열린 메뉴의 그린 머리·행을 모아(`AssetBrowserMenuProbe.h` — 끌어 놓기 메뉴 검사와 같이 쓴다) 머리 "Move/Copy to {Folder}"와 보일 행을 본 뒤 그 행을 `MenuRow::Invoke`로 누른다.
      - 이름 편집기 글·Enter·Esc는 창 입력과 같은 길(`Application::RouteKey` — 글자 Text 이벤트, KeyDown·KeyUp)로 보낸다. 편집기는 배치 끝 대기 동작을 마친 행에서 찾는다.
      - 화면: 에셋은 지금 폴더 보기 원본 줄(`shown_`), 폴더는 트리 부모 아래 행이다. 옛 경로 별칭은 `/Game` 별칭 표에서 그 경로 키가 같은 id를 가리키는지다.
      - 삭제의 휴지통은 세션 `TrashDirectory(Game)`(이 실행 휴지통)의 `<id>.rasset`(22.6절 — `AssetService::DeleteToTrash` 이름)이 삭제 전에 없고, 삭제 뒤 있고, Undo 뒤 다시 없는지로 본다.
      - 고른 것: 동작 결과가 지금 보기에 있으면 그것이 골라진다(Undo는 되돌린 원래 경로 — 이동·이름 바꾸기·폴더 이동·삭제의 Undo, 이름 바꾸기·같은 폴더 사본·복제는 그 결과).
      - 정리는 동작이 쉬고 대화상자가 없을 때만 시작하고(앞 검사가 남긴 물음에 답하지 않는다), 물음이 정확히 둘(폴더 물음·에셋 삭제 확인)인지 본다. 검사 끝에는 동작·대화상자·메뉴가 남지 않았는지 보고, 바꾼 `pointerInTree_`를 되돌린다.
      - 확인 대화상자는 Asset Browser 물음 대화상자(`AssetBrowserDialogPrompter::OpenDialog`)의 첫 단추(Delete·Yes)를 누른다. 정리는 폴더 물음과 이어지는 에셋 삭제 확인 둘까지만 답한다.
      - 정리 범위: 차례 1의 Redo로 `SelfTestRock`이 `A` 안에 있으므로 `A`와 함께 지워진다(임포트 검사가 만든 에셋 — 뒤에 쓰는 검사가 없다). 원본 `Sources/SelfTestRock.tga`는 콘텐츠가 아니라 남는다. 다른 패널 검사가 만든 `Maps` 레벨(`SelfTestLevel`·`InspectorSelfTest`·`TryoutSelfTest`·`NewLevel`)은 그 패널 검사 몫이라 PA1e 정리에 넣지 않는다(36.6절 28).

### 36.4 시험

- **EditorTests — 폴더:**
  - `AssetBrowserActions_CreateFolder`: 정확한 경로로 만들기, 겹침 거부, `/Engine`·마운트 뿌리 거부, 기록 없음.
  - `AssetBrowserModel_PendingFolder`: 임시 폴더 표지·부모·자식 목록·카드, 겹침 거부, 잘못된 이름 거부, Rebuild가 지움.
- **EditorTests — 폴더 삭제(PA1c0·PA1c):**
  - `AssetIndex_RemoveFolder*`
  - `EditorAssetSession_DeleteFolderUndoRedo`
  - `AssetBrowserActions_DeleteFolder`: 에셋 둘 든 폴더, 참조자 확인, 하위 폴더, 패키지가 아닌 파일, 열린 dirty 패키지, 중간 실패면 폴더를 남김, undo로 에셋·디렉터리 되살림, 빈 폴더 바로 삭제, `/Engine` 거부.
- **EditorTests — 폴더 Save All(PA1c2):**
  - `ShellFolderSaving_SavesUnderFolders`: 깨끗하면 꺼짐·참, 폴더 아래 둘만 저장(이름 앞부분만 같은 형제·폴더 자신과 같은 경로는 남음, 대소문자 무시), 레벨은 그 아래일 때만 콜백, 에셋 편집 없이 레벨만, 레벨 저장 실패·콜백 없음은 거짓, 에셋이 레벨보다 먼저, 읽기 전용 레벨은 대상이 아님. 에셋 저장 실패(첫 실패에서 멈춤·그 id)는 `ShellSaveContent_CollectsAndSavesSelected`가 본다.
- **EditorTests — 배치(PA2):**
  - `PlacementCatalog_*`(PA2a): 분류 항목 순서, 없는 타입 빠짐과 Info(한 번), 빈 분류(Shapes), Volumes 판정(`Volume` 파생 — PhysicsVolume·NavMeshBoundsVolume·NavModifierVolume), All에서 Abstract·Deprecated·NotPlaceable·HiddenInPicker 빠짐과 순서, Recent 이름 순서와 모르는 이름 빠짐, 아이콘 부모 사슬(아이콘 없는 파생은 부모 아이콘). SVG 파일이 실제로 그려지는지는 PA3 snapshot이 본다(EditorTests는 엔진 콘텐츠 폴더를 모른다). World 밖 타입(Gameplay·Navigation)은 시험 의존으로 등록한다.
  - `OutlinerActions_MakeUniqueLabel`(PA2b): `PointLight`·`PointLight2`, `Light5` → `Light6`, 다음 번호도 겹치면 더 올림, 대소문자 무시, ignore, 파괴 대기 제외, 빈 label Actor는 타입 이름으로 겹침, 앞 0 숫자는 다른 이름, 9자리 넘는 끝 숫자, 빈 이름·상한.
  - `OutlinerActions_PlaceActor*`(PA2b): 범위 제목·고름·Empty Actor 루트·undo 하나, Tryout·빈 이름·낡은 revision·레벨 없음 거부, 중간 실패(Actor가 아닌 타입)면 범위를 취소하고 기록이 늘지 않으며 다음 배치가 된다.
  - `PlacementRecent_*`·`PlacementPreferences_*`(PA2b): 20개 자르기·중복 제거(앞으로, 새 철자)·Assign 빼기, 설정 왕복(저장한 사용자 파일을 새 문맥이 읽어 되살림)·여러 번 쓰기·사용자 층 없음(Info, 메모리 값)·붙지 않은 값.
- **EditorTests — 선택·붙이기(PA4):**
  - `LevelSelection_*`(PA4a): All·None·Invert(대상 레벨만 — 다른 레벨 Actor·파괴 대기 제외), Children(직접 자식만, 지금 선택 남김, 중복 없음)·Descendants(손자까지), SameClass(정확한 타입 — 하위 타입 빠짐, 여러 타입 고름), 적용이 기록 하나·같으면 기록 없음.
  - `LevelEditorCommands_*`(PA4a): 셋 정의(글·단축키).
  - `LevelSelection_CanApply*`(PA4a): 문서 없음 거짓, 열린 레벨·선택 없음이면 All·None·Invert만 참, 선택이 있으면 전부 참. 적용 거부: 지금 선택이 모두 다른 레벨이면 Children·SameClass가 NoTargets이고 선택·기록이 그대로다.
  - `OutlinerActions_AttachCandidates`(PA4b): 고른 것·자손·이미 부모인 Actor·루트 없는 Actor·Static 아래 Movable이 아닌 경우 빠짐, 여럿 고르면 모두에 되는 것만, 다른 레벨·파괴 대기 빠짐, 빈 level은 영구 Level·하위 레벨 대상은 그 레벨 Actor만(`IsLevelActor` 포함), 보이는 이름 순(대소문자 무시, 빈 label은 타입 이름), 검색(대소문자 무시 부분 글·빈 검색 전부).
  - `LevelEditorCommands_*`(PA4b): Detach 정의(글·설명·단축키 없음).
  - `OutlinerActions_ReferencedAssets`(PA4c): 루트 → 나머지 Component → Actor 차례, null 참조 빠짐, EditorOnly 필드·EditorOnly 타입 Component 빠짐, 여러 Actor의 같은 참조는 한 번(처음 차례), 다른 레벨·파괴 대기 Actor 빠짐, 빈 선택은 빈 결과.
  - `OutlinerActions_ReferencedAssetShapes`(PA4c): 일반 `AssetId` 필드, Soft 참조 배열(null 원소 빠짐), `AssetId` 키 사전을 모두 모은다(필드 사이 차례는 스키마 필드 차례, 배열·사전 안은 원소 차례). 사전 값 struct의 마지막 필드가 EditorOnly여도 다음 키는 빠지지 않는다(EditorOnly는 경로 단계별 — fixture `AssetReferenceComponent`).
  - `LevelEditorCommands_*`(PA4c): Browse to Asset(s)·Edit Asset·Edit Multiple Assets 정의(글·설명·단축키).
  - `ShellAssetBrowsing_*`(PA4c): `ShowAssets`가 목록을 주 provider에 넘김, 빈 목록 InvalidArgument, `ShowAsset`은 하나짜리.
- **self-check — Actor Options(PA4b):** Outliner 레벨 흐름에서 부모·자식 Actor로 Outliner 문맥 메뉴를 실제로 연다. 고른 것이 없으면 "Actor Options" 머리가 없다. 자식을 고르면 "Actor Options" 머리, Attach To·Detach 행(Detach 켜짐)이 있고 Select Immediate Children은 없다. 부모를 고르면 Select Immediate Children 행이 있고 Detach는 꺼져 있다. 자식에서 Detach 행을 눌러 떼어지고(Undo로 되돌림), Attach To 하위 메뉴를 열어 "None" 행과 선택기 후보(자기·자손 빠짐)를 본다. 붙지 않은 셋째 Actor로 검색 상자 초점·글자 입력으로 거른 뒤 붙이는 길 셋 — 캡처로 배치된 행을 포인터로 누름, 후보 하나 남은 검색 상자 Enter, 목록에서 고르고 Enter — 을 하나씩 해 메뉴가 닫히고 범위 하나로 붙는지 보고 되돌린다(개정 20). 하위 메뉴 열림 캡처 `OutlinerAttachToMenu.ppm`.
- **self-check — Asset Options(PA4c):** Outliner 레벨 흐름에서 참조가 없는 Actor를 고르면 "Asset Options" 머리가 없다. PointLight를 놓고 루트(`PointLightComponent`)의 `lightFunctionMaterial`을 엔진 머티리얼(`/Engine/Materials/M_DefaultSurface`), `iesTexture`를 색인에 없는 id로 쓴다. 광원 Soft 참조 필드는 아직 setter가 묶이지 않아(`ROCKS_SETTER` 없음 — WorldEditing 3.2절, 파생 컴포넌트는 카탈로그 순서) 편집 명령 `SetProperty`가 NotEditable로 받지 않는다. 그래서 `LightComponent::SetLightFunctionMaterial`·`SetIesTexture`로 직접 쓴다(배치 되돌리기가 광원째 지운다). 고르면 첫 머리가 "Asset Options"이고 행이 Browse to Asset(s)(단축키 칸 Ctrl+B)·"Edit M_DefaultSurface"(Ctrl+E)다(색인에 없는 참조는 세지 않는다). Browse 행을 누르면 주 브라우저 선택이 그 머티리얼이다(엔진 콘텐츠가 숨겨져 있었으면 켜진다). Edit 행을 누르면 그 에셋 편집 창이 열린다(셸 검사 문맥 `assetEditorOpen`) — 검사가 닫는다(`closeAssetEditor`). `iesTexture`를 self-test 레벨 에셋으로 바꾸면 행이 "Edit Multiple Assets"(Ctrl+Shift+E)다. Outliner에서 Ctrl+E를 누르면 확인 대화상자가 열리고 No를 누르면 아무것도 열리지 않는다. 다시 물은 동안 둘째 참조를 색인에 없는 id로 되돌리고 Yes를 누르면 그 머티리얼만 열린다(대답 때 다시 모음 — 레벨 에셋을 열면 편집 중인 레벨이 바뀌므로 검사는 레벨을 열지 않는다). 참조 하나에서 Ctrl+Shift+E는 묻지 않고 연다. 주 브라우저를 레벨 에셋으로 옮겨 둔 뒤 Ctrl+B를 누르면 그 머티리얼로 찾아간다. Asset Browser 찾아가기 self-check(22장 검사 안)는 같은 폴더 둘, 첫 에셋만 보이는 형식 필터(둘째를 가리면 푼다), 다른 폴더 에셋(고르지 않음), 숨긴 엔진 콘텐츠(켜고 끝에 원래대로)를 본다 — 콘텐츠에 그런 에셋이 없으면 Info로 건너뛴다. 메뉴 열림 캡처 `OutlinerAssetOptions.ppm`. 끝나면 그 PointLight 배치를 되돌린다.
- **EditorTests — 끌어 놓기 Move/Copy(PA1d):**
  - `EditorAssetSession_Copy*`: 다른 폴더로 같은 이름·새 id, 대상에 같은 이름이 있으면 `<이름>1`, 열린 dirty 원본은 편집 포함(사본을 열어 편집 값을 본다)·열림 유지, 이 호출이 연 원본은 닫힘, undo·redo(같은 id), `/Engine` → `/Game`, 대상 경로 규칙 오류.
  - `AssetBrowserActions_CanMoveCopyItem`: 항목별 옮김·복사 판정(제자리 옮김 거부·복사 허용, 폴더를 자기·자손·부모로 복사 거부, `/Engine` 대상 복사 거부, 마운트 뿌리 거부).
  - `AssetBrowserActions_CopyTo`: 에셋 둘, 폴더(하위 빈 폴더·에셋 상대 경로·저장 안 한 새 패키지), 이미 있는 대상 폴더(대소문자 다름)에 합침과 고유 이름, `/Engine` 폴더 → `/Game`, 기록 하나·undo, 중간 실패(실패 경로·뿌리는 고름).
  - `AssetBrowserDropMenu_*`: 판정 글(하나·여럿·일부 무시·자기 자신·없음), 메뉴 항목 보이는 조건(move·copy), `Filter`(고른 동작으로 거름 — 건너뛸 항목, 대상 없음).
- **self-check — 끌어 놓기·기본 조작(PA1d·PA1e):** 36.3절 22 차례. 메뉴 열림 캡처 `AssetBrowserDropMenu.ppm`. 엔진 콘텐츠(사용자 프로젝트)에서는 끌기 판정·메뉴 항목만 본다(놓지 않는다): 엔진 에셋을 `/Engine` 뿌리에 놓아 연 메뉴의 그린 항목이 머리 "Move/Copy to Engine"(그린 글은 대문자 — 대소문자 무시 비교)과 Move Here 한 행이다(Copy Here 없음).
- **self-check — 주 메뉴 Select(PA4a):** 막대가 File·Edit·Window·Select·Help 차례다. 셸 주 메뉴 막대(`ui::MenuBar`)에서 Select 메뉴를 실제로 열어 그린 행을 본다: 차례 Select All·Unselect All·Invert Selection·Hierarchy·구분선·All of Same Class, 단축키 칸이 지금 바인딩의 첫 chord 글자(Invert는 빈 칸). Hierarchy 행으로 하위 메뉴를 열어 머리 "Hierarchy"와 Select Immediate Children·Select All Descendants 행(단축키 칸 포함)을 본다. Outliner 레벨 흐름에서 부모·자식 Actor로 열린 Select 메뉴 행을 눌러(Select All → 둘, 다시 열어 Unselect All → 0) 고르고, Outliner 키는 `OnKeyEvent`로 보낸다(부모만 고르고 Ctrl+Alt+D → 둘, Escape → 0). Tryout 키 양보: 시험용 Tryout 상태(도는 중)를 메뉴 문맥에 잠시 두면 Escape는 처리되지 않고 선택이 그대로이며 Ctrl+Alt+D는 여전히 돈다. Select 메뉴 열림 캡처 `MainMenuSelect.ppm`(셸 검사가 기능 모듈 막대 메뉴마다 연다). 셸 픽셀 표본(16.14절)의 "메뉴 막대 가운데 화소가 창 바탕이 아님" 검사는 뺀다 — 막대는 제목 줄 위에 제 바탕 없이 놓여 막대 메뉴가 다섯이 되면 가운데가 글자 사이에 온다. 막대는 메뉴 이름 글자 검사로 본다.
- **Asset Browser self-check:**
  - 폴더 메뉴 묶음 순서. All 메뉴에 New Folder·Rename이 없음.
  - 트리 New Folder: 트리 임시 행이 이름 편집 중이고, Esc면 디스크에 없고, 다시 만들어 Enter면 있고 그 폴더로 간다.
  - 자산 보기 New Folder: 카드 이름 편집, Enter면 만들고 고른다.
  - 트리 기존 폴더 이름 바꾸기(Move)와 undo.
  - 트리 Delete(PA1c1): `/Game` 뿌리는 꺼짐, 빈 폴더는 묻지 않고 지워지고 남은 조상으로 간다, Undo로 되살아남.
  - Save All(PA1c2): 바뀐 것이 없는 새 폴더에서는 꺼짐, `/Engine`은 쓸 수 없는 폴더(Save All·Delete 없음).
  - 캡처 `AssetBrowserFolderMenu.ppm`(뿌리 — Delete·Rename 꺼짐), `AssetBrowserFolderDeleteMenu.ppm`(지울 수 있는 폴더 — Delete 켜짐).
- **Outliner self-check:**
  - 빈 자리·Actor 메뉴 묶음 순서.
  - Place Actor → Point Light 배치 → 행이 보이고 골라짐 → Undo로 사라짐.
  - 모듈이 내려가면 Add 메뉴 묶음이 빠진다.
  - 주 툴바 Add 메뉴 열림 캡처 `ToolBarAddMenu.ppm`(PA3b — Place Actors·Recent 포함).
- **PA3b 세부(개정 10):**
  - 셸 self-check: Add 메뉴 `Outline`이 Get Content 묶음 뒤에 동적 묶음 `PlaceActors`·`Recent`를 갖는다. Add 콤보를 열면 메뉴가 그려지고 `ToolBarAddMenu.ppm`을 쓴 뒤 닫는다.
  - Outliner self-check: 문맥 메뉴 묶음 순서 ActorEdit·PlaceActors·History. 레벨 흐름에서 문맥 메뉴 Place Actor → Lights → Point Light 행(켜짐)을 실제로 누르면 행이 하나 늘고 그 행이 골라지며(밖에서 바뀐 선택 — 보이기 일 처리) 기록이 하나 늘고, Add 메뉴(같은 문맥으로 채움) Recent에 Point Light 행이 생기며, Undo로 행이 사라진다. 밖에서 접힌 부모 아래 자식을 고르면 부모가 펼쳐지고 자식이 골라져 보인다.
  - EditorTests `OutlinerActions_PlaceActorUsesTargetLevel`: 대상 레벨이 있으면 그 레벨, 비면 영구 Level.
  - 모듈이 내려갈 때 묶음이 빠지는 것은 셸 self-test가 모듈을 내릴 수 없어 메뉴 등록부 소유자 놓기 시험(25장)으로 갈음한다(36.6절 16).
- **셸 self-check(PA3a):**
  - 주 툴바에 Add 콤보(`Content` 묶음, Browse Level 뒤, 채우기 있음)가 있고, Add 메뉴(`Outline`) 첫 묶음이 Get Content이고 그 항목이 Import Content 동작이다.
  - Import Content → 경로 대화상자(폴더 모드, 제목) 캡처 `ImportContentDialog.ppm` → Esc로 닫힘.
  - `ShellAssetBrowsing::ImportInto`: 모르는 폴더 NotFound, `/Engine` InvalidArgument(Asset Browser 보기 self-check가 실제 보기로 — 파일 대화상자를 여는 성공 길은 사람 확인, 셸 시험 provider로 EditorTests `ShellAssetBrowsing_ImportInto` — 걸린 것 없음 NotReady·대체 보이기·주 provider로 넘김).
  - 툴바 채우기 문맥의 `LevelEditorMenuContext`(levels·types·tryout)와 `PanelRegistry::Services().tryout`이 셸 Tryout 상태를 가리키고, 그 상태가 Tryout 밖에서 거짓·Tryout 중 참·Stop 뒤 거짓이다.
- **화면 확인(직접):** 폴더 메뉴·Add 메뉴·Outliner 메뉴 snapshot을 UE 메뉴 구성과 대조한다.

### 36.5 단계

| 단계 | 내용 | 완료 기준 |
|---|---|---|
| PA1a·PA1b | 한 커밋으로 한다(PA1a 메뉴가 옛 "바로 만들기" 흐름을 드러내지 않게).<br>PA1a: 폴더 트리 행 이름 편집, F2, 트리 오른쪽 누름, 폴더 카드 메뉴 통일, 폴더 메뉴(STD182의 New Folder·Folder Options·Bulk의 Reference Viewer).<br>PA1b: 임시 새 폴더(STD183 — 트리·자산 보기 모두) | EditorTests, self-check, snapshot |
| PA1c0 | 폴더 지우기 백엔드: 세션·색인 `RemoveFolder`, 단계 종류, undo·redo(스펙 먼저 — 22.5절·33.12절) | EditorTests |
| PA1c1 | 폴더 삭제(STD185 — 확인 대화상자, 36.3절 12) | EditorTests, self-check, snapshot |
| PA1c2 | 폴더 Save All(셸 확장 `PanelContext` 저장 길 — 그 폴더 아래 dirty 레벨 포함, 36.3절 13) | EditorTests, self-check |
| PA1d | 끌어 놓기 Move/Copy 메뉴, 세션 `Copy`·`CopyTo`, 판정 글, 결과 알림(STD189, 36.3절 21) | EditorTests, self-check, snapshot |
| PA1e | 에셋 기본 조작 self-check(실제 UI 경로 — 디스크·색인·화면), 검사 흔적 정리(36.3절 22) | self-check |
| PA1f | Advanced Copy Here(UE `AssetTools::BeginAdvancedCopyPackages` — 의존 목록·고르기 대화상자, 사본으로 참조 고침). 스펙 먼저 | EditorTests, self-check, snapshot |
| PA2a | 추상 `Volume` 기반, `PlacementCatalog`, 클래스 아이콘 SVG(36.3절 4·14) | EditorTests |
| PA2b | `PlaceActor` 흐름, label 규칙, Recent·`PlacementUserSettings`(36.3절 15) | EditorTests |
| PA3a | `ShellTryoutState`·`LevelEditorMenuContext`, 주 툴바 Add 콤보·AddQuickMenu Get Content, Import Content(경로 대화상자 → `ImportInto`), 36.3절 16 | EditorTests, self-check, snapshot |
| PA3b | Add 메뉴 Place Actors·Recent 묶음, Outliner 메뉴 Place Actor, 밖에서 바뀐 선택 보이기(36.3절 17) | self-check, snapshot |
| PA4a | 선택 계산 `LevelSelection`, 명령 셋 `LevelEditor`, 주 메뉴 Select, Outliner 선택 단축키(36.3절 18) | EditorTests, self-check, snapshot |
| PA4b | Outliner Actor Options 묶음: Select Immediate Children·Attach To·Detach(36.3절 19) | EditorTests, self-check, snapshot |
| PA4c | Outliner Asset Options 묶음: Browse to Asset(s)·Edit {Name}·Edit Multiple Assets(36.3절 20) | EditorTests, self-check |
| PA5 | Place Actors 패널: 분류 탭·검색·목록·누르면 배치(UE `SPlacementModeTools`, 배치 판 20장 왼쪽 닫힌 자리) | self-check, snapshot |
| PA6 | Actor 복제·복사·잘라내기·붙여넣기(WorldCommands 복제 명령 + 클립보드 글 형식 — UE `edactCopySelected` T3D 대응, 스펙 먼저). Outliner 빈 자리 Edit 하위 메뉴 | EditorTests |
| PA7a | 폴더 Set Color·Favorites, 배치 Favorites 분류 | EditorTests, snapshot |
| PA7b | 기본 도형 `/Engine/BasicShapes`(Cube·Sphere·Cylinder·Cone·Plane 메시 에셋 — 메시 세션과 조율)와 Shapes 분류 | 스펙 |
| PA7c | Actor 폴더(UE `FolderPath` — World EditorOnly 필드, 24.7절), Outliner Create Folder | 스펙 |

막힌 것이 없는 단계: PA1–PA4, PA7a. 차례는 PA1d → PA1e → PA4b → PA4c → PA1f다.
선행이 있는 단계:
- PA5는 PA2 뒤다.
- PA6은 backend 설계가 먼저다.
- PA7b·PA7c는 각 선행(메시 에셋·World 필드)이 있어야 한다.

### 36.6 UE와 다른 점

1. **임시 새 폴더의 초점 잃음.** UE는 확정(잘못된 이름이면 "NewFolder"로)하고, Rocks는 버린다. 다른 창을 눌렀다가 원치 않는 `NewFolder`가 남지 않게 하려는 것이다(Enter만 만든다).
2. **Outliner 빈 자리 메뉴에 Place Actor가 있다.** UE는 viewport 메뉴에만 둔다. viewport(ST9b)가 생겨도 남긴다.
3. **배치 위치.** viewport가 없는 동안은 원점이다. ST9b 뒤에는 UE처럼 viewport 카메라 앞으로 바꾼다(`GEditor->ClickLocation` 대응 — 화면 가운데 광선이 맞는 곳, 없으면 카메라 앞 일정 거리).
4. **폴더 삭제를 되돌릴 수 있다.** UE는 되돌리지 않는다 — STD49와 같은 이유다.
5. **Tryout 중에는 배치가 꺼진다.** UE는 PIE 중에도 편집 World에 놓을 수 있다. Rocks는 Tryout 중 편집 World 변경과 Tryout 복제 사이의 규칙이 정해질 때까지(ST10d) 배치를 꺼 둔다.
6. **All·Volumes 분류는 HiddenInPicker도 거른다.** UE는 NotPlaceable·Abstract·Deprecated·NewerVersionExists를 거르고 HideDropDown(HiddenInPicker 대응)은 거르지 않는다(`PlacementModeModule.cpp` 800·951행). NewerVersionExists는 Rocks에서 은퇴한 타입 버전이 목록에 없는 것으로 대응한다.
7. **Add 콤보 자리.** UE는 별도 `AssetsToolBar`(EditorModes 뒤, Blueprints·Cinematics와 같은 묶음)에 두고, Rocks는 주 툴바 Browse Level 뒤에 둔다. Blueprints·Cinematics 대응이 생기면 같은 묶음에 더한다.
8. **할 일이 없는 Save All은 꺼진다.** UE는 폴더 Save All을 늘 켜 둔다.
9. **폴더 삭제 확인의 수는 조상 대상 수다.** UE는 고른 폴더 전부(`PathsToDelete.Num()`)를 센다. Rocks는 다른 대상의 자손을 뺀 수다(실제로 지울 대상).
10. **저장하지 않은 새 에셋이 든 폴더는 남긴다.** UE `GetAssetsInPaths`는 메모리에만 있는 새 에셋도 지운다. Rocks는 폴더를 남기고 Warning이다(색인에 없는 열린 패키지는 휴지통 단계가 없어 되돌릴 수 없다).
11. **폴더 Save All은 첫 실패에서 멈춘다.** UE `BulkSaveItems`(`PromptForCheckoutAndSave`)는 전부 저장해 보고 실패한 것을 모아 보인다. Rocks는 Save Content 물음과 같은 저장 길(`ShellSaveContent::SaveSelected` — 첫 실패의 id와 진단을 대화상자로)을 쓴다. 여러 실패를 모아 보이는 일은 Save Content 물음과 함께 바꾼다.
12. **`Volume`은 `Actor`를 바로 상속한다.** UE `AVolume`은 `ABrush`(BSP brush 모양) 파생이다. Rocks에는 brush가 없어 볼륨 모양은 각 볼륨의 선언 Component(예: `PhysicsVolume`의 BoxComponent)가 맡는다.
13. **label 끝 숫자는 9자리까지 읽는다.** UE `SplitActorLabel`은 끝 숫자 전체를 `FCString::Atoi`로 읽어 int32를 넘으면 값이 정해지지 않는다. Rocks는 9자리를 넘는 끝 숫자를 숫자가 없는 것으로 보고 뒤에 2부터 붙인다(결정적).
14. **Add 콤보에 글자가 없다.** UE는 `AssetsToolBar`(글자 보이는 스타일)의 콤보라 "Add" 글이 보인다. Rocks 주 툴바 왼쪽은 아이콘만 보이므로(File·Play와 같다) 아이콘과 펼침 표시만이고 글은 툴팁이다. 블록마다 글자 보이기를 덮어쓰는 기능(툴바 빌더)이 생기면 UE처럼 글을 보인다.
15. **Import Content는 Asset Browser 보기가 연다.** UE는 `AssetTools::ImportAssetsWithDialogAsync(path)`로 Content Browser 없이 파일 대화상자를 열고, 임포트 뒤 브라우저를 결과로 맞춘다. Rocks 임포트 흐름(파일 대화상자·옵션·충돌 물음)은 Asset Browser 보기에 있으므로 주 브라우저(없으면 Content Drawer)를 그 폴더로 옮긴 뒤 그 보기의 Import를 연다 — 결과가 보이는 자리는 UE와 같다.
16. **Add 메뉴 순서·Place Actors 묶음 모양.** UE는 Basic 분류를 "Place Actors" 묶음 첫 하위 메뉴로 두고 나머지 분류를 같은 묶음에 동적으로 이어 붙이며(`PMQCreateMenu`·`CreateAllCategories`) 그 묶음을 맨 앞에 넣는다. Rocks는 한 동적 묶음이 Basic부터 All까지 차례로 하위 메뉴를 두고, Get Content 뒤에 둔다(셸 묶음이 먼저 등록되고 모듈 묶음은 뒤에 붙는다). 모듈이 내려갈 때 묶음이 빠지는지는 self-test 대신 메뉴 등록부 소유자 시험이 본다.
17. **배치 분류 하위 메뉴에 아이콘이 없다.** UE는 분류 하위 메뉴에 분류 아이콘(`Category->DisplayIcon`)을 둔다. Rocks에는 분류 아이콘이 아직 없어(SVG) 글만 둔다. 분류 아이콘은 Place Actors 패널(PA5)과 함께 만들고 그때 하위 메뉴에도 단다(`ui::MenuBuilder::AddSubMenu` 아이콘 인자 포함).
18. **선택 보이기 설정이 없다.** UE는 `bAlwaysFrameSelection`(기본 참)이 거짓이면 굴리지 않는다. Rocks Outliner는 그 설정이 없어 늘 굴린다(UE 기본과 같다).
19. **Select 메뉴 범위·확인.** UE Select 메뉴의 By Type 묶음(BSP·Emitters·Geometry Collections 등)과 Same Archetype은 대응 기능이 없어 두지 않는다. UE 막대의 Tools·Build·Actions 메뉴(`ExtendMenuBar`)는 대응 기능이 생길 때 더한다. 막대 항목 툴팁("Level Selection")·Hierarchy 툴팁("Hierarchy selection tools")·Hierarchy와 All of Same Class 아이콘은 `ui::MenuBuilder::AddSubMenu`·막대 항목에 툴팁·아이콘 인자가 생길 때 단다(36.6절 17과 함께). All of Same Class 결과의 새 Actor 순서는 레벨 훑기 순서다(UE는 고른 타입마다 차례로 더한다 — 선택 집합은 같다). UE는 Actor가 5000개 이상이면 Select All·Invert 전에 묻는다(`MaxActorsToSelectBeforeWarning`) — Rocks는 묻지 않는다(엔진이 많은 Actor를 감당하고 고르기는 undo 하나다). 숨긴 Actor(`IsHiddenEd`)를 빼는 규칙은 편집기 숨김이 없어 없다.
20. **선택 단축키 범위.** UE `LevelEditor` 명령은 레벨 편집기(viewport·Outliner)에 초점이 있을 때 키로 돈다. Rocks는 viewport(ST9b)가 아직 없어 Outliner에 초점이 있을 때만 돈다(주 메뉴 항목은 늘 된다). 선택 계산은 대상 레벨의 Actor만 본다(UE는 World 전체 — Rocks 레벨 편집 문서는 편집 중인 레벨 하나다). Tryout 중 Tryout 키 양보는 Outliner 목록에서 한다(UE는 viewport가 PlayWorld 목록을 먼저 본다 — 같은 결과: Escape는 Stop).
21. **끌어 놓기 결과 알림 자리.** UE는 커서 옆 작은 알림(`ContentBrowserUtils::DisplayMessage`)이고, Rocks는 셸 알림 목록(27장 STD93)이다. 글은 같다.
22. **Advanced Copy Here는 PA1f에서 더한다.** 그 전까지 끌어 놓기 메뉴는 Move Here·Copy Here 둘이다.
23. **Copy Here undo는 사본만 지운다.** 복사가 만든 폴더는 New Folder처럼 기록이 없어 남는다(UE는 콘텐츠 복사를 되돌리지 않는다).
24. **폴더를 제 부모·자기 아래에 복사하지 않는다.** 제 부모는 대상 `<부모>/<이름>`이 원본 자신이라 거부한다(UE `CopyFolders`는 막지 않고 같은 폴더 안에 고유 이름 사본을 만든다). 자기 아래는 복사하는 동안 원본이 자라 끝이 없어 거부한다(UE `CanCopyItem`은 자기 자신만 거부한다).
25. **복사 대상은 `/Game`만이다.** UE는 옮김·복사가 같은 쓰기 가능 판정(`CanModifyPath`)을 쓴다. Rocks는 폴더·콘텐츠를 만드는 곳을 `/Game`으로 둔 결정(23장 STD51 — 임포트·New Folder·New Asset)을 따라 복사 대상은 `/Game`이고, 옮김은 22.5절 ST8a5c대로 같은 마운트 안이다(`/Engine` 안 정리는 엔진 개발 조작으로 남긴다).
26. **폴더 복사는 빈 하위 폴더도 만든다.** UE `CopyFolders`는 뿌리 경로만 더하고 하위 폴더는 에셋 경로로 생긴다(빈 하위 폴더는 빠진다). Rocks 폴더는 디스크 디렉터리라 툴팁 "preserving the structure of any copied folders"대로 빈 것까지 만든다.
27. **건너뛴 항목 알림 글.** UE는 데이터 소스가 돌려주는 이유 글(예: "Can't move Item inside the same location")을 보인다. Rocks 판정은 이유를 돌려주지 않아 "Cannot move '{Name}' to '{Folder}'"·"Cannot copy …" 한 가지 글이고 원인은 Warning 로그에 둔다.
28. **self-test 레벨은 PA1e 정리 밖이다.** 다른 패널 검사(Level·Inspector·Tryout)가 만든 `Maps` 레벨은 self-test 프로젝트에 남는다(self-test 프로젝트는 실행마다 새로 만든다). 그 패널 검사가 스스로 지우는 것은 그 단계 몫이다.
29. **Attach To 선택기 범위.** UE 선택기 오른쪽의 대화형 고르기 단추(`AttachActorIteractive` — viewport에서 눌러 고름)는 viewport(ST9b)가 생길 때 더한다. 부모 루트에 소켓이 있을 때의 소켓 고르기 팝업(`SSocketChooserPopup`)은 SceneComponent 소켓이 생길 때 더한다(그 전까지 소켓 없이 루트에 붙는다 — UE의 소켓 없는 길과 같다). 선택기 목록은 UE Scene Outliner 전체(열 머리 없음·계층 트리)가 아니라 이름 순 평면 목록이다 — 고르는 데 계층이 필요 없고 Outliner 트리 표기는 Outliner 패널이 맡는다. 하위 메뉴 행 툴팁 "Attach Actor as child"와 아이콘(UE `Actors.Attach`)은 36.6절 19처럼 `AddSubMenu`에 툴팁·아이콘 인자가 생길 때 단다.

30. **참조 에셋은 리플렉션 훑기다.** UE는 Actor 클래스마다 `GetReferencedContentObjects`가 정한다(StaticMeshActor는 메시만, DecalActor는 머티리얼만, Blueprint 클래스면 그 Blueprint가 우선). Rocks Actor는 Component 조합이라 루트부터 모든 에셋 참조 값을 모은다 — 기본값(빈 override)이면 UE와 같은 하나지만 머티리얼 override 등을 쓴 Actor는 여럿이 되어 "Edit Multiple Assets"가 된다. Blueprint 우선에 대응하는 prefab 우선(prefab 배치 Actor면 그 prefab)은 편집기 prefab 배치(PF5·LP7)가 생길 때 더한다.
31. **여러 폴더의 참조는 첫 폴더만 고른다.** UE `SyncBrowserToAssets`는 경로 트리에서 여러 폴더를 함께 골라 모두 보인다. Rocks 폴더 트리는 한 폴더만 고르므로 첫 참조의 폴더로 가서 그 폴더의 참조만 고른다. 폴더 트리 여러 고름이 생기면 UE처럼 바꾼다.
32. **Asset Options 단축키 범위.** UE Browse to Asset(s)(Ctrl+B)·Edit Asset(Ctrl+E)은 레벨 편집기(viewport·Outliner) 키다. Rocks는 viewport(ST9b)가 없어 36.6절 20처럼 Outliner 초점에서만 돈다. 확인 대화상자 제목은 UE `FMessageDialog::Open` 기본처럼 비워 둔다.
33. **Soft 참조도 Edit 대상이다.** UE는 로드된 강한 참조(`GetReferencedAssetsForEditorSelection`)만 Edit·Edit Multiple로 세고, Soft 참조(`GetSoftReferencedAssetsForEditorSelection`)만 있으면 Browse 행만 켜진다. Rocks 컴포넌트는 UE의 강한 참조 자리(광원 머티리얼·메시 등)를 Soft로 두므로 둘을 함께 센다.
34. **색인에 없는 참조는 묶음에 넣지 않는다.** UE는 없는 Soft 참조만 있어도 Browse 행을 띄운다(찾아가기는 아무것도 하지 않는다). Rocks는 찾아가거나 열 수 없는 참조를 빼고, 남는 것이 없으면 묶음을 두지 않는다.
35. **엔진 콘텐츠 켜기는 첫 에셋의 폴더로 정한다.** UE `PrepareToSyncItems`는 항목 중 하나라도 엔진 콘텐츠면 켠다. Rocks는 첫 에셋의 폴더만 보이므로(31) 그 폴더가 엔진 콘텐츠일 때만 켠다. 알림 글은 UE와 같고 설정 줄은 4칸 들여 쓴다.

### 36.7 개정 이력

| 개정 | 날짜 | 내용 |
|---|---|---|
| 23 | 2026-12-15 | PA4c 리뷰 반영: 36.3절 20 닫힌 에셋 세션이면 묶음 숨김, 형식 필터는 그 폴더 항목 전부로 판정, 고르기 실패도 꼬리말·보이기 뒤 실패 전달, 36.4절 `ReferencedAssetShapes` 시험·self-check Yes·Ctrl+Shift+E·Ctrl+B·브라우저 검사 추가, 36.6절 33–35, 작업표 이름·self-check 대화상자 글 정정 |
| 22 | 2026-12-15 | PA4c 구현 중 보강: 36.3절 20 여러 에셋 보이기가 숨긴 엔진 콘텐츠를 켜고 알림(UE `PrepareToSyncItems`), 36.4절 self-check 참조 쓰기를 광원 setter 직접 호출로(광원 필드 setter 미연결), Asset Browser 찾아가기 self-check에 엔진 에셋 항목 |
| 21 | 2026-12-15 | PA4c 세부(36.3절 20 — `OutlinerActions::ReferencedAssets` 훑기 범위·차례, 색인 거름, `ActorAsset` 묶음 자리·조건, 명령 `LevelEditorBrowseToAssetCommand`·`EditAssetCommand`·`EditAssetsCommand` 글·단축키·아이콘, 여럿 확인 대화상자, `LevelEditorMenuContext` 재료, `AssetBrowsingProvider::ShowAssets`), 36.3절 9·STD188 글 맞춤, 36.4절 시험·self-check, 36.6절 30–32 |
| 20 | 2026-12-15 | PA4b 리뷰 반영(36.3절 19 — 검색 늦춤·힌트를 Outliner·UE와 같게, Detach 아이콘, 붙이지 못한 Warning), 36.4절 시험(빈 level·하위 레벨)·self-check(빈 자리 메뉴, 붙이는 길 셋), 36.6절 29 Attach To 아이콘 |
| 19 | 2026-12-15 | PA4b 구현 세부(36.3절 19): 검색 상자 Enter(맞는 후보 하나), `OutlinerActions::IsLevelActor` 공용, 선택기 초점·크기·아이콘·고름 수명 |
| 18 | 2026-12-15 | PA1e 리뷰 반영(36.3절 22): 휴지통은 실행 휴지통의 `<id>.rasset`, 고른 것·Undo 색인 확인, 정리 전 조건·물음 수, 끝 상태 확인 |
| 17 | 2026-12-15 | PA4b 세부(36.3절 19 — `ActorOptions` 묶음 자리·조건, Select Immediate Children 보임, Attach To "None"·`OutlinerActorPicker`·`AttachCandidates`, `LevelEditorDetachCommand`), 36.4절 시험·self-check, 36.6절 29 |
| 16 | 2026-12-15 | PA1e 구현 세부(36.3절 22 — `A`·`B` 준비, 메뉴 행 찾기·누르기, 이름 편집기 키 경로, 화면·별칭·휴지통 확인, 대화상자 첫 단추, 정리 범위), 36.6절 28 |
| 15 | 2026-12-14 | PA1d 리뷰 반영: 폴더 복사에 저장 안 한 새 패키지, 이미 있는 대상 폴더 철자·확인 뒤 생긴 폴더, 뿌리 먼저 고름, 거르기 `AssetBrowserDropVerdict::Filter`·대상 없음 알림 하나, 36.4절 시험·self-check 메뉴 행, 36.6절 24 보탬·25–27 |
| 14 | 2026-12-14 | 끌어 놓기를 UE처럼 Move/Copy 메뉴로(STD189, 36.3절 21 — 항목별 판정·판정 글·결과 알림, 세션 `Copy`·폴더 복사), 에셋 기본 조작 self-check(36.3절 22 — 디스크·색인·화면, 검사 흔적 정리), 36.4절 시험, 단계 PA1d·PA1e·PA1f, 36.6절 21–24 |
| 13 | 2026-12-14 | PA4a 리뷰 반영: 켜짐 판정 `LevelSelection::CanApply` 하나, 대상 레벨에 고른 것이 없으면 NoTargets, Tryout 중 PlayWorld 키 양보(Escape Stop 회귀), 셋 없음 Warning 한 번, 36.4절 self-check를 실제 막대 메뉴·Hierarchy 하위 메뉴·단축키 칸·`OnKeyEvent`로, `CanApply` 시험, 36.6절 19·20 보탬 |
| 12 | 2026-12-14 | 36.3절 18–20(PA4: 선택 계산 `LevelSelection`, 명령 셋 `LevelEditor`·UE 글·단축키, 주 메뉴 Select 자리·항목, Outliner 선택 단축키, Actor Options·Asset Options 자리), PA4를 PA4a·PA4b·PA4c로 나눔, 36.4절 시험, 36.6절 19·20 |
| 11 | 2026-12-14 | PA3b 리뷰 반영: Add 메뉴 묶음 이름은 `ShellMenuNames.h`, 툴팁은 Help, 선택 보이기는 접힌 조상을 펼치고 숨은 탭이면 요청을 남김, 설정에 붙지 못하면 한 번만 알림, self-check는 메뉴 행을 실제로 누름·Recent 행, `PlaceActorUsesTargetLevel` 시험, 36.6절 17·18 |
| 10 | 2026-12-14 | 36.3절 17 구현 세부(`PlacementMenus`, 남긴 이름 집합 공유, `PlacementItem::help`, 정적 `PlaceActor`, `MakeOutlinerLevelTarget`, Outliner `SetMenuContext`·`applyingSelection_`), 36.4절 PA3b 세부, 36.6절 16 |
| 9 | 2026-12-14 | PA3a 리뷰 반영: `ImportInto`가 형식 필터도 풂, 임포트할 수 없는 세션 NotReady(Warning)와 Busy를 나눔, Add 메뉴 `Outline`·채우기 문맥·패널 Tryout 재료 self-check, 실제 보기 `ImportInto` 오류 self-check, 툴바 소멸 때 오류 대화상자 닫기 |
| 8 | 2026-12-14 | 36.3절 16·17(PA3 모양: `ShellTryoutState`·`LevelEditorMenuContext`, Add 콤보·Get Content·Import Content·`ImportInto`, 배치 메뉴 묶음·켜짐·툴팁·Recent·밖에서 바뀐 선택 보이기, Outliner Place Actor), PA3을 PA3a·PA3b로 나눔, 36.4절 시험, 36.6절 14·15 |
| 7 | 2026-12-14 | PA2b 리뷰 반영: label이 빈 Actor는 타입 도구 이름으로 비교(UE `GetActorLabel(true)`), label 비교를 한 번 훑기로(O(n), StringView를 빌림 밖으로 내지 않음), label 경로 없음 Error, Recent `Assign`이 뺀 이름 Info, `SetRecent`는 전용 태그 `ReplaceLayerText`(입력이 쌓이지 않음), Release 실패면 빈 값·Warning, 36.4절 시험 이름·보강. 설정 화면이 노출 필드 없는 struct(`PlacementUserSettings`)를 절로 만들지 않음(31장 세부 1) |
| 6 | 2026-12-14 | PA2b 구현 맞춤: 배치 범위 제목을 UE와 같은 "Create Actor"로 바로잡음, label을 Spawn 전에 정함(파괴 대기 제외), 끝 숫자 9자리·빈 이름·상한 오류, 36.6절 13 |
| 5 | 2026-12-14 | 36.3절 14·15(PA2 모양: `Volume`·`PlacementCatalog` 표·고를 수 있는 타입·아이콘 사슬, `PlaceActor`·label·Recent·설정), 36.3절 4 아이콘 규칙을 기존 아이콘에 맞춤, PA2를 PA2a·PA2b로 나눔, 36.4절 시험, 36.6절 12 |
| 4 | 2026-12-14 | PA1c2 리뷰 반영: 읽기 전용 레벨 제외, 에셋 실패면 레벨 저장 안 함, 레벨 경로 없음 NotFound, 동작 중·목록 실패면 꺼짐, `/Engine`에는 Save All·Delete 없음(UE `bCanBeModified`), 36.4절 Save All 시험·self-check, 36.6절 11. 36.3절 13에 PA1c2 모양(추상 `ShellContentSaving`·`ShellFolderSaving`, 순서, 목록 실패, 메뉴). PA1c를 PA1c1(Delete)·PA1c2(Save All)로 나눔. 폴더 기록 없음 NotFound, self-check 트리 Delete·캡처 둘, 36.6절 9·10. 36.3절 12와 STD185 확인 문구를 UE `AssetViewUtils::DeleteFolders`에 맞춤: 제목 "Delete", 하나면 전체 경로, 지어낸 본문 문구 뺌, 이어 에셋 삭제 확인(물음 둘). 에셋 실패는 삭제 흐름 실패 처리. 폴더 단계 Warning 문구를 원인마다 나눔 |
| 3 | 2026-12-14 | 36.3절 11–13: 폴더 지우기 백엔드(`AssetIndex::RemoveFolder`·세션 `RemoveFolder`·단계 종류 `RemoveFolder`, 폴더마다 단계 하나), 폴더 삭제 흐름(조상만·확인·모두 지웠을 때만 폴더·패키지 아닌 파일이면 남김), 폴더 Save All 셸 서비스 `ShellContentSaving`. 36.6절 8 |
| 2 | 2026-12-13 | 설계 리뷰 반영. 폴더 메뉴: 맨 위 New Folder, Add/Import에서 Folder 묶음 뺌, Reference Viewer는 Bulk로, 폴더 카드도 같은 메뉴. 새 폴더의 잘못된 이름·Enter 규칙. 배치: 분류 이름 Recent·All, Basic도 하위 메뉴, Panel이 Recent 앞, 추상 `Volume` 기반, label은 타입 이름과 끝 숫자 규칙, Empty Actor 루트, Tryout 중 꺼짐. Add 메뉴 이름 `Shell.MainToolBar.AddQuickMenu`, Import Content는 경로 고르기 먼저. 선택 명령은 주 메뉴 Select로. 폴더 삭제에 확인·백엔드 단계 PA1c0. Save All은 PA1c(셸 확장). PA7을 PA7a–c로 나눔. 시험 보강 |
| 1 | 2026-12-13 | 설계: 폴더 트리 메뉴·임시 새 폴더·폴더 삭제·배치 목록·배치 진입점·Outliner Actor 메뉴(STD182–STD188), 단계 PA1–PA7 |
