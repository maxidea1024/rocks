## 33. 에셋 종류 등록·선택기·참조 찾기(ST8d 상세 설계)

ST8d(09장)의 기준이다. 에셋 형식마다 이름·아이콘·색·범주·열기·만들기를 한 곳에 등록하고(종류 등록부), 그 위에 형식별 문맥 메뉴, 일반 에셋 편집 창, 새 폴더·새 에셋, 재사용 에셋 선택기, 참조 보기를 얹는다. 24장 STD62의 `AssetOpenRegistry`(여는 함수만)와 22장의 AssetBrowser 안 아이콘 표(`AssetTypeIcons`)를 대체한다.

상태: 개정 33(2027-01-03 — 33.12절 16 처음 내용과 먼저 고르기 — 구현, 빌드 전). 개정 32(2027-01-03 — 33.12절 15 만들기 메뉴의 차례와 종류 — 구현, 빌드 전). 개정 31(2027-01-01 — STD149에 범주 `Foliage` — 구현). 개정 30(2026-12-30 — 33.12절 10 요청의 토큰 — 구현). 개정 29(2026-12-30 — 같은 절 설계). 개정 28(2026-12-28 — 33.12절 11 이름을 짓기 전에 묻기). 개정 27(2026-12-27 — 33.12절 14 묶음만 하는 종류 — 구현). 개정 26(2026-12-28 — 33.12절 13 셸 종류의 기본값 만들기 — 구현). 개정 25(2026-12-26 — 33.12절 11 만드는 방법 더하기 — 구현). 개정 24(2026-12-26 — 33.12절 10 이름 짓기 시작 — 구현). 개정 23(2026-12-25 — 33.12절 12 레벨에 놓기 — 구현). 개정 22(2026-12-25 — 33.15절 5 저장 물음 — 구현). 개정 21(2026-12-23 — 33.13절 10·11 Inspector 에셋 칸 끌어 놓기·struct 에셋 칸, MaterialEditor ME2c — 구현). 개정 19(2026-12-22 — 33.15절 에셋 창 닫기 물음, MeshEditor 요청 MXR13 — 구현). 개정 18(2026-12-17 — STD150·33.10절 4·6 일반 창이 에셋 편집기 host 기본 공장으로, MaterialEditor 5.7절 ME1b2). 개정 17(2026-12-12 — ST8d1–ST8d6 끝, 교차 검증 반영 끝).

### 33.1 확인한 사실

- UE 5.8(로컬 클론 `C:\github\UnrealEngine`, 경로는 `Engine/` 아래):
  - **종류 정의.** `UAssetDefinition`(`Source/Editor/AssetDefinition/Public/AssetDefinition.h`)이 형식 하나의 편집기 쪽 정의다. 가상 함수: `GetAssetDisplayName`(469행 — 에셋별 판 477행), `GetAssetClass`(480행), `GetAssetColor`(483행), `GetAssetDescription`(486행), `GetAssetCategories`(489행), `OpenAssets`(509행), `CanImport`(535행), `GetThumbnailBrush`·`GetIconBrush`(593·599행).
  - **조회는 부모 사슬이다.** `UAssetDefinitionRegistry::GetAssetDefinitionForClass`(`AssetDefinition/Private/AssetDefinitionRegistry.cpp` 51–63행)는 클래스에서 `GetSuperClass`로 올라가며 처음 등록된 정의를 돌려준다.
  - **열 편집기가 없으면 일반 편집기다.** 기본 정의의 `OpenAssets`가 `FSimpleAssetEditor::CreateEditor`(`Source/Editor/UnrealEd/Private/AssetDefinitionDefault.cpp` 20행)를 연다 — 대상 객체의 Details 창 하나다.
  - **형식별 문맥 메뉴.** `FAssetContextMenu::RegisterMenuHierarchy`(`Source/Editor/ContentBrowser/Private/AssetContextMenu.cpp` 407–436행)가 "ContentBrowser.AssetContextMenu.<클래스>"를 부모 클래스 메뉴를 부모로 등록한다(최상위의 부모는 "ContentBrowser.AssetContextMenu"). 형식 모듈은 자기 클래스 메뉴에 항목을 더하고, 파생 형식은 부모 항목을 물려받는다.
  - **참조 보기.** 명령 "Reference Viewer..."(Shift+Alt+R — 예: `Source/Editor/AudioEditor/Private/SoundClassEditorCommands.cpp` 15행)가 그래프 창을 연다(`Plugins/Editor/AssetManagerEditor/.../ReferenceViewer/`). 기본 깊이는 참조자·의존 각 1, 폭 20, 의존 종류는 hard·soft가 켜져 있다.
  - **에셋 선택기 설정.** `FAssetPickerConfig`(`Source/Editor/ContentBrowser/Public/IContentBrowserSingleton.h` 176행): 고르기 방식(`SelectionMode` 179행 — 기본 Multi), 보기 형식(`InitialAssetViewType` 291행 — 기본 Tile), `bAllowNullSelection`(312행 — 기본 거짓), 필터(`Filter.ClassPaths`), 고름·두 번 누름 delegate.
  - **속성 칸 선택 메뉴.** `SPropertyMenuAssetPicker`(`Source/Editor/PropertyEditor/Private/UserInterface/PropertyEditor/SPropertyMenuAssetPicker.cpp`)는 묶음 셋이다: "Create New Asset"(만들 수 있는 형식), "Current Asset"(Edit·Copy·Paste·Clear), "Browse"(에셋 선택기 — 허용 클래스가 `Filter.ClassPaths`). 목록 안에 "None" 항목은 없다(지우기는 Clear).
  - **새 폴더·새 에셋.** Add 메뉴("ContentBrowser.AddNewContextMenu")가 New Folder와 만들 수 있는 형식(Basic·범주별 하위 메뉴)을 보인다. 새 에셋은 임시 항목을 목록에 넣고 이름 편집이 끝나면 만든다(`BeginCreateDeferredItem`·`EndCreateDeferredItem`). 빈 폴더는 에셋 등록부의 경로 캐시(`AddPath`)로 보인다.
- Rocks:
  - `AssetOpenRegistry`(EditorFramework public `Shell/`, 24장 STD62)는 대표 타입마다 여는 함수 하나다(`Register`·`CanOpen`·`Open`·`Count`, 토큰 `AssetOpenToken`). 셸이 `LevelAsset`을 등록한다(`ShellLevels`). `EditorShell::AssetOpeners()`와 `PanelContext::openers`가 나른다. 정확히 같은 타입만 찾는다(부모 사슬 없음).
  - AssetBrowser 형식 칸은 대표 타입 id를 `TypeRegistry`로 풀어 도구 이름을 보이고, 아이콘·색은 AssetBrowser 안 표 `AssetTypeIconTable`(도구 이름 30개 → `VectorImageKey`·`ThemeSlot`)에서 찾는다. 그림은 `Engine/Content/Editor/Icons/AssetBrowser/`다. 형식 이름은 현지화되지 않는다.
  - Filters 메뉴는 색인에 있는 형식만 보인다(22장 22.9절 — 범주 메뉴는 ST8d로 미룸).
  - 타입 스키마는 단일 base id를 쥔다(`TypeSchema` — 0이면 Object 직접 파생). 부모 사슬은 `TypeRegistry`로 걷는다.
  - `MenuRegistry`(25장)는 메뉴마다 부모(`MenuDesc::parent`)를 받아 부모 메뉴부터 합친다. 등록 안 된 이름에도 더할 수 있다(UE `ExtendMenu`). AssetBrowser 항목 메뉴는 "AssetBrowser.ItemContextMenu" 하나다.
  - 색인(`AssetIndex`)은 패키지 파일만 안다. 폴더는 패키지 경로에서 나오므로 빈 폴더가 보이지 않고 새 폴더 만들기가 없다(22장 22.9절). 새로 만들기는 폴더 메뉴의 "New Level" 하나다(`AssetBrowserActions::CreateLevel`).
  - 색인은 의존·참조자를 안다: `Dependencies(id, kinds, out)`·`Referencers(id, kinds, out)`, 종류 Hard·Soft·EditorOnly·Build·ImportOwner(`DependencyKindBit`). 지우기 대화상자가 참조자를 보인다.
  - Inspector 에셋 칸(`MakeAssetValue`·`MakeAssetObjectValue`, 29장 ST6b3d)은 검색 콤보("None" 항목 + 색인 후보)·Use Selected·찾아가기 단추다. Inspector는 AssetBrowser를 모르고 `ShellAssetBrowsing`(선택 읽기·보이기 다리)으로만 닿는다.
  - 셸에는 `AssetEditing` 소유자가 없다(32장 32.1절). Inspector는 에셋 문서의 객체도 대상으로 받는다(`FieldHandle::PicksAssets` 경로).

### 33.2 결정

| ID | 결정 | 이유 |
|---|---|---|
| STD146 | **종류 등록부 `AssetKindRegistry`(EditorFramework public `Shell/`)가 `AssetOpenRegistry`를 대체한다.** 등록 하나(`AssetKindDesc`)는 대표 타입, 표시 이름(Text), 아이콘, 색, 범주 bit, 여는 함수(없어도 된다), 만드는 함수(없어도 된다), lease다. 토큰은 `AssetKindToken`. `EditorShell::AssetKinds()`·`PanelContext::kinds`로 나른다. 옛 이름은 남기지 않는다 | UE `UAssetDefinition` 대응. 이름·아이콘·열기가 흩어지면 형식을 더할 때 세 곳을 고쳐야 한다 |
| STD147 | **조회는 부모 사슬이다.** `Find(type)`은 타입에서 base로 올라가며 처음 등록된 종류다. 등록부는 셸 `TypeRegistry`를 쥔다(없으면 정확히 같은 타입만 — 시험용). 찾지 못하면 null이고, 부르는 쪽이 일반 아이콘·도구 이름을 쓴다 | UE `GetAssetDefinitionForClass`와 같다. 파생 형식이 부모의 아이콘·메뉴를 물려받는다 |
| STD148 | **편집기 없는 엔진 형식은 셸이 기본 종류로 등록한다**(`ShellAssetKinds` — EditorFramework private `Shell/`, 지금의 아이콘 표를 옮김). 표시 이름은 `Loc("AssetKind.<도구 이름>", "<UE식 이름>")`("Static Mesh", "Material Instance" 등). 편집기 모듈(ST12)이 생기면 그 형식을 표에서 빼고 자기 모듈에서 등록한다(같은 타입 두 등록은 AlreadyExists — 조용한 덮어쓰기 없음) | 한 형식의 정의는 한 곳이어야 한다. 편집기 전에도 이름·아이콘은 필요하다 |
| STD149 | **범주는 고정 bit 집합 `AssetCategory`다**: Basic·Animation·Material·Texture·Audio·Physics·UI·Input·Gameplay·Foliage·Misc. Filters 메뉴는 범주별 하위 메뉴로 등록된 종류 전부를 보인다(색인에 없는 형식도 — UE와 같다). 범주 표시 이름은 Loc | UE `EAssetCategoryPaths` 대응. 범주 경로 문자열(UE 하위 범주)은 쓰는 곳이 생기면 넓힌다 |
| STD150 | **여는 함수가 없는 종류는 일반 에셋 창으로 연다**(개정 3). 셸이 창(`ShellAssetWindows` — 비모달 보조 창, 에셋마다 하나)을 쥐고 등록부의 대체 여는 쪽이 된다(`SetFallbackOpener` — 하나, 두 번은 AlreadyExists). 창 내용은 Inspector 모듈이 등록한 에셋 세부 공장(`ShellExtensions::RegisterAssetDetails`)이 만든다. 공장이 없으면 `Open`은 NotFound다. 같은 에셋은 같은 창을 앞으로 가져온다. ME1b2부터 창은 공개 에셋 편집기 host(`ShellAssetEditors` — MaterialEditor 5.7절)의 기본 공장 `GenericAssetEditor`이고 메뉴 막대·툴바·상태 표시줄이 있다(개정 18) | UE `FSimpleAssetEditor`는 UnrealEd(셸)에 있고 PropertyEditor 모듈의 Details 창을 쓴다. Inspector가 EditorFramework에 의존하므로 셸이 창을, Inspector가 내용을 맡는다 |
| STD151 | **셸이 에셋 편집 세션을 쥔다**(`ShellAssetEditing` — `AssetEditing` 소유자, 개정 3). 에셋 세션 집합과 레벨 세션의 문서 표(`EditorLevelSession::Documents()`)를 쓴다 — 레벨 세션의 `EditCommands`가 에셋 문서도 쓴다. 자동 저장 참여자로 건다. 창은 닫아도 패키지를 열린 채(dirty 그대로) 둔다(UE 에셋 편집기와 같다). 나가기·프로젝트 바꾸기는 dirty 에셋 패키지를 묻는다(Save Content — UE `FEditorFileUtils::SaveDirtyPackages`) | 32장이 남긴 빈자리(에셋 편집 소유자)다. 편집기 모듈도 같은 세션을 쓴다 |
| STD152 | **형식별 문맥 메뉴는 "AssetBrowser.AssetContextMenu.<도구 이름>"이다.** 등록부가 종류를 등록할 때 그 메뉴를 부모 사슬(부모 종류 메뉴, 끝은 "AssetBrowser.ItemContextMenu")로 등록한다. 항목 메뉴는 고른 에셋들의 가장 가까운 공통 종류 메뉴를 채운다(섞이면 기본 메뉴). 공통 항목에 Copy Reference(`<도구 이름>'<논리 경로>'`)와 Reference Viewer...(Shift+Alt+R)를 더한다 | UE `RegisterMenuHierarchy`와 같다. 형식 모듈이 자기 메뉴에만 더한다 |
| STD153 | **빈 폴더는 색인의 경로 목록이 안다.** `AssetIndex`가 검색 때 Content 아래 폴더를 기록하고(`Folders` — 패키지 없는 폴더 포함), `AddFolder`가 디스크에 만들고 기록한다. Add 단추·빈 자리 메뉴가 New Folder와 만들 수 있는 종류(범주별 하위 메뉴)를 보인다. 새 에셋은 임시 항목 + 이름 편집, 확정하면 종류의 만드는 함수다(New Level을 이 길로 옮긴다) | UE `AddPath`·`BeginCreateDeferredItem`과 같다. 폴더를 AssetBrowser가 따로 훑으면 색인과 어긋난다 |
| STD154 | **에셋 선택기 `AssetPicker`는 AssetBrowser 모듈의 Element다.** 설정 `AssetPickerConfig`: 허용 타입 목록(부모 사슬로 맞춤), 고르기 방식(한 개·여러 개), 처음 보기(목록·타일 — 기본 타일), 검색 글, 고름·두 번 누름 delegate, 빈 고름 허용(기본 거짓). Inspector는 `ShellAssetBrowsing::OpenAssetPicker`로만 연다(공급자 AssetBrowser) | UE `FAssetPickerConfig` 기본값과 같다. Inspector가 AssetBrowser에 의존하지 않는다 |
| STD155 | **Inspector 에셋 칸 펼침은 UE 속성 메뉴 모양이다**: "Current Asset"(Edit — 종류로 열기, Copy, Paste, Clear — NoClear면 없음), "Browse"(선택기 — 허용 타입이 필터). 목록 안 "None"은 없다. "Create New Asset" 묶음은 만들 수 있는 허용 종류가 있을 때만 보인다. File › Open Level...은 LevelAsset 선택기 대화상자다 | UE `SPropertyMenuAssetPicker`와 같다. 지우기가 한 곳(Clear)이다 |
| STD156 | **참조 보기는 트리 패널 "Reference Viewer"다**(AssetBrowser 모듈 패널). 고른 에셋 전부를 뿌리로 참조자 트리와 의존 트리를 나란히 보인다. 기본 깊이 1(펼치면 다음 단계를 읽는다), 마디마다 폭 20(넘으면 "N more" 행), 종류 Hard·Soft·EditorOnly 켬(Build·ImportOwner는 토글 — UE ReferenceViewerSettings 기본). 두 번 누르기는 그 에셋을 뿌리로, Enter는 종류로 열기다. 그래프 보기는 노드 그래프 화면(`GraphView`) 뒤 후속이다 | UE 기본값과 같은 범위. 그래프 Element가 아직 없다 — 트리가 같은 사실을 먼저 보인다 |
| STD451 | **다른 모듈의 답 함수는 셸이 쥐고, 부른 쪽은 토큰을 쥔다**(개정 29). `ShellAssetBrowsing`의 이름 짓기와 에셋 고르기는 `AssetBrowsingToken`을 돌려주고, 토큰을 놓으면 함수를 그 자리에서 없앤다. lease만으로는 모자란다. 함수가 잡은 등록 객체는 모듈보다 먼저 사라질 수 있다. 약한 참조를 쓰지 않는 까닭은 함수 자신이 부른 쪽 모듈의 코드이기 때문이다. 세부는 33.12절 10이다. |

### 33.3 구조

- `AssetKindRegistry`(EditorFramework public `Shell/AssetKindRegistry.h`):
  - `AssetKindDesc { TypeId type; Text displayName; ui::VectorImageKey icon; ui::ThemeSlot tint; uint32 categories; AssetOpener open; AssetCreator create; ModuleLease lease; }`.
  - `AssetCreator = Delegate<Result<AssetId>(const AssetCreateArgs&)>` — `AssetCreateArgs`는 폴더 논리 경로·이름(확정된 것)·이 종류 타입이다. 실패 알림은 만드는 쪽이 한다.
  - API: `Register(AssetKindDesc&&) → Result<AssetKindToken>`, `Find(TypeId) → const AssetKindDesc*`(부모 사슬), `FindExact(TypeId)`, `CanOpen(TypeId)`(대체 포함), `Open(TypeId, AssetId)`, `CanCreate(TypeId)`, `Create(TypeId, args)`, `Each(callback)`(등록 순서), `SetFallbackOpener(AssetOpener, ModuleLease) → Result<AssetKindToken>`, `Revision()`(등록·해제마다 — 형식 칸 캐시가 본다), `MenuName(TypeId, String& out)`.
  - 오류: null 타입·빈 이름 InvalidArgument, 같은 타입 AlreadyExists, 할당 실패. 놓지 않은 등록이 남은 채 부서지면 Error 로그다. 토큰은 등록부보다 먼저 놓아야 한다(등록부보다 오래 산 토큰은 계약 위반 — 토큰을 끊지 않는다).
- `AssetCategory`(같은 폴더 `AssetCategory.h`): bit enum과 `AssetCategoryText(category) → Text`.
- `ShellAssetKinds`(EditorFramework private `Shell/`): 기본 종류 표와 등록·해제. `ShellLevels`는 LevelAsset 종류(열기·만들기)를 등록하고 표에는 LevelAsset이 없다.
- `ShellAssetEditing`(EditorFramework private `Shell/`): `AssetEditing` 소유, 에셋 세션 연결, 자동 저장 참여자 등록(32장 STD141 확장), 에셋 하나 저장(`Save(AssetId)`). Save All은 없다(후속).
- `ShellAssetEditors`(EditorFramework private `Shell/` — ME1b2a까지 `ShellAssetWindows`) — 에셋 편집기 host, 일반 에셋 창은 기본 공장 `GenericAssetEditor`다. 셸이 `SetFallbackOpener`를 걸고, 일반 창 내용은 Inspector가 확장 공장으로 준다(33.10절·MaterialEditor 5.7절).
- AssetBrowser:
  - `AssetBrowserType`이 종류 등록부를 본다(이름 = 표시 이름 문자열, 없으면 도구 이름 — 표시 이름은 Text라 언어가 바뀌면 캐시를 다시 만든다).
  - `AssetPicker`(AssetBrowser private `Picker/`), 선택기 대화상자. 다른 모듈은 `ShellAssetBrowsing::OpenAssetPicker`로 쓴다.
  - `ReferenceViewerPanel`(패널 id "ReferenceViewer").
  - 메뉴: 종류별 메뉴 등록은 등록부가 하므로 AssetBrowser는 기본 메뉴 "AssetBrowser.ItemContextMenu"만 등록한다.
- `ShellAssetBrowsing`: `OpenAssetPicker(owner, AssetPickerDialogArgs&&)`·`ShowReferences(Span<const AssetId>)`를 더한다(공급자 없으면 NotFound).
- `AssetIndex`(Developer `AssetDatabase`): `Folders(mount, out)`·`AddFolder(files, path)`, 검색이 폴더를 기록한다. 에셋 시스템 문서에 개정을 적는다.

### 33.4 세부

1. **표시 이름과 정렬.** 형식 칸·Filters 메뉴·선택기 형식 목록은 표시 이름(현재 언어)을 보이고 그 순서로 줄 세운다. 형식 검색어(`type:`)는 도구 이름과 표시 이름 둘 다 맞춘다.
2. **기본 종류 표.** 지금 아이콘 표 30개를 옮기고 범주를 붙인다(편집기 모듈이 생긴 형식은 그 모듈이 같은 값으로 등록하고 표에서 빠진다 — Material은 EditorMaterial, StaticMesh·SkeletalMesh는 EditorMesh, STD148): 머티리얼 무리 Material, 텍스처 무리 Texture, 메시 Basic(StaticMesh)·Animation(SkeletalMesh·Skeleton·AnimationClip), 사운드 Audio, 곡선·곡선 표 Misc, InputAction·InputContext Input, PhysicalMaterial Physics, WidgetAsset UI, PrefabAsset Basic, LevelAsset Basic(ShellLevels). 형식이 TypeRegistry에 없으면 Info 로그와 그 형식만 빠진다(그 모듈이 없는 구성). 조회 오류·등록 실패는 Error 로그와 그 형식만 빠진다(나머지 종류는 그대로 — 셸은 계속).
3. **일반 에셋 창.** 열기 = `ShellAssetEditing`으로 패키지를 열고 대표 객체를 Inspector 대상으로 둔다. 창 제목은 에셋 이름, dirty면 "*" 붙임. 닫을 때 묻지 않는다 — 패키지는 dirty 그대로 남고 나가기·레벨 닫기의 저장 묻기(32장)가 다룬다(UE 단순 에셋 편집기 창도 닫을 때 묻지 않는다). 닫는 중이지만 문서가 아직 있는 창을 다시 열면 새로 만들지 않고 그 창을 되살린다. 패키지가 지워지거나 이름이 바뀌면 창이 따라간다(지우면 닫음). 크기 기본 480×640, 사용자 크기는 기억하지 않는다(UE도 창마다 레이아웃을 쓰지만 단순 창은 기본 크기 — 후속).
4. **문맥 메뉴 채우기.** 고른 에셋 모두의 공통 조상 종류를 구한다(첫 에셋의 사슬에서 나머지 모두가 그 타입의 파생인 가장 가까운 것). 그 종류 메뉴가 등록되어 있으면 그것, 아니면 "AssetBrowser.ItemContextMenu"를 채운다. 문맥 객체는 지금처럼 `AssetBrowserView`이고, 형식 모듈 동적 묶음은 선택을 `SelectedAssets`로 읽는다.
5. **Copy Reference.** 고른 에셋마다 `<도구 이름>'<논리 경로>'` 한 줄(여럿이면 줄바꿈). Inspector Paste는 이 형식과 논리 경로만 있는 글 둘 다 받는다. 형식이 허용 타입이 아니면 Warning 알림과 쓰지 않음.
6. **New Folder.** 이름 "NewFolder"(있으면 "NewFolder1"…)로 만들고 바로 이름 편집이다. `/Engine`·읽기 전용 마운트는 안 된다(메뉴 비활성 + 툴팁 이유). 폴더 이름 규칙은 논리 경로 규칙과 같다(어기면 이름 편집 오류 표시).
7. **새 에셋.** 종류의 `create`가 있는 것만 Add 메뉴에 보인다(범주 하위 메뉴, Basic은 위에 바로). 고르면 그 폴더에 임시 항목("New<도구 이름>" 이름 편집)을 넣고, Enter면 `Create`, Escape·초점 잃음이면 버린다. 만든 뒤 고르고 보이게 한다. 이름 충돌·만들기 실패는 알림과 임시 항목 제거다.
8. **선택기.** 위에 검색 상자, 아래 목록(타일·목록), 아래 줄에 항목 수. 폴더 트리는 없다(UE 선택기도 기본은 경로 없이 전체 — `bCanShowFolders` 기본 거짓). 형식은 허용 타입이 거른다(형식 칩·Filters 메뉴는 후속 — 개정 10). 누르면 고름, 두 번 누르기·Enter면 확정. Escape는 담은 쪽(메뉴·대화상자)이 닫는다. 세부는 33.13절.
9. **Inspector 에셋 칸.** 펼침 단추가 메뉴를 연다(세부는 STD155). Edit는 그 에셋을 종류로 연다(`AssetKindRegistry::Open`). Use Selected·찾아가기 단추는 그대로 둔다. 객체 참조 칸(레벨 객체)은 바뀌지 않는다.
10. **참조 보기.** 행은 아이콘·이름·종류(의존 종류 글 표지 — Hard·Soft·Editor Only·Build·Import Owner; UE 그래프의 실선·점선은 그래프 보기 때)이다. 다른 마운트(`/Engine`)도 보인다. 색인에 없는 의존(MissingDependency)은 Warning 색 행 "Missing: <id>"다. 문맥 메뉴는 열기·Browse to Asset·여기를 뿌리로(메뉴를 연 때의 AssetId를 잡고, 실행 때 색인에서 다시 찾는다). 색인이 바뀌면(Revision) 펼친 상태를 지키며 다시 읽는다. 뿌리가 바뀌면 모듈이 기억한다(패널을 다시 열면 같은 뿌리).

### 33.5 시험

- EditorTests `AssetKindRegistry_*`: 등록·해제·AlreadyExists·InvalidArgument, 부모 사슬 조회(파생 타입이 부모 종류), 대체 여는 쪽, 만들기 오류 전달, 메뉴 부모 사슬 등록(Outline으로 부모 항목이 보임), 토큰이 남은 채 소멸.
- `ShellAssetKinds_*`: 기본 표 모든 항목이 등록되고 도구 이름이 TypeRegistry에 있음(없는 이름은 실패 — 표가 엔진과 어긋나면 잡는다).
- `AssetIndex_*`(AssetDatabase 시험): 빈 폴더 기록, AddFolder, 이름 바꾸기·지우기 뒤 폴더 목록, 마운트 다시 읽기.
- AssetBrowser `CheckSelf` 확장: Add 메뉴 항목, New Folder → 이름 편집 → 확정, 새 에셋 임시 항목 Escape 버림·Enter 만듦·undo, Copy Reference 글, 공통 종류 메뉴 고르기.
- Inspector 시험: 에셋 칸 메뉴 묶음, Paste 두 형식, Clear·NoClear, 허용 타입 밖 Paste 거절.
- `AssetPicker` 시험: 허용 타입 필터(파생 포함), 한 개·여러 개 고르기, 빈 고름 금지, 검색.
- `ReferenceViewer` 시험: 깊이 1 읽기, 펼치기, 폭 20 "N more", 종류 토글, 없는 의존 행.
- Strata self-test: 일반 에셋 창(InputAction 견본) 열기·캡처, 선택기 대화상자 캡처, 참조 보기 캡처.
- 교차 검증 반영(개정 17): `ShellAssetKinds_RegisterSkipsMissingTypes`가 이름 충돌 종류 하나만 빠지고 나머지는 등록됨(먼저 온 종류 유지)을 본다.
- 시험 틈(후속): 닫는 중 창 되살리기, 저장 묻기 중 ConfirmDiscard 무시, Reference Viewer 뿌리 기억, 선택기·형식 칸의 종류 Revision 다시 만들기, 선택기 고름이 줄 때 알림은 self-test·코드 읽기로만 확인했다.

### 33.6 한계·UE와 다른 점

- 참조 보기는 트리다(UE는 그래프). 그래프는 `GraphView` 뒤 후속이다.
- 범주는 고정 bit다(UE는 범주 경로 — 하위 범주가 필요해지면 넓힌다).
- 썸네일은 ST8b(SP-RN4)다. 종류 등록부의 아이콘이 썸네일 없는 동안의 그림이다.
- 일반 에셋 창은 창 레이아웃을 기억하지 않는다.
- 지우기 대화상자의 Replace References·Force Delete(UE)는 이 단계에 없다(22장 지우기 그대로 — 후속 후보).
- Copy Reference 글은 `<도구 이름>'<논리 경로>'`다(UE는 `/Script/<모듈>.<클래스>'<경로>.<객체>'`). Rocks 도구 이름이 경로 역할을 하므로 UE 글과 섞어 붙이지 않는다.
- 문서 소유 규칙(같은 패키지를 레벨 세션과 에셋 창이 함께 열 때 누가 저장·닫기를 맡는지)은 ST12(노드 그래프 편집기) 전에 정한다. 지금은 에셋 창이 자기 문서만 닫는다.
- Inspector 에셋 칸의 Browse는 선택기에 허용 타입만 넘긴다. 형식 목록(`types`)을 같이 넘기면 선택기가 등록부를 다시 걷지 않는다(성능 후속).
- `AssetKindRegistry::SetTypes`도 `Revision`을 올린다(부모 사슬이 바뀌면 형식 칸·선택기 캐시가 다시 만들어진다).

### 33.7 단계

| 단계 | 내용 | 확인 |
|---|---|---|
| ST8d1 | `AssetKindRegistry`·`AssetCategory`·`ShellAssetKinds`, `AssetOpenRegistry` 제거, AssetBrowser 형식 칸·Filters 범주 메뉴 — 끝 | EditorTests, AssetBrowser CheckSelf, Strata self-test |
| ST8d2 | 세부는 33.10절 단계 ST8d2a–ST8d2c | EditorTests, self-test 캡처 |
| ST8d3 | 형식별 문맥 메뉴 사슬, Copy Reference(33.11절 — Reference Viewer 항목은 ST8d6) — 끝 | EditorTests `AssetKindRegistry_MenusFollowKindChain`·`AssetReferenceText_FormatsAndParses`, AssetBrowser CheckSelf |
| ST8d4 | 세부는 33.12절 단계 ST8d4a–ST8d4c | AssetDatabase 시험, EditorTests, CheckSelf |
| ST8d5 | 세부는 33.13절 단계 ST8d5a–ST8d5c — 끝 | 시험, self-test 캡처 |
| ST8d6 | Reference Viewer 패널과 항목 메뉴 Reference Viewer...(Shift+Alt+R) — 세부는 33.14절 단계 ST8d6a·ST8d6b — 끝 | 시험, self-test 캡처 |

### 33.8 개정 이력

| 개정 | 날짜 | 내용 |
|---|---|---|
| 1 | 2026-12-12 | 설계: UE AssetDefinition·AssetContextMenu·AssetPicker·SPropertyMenuAssetPicker·Reference Viewer 확인 사실, STD146–STD156, 구조·세부·시험·한계, 단계 ST8d1–ST8d6 |
| 2 | 2026-12-12 | ST8d1 구현 기록(33.9절). 만드는 함수·대체 여는 쪽·메뉴 이름은 쓰는 단계(ST8d2·ST8d3·ST8d4)에서 더한다 |
| 3 | 2026-12-12 | ST8d2 세부(33.10절): 창은 셸이, 내용은 Inspector 공장이(STD150 개정), 에셋 편집 세션은 레벨 세션 문서 표를 쓰고 창을 닫아도 패키지는 dirty로 남는다, 나가기 Save Content 물음(STD151 개정). 단계 ST8d2a–ST8d2c |
| 4 | 2026-12-12 | ST8d2b 세부(33.10절 3·4·8): 공장은 내용과 놓기 함수(`AssetDetailsContent`)를 돌려준다, 셸 명령 셋 `Strata.AssetEditor`(Save Ctrl+S — UE FAssetEditorCommonCommands), 대체 여는 쪽은 종류가 있는 형식만 |
| 5 | 2026-12-12 | ST8d2c 세부(33.10절 10): `ShellSaveContent`(UE Save Content 물음 — 고르기 칸 행, Save Selected·Don't Save·Cancel), `ShellExitPrompts`(레벨 물음 → Save Content 사슬, close guard·프로젝트 바꾸기), `ShellLevels::RequestExit` 없앰 |
| 6 | 2026-12-12 | ST8d3 세부(33.11절): 종류 메뉴는 `AssetKindRegistry::AttachMenus`가 등록(조상 종류 메뉴가 부모, 끝은 기본 항목 메뉴), `CommonKindType`·`MenuName`, Copy Reference와 `AssetReferenceText`. Reference Viewer 항목은 ST8d6으로 옮김 |
| 7 | 2026-12-12 | ST8d4 세부(33.12절): 색인 폴더(에셋 시스템 7.1절 25 A2j)·`EditorAssetSession::AddFolder`, Add 단추·메뉴 `AssetBrowser.AddNewContextMenu`(UE 묶음 순서), New Folder, `AssetCreator`·새 에셋 임시 항목, New Level을 Add 메뉴로 옮김. 단계 ST8d4a–ST8d4c |
| 8 | 2026-12-12 | ST8d4b 구현 기록(33.12절 7): 빈 묶음은 `MenuBuilder`가 머리글을 첫 항목까지 미뤄 지운다, `ActionButton` 글자는 Text, New Level은 ST8d4c까지 NewBasicAsset 묶음 |
| 31 | 2027-01-01 | STD149: 범주 `Foliage`(UE `EAssetCategoryPaths::Foliage`, 식생 플러그인의 종류가 쓴다) |
| 33 | 2027-01-03 | 33.12절 16: 새 에셋의 타입 hook, 클래스 먼저 고르기, 종류 넷과 머리글 묶음을 더하고 Terrain Layer Info를 TerrainEditor가 등록한다. |
| 32 | 2027-01-03 | 33.12절 15: 만들기 메뉴의 범주·항목 차례, 범주 `AI`·`Data`·`World`·`FX`, 기본값으로 만드는 종류 14개 추가 |
| 30 | 2026-12-30 | 33.12절 10: `AssetBrowsingToken` 구현과 시험. `ShellLevels`는 고르는 중 표시를 토큰으로 대신하고 `MeshBatchCommands`는 자신을 약하게 잡는다 |
| 29 | 2026-12-30 | 33.12절 10: 이름 짓기와 에셋 고르기 요청의 토큰 `AssetBrowsingToken`(설계) |
| 28 | 2026-12-28 | 33.12절 11: 이름을 짓기 전에 묻는 만드는 방법 `AssetCreationDesc::begin`(애니메이션 블렌드 AB8e3) |
| 27 | 2026-12-27 | 33.12절 14: 에셋이 없는 묶음 종류 `AssetKindDesc::isAbstract`(render target 종류 넷의 공용 메뉴). 종류의 `createSection`은 render target 종류도 쓴다 |
| 26 | 2026-12-28 | 33.12절 13: 셸 종류 테이블의 `create` — 기본값 에셋 만들기(Physical Material, Physical Material Mask) |
| 25 | 2026-12-26 | 33.12절 11: 타입은 같고 처음 내용이 다른 에셋을 만드는 방법 `RegisterCreation`, 만들기 메뉴의 머리글 `createSection` |
| 24 | 2026-12-26 | 33.12절 10: 다른 모듈이 시작하는 이름 짓기 `ShellAssetBrowsing::BeginCreate` |
| 23 | 2026-12-25 | 33.12절 12: 레벨에 놓기 `AssetKindDesc::placement`(42.10절 — 만들 Actor와 루트 필드) |
| 22 | 2026-12-25 | 33.15절 5(구현): 에셋 창의 Save 전에 내용이 묻는다(`AssetEditorContent::confirmSave` — MaterialEditor 12.4절). 1의 No는 실행 취소로 되살릴 수 있으면 바로 값을 버려도 된다 |
| 21 | 2026-12-23 | 33.13절 10·11(구현): Inspector의 모든 에셋 칸이 Asset Browser에서 끌어 온 에셋을 받는다. 끌기 연산은 공용 `AssetDragOperation`(22장 개정 32)이다. struct 에셋 칸 `MakeAssetReferenceCell`과 `InspectorStructCellOptions`(MaterialEditor ME2c) |
| 20 | 2026-12-23 | 33.12절 9: 만들기 메뉴의 범주 안 하위 메뉴 `AssetKindDesc::createMenu`(오디오 모듈레이션 종류) |
| 19 | 2026-12-22 | 33.15절(구현): 에셋 창을 닫거나 에디터를 끝내기 전에 창 내용이 묻는다(`AssetEditorContent::hasUnapplied`·`confirmClose`), 끝내기 사슬은 에셋 창 → 레벨 → Save Content, 저장만 묻는 `ConfirmSave`를 나눔(MeshEditor 9.7절 요청 MXR13) |
| 18 | 2026-12-17 | STD150·33.10절 4·6: 일반 에셋 창이 공개 에셋 편집기 host(`ShellAssetEditors`)의 기본 공장 `GenericAssetEditor`로 옮겨 가고 메뉴 막대·툴바·상태 표시줄이 생김(MaterialEditor 5.7절 ME1b2) |
| 17 | 2026-12-12 | 교차 검증 반영: 33.3절 이름 정정(`ShellAssetWindows`·`AssetPicker` private·`AssetPickerDialogArgs`·`AssetCategoryText`·Save All 없음), 토큰 수명 문구, 33.4절 2(없는 형식 Info·종류별 Error 건너뜀)·3(닫을 때 묻지 않음, 닫는 중 창 되살리기)·10(글 표지, 메뉴 AssetId, 뿌리 기억), STD156(여러 뿌리·EditorOnly 켬), 33.5절 시험 틈, 33.6절 주의 넷 |
| 16 | 2026-12-12 | ST8d6b 구현 기록(33.14절 8): 명령 셋 Strata.AssetBrowser(모듈이 패널 다음에 올림), 보기의 둘째 범위 목록, Explore 묶음 Reference Viewer..., 셸 self-test 명령 검사 완화, 캡처 `AssetBrowserItemMenu.ppm`. ST8d6 끝 |
| 15 | 2026-12-12 | ST8d6b 구현 기록(33.14절 7): 패널·트리 원본·행 파일, 펼침은 모델 기준(다시 만들면 트리 다시 맞춤), 고름은 한 쪽만, 모듈이 뿌리를 기억, 문구 `ReferenceViewer.Kind.Join`·`ReferenceViewer.Menu.MakeRoot.ToolTip`. 명령·항목 메뉴는 이어서 |
| 14 | 2026-12-12 | ST8d6 세부(33.14절): 뿌리는 고른 에셋 전부(UE와 같다), 거르기 기본에 EditorOnly 켬(UE ini 기본값 — STD156의 토글 셋 가운데 EditorOnly만 켠다), More 행 폭 늘리기, 열기는 `ShellExtensions::RegisterReferenceViewer`·`ShellAssetBrowsing::ShowReferences`(목록), 명령 셋 Strata.AssetBrowser, 단계 ST8d6a·ST8d6b |
| 13 | 2026-12-12 | ST8d5c 구현 기록(33.13절 9): `FieldHandle::AssetBrowsing`(공개 헤더가 `AssetPickerConfig`를 모른다)·`AssetDisplayName`, "Missing Asset" 글, `AssetDetailsArgs.kinds`, Edit 아이콘, self-test `AssetFieldMenu.ppm` |
| 12 | 2026-12-12 | ST8d5b 구현 기록(33.13절 8): 공장 등록은 `ShellExtensions::RegisterAssetPicker`(토큰 `ShellExtensionToken`), 명령은 Strata.MainFrame `MainFrameOpenLevelCommand`·문구 `Shell.Commands.OpenLevel*`, 바닥줄은 `AssetBrowser.Footer` 그대로, self-test는 열기·캡처(`OpenLevel.ppm`)·Escape 취소 |
| 11 | 2026-12-12 | ST8d5a 구현 기록(33.13절 7): `AssetPicker`는 AssetBrowser private(셸 공장으로만), 빈 고름 항목 후속, 질의 `flat`·`typeCells`, 행 host `AssetBrowserRowHost` |
| 10 | 2026-12-12 | ST8d5 세부(33.13절): 선택기 설정은 EditorFramework `AssetPickerConfig`(Inspector가 AssetBrowser를 모른다), 셸 선택기 공장·대화상자, File › Open Level...(Ctrl+O), Inspector 에셋 칸 메뉴(Current Asset·Browse — Create New Asset은 저장 대화상자 뒤 후속), `FieldHandle::AcceptsAsset`. 33.4절 8 형식 칩은 후속. 단계 ST8d5a–ST8d5c |
| 9 | 2026-12-12 | ST8d4c 구현 기록(33.12절 8): 종류 등록부 `CanCreate`·`Create`, 모델 임시 항목(`AddPendingItem`), 임시 항목은 다시 만들어도 다시 넣고 이름 편집을 다시 연다, 폴더 메뉴 New Level·`AssetBrowserActions::CreateLevel` 삭제 |

### 33.9 구현 기록

- **ST8d1**(2026-12-12):
  - EditorFramework 공개 `Shell/`: `AssetCategory`(bit enum, `AssetCategoryAt`·`AssetCategoryText` — 현지화 키 `AssetCategory.<이름>`), `AssetKindDesc`(`AssetOpener` 포함), `AssetKindToken`, `AssetKindRegistry`(`Register`·`Find`(부모 사슬 — 상한 64단계)·`FindExact`·`CanOpen`·`Open`·`Count`·`At`·`Revision`·`SetTypes`). `AssetCreator`·`SetFallbackOpener`·`MenuName`은 아직 없다(33.3절 — 쓰는 단계에서 더한다).
  - `AssetOpenRegistry`·`AssetOpenToken`을 지웠다. `EditorShell::AssetKinds()`, `PanelContext::kinds`·`PanelServices::kinds`로 바꿨다(다른 세션에 알림).
  - 셸: `ShellLevels::RegisterKind`(LevelAsset — "Level", Basic, 열기), `ShellAssetKinds`(기본 표 29줄, 표시 이름 키 `AssetKind.<도구 이름>`). `RunWindows`가 타입 세션을 연 뒤 `SetTypes`와 표 등록을 한다. 셸 타입 세션(`AssetTypeModules`)에 모듈이 없는 형식(지금 InputAction·InputContext·WidgetAsset)은 빠지고 Info 한 줄로 남는다(그 에셋은 색인에서도 Unknown이다 — 타입 세션에 모듈을 더하는 것은 에셋 시스템 쪽 일이다).
  - AssetBrowser: 아이콘 표(`AssetTypeIcons.cpp`)를 지우고 `AssetBrowserIcons.h`(폴더·일반 아이콘)만 남겼다. `AssetBrowserType`은 도구 이름(필터 키), 표시 이름 Text, 푼 label(정렬·열 폭), 아이콘·색·범주·`hasKind`를 쥔다. 모델 `Rebuild(session, types, kinds)`가 종류 등록부 Revision이 바뀌면 칸을 다시 맞추고 모든 종류의 칸을 만든다. label은 보기가 건 `AssetBrowserLabelResolver`(`ResolveDisplayText`)로 풀고 언어가 바뀌면 `ResolveTypeLabels`가 다시 푼다. Type 정렬은 label 순이다.
  - Filters 메뉴는 범주 하위 메뉴(보이는 형식이 있는 범주만, 표시 이름 순)와 맨 끝 Unknown 항목이다.
  - 시험: `AssetKindRegistry_*` 4(부모 사슬은 Texture 모듈 타입 — Texture ← Texture2D·TextureCube), `ShellAssetKinds_*` 2, `AssetBrowserModel_TypesAndEngine`에 종류 경우. AssetBrowser self-check `CheckKinds`: 모든 종류의 칸, 종류 있는 에셋 폴더 목록 캡처(`AssetBrowserKinds.ppm` — 형식 칸 "Material"), Filters 메뉴 캡처(`AssetBrowserFilters.ppm` — 범주 일곱). 캡처를 직접 확인했다.

### 33.10 ST8d2 세부(일반 에셋 창)

1. **확인한 사실**(UE 5.8):
   - `UAssetDefinitionDefault::OpenAssets`(`Source/Editor/UnrealEd/Private/AssetDefinitionDefault.cpp` 20행)가 `FSimpleAssetEditor::CreateEditor(EToolkitMode::Standalone, ...)`을 연다. 창은 대상 객체의 Details 하나다.
   - 에셋 편집기 창을 닫아도 패키지는 메모리에 dirty로 남는다(닫기 물음 없음). 나가기는 `FEditorFileUtils::SaveDirtyPackages`(`Source/Editor/UnrealEd/Public/FileHelpers.h` 401행)가 dirty 패키지 목록 대화상자("Save Content" — 고르기 칸, Save Selected·Don't Save·Cancel)를 연다.
2. **`ShellAssetEditing`**(EditorFramework private `Shell/`):
   - `AssetEditing(allocator, assets.Session().Packages(), levels.Session().Documents())`를 쥐고 레벨 재료 다음에 `Start`한다. 시작 실패는 Error와 에셋 편집 없음(대체 여는 쪽을 등록하지 않는다)이다.
   - `Open(AssetId) → Result<AssetDocument*>`: 패키지가 열리지 않았으면 집합 `Open(id)` 뒤 `OpenDocument`. 레벨 패키지는 InvalidArgument(레벨은 ShellLevels 몫).
   - `Save(AssetId)`: 세션 `BeginWrite` 구간에서 `AssetEditing::Save`. `CloseDocument(AssetDocument&)`: 창이 닫힐 때 문서만 닫는다.
   - `DirtyPackages(out)`: 레벨 밖 dirty 패키지(나가기 물음).
   - 자동 저장: `ShellAutosave`가 `editing.Autosave()`를 참여자로 더 건다.
3. **에셋 세부 공장**(`ShellExtensions::RegisterAssetDetails(AssetDetailsExtension&&)` — 하나, 두 번은 AlreadyExists, 토큰은 `ShellExtensionToken`): `AssetDetailsArgs { Allocator* allocator; EditDocument* document; EditCommands* commands; ObjectHandle object; EditorAssetSession* assets; ShellAssetBrowsing* browsing; SharedPtr<ui::TextShaper> shaper; }` → `Result<AssetDetailsContent>`. `AssetDetailsContent { SharedPtr<ui::Element> element; Delegate<void()> release; }` — 셸은 문서를 닫기 전에(창 닫기·패키지 닫기·셸 끝) `release`를 부르고, 내용은 그 뒤 문서·명령·객체를 쓰지 않는다(문서 구독을 푼다). 창이 내용 Element를 쥐므로 문서보다 오래 살 수 있어서다. `ShellExtensions::MakeAssetDetails(args)`는 등록 중계다(없으면 NotFound). Inspector 모듈이 `InspectorView`(보기 ID `AssetDetails`, 보기 상태는 모듈이 쥔 것 하나 — 창마다 따로 두지 않는다, 잠금 없음)로 만들고 `release`는 빈 대상 `SetTargets({})`다.
4. **`ShellAssetWindows`**(EditorFramework private `Shell/` — ME1b2a에서 `ShellAssetEditors`로 이름을 바꿔 옮겼고 기본 공장 `GenericAssetEditor`가 됐다. 아래 열기·제목·명령·닫기는 그대로이고 창 틀에 메뉴 막대(ME1b2a)·툴바·상태 표시줄(ME1b2b)이 더해진다 — MaterialEditor 5.7절):
   - 대체 여는 쪽: 같은 에셋 창이 있으면 `ShowAndActivate`. 없으면 `ShellAssetEditing::Open` → 공장 → `UiWindowSet::Add`(owner 주 창, 480×640, 최소화 가능·최대화 가능 — 편집 창이다).
   - 창 제목은 에셋 이름이고 dirty면 "*"를 붙인다(프레임마다 바뀔 때만).
   - 창 명령: Undo·Redo(Generic — 레벨 세션 `EditCommands::Undo`·`Redo`에 그 에셋 문서 header, 가능 여부는 문서 기록부), Save(새 셸 명령 셋 `Strata.AssetEditor` — 그 에셋 저장). 저장 실패는 오류 대화상자다. 창마다 명령 목록을 만들어 그 창의 Application에 건다.
   - 창 닫기: 문서를 닫고(`CloseDocument`) 패키지는 둔다. 패키지가 닫히거나 지워지면(`AssetEditingListener::OnDocumentClosing`) 창을 닫는다.
5. **나가기 물음**: 주 창 close guard가 레벨 물음 다음에 dirty 에셋 패키지를 묻는다. 대화상자 "Save Content"(행마다 고르기 칸·경로, 기본 켬, Save Selected·Don't Save·Cancel). Save Selected 실패는 오류 대화상자와 나가기 취소다. 프로젝트 바꾸기(ShellProjectSwitch)도 같은 물음을 거친다.
6. **self-test**: 엔진 머티리얼(종류는 있고 여는 함수 없음)을 대체 여는 쪽으로 열어 창·제목·Inspector 행을 보고 캡처한다(`AssetProperties.ppm` — ME1b2부터 메뉴 막대·툴바·상태 표시줄도 본다, ME1c에서 머티리얼은 머티리얼 창으로 옮긴다). 같은 에셋을 다시 열면 같은 창이다. 창을 닫으면 문서가 닫히고 패키지는 남는다. 나가기 물음은 시험 프로젝트의 새 에셋으로 보기 행을 만들어 캡처한다(`SaveContent.ppm`). `/Game` 밖 에셋 창은 읽기 전용이고 툴바 끝에 Read Only 표시가 붙는다(MaterialEditor 5.7절 ME1b4 — 개정 18, Asset Browser와 같은 편집 가능 판정).
7. **단계**:

| 단계 | 내용 | 확인 |
|---|---|---|
| ST8d2a | 완료 — `ShellAssetEditing`(열기·저장·문서 닫기·dirty 목록·자동 저장 참여, `ShellAutosave::SetAssetEditing`, RunWindows가 레벨 재료 뒤에 만든다) | EditorTests `ShellAssetEditing_OpenSaveClose` |
| ST8d2b | 완료 — `AssetKindRegistry::SetFallbackOpener`, `ShellExtensions::RegisterAssetDetails`·`MakeAssetDetails`(`AssetDetailsContent`·`AssetDetailsListener`), Inspector 공장(보기 ID `AssetDetails`), 셸 명령 셋 `Strata.AssetEditor`, `ShellAssetWindows`(창·제목·Undo·Redo·Save, 제목은 색인 경로 먼저) | EditorTests `AssetKindRegistry_FallbackOpensKindsWithoutOpener`·`ShellExtensions_AssetDetailsFactory`, self-test `AssetProperties.ppm`(직접 확인) |
| ST8d2c | 완료 — 나가기·프로젝트 바꾸기 Save Content 물음(세부 10 — `ShellSaveContent`·`ShellExitPrompts`) | EditorTests `ShellSaveContent_*`, self-test `SaveContent.ppm` |

8. **명령 셋 `Strata.AssetEditor`**: 셸이 셋째 명령 셋으로 등록한다(단축키 표 범주 "Asset Editor" — UE `FAssetEditorCommonCommands` 문맥 `AssetEditor`, `Source/Editor/UnrealEd/Private/Toolkits/AssetEditorCommonCommands.cpp` 14행 SaveAsset "Save" Ctrl+S). Generic·MainFrame과 관계(부모)가 없어 Save Current Level의 Ctrl+S와 충돌 검사에 걸리지 않는다(창이 다르다). 명령 ID는 `AssetEditorSaveCommand`(`GenericCommandIds.h`), 셋 이름 `AssetEditorCommandSetName`이다.
9. **대체 여는 쪽**: `AssetKindRegistry::SetFallbackOpener(AssetOpener&&, ModuleLease) → Result<AssetKindToken>`(빈 함수 InvalidArgument, 이미 있음 AlreadyExists). `CanOpen`·`Open`은 찾은 종류에 여는 함수가 없으면 대체 여는 쪽을 쓴다. 종류가 없는 형식(Unknown)은 그대로 NotFound다(무엇인지 모르는 형식을 창으로 열지 않는다). 걸기·놓기마다 `Revision`이 오른다.
10. **ST8d2c 세부 — Save Content 물음**(개정 5):
    - 확인한 사실(UE 5.8): `FEditorFileUtils::SaveDirtyPackages`가 `FPackagesDialogModule`을 연다. 제목은 "Save Content", 글은 "Select Content to Save"(`FileHelpers.h` 493–494행)다. 단추는 Save Selected("Attempt to save the selected content")·Don't Save("Do not save any content")·Cancel("Do not save any content and cancel the current operation")이다(`FileHelpers.cpp` 4690–4695행). 행은 고르기 칸·Asset·File·Type 열이다(`SPackagesDialog`). 저장 실패는 "Packages Failed To Save" 대화상자다.
    - **`ShellSaveContent`**(셸 private `Shell/`): `ShellAssetEditing`의 dirty 패키지를 묻는다.
      - `CollectRows(out)`: `DirtyPackages` 순서로 행(`SaveContentRow` — id, 이름, 경로, 고름 기본 켬)을 만든다. 경로는 색인 경로가 먼저이고, 색인에 없으면 집합의 첫 저장 경로다(에셋 창 제목과 같다).
      - `SaveSelected(ids, failure)`: 차례로 `ShellAssetEditing::Save`를 부르고 첫 실패에서 멈춘다(실패 id·진단을 돌려준다). 앞에서 저장한 것은 저장된 채다(UE도 성공한 패키지는 남는다).
      - `Confirm(next)`: dirty 패키지가 없으면 바로 `next`를 부른다. 물음이 열려 있으면 Info를 남기고 무시한다. 창이 없으면 Error를 남기고 취소한다(버리지 않는다). 그 밖에는 `CustomDialog`(제목·글·행 목록 — 고르기 칸, 이름, 흐린 경로)를 연다. Save Selected는 고른 행을 저장한다. 실패하면 오류 대화상자를 띄우고 `next`를 부르지 않는다. 모두 성공하면 `next`를 부른다(고른 것이 없어도). Don't Save는 `next`를 부른다(패키지는 dirty 그대로 — 나가면 버려진다). Cancel·닫기는 Info만 남긴다.
      - 문구: `Shell.SaveContent.Title` "Save Content", `Shell.SaveContent.Message` "Select Content to Save", `Shell.SaveContent.SaveSelected` "Save Selected"와 툴팁, `Shell.SaveContent.DontSave` "Don't Save"와 툴팁, Cancel은 `ui::CommonText::Cancel`(툴팁 `Shell.SaveContent.CancelToolTip`), 실패 `Shell.SaveContent.FailedTitle` "Packages Failed To Save"·`Shell.SaveContent.Failed` "{Name} could not be saved ({Error}, {Diagnostic}).".
    - **`ShellExitPrompts`**(셸 private `Shell/`): 나가기·프로젝트 바꾸기의 물음 사슬이다. 레벨 물음(`ShellLevels::ConfirmDiscard`)을 먼저 하고, 그다음 Save Content(`ShellSaveContent::Confirm`)를 거쳐 `next`를 부른다.
      - `RequestExit()`는 주 창 close guard다. 확인 표지가 켜졌거나 묻을 것이 없으면 참이다. 아니면 사슬을 열고 거짓을 돌려준다. 사슬이 끝나면 표지를 켜고 주 창 닫기를 다시 요청한다.
      - `ConfirmDiscard(next)`는 프로젝트 바꾸기·다시 띄우기에 쓴다. `ConfirmExit()`는 표지를 켠다(레벨 표지도 켠다).
      - `ShellLevels::RequestExit`를 없앤다. `ShellProjectSwitch`는 `ShellLevels` 대신 `ShellExitPrompts`를 쓴다.
      - 레벨 열기(`ShellLevels::OpenLevel`)는 에셋 패키지를 묻지 않는다. UE 맵 열기도 맵 패키지만 묻는다.
    - 시험:
      - EditorTests `ShellSaveContent_CollectsAndSavesSelected`(실제 세션): dirty 둘 → 행 둘(경로·고름), 하나만 저장 → 그것만 깨끗하다. 닫힌 id 저장은 실패 id와 오류를 돌려준다.
      - self-test `CheckSaveContent`: 에셋 창 검사 뒤 열린 엔진 머티리얼 패키지를 dirty로 표시하고(`SetDirty` — 저장하지 않는다) `ShellExitPrompts::ConfirmDiscard`를 부른다. 대화상자와 행 하나(고름 켬)를 보고 캡처 `SaveContent.ppm`을 쓴다. Cancel → `next` 안 불림, Save Selected(고름을 끈 채) → 아무것도 저장하지 않고 `next` 불림, Don't Save → `next` 불림. 패키지는 dirty 그대로임을 본 뒤 `SetDirty(false)`로 되돌린다.

### 33.11 ST8d3 세부(형식별 문맥 메뉴·Copy Reference, 개정 6)

1. **확인한 사실**(UE 5.8):
   - `FAssetContextMenu::RegisterMenuHierarchy`(`ContentBrowser/Private/AssetContextMenu.cpp` 407–436행)는 클래스마다 "ContentBrowser.AssetContextMenu.<클래스>"를 부모 클래스 메뉴를 부모로 등록한다. 고른 에셋들의 공통 클래스(`GetCommonClass`)의 메뉴를 연다.
   - Copy Reference(같은 파일 749–755행 "References" 묶음, 툴팁 `CopyExportPathBaseTooltip` "Copies reference paths for the selected asset(s) to the clipboard")는 에셋마다 `<클래스>'<경로>'` 한 줄이다(`FAssetData::GetExportTextName`).
2. **`AssetKindRegistry` 메뉴 연결**(EditorFramework public):
   - 이름: `AssetContextMenuPrefix` "AssetBrowser.AssetContextMenu.", 사슬 끝 `AssetContextMenuBase` "AssetBrowser.ItemContextMenu"(`AssetKindMenuNames.h` — Asset Browser가 이 이름으로 기본 메뉴를 등록한다).
   - `AttachMenus(MenuRegistry*)`: 자기 소유자 토큰("AssetKinds")으로 종류마다 메뉴 "<접두><도구 이름>"을 등록한다. 부모는 가장 가까운 조상 종류의 메뉴이고, 없으면 기본 메뉴다. null이면 떼고 종류 메뉴를 모두 뺀다. 등록·놓기·`SetTypes` 때마다 다시 맞춘다(소유자를 새로 만들어 모두 다시 등록한다 — 다른 소유자가 종류 메뉴에 더한 항목은 이름으로 남는다). 다시 맞추기 실패는 Warning이다(등록 자체는 성공).
   - `MenuName(TypeId, String&)`: 그 타입의 종류(부모 사슬) 메뉴 이름이다. 종류가 없으면 NotFound, 형식 등록부가 없으면(도구 이름을 모름) NotReady다.
   - `CommonKindType(Span<const TypeId>)`: 첫 타입의 사슬에서 종류가 있고 나머지 모두가 그 파생인 가장 가까운 타입이다(없으면 빈 TypeId).
3. **Asset Browser 항목 메뉴**: 고른 것이 모두 에셋이면 `CommonKindType`의 메뉴(`MenuName`)를 채운다. 폴더가 섞였거나 공통 종류가 없거나 메뉴를 못 구하면 기본 메뉴다. 종류 메뉴는 기본 메뉴를 부모로 물려받으므로 기본 묶음이 그대로 보인다.
4. **Copy Reference**: Explore 묶음 Copy Path 다음 "Copy Reference"(`AssetBrowser.Menu.CopyReference`, 툴팁 "Copies reference paths for the selected assets to the clipboard."). 고른 에셋마다 `FormatAssetReference`로 한 줄, 여럿이면 줄바꿈이다. 폴더만 고르면 꺼진다.
   - `AssetReferenceText.h`(EditorFramework public): `FormatAssetReference(toolName, path, String& out)` → `<도구 이름>'<논리 경로>'`, `ParseAssetReference(text) → Result<AssetReferenceParts>`(앞뒤 공백 무시, 따옴표 형식과 논리 경로만 있는 글 둘 다 — 형식이 없으면 toolName이 빈다, 깨진 따옴표·빈 경로 InvalidArgument). Inspector Paste(ST8d5)가 쓴다.
5. Reference Viewer... 항목은 패널과 함께 ST8d6에서 더한다(자리만 두지 않는다).
6. **시험**: EditorTests `AssetKindRegistry_MenusFollowKindChain`(부모 사슬 메뉴 — 기본·조상 메뉴 항목이 Outline에 보임, 공통 종류, 놓으면 메뉴 빠짐, AttachMenus(null)), `AssetReferenceText_FormatsAndParses`(왕복, 경로만, 공백, 깨진 글). AssetBrowser self-check: 공통 종류 메뉴 이름(머티리얼 하나 → 그 종류 메뉴, 폴더 섞임 → 기본), Copy Reference 글.
7. **구현 기록**(2026-12-12): 위 2–4대로 했다. 더한 것:
   - 셸 모듈은 `SetTypes` 뒤에 `AttachMenus(&menus)`를 걸고 끝에서 뗀다. 등록부가 메뉴를 건 채 소멸하면 Error다.
   - Asset Browser `AssetBrowserItemContextMenuName`은 그대로 두고 `AssetBrowserMenus.cpp`의 static_assert로 `AssetContextMenuBase`와 같음을 묶는다(공개 헤더가 EditorFramework를 보지 않는다).
   - 종류 메뉴를 고르는 조건(모두 에셋·공통 종류·이름·등록)은 `AssetBrowserView::SelectionKindMenu`다. 메뉴 이름을 못 구하거나 등록이 안 됐으면 Warning 뒤 기본 메뉴다.
   - Copy Reference 글은 보기 순서이고 줄 구분은 `\n`이다. 섞인 고르기에서는 폴더를 뺀다.

### 33.12 ST8d4 세부(폴더·Add 메뉴·새 에셋, 개정 7)

1. **확인한 사실**(UE 5.8):
   - Add 단추와 빈 자리 메뉴는 "ContentBrowser.AddNewContextMenu"를 채운다(`SContentBrowser.cpp` 2997행). 툴팁은 "Create new content in {0}..."이고, 쓸 수 없는 경로면 "Cannot write to path {0}..."다(3132–3135행).
   - 묶음 순서:
     - "ContentBrowserNewFolder"(머리글 "Folder" — New Folder, 툴팁 "Create a new folder in {0}." / "Cannot create new folders in {0}.", `NewAssetOrClassContextMenu.cpp` 92–120행).
     - "ContentBrowserGetContent"(Import to Current Folder).
     - "ContentBrowserNewBasicAsset"("Create Basic Asset").
     - "ContentBrowserNewAdvancedAsset"("Create Advanced Asset" — 범주 하위 메뉴, `NewAssetContextMenu.cpp` 312–373행).
   - 새 폴더 기본 이름은 "NewFolder"다(`SContentBrowser.cpp` 5355행). 새 에셋 기본 이름은 `UFactory::GetDefaultNewAssetName`("New" + 클래스 이름)이다. 새 에셋은 임시 항목을 만들고 이름 편집이 끝나면 만든다(`ContentBrowserAssetDataSource.cpp` 4003–4043행 `OnBeginCreateAsset`).
   - 빈 폴더는 에셋 등록부 경로 캐시(`IAssetRegistry::AddPath`)가 안다.
2. **단계**:

| 단계 | 내용 | 확인 |
|---|---|---|
| ST8d4a | 색인 폴더 목록(에셋 시스템 7.1절 25 A2j)과 `EditorAssetSession::AddFolder` — 끝 | EngineTests `AssetIndex_Folders*`, EditorTests |
| ST8d4b | Asset Browser 폴더 합치기, New Folder, Add 단추·메뉴(`AssetBrowser.AddNewContextMenu`) — 끝(아래 7) | EditorTests 모델, CheckSelf·캡처 |
| ST8d4c | `AssetCreator`·새 에셋 임시 항목, New Level을 이 길로 옮김 — 끝(아래 8) | EditorTests, CheckSelf |

3. **ST8d4a — 색인 폴더**:
   - 기록은 색인이 한다(에셋 시스템 7.1절 25). `AssetIndex::Folders(mount, out)`는 Content 아래 디렉터리 전부(패키지 없는 것 포함)를 비교 키 순으로 준다.
   - `EditorAssetSession::AddFolder(StringView path)`는 논리 경로 폴더를 디스크에 만들고 색인에 기록한다(Revision이 오른다). 되돌리기 기록에는 넣지 않는다(UE 폴더 만들기도 undo가 없다).
   - 오류:
     - 경로 규칙 위반·마운트 뿌리·없는 마운트는 InvalidArgument다.
     - 같은 이름의 디렉터리·파일이 있으면 AlreadyExists다.
     - 디스크 오류는 그 오류다.
4. **ST8d4b — Asset Browser**:
   - 모델 `Rebuild`는 패키지 경로에서 나온 폴더에 색인 폴더를 더한다(같은 키는 하나). 빈 폴더 카드도 보인다.
   - Add 단추(툴바 맨 앞, 아이콘 Add·글 "Add")는 메뉴 `AssetBrowser.AddNewContextMenu`를 연다. 빈 자리 메뉴 `AssetBrowser.AreaContextMenu`는 이 메뉴를 부모로 물려받고 History 묶음을 뒤에 둔다. 묶음 순서는 다음과 같다.
     - `Folder`(머리글 "Folder" — New Folder).
     - `GetContent`(Import to '{Folder}'...).
     - `NewBasicAsset`(머리글 "Create Basic Asset" — Basic 범주 종류).
     - `NewAdvancedAsset`(머리글 "Create Advanced Asset" — 범주 하위 메뉴, Basic 밖 범주).
     - 만들 수 있는 종류가 없는 묶음은 빈다(머리글도 안 보인다 — 메뉴 등록부 규칙).
   - New Folder:
     - 지금 폴더(All이면 꺼짐) 안에 "NewFolder"(있으면 "NewFolder1"…)로 만들고, 그 카드를 고르고 이름 편집을 연다.
     - 쓸 수 있는 곳은 임포트·New Level과 같은 `/Game` 아래다(`CanImportInto`). 아니면 꺼지고 툴팁이 이유다("Cannot create new folders in {Folder}."). Add 단추도 같은 규칙으로 툴팁만 바뀐다(단추는 늘 켜짐 — 메뉴 안 항목이 꺼진다).
     - 폴더 카드 문맥 메뉴 Folder 묶음에도 New Folder(그 폴더 안)가 있다.
   - 문구: `AssetBrowser.Add` "Add", `AssetBrowser.AddToolTip` "Create new content in {Folder}...", `AssetBrowser.AddCannotWrite` "Cannot write to path {Folder}...", `AssetBrowser.Menu.NewFolder` "New Folder", `AssetBrowser.Menu.NewFolderToolTip` "Create a new folder in {Folder}.", `AssetBrowser.Menu.NewFolderCannot` "Cannot create new folders in {Folder}.", 묶음 머리글 `AssetBrowser.Menu.FolderHeading` "Folder"·`AssetBrowser.Menu.CreateBasicHeading` "Create Basic Asset"·`AssetBrowser.Menu.CreateAdvancedHeading` "Create Advanced Asset".
5. **ST8d4c — 새 에셋**:
   - `AssetKindDesc::create`(`AssetCreator = Delegate<Result<AssetId>(const AssetCreateArgs&)>`, `AssetCreateArgs { StringView path; TypeId type; }` — 확정된 논리 경로)가 있는 종류만 Add 메뉴에 보인다. 실패 알림은 만드는 쪽이 한다.
   - 고르면 지금 폴더에 임시 항목("New<도구 이름>" — 비었으면 뒤에 번호)을 넣고 이름 편집을 연다. Enter면 그 경로로 `create`를 부르고, 만든 에셋을 고르고 보이게 한다. Escape·초점 잃음이면 임시 항목을 버린다. 만들기가 실패하면 임시 항목을 버린다.
   - 셸 `ShellLevels::RegisterKind`는 LevelAsset 종류에 `create`(=`EditorAssetSession::CreateLevel`, 되돌리기 기록 포함)를 단다. 폴더 메뉴의 New Level 항목과 `AssetBrowserActions::CreateLevel` 직접 경로를 지운다(Add 메뉴 Basic의 Level이 대신한다).
6. **시험**:
   - EngineTests(AssetDatabase) `AssetIndex_FoldersRecordEmptyDirectories`(빈 폴더·중첩·잘못된 이름은 빠짐), `AssetIndex_FoldersFollowRefreshPaths`(하위 트리·이동·지우기·RebuildMount·MarkRootLost), `AssetIndex_AddFolder`(디스크·기록·Revision·오류).
   - EditorTests `EditorAssetSession_AddFolder`, `AssetBrowserModel_EmptyFolders`.
   - AssetBrowser CheckSelf: Add 메뉴 묶음, New Folder → 이름 편집 → 확정, 새 레벨 임시 항목 Escape 버림·Enter 만듦·undo, Add 메뉴 캡처(`AssetBrowserAdd.ppm`).
7. **ST8d4b 구현 기록**(2026-12-12): 위 4대로 했다. 더한 것:
   - 빈 묶음 규칙은 `ui::MenuBuilder`가 맡는다. `BeginSection`의 머리글·구분선은 그 묶음의 첫 항목이 올 때 넣으므로, 채울 것이 없는 동적 묶음(NewAdvancedAsset)은 아무것도 남기지 않는다(UE ToolMenus가 빈 묶음을 빼는 결과와 같다). 시험 `UiFramework_MenuSectionsWithoutItemsLeaveNothing`.
   - Add 단추는 `ui::ActionButton`(Positive — "+ Add", 메뉴 콤보)이다. 글자를 현지화하려고 `ActionButton::Args::text`·`SetText`를 Text로 바꿨다(LZ2d6 baseline 두 줄을 허용 목록에서 뺐다). 툴팁은 지금 폴더가 바뀔 때(`SyncPath`) 맞춘다. 쓸 수 있는지는 `/Game` 아래와 세션 임포트 가능만 본다(동작 중인지는 보지 않는다 — UE와 같다).
   - 빈 자리 메뉴는 Add 메뉴를 부모로 물려받으므로 묶음 차례가 Folder·GetContent·NewBasicAsset·NewAdvancedAsset·AssetHistory다. 앞 `AssetCreate` 묶음은 없앴다. New Level은 ST8d4c까지 NewBasicAsset 묶음에 있다.
   - New Folder는 `AssetBrowserActions::CreateFolder`(동작 종류 CreateFolder — 실패 문구 "create a folder at")다. 이름은 `DuplicateNameSequence("NewFolder")` 후보를 차례로 `AddFolder`에 넘기고 AlreadyExists면 다음 후보다. 폴더 카드 문맥 메뉴 Folder 묶음에는 New Folder·New Level(그 폴더 안)이 있다.
   - `/Game` 판정(마운트 뿌리 포함)은 `AssetBrowserGamePath.h`의 `IsAssetBrowserGamePath` 하나다(`ParseLogicalPath`는 뿌리를 받지 않는다).
   - 빈 폴더 이름 바꾸기는 기존 Rename(서비스 Move의 디렉터리 이동)이고 색인 폴더 목록은 같은 호출의 이름 바꾸기 검색이 바꾼다.
   - self-test `CheckNewFolder`: All·`/Engine` 꺼짐, `/Game` 켜짐, Add 메뉴 열림·캡처 `AssetBrowserAdd.ppm`(직접 확인), Audio 묶음을 펼친 캡처 `AssetBrowserAddAudio.ppm`, NewFolder·NewFolder1, 배치 뒤 이름 편집, 확정하면 SelfTestFolder로 바뀜.
8. **ST8d4c 구현 기록**(2026-12-12): 위 5대로 했다. 더한 것:
   - 종류 등록부는 `CanCreate(type)`(정확히 그 타입의 종류에 `create`가 있는지 — 부모 사슬은 보지 않는다, 만들 타입이 정해져야 한다)와 `Create(args)`(없으면 NotFound, 있으면 결과 그대로)를 준다. 시험 `AssetKindRegistry_CreateCallsTheCreatorOfTheKind`.
   - 셸 레벨 종류의 `create`는 `EditorAssetSession::CreateLevel`을 부르고, 실패하면 Error 로그와 오류 창("The level could not be created ({Error}, {Diagnostic}).", `Levels.Error.Create`)을 띄운 뒤 실패를 돌려준다.
   - 임시 항목은 모델 항목(`AssetBrowserItem::pending`)이다. `AssetBrowserModel::AddPendingItem(folder, name, type)`이 넣고(같은 키 폴더·에셋이 있으면 AlreadyExists), 형식 개수에는 세지 않는다. 기본 이름은 "New" + 형식 칸 도구 이름이고 `DuplicateNameSequence` 후보를 AlreadyExists가 아닐 때까지 넘긴다. 시험 `AssetBrowserModel_PendingItem`.
   - 모델을 다시 만들면(색인 Revision 등) 보기가 임시 항목을 같은 폴더·이름으로 다시 넣는다(키는 비교 키 해시라 같다). 이름 편집이 끊겼으면 다시 열고, 다른 폴더로 가서 보기에 없으면 버린다(Info 로그).
   - 이름 짓는 중엔 Add 메뉴가 꺼지고, 임시 항목에는 문맥 메뉴 조작·두 번 누르기·끌기가 없다.
   - Enter만 만들고, 초점 잃음·Escape는 버린다(위 5 — UE는 초점 잃음도 확정한다). 목록 배치 중 Enter는 이름 바꾸기와 같이 배치 끝으로 미룬다. 배치 중 초점 잃음은 행 회수가 초점을 뺏은 것이라 버리지 않고 배치 끝에서 이름 편집을 다시 연다(초점 잃음을 확정으로 받으면 배치가 에셋을 만들어 버린다).
   - 만든 에셋은 색인 id(`AssetIndex::FindById`)로 경로를 찾아 고르고 보이게 한다.
   - 폴더 카드 메뉴의 New Level, `AssetBrowserActions::CreateLevel`·동작 종류 CreateLevel·실패 문구, 시험 `AssetBrowserActions_CreateLevel`을 지웠다. 대신 `AssetBrowserActions_CreateFolder`(NewFolder·NewFolder1, 되돌리기 기록 없음, `/Engine` 실패)를 더했다.
   - self-test `CheckNewAsset`(앞 `CheckNewLevel` 대체): `/Engine` 꺼짐·`/Game` 켜짐, 임시 항목 고름·이름 편집, Escape면 아무것도 안 생김, Enter면 SelfTestLevel이 생기고 골라짐·되돌리기 하나, undo로 사라짐.
9. **범주 안 하위 메뉴**(AU10h5b2, AudioSystem 3.60c.4절): 한 범주에 종류가 많으면 `AssetKindDesc::createMenu`로 한 겹 더 묶는다(UE `FAssetCategoryPath`의 하위 범주). 같은 문구(같은 Loc 키)끼리 한 하위 메뉴가 되고 바로 보이는 종류 뒤에 온다. 다른 모듈도 같은 키를 쓰면 함께 모인다. Basic 묶음은 보지 않는다. 시험 `AssetBrowser_CreateMenuGroupsKinds`.
10. **다른 모듈이 시작하는 이름 짓기**(MaterialEditor 15.5절 15 — UE `IContentBrowserSingleton::CreateNewAsset`): 고른 에셋에서 새 에셋을 만드는 메뉴(Create Material Instance)도 5와 같이 임시 항목에서 이름을 짓는다. `ShellAssetBrowsing::BeginCreate(AssetInlineCreateArgs)`가 주 브라우저를 앞에 내고, 그 폴더로 가서(검색과 형식 필터를 푼다) 받은 이름(차 있으면 뒤에 번호)으로 임시 항목을 넣는다. Enter면 받은 `create`를 부른다. 비었으면 종류의 만드는 함수다. `/Engine`은 InvalidArgument, 이미 이름을 짓는 중이거나 에셋 작업이 도는 중이면 Busy다. 시험은 `ShellAssetBrowsing_*`와 self-test `CheckNewAsset`이다.
    - **토큰(STD451, 개정 29, 개정 30에서 구현).** 부르는 쪽의 람다는 등록 객체나 등록이 가진 것을 잡는다. 사람이 이름을 짓거나 에셋을 고르는 사이에 등록이 풀리면 부를 객체가 없다. 그래서 `ShellAssetBrowsing::BeginCreate`와 `OpenAssetPicker`는 `Result<AssetBrowsingToken>`을 돌려주고, 부르는 쪽은 답을 받을 때까지 토큰을 멤버로 쥔다. 토큰을 놓으면 받은 함수를 그 자리에서 없앤다.
        - `AssetBrowsingToken`은 이동만 되는 공개 타입이다. `Reset()`과 소멸자가 놓고, `IsActive()`는 아직 답을 기다리는지다. 새 토큰을 대입하면 앞의 것을 놓는다. `ShellAssetBrowsing`을 가리키지 않으므로 셸보다 늦게 사라져도 된다.
        - **결과를 버리면 요청이 바로 취소된다.** `AssetInlineCreateArgs`와 `AssetPickerDialogArgs`의 예는 `(void)`로 버리고 있으므로 멤버에 두는 예로 고친다.
        - 셸은 받은 함수를 공유 상태에 두고 브라우저와 대화상자에는 셸의 람다만 넘긴다. **상태는 셸의 람다가 강하게, 토큰은 약하게 쥔다.** 이름 짓기를 Esc로 그만두면 브라우저가 람다를 부르지 않고 버리는데, 그때 받은 함수도 사라지고 `IsActive()`가 거짓이 된다.
        - provider의 `BeginCreate`는 그대로 `Result<void>`다. `create`가 비었으면 감싸지 않고 빈 채 넘기며, 이때 토큰은 처음부터 `IsActive()`가 거짓이다.
        - 답은 한 번이다. 셸의 람다는 상태에서 함수를 꺼낸 뒤 부른다. 고르기는 어느 쪽 답이든 `onChosen`과 `onCancelled`를 함께 비운다. 받은 함수 안에서 새 요청을 시작하고 같은 멤버에 토큰을 대입해도 부르던 함수가 사라지지 않는다(스켈레톤 고르기 다음의 이름 짓기가 그렇다).
        - **등록의 `Release()`는 다른 것보다 먼저 토큰을 놓는다.** 등록은 소멸자가 아니라 `Release()`로 끝나고 멤버는 그 뒤에도 남는다.
        - 토큰을 놓아도 임시 항목이나 대화상자는 닫지 않는다. 그 뒤에 답하면 아무것도 만들지 않고 Warning을 남기며, `create`의 답은 `ErrorCode::Cancelled`다. 임시 항목은 다른 실패와 같이 목록에서 빠진다. 기능이 사라진 뒤이므로 사용자 알림은 띄우지 않는다.
        - 실패하면 토큰이 없고 받은 함수는 돌아오기 전에 부서진다. 부르는 쪽의 앞 토큰은 그대로다(Busy로 거절된 두 번째 요청이 첫 요청을 지우지 않는다).
        - 부르는 곳: `MaterialInstanceRegistration`·`InputEditorRegistration`은 멤버로 쥔다. `ShellLevels`(레벨 열기)도 멤버로 쥐며, 고르는 중인지는 따로 두던 플래그 대신 토큰의 `IsActive()`로 안다. 오디오의 임펄스 응답 만들기는 그 기능이 트렁크에 온 뒤 같게 한다.
        - `EditorAnimation`은 등록 셋이 `SharedPtr<AssetBrowsingToken>`을 갖고 `SkeletonAssetCreateServices`가 그것을 약하게 가리킨다. 서비스는 열린 메뉴의 명령에 복사되므로 참조로 두면 등록보다 오래 남을 수 있다. 자리가 없으면 요청을 시작하지 않는다. 서비스가 커져 `Delegate`의 안쪽 크기(48 byte)를 넘는 람다는 공유 객체 하나로 묶는다.
        - `OpenPathDialog`는 바꾸지 않는다. 부르는 곳은 요소의 약한 참조를 잡거나 셸 자신의 객체(`ShellToolBarAdd`, `ShellLevels`)다. 예외가 둘이다. `MeshBatchCommands`는 모듈이 끝날 때 부서지는 자신을 그대로 잡으므로 약한 참조로 바꿨다(모듈이 `SharedPtr`로 쥔다. 명령 객체가 사라진 뒤의 답은 아무것도 하지 않는다. 모듈보다 물음이 먼저 닫혀야 하는 것은 그대로다). `StaticMeshConversion`은 자기 상태를 강하게 쥐지만 그 안의 에셋 세션은 셸의 것이라 그대로 둔다.
        - 구현: 공유 상태는 비공개 `AssetBrowsingRequest`(`Shell/AssetBrowsingRequest.h`)다. 답과 취소를 한 번만 전하고, 끝난 요청의 답에 Warning을 남기는 일도 여기서 한다.
        - 시험: `ShellAssetBrowsing_*`(답 한 번, 놓은 뒤의 답, 실패한 요청, 두 번째 요청이 Busy일 때 앞 토큰), 부르는 쪽마다 등록을 놓은 뒤의 답(`MaterialInstance_ReleaseEndsTheNaming`, `InputEditorRegistrationTests`, `EditorAnimation_BlendReleaseEndsTheNaming`, `AnimationCompositionRegistrationTests`, `AnimationGraphCreateTests`), `MeshBatchCommandsTests`의 늦은 답.
        - 시험: 토큰을 놓은 뒤의 답은 함수를 부르지 않는다. 놓는 순간 람다가 잡은 객체가 부서진다. 이름 짓기를 버리면 `IsActive()`가 거짓이다. 함수 안에서 새 토큰을 대입해도 끝까지 돈다. Busy 뒤에도 첫 요청이 산다. 빈 `create`는 종류의 만드는 함수로 간다. 고르기의 `onChosen`·`onCancelled`도 같다. 등록마다 `Release()` 뒤의 답이 아무것도 만들지 않는다.
11. **타입은 같고 처음 내용이 다른 에셋**(MaterialEditor 15.6절 — UE는 클래스마다 `UFactory`를 둔다): 머티리얼 레이어와 레이어 혼합은 머티리얼 함수와 타입이 같다. 종류의 `create`는 하나뿐이므로 `AssetKindRegistry::RegisterCreation(AssetCreationDesc)`으로 만드는 방법을 더한다. 이름, 처음 이름, 아이콘, 범주, 만드는 함수를 준다. 메뉴에는 종류와 나란히 보이고, 고르면 5와 같이 임시 항목에서 이름을 짓는다. 토큰을 놓으면 빠진다.
    - `createSection`(종류와 만드는 방법 모두)은 범주 메뉴 안의 머리글이다(UE `FAssetCategoryPath`의 section). 같은 글끼리 한 머리글 아래에 모이고, 머리글이 없는 것이 먼저 온다.
    - **이름을 짓기 전에 묻기**(개정 28, 애니메이션 블렌드 10.2절 — UE `UFactory::ConfigureProperties`): 스켈레톤처럼 먼저 골라야 만들 수 있는 에셋은 `create` 대신 `begin`을 준다. 둘 가운데 하나만 준다. 메뉴를 누르면 Asset Browser는 임시 항목을 넣지 않고 지금 폴더의 경로와 자기 요소, 셸 연결(`ShellAssetBrowsing`)을 넘겨 `begin`을 부른다. 받은 쪽은 창을 띄우고, 고르면 10의 `ShellAssetBrowsing::BeginCreate`로 이름 짓기를 시작한다. 고르지 않고 닫으면 아무것도 생기지 않는다.
    - 시험 `AssetKindRegistry_*`·`AssetBrowser_CreateMenu*`. self-test는 레이어를 이 방법으로 만들어 연다.
12. **레벨에 놓기**(ST9c4, 42.10절 2): `AssetKindDesc::placement`(`AssetPlacement { TypeId actor; StringView rootField; bool isActorField; }`)가 있는 종류는 Asset Browser에서 레벨 viewport로 끌어 놓을 수 있다(UE `UActorFactory`). 만들 Actor 타입과, 그 루트 컴포넌트에서 에셋 참조를 쓸 필드다. `isActorField`가 참이면 루트 컴포넌트가 아니라 Actor 자신의 필드다(예: `FoliageVolume`의 `spawner`). 하나만 있으면 등록이 InvalidArgument다. 파생 타입은 가장 가까운 종류의 것을 쓴다(`AssetKindRegistry::Placement`).
13. **셸 종류의 기본값 만들기**(PhysicsModule PH15f): 셸 종류 테이블(`ShellAssetKindRow`)의 `create`가 참이면 새 에셋 메뉴에 나오고 기본값 객체를 만든다. 만들기는 에셋 세션의 `CreateAsset`이다(이름 짓기와 실행 취소는 다른 종류와 같다). 실패하면 로그와 알림을 남긴다. 지금은 Physical Material과 Physical Material Mask다. 다른 줄은 기본값만으로 쓸 수 있는지 그 기능이 정한 뒤에 켠다.
14. **묶음만 하는 종류**([RenderTargetTexture 8.1절](../RenderTargetTexture/05-Editor.ko.md)): `AssetKindDesc::isAbstract`인 종류는 그 타입 그대로인 에셋이 없다. 파생 종류의 문맥 메뉴가 이 종류의 것을 물려받고, 파생 종류를 섞어 고르면 이 종류의 메뉴가 열린다. Filters 메뉴에는 보이지 않는다. 시험 `RenderTargetKinds_RegisterAndRollBack`, `RenderTargetKinds_NewAssetSizes`.
15. **만들기 메뉴의 차례와 종류**(개정 32, UE `NewAssetContextMenu`·`AssetDefinition` 대조): 범주 하위 메뉴는 이름 차례(`AssetCategoryAt`)이고 만들 것이 없는 범주는 숨긴다. 한 범주 안은 묶지 않은 것, 하위 메뉴, 머리글 묶음이고, 묶음은 이름 차례, 그 안은 보이는 이름 차례다(`ListCreateItems`, 화면 언어의 순서). 범주 `AI`·`Data`·`World`·`FX`를 더했다. 커브 넷은 Data, Terrain Grass Type은 Foliage로 옮겼다. 13의 기본값 만들기에 Material Aggregate, Material Parameter Collection, Subsurface·Specular·Toon Profile, Runtime Virtual Texture, Touch Controls, Terrain Grass Type을 켰고, World Layer, HLOD Layer, Input Icon Set, Rich Text Style Sheet, Ability Input Map, Ability Kit을 테이블에 더했다. 기본값이 쿠킹을 통과하는지는 빌드 뒤 확인한다. 남은 것: Terrain Layer Info와 Blackboard(처음 내용 필요), Color Curve Atlas, Ability Definition과 Pose Retarget(먼저 고르기), 커브 에셋(커브 창 연결). 하위 객체가 내용인 종류(Behavior Tree, Environment Query, Smart Object, State Tree, Tag Effect Table)는 그 객체를 만드는 화면이 생긴 뒤에 켠다.
16. **처음 내용과 먼저 고르기**(개정 33, UE 5.8.4 대조):
    - **새 에셋의 타입 hook**: `EditorAssetSession::CreateAsset`이 init 다음, 저장 전에 `RebuildSource`(까닭 New)와 `NormalizeSettings`를 부른다. 명령줄 `asset-new`와 같은 차례라, 처음 내용이 필요한 타입은 hook 하나로 두 길을 모두 채운다. Color Curve Atlas는 팩토리 너비를, Blackboard는 `SelfActor` key를 얻는다(`RegisterBlackboardAssetHooks`, Ai 모듈, UE `UpdatePersistentKeys`). hook이 실패하면 파일이 생기지 않는다.
    - **클래스 먼저 고르기**: `ShellAssetBrowsing::OpenClassPicker`가 `ClassPickerDialog`를 열고 답을 `AssetBrowsingToken`으로 한 번 준다(10과 같은 수명). 셸 테이블의 줄에 `classPick`(필드 이름, 창 제목, 처음 이름)이 있으면 그 필드의 기반 클래스에서 고른 뒤 이름을 짓고, 만든 객체의 필드에 고른 클래스를 쓴다. Ability Definition이 쓴다(UE `UGameplayAbilitiesBlueprintFactory`).
    - **더한 종류**: Color Curve Atlas(Data), Blackboard(AI), Ability Definition(Gameplay), Pose Retarget(Animation). Pose Retarget은 UE `UIKRetargeter`처럼 묻지 않고 만들며 rig 둘은 에셋 창에서 고른다. 고르기 전의 쿠킹은 `MissingRig` 오류다. Terrain Layer Info는 셸 테이블에서 빼고 TerrainEditor가 등록한다. layer 이름은 지은 에셋 이름이고 내용은 `TerrainLayerInfoAssets::CreateAt`이 채운다.
    - **머리글**(UE `ECategoryMenuType::Section`): Data "Curve", Material "Profiles", Texture "Virtual Texture"와 "Texture Graph", Input "Input Actions"·"Haptics"·"Touchscreen", Physics "Physical Material", UI "Font", World "World", AI "NPC", Gameplay와 Misc "Other". Haptics는 하위 메뉴에서 머리글로 바꾼다. 여러 모듈이 함께 쓰는 머리글은 `asset_create_sections`에 하나만 둔다.
    - **Basic에도 두는 종류**(UE): Material, Material Instance, Animation Graph. Level은 World에도 둔다.
    - **아직 켜지 않는 종류**: Physics Asset은 스킨 메시에서 몸을 만드는 기능이 없어 먼저 그것을 구현한다(UE `FPhysicsAssetUtils::CreateFromSkeletalMesh`). 커브 셋은 커브 에셋 창, 하위 객체가 내용인 종류는 안쪽 객체를 만드는 칸이 생긴 뒤에 켠다. Curve Table은 CSV·JSON 가져오기로, Prefab은 레벨의 선택을 저장해 만든다.
    - **시험**: `ShellAssetKinds_CreatableRows`, `ShellAssetKinds_ClassPickNamesAndWritesTheClass`, `ShellAssetBrowsing_ClassPickerAnswersOnce`, `ShellAssetBrowsing_ClassPickerRejectsMissingParts`, `EditorAssetSession_CreateAssetRunsTypeHooks`, `BlackboardAssetHooks_NewBoardGetsSelfKey`, `TerrainPaintLayers_KindNamesLayerAfterAsset`, `CreatedAssets_DefaultsCookWithProductProcessors`(Pose Retarget을 뺀 기본값 종류를 제품 처리기로 쿠킹한다).

### 33.13 ST8d5 세부(에셋 선택기·Inspector 에셋 칸 메뉴·Open Level, 개정 10)

1. **확인한 사실**(UE 5.8):
   - `FAssetPickerConfig`(`IContentBrowserSingleton.h`): `SelectionMode` 기본 Multi, `InitialAssetViewType` 기본 Tile, `bAllowNullSelection` 기본 거짓, `Filter.ClassPaths`·`bRecursiveClasses`(파생 포함), `OnShouldFilterAsset`(더 거르기), `OnAssetSelected`·`OnAssetDoubleClicked`·`OnAssetEnterPressed`, `InitialAssetSelection`, `bFocusSearchBoxWhenOpened`, `bAllowDragging`.
   - 속성 칸 메뉴(`SPropertyMenuAssetPicker.cpp` 41–230행):
     - 묶음 "Create New Asset"(만들 수 있는 공장이 있을 때), "Current Asset"(Edit — 값이 있을 때, Copy·Paste — 복사 허용일 때, Clear — 지우기 허용일 때), "Browse".
     - Browse는 선택기를 `SBox` 300×300(`PropertyEditorAssetConstants::ContentBrowserWindowSize`)에 담는다. 보기는 List(메타데이터로 바꿈), 빈 고름 거짓, 검색 상자 초점, 끌기 거짓이다.
     - 고르면(`OnAssetSelected`) 값을 쓰고 메뉴를 닫는다.
   - File › Open Level...(`GlobalEditorCommonCommands.cpp` 65행 — "Loads an existing level", Ctrl+O)은 `FOpenAssetDialogConfig`(제목 "Open Level", World 클래스, 한 개 고르기) 대화상자다(`FileHelpers.cpp` 2940행). 대화상자 단추는 "Open"·"Cancel"(`SAssetDialog.cpp` 152·417행), 기본 크기 1152×648(경로 트리 포함, `ContentBrowserSingleton.cpp` 804행)이다.
2. **단계**:

| 단계 | 내용 | 확인 |
|---|---|---|
| ST8d5a | `AssetPickerConfig`(EditorFramework)·`AssetPicker`(AssetBrowser), 행 host 분리 — 끝(아래 7) | EditorTests `AssetPicker_*` |
| ST8d5b | 셸 선택기 공장·대화상자(`ShellAssetBrowsing`), File › Open Level...(Ctrl+O) — 끝(아래 8) | EditorTests, self-test 캡처 |
| ST8d5c | Inspector 에셋 칸 메뉴(Current Asset·Browse), `FieldHandle::AcceptsAsset` — 끝(아래 9) | Inspector 시험, self-test 캡처 |

3. **ST8d5a — 선택기**:
   - 설정은 EditorFramework public `Shell/AssetPickerConfig.h`다(Inspector가 AssetBrowser를 모르고 셸 공장으로 받으므로 설정 형은 공용 층에 둔다). 내용:
     - `Span<const TypeId> types` — 허용 타입(부모 사슬로 맞춤 — 파생 포함). 비면 모든 형식이다.
     - `AssetPickerFilter filter`(`Delegate<bool(AssetId)>`) — 더 거르기(거짓이면 뺀다, 비면 안 거름).
     - `AssetPickerSelectionMode selection = Multi`(Single·Multi), `AssetPickerViewMode view = Tile`(Tile·List).
     - `AssetId initialSelection`. 빈 고름 항목(UE `bAllowNullSelection`, 기본 거짓)은 쓰는 곳이 없어 후속이다(Inspector는 Clear가 지운다).
     - `bool focusSearch = true`.
     - `bool allowDragging = false`, `AssetPickerRefresh* refresh = nullptr` — 밖으로 끌기와 다시 거르기(애니메이션 블렌드 10.2절).
     - `AssetPickerCallback onSelected`·`onConfirmed`(`Delegate<void(Span<const AssetId>)>` — 고름이 바뀜·두 번 누르기/Enter).
   - `AssetPicker`(AssetBrowser private `Picker/AssetPicker.h`)는 Element다. 다른 모듈은 셸 공장(ST8d5b)으로만 만든다. 자기 `AssetBrowserModel`을 쥐고 색인 Revision이 바뀌면 다시 만든다(고름 유지).
     - 모양: [검색 상자] / [타일·목록] / [항목 수 줄]. 검색은 Asset Browser와 같은 이름 부분 일치다. 마운트는 전부(`/Engine` 포함 — 엔진 기본 에셋을 고를 수 있게, UE는 설정이 켤 때만)다. 폴더 카드는 없다.
     - 행은 Asset Browser 행(`AssetBrowserAssetRow`)을 그대로 쓴다. 그러려고 행이 보던 본체를 `AssetBrowserRowHost` 인터페이스로 뺀다(셰이퍼·모델·형식 글·목록·열 머리·이름 확인/확정·끌어 놓기). 선택기 host는 이름 편집·끌어 놓기를 하지 않는다.
     - 모델 질의 `AssetBrowserQuery`에 `Span<const uint32> typeCells`(비면 안 거름)를 더한다. 선택기가 다시 만들 때 허용 타입에 맞는 형식 칸을 구한다(`TypeRegistry` 부모 사슬).
     - 오류: 세션 없음 NotReady, 할당 실패. 다시 만들기 실패는 Warning과 빈 목록이다.
   - 시험: EditorTests `AssetPicker_FiltersByTypeChain`(파생 포함·filter delegate·맞는 칸 없음), `AssetPicker_SelectsAndConfirms`(Single·Multi, onSelected·onConfirmed), `AssetPicker_SearchAndInitialSelection`(검색, 처음 고름).
4. **ST8d5b — 셸 연결·Open Level**:
   - `ShellAssetBrowsing::SetPickerFactory(AssetPickerFactory, ModuleLease) → Result<AssetPickerFactoryToken>`(놓으면 공장이 빠진다, 두 번은 AlreadyExists), `MakeAssetPicker(const AssetPickerConfig&) → Result<SharedPtr<ui::Element>>`(공장 없으면 NotFound). AssetBrowser 모듈 Startup이 건다.
   - `ShellAssetBrowsing::OpenAssetPicker(const ui::Element& owner, AssetPickerDialogArgs&&)`: `ui::CustomDialog`에 선택기와 단추 "Open"(Confirm, 고름이 있을 때만 켬)·"Cancel"을 담은 모달 창이다. 크기 800×560(경로 트리가 없어 UE보다 작다). 두 번 누르기·Enter는 Open이다. 결과 `onChosen(Span<const AssetId>)`(취소면 빈 span은 부르지 않고 `onCancelled`).
   - File › Open Level...(셸 `ShellLevels`, 명령 Strata.Levels.OpenLevel, Ctrl+O, 툴팁 "Loads an existing level"): LevelAsset 한 개 고르기 대화상자, 고르면 `OpenLevel`(dirty면 저장 물음 그대로)이다.
   - 문구: `AssetPicker.Open` "Open", `Levels.Menu.OpenLevel` "Open Level...", `Levels.Menu.OpenLevelToolTip` "Loads an existing level", `Levels.Dialog.OpenLevelTitle` "Open Level", 항목 수 `AssetPicker.ItemCount` "{Count} items".
   - self-test: Open Level 대화상자를 열어 캡처(`AssetPickerDialog.ppm`), 셸 레벨 하나를 골라 Open이 그 레벨을 연다.
5. **ST8d5c — Inspector 에셋 칸**:
   - 에셋 칸(AssetId·Soft·에셋 문서 객체 참조)의 검색 콤보를 메뉴 콤보로 바꾼다(글은 지금 에셋 이름, 없으면 "None", 대상마다 다르면 "Multiple Values"). 객체 참조 칸(레벨 객체)은 그대로 검색 콤보다. Use Selected·찾아가기 단추는 그대로다.
   - 메뉴 콤보는 새 `ui::ComboButton`(UiFramework `Controls/ComboButton.h` — UE SComboButton)이다: `MenuAnchor` + 콤보 모양(`ComboBoxStyle`, 테마 "ComboBox")·오른쪽 아래 화살표. `ComboBox`가 이것을 상속한다(UE SComboBox : SComboButton — 모양·화살표·`SetComboStyle`·`SetThemeComboStyle`이 기반으로 옮겨 간다, 동작 그대로). Args {content, makeMenu, onOpening, focusMenuOnOpen}.
   - 칸의 메뉴 상태는 Inspector private `InspectorAssetMenu`(Editors)다: 항목 켜짐(`CanEdit`·`CanCopy`·`CanPaste`·`CanClear`)과 동작(`Edit`·`Copy`·`Paste`·`Clear`·`Pick(AssetId)`·`MakeBrowser`)을 메뉴 밖에서 부를 수 있다(시험). 콤보는 그 상태를 쥔 `InspectorAssetCombo : ui::ComboButton`이다(`Menu()`로 꺼낸다).
   - 메뉴 묶음(UE 순서):
     - "Current Asset": Edit(값이 있고 `AssetKindRegistry::CanOpen` — 종류로 열기), Copy(`FormatAssetReference` 글을 클립보드로), Paste(클립보드를 `ParseAssetReference` → 색인 경로로 찾고 `AcceptsAsset`이면 쓴다. 못 찾거나 안 맞으면 Warning 로그와 쓰지 않음 — 켜짐은 클립보드 글이 해석될 때), Clear(NoClear면 없음).
     - "Browse": 셸 선택기(`MakeAssetPicker` — List, 300×300, Single, 빈 고름 거짓, 처음 고름 = 지금 값, filter = `FieldHandle::AcceptsAsset`). 누르면 값을 쓰고 메뉴를 닫는다. 공장이 없으면 묶음이 빈다(Warning 한 번).
     - "Create New Asset"은 없다(UE는 저장 대화상자로 경로를 고른다 — 저장 대화상자 뒤 후속).
   - `FieldHandle::AcceptsAsset(AssetId) → Result<bool>`: `AssetChoices`와 같은 조건(대표 타입·Soft 기대 형식·AllowedTypes·ExcludedTypes·MustImplement)을 에셋 하나에 본다(상한 없음). 색인에 없거나 id가 겹친 에셋은 거짓이다.
   - `FieldHandle::AssetReference(String& out)`: 지금 값 에셋의 참조 글(`FormatAssetReference(도구 이름, 경로)` — 도구 이름은 형 schema `toolName`, 없으면 `name`). 값이 다르거나 비었거나 색인에 없으면 NotFound.
   - `FieldHandle::ParseAsset(StringView text) → Result<AssetId>`: `ParseAssetReference` → `ParseLogicalPath` → 색인 `FindByPath` → `AcceptsAsset`. 글 오류 InvalidArgument, 없음 NotFound, 안 맞음 TypeMismatch.
   - `FieldHandle::CanEditAsset()`·`EditAsset()`: 값 에셋(객체 참조는 그 패키지 에셋)을 종류 등록부로 연다(`AssetKindRegistry::Open`). 종류 등록부가 없으면 NotReady.
   - `FieldHandle::MakeAssetPicker(AssetPickerConfig&&)`: 문맥 browsing의 `MakeAssetPicker`(없으면 NotReady).
   - Inspector 에셋 문맥 `InspectorAssetContext`에 `AssetKindRegistry* kinds`(Edit)를 더한다.
   - 문구: `Inspector.Asset.CurrentAsset` "Current Asset", `Edit` "Edit"·"Edit this asset", `Copy` "Copy"·"Copies the asset to the clipboard", `Paste` "Paste"·"Pastes an asset from the clipboard to this field", `Clear` "Clear"·"Clears the asset set on this field", `Browse` "Browse".
   - 시험: Inspector `InspectorAssetRef_*`에 메뉴 묶음(값 있음·없음·NoClear), Paste 두 형식(`Tool'path'`·경로만), 허용 밖 Paste 거절, `AcceptsAsset`. self-test 메뉴 캡처(`InspectorAssetMenu.ppm`).
6. **한계**: 선택기에 형식 칩·Filters 메뉴·보기 전환 단추·경로 트리가 없다(허용 타입이 거르고 처음 보기는 설정). Create New Asset은 저장 대화상자 뒤다.
7. **ST8d5a 구현 기록**(2026-12-12): 위 3대로 했다. 더한 것:
   - `AssetPicker`는 AssetBrowser private이다(공개하면 AssetBrowser가 UiCore·EditorFramework를 공개 의존해야 한다 — 쓰는 쪽은 셸 공장 하나로 받는다). 설정 형만 EditorFramework public(`AssetPickerConfig`·`AssetPickerSelectionMode`·`AssetPickerViewMode`)이다.
   - 행 host `AssetBrowserRowHost`(Views)를 `AssetBrowserView`와 `AssetPicker`가 구현한다. 열 머리가 없는 host(선택기 목록)면 행이 [아이콘 + 이름 | 형식(폭 35%)]으로 스스로 나눈다(UE SAssetListItem). 타일·목록 칸 수치는 `AssetBrowserViewMetrics.h`, 바닥줄 문구는 `AssetBrowserTexts.h`로 옮겨 같이 쓴다(같은 Loc 키).
   - 모델 질의 `AssetBrowserQuery`에 `typeCells`(허용 형식 칸 — OR)와 `flat`(검색 없이도 폴더 아래 에셋 전부, 폴더 카드 없음)을 더했다. 허용 타입이 있는데 맞는 칸이 없으면 선택기가 빈 목록으로 둔다(빈 `typeCells`는 "거르지 않음"이라 그대로 넘기지 않는다).
   - 허용 타입 맞춤은 형식 칸 타입에서 `TypeRegistry::Acquire(...).Schema().baseType`으로 64단계까지 올라간다(종류 등록부 `Find`와 같은 방식). 등록부가 없으면 정확히 같은 타입만이다.
   - 에셋 id는 목록 키 → 모델 경로 → 색인 `FindByPath`다(임시 항목·색인에 없는 항목은 빠진다). 더 거르기는 이 id로 부른다.
   - 고름 알림은 사람 고름만이다(처음 고름·다시 모으기의 코드 고름은 알리지 않는다). Enter는 선택기 `OnKeyEvent`가 받는다(검색 상자·목록에서 올라온 것).
   - 색인 Revision이 바뀌면 배치 때·검색 때 다시 만든다(보이는 고름 유지).
8. **ST8d5b 구현 기록**(2026-12-12): 위 4대로 했다. 바꾼 것·더한 것:
   - 공장 등록은 `ShellAssetBrowsing::SetPickerFactory`가 아니라 셸 확장 등록부 `ShellExtensions::RegisterAssetPicker(AssetPickerExtension{make, lease}) → Result<ShellExtensionToken>`다(에셋 세부 공장 `RegisterAssetDetails`와 같은 자리 — 모듈 수명 토큰을 한 가지로 쓴다). 빈 공장 InvalidArgument, 두 번 AlreadyExists, 공장이 null element를 주면 Error 로그와 InvalidArgument다. 공장 인자 `AssetPickerArgs`(allocator·세션·형식 등록부·종류 등록부·셰이퍼·lease)는 셸이 `ShellAssetBrowsing::SetPickerSource`로 한 번 주고, lease는 등록부가 등록한 모듈의 것으로 채운다. 선택기는 lease를 쥐어(`AssetPicker::KeepModule`) 살아 있는 동안 AssetBrowser 모듈을 내리지 않는다.
   - `ShellAssetBrowsing::MakeAssetPicker(AssetPickerConfig&&)`(config는 옮긴다 — 콜백을 담는다), `CanMakeAssetPicker()`(재료와 공장이 다 있음). 대화상자 크기는 `AssetPickerDialogSize`(800×560) 상수다. 결과 콜백은 `AssetPickerDialogArgs{title, config, onChosen, onCancelled}`이고, 대화상자가 config의 `onSelected`·`onConfirmed`를 자기 것으로 덮는다(쓰는 쪽은 결과 콜백만 쓴다). 처음 고름이 있으면 Open이 처음부터 켜진다.
   - 초점: 선택기 `FocusDelegate`가 `focusSearch`면 검색 칸, 아니면 목록이다. 대화상자는 연 뒤 선택기에 초점을 준다(Escape는 검색 칸에서 대화상자까지 올라가 Cancel이다).
   - 명령은 Strata.Levels 셋이 아니라 기존 창 단위 셋 Strata.MainFrame의 `MainFrameOpenLevelCommand`(번호 5, Save Current Level과 같은 셋 — 레벨 명령이 한 셋에 있다)다. 문구 키도 셋을 따라 `Shell.Commands.OpenLevel` "Open Level..."·`Shell.Commands.OpenLevelToolTip` "Loads an existing level"이다. File 메뉴 레벨 묶음에 Save 앞 `OpenLevel` 명령 항목이다. 켜짐은 대화상자가 닫혀 있고 창·선택기가 있을 때다. `ShellLevels::OpenLevelDialog`가 열고 `IsChoosingLevel`이 상태다.
   - 항목 수 바닥줄은 새 키 `AssetPicker.ItemCount` 대신 Asset Browser 바닥줄 문구(`AssetBrowser.Footer`·`AssetBrowser.FooterSelected`)를 그대로 쓴다(33.13절 7).
   - self-test는 열기·캡처(`OpenLevel.ppm`)·두 번 열기 AlreadyExists·Escape 취소(레벨이 열리지 않음)다. 골라 열기는 뒤 검사("시작 때 레벨 없음")의 상태를 바꾸므로 self-test에서 빼고, 고름 → `OpenLevel`은 같은 `OpenLevel` 경로(종류 여는 쪽)를 ST9a5 self-test가 본다.
   - 시험: EditorTests `ShellExtensions_AssetPickerFactory`(없음 NotFound·빈 공장·두 번·null element·토큰 놓기, 재료 없는 `ShellAssetBrowsing` NotFound).
9. **ST8d5c 구현 기록**(2026-12-12): 위 5대로 했다. 바꾼 것·더한 것:
   - `FieldHandle::MakeAssetPicker(AssetPickerConfig&&)` 대신 `FieldHandle::AssetBrowsing() → ShellAssetBrowsing*`(문맥에 없으면 null)다. Inspector는 EditorFramework를 private으로만 의존해 공개 헤더가 `AssetPickerConfig`를 담을 수 없다(전방 선언만 된다). 선택기 설정은 Inspector private `InspectorAssetMenu::MakeBrowser`가 만든다.
   - `FieldHandle::AssetDisplayName(AssetId, String& out)`를 더했다(색인 에셋 이름 — 콤보 글). 값이 색인에 없으면 콤보 글은 "Missing Asset"(`Inspector.Asset.Missing`)이고, 빈 값 글은 `Inspector.Asset.None` "None"이다.
   - 칸은 [`InspectorAssetCombo` | Use Selected | 찾아가기]이고 AssetId·Soft 칸과 에셋 문서 객체 참조 칸이 같은 함수(`AssetValueEditor.cpp`)로 만든다. 값이 바뀌면 콤보 글과 찾아가기 켜짐만 고친다.
   - Copy·Paste는 `ui::Platform`의 클립보드 함수를 쓴다(없으면 꺼짐). Paste 켜짐은 클립보드 글을 `ParseAsset`이 받을 때다. 실패는 Warning 로그와 값 그대로다.
   - 아이콘: Edit는 새 `Common/Edit.svg`(연필), Copy·Clear는 공용 Copy·Delete, Paste는 `Common/Paste`다. 선택기는 `InspectorAssetBrowserSize`(300×300) SizeBox 안이고 열 때 검색 칸에 초점이다(`focusMenuOnOpen`).
   - Edit의 종류 등록부는 `InspectorAssetContext::kinds`로 오고, 에셋 창 Inspector에도 오도록 `AssetDetailsArgs`에 `kinds`를 더했다(`ShellAssetWindows`가 Attach 때 받아 넘긴다).
   - 테마 이름 인자 `SetThemeComboStyle`은 `ComboButton`으로 옮겨 현지화 허용 목록 항목도 옮겼다. 새 공개 문자열 인자(`AssetDisplayName`·`AssetReference`의 out, `ParseAsset`의 text)는 허용 목록에 이유와 함께 올렸다.
   - self-test 캡처는 `InspectorAssetMenu.ppm` 대신 `AssetFieldMenu.ppm`이다: 에셋 창(M_DefaultSurface) 속성 표를 "Asset"으로 거르고 펼쳐 첫 에셋 칸 메뉴를 연다(Current Asset·Browse 구역이 그려졌는지 본 뒤 닫는다). 레벨 Inspector에는 에셋 칸이 있는 기본 액터가 없다.
   - 시험: EngineTests `UiFramework_ComboButtonOpensItsMenuWithComboLook`, EditorTests `InspectorAssetRef_Menu`(AcceptsAsset·참조 글·ParseAsset 경우·Copy/Clear/Paste·종류 등록부 Edit·가짜 공장 선택기), 기존 `InspectorAssetRef_*`·`InspectorAssetObject_*`는 메뉴 콤보로 고쳤다.
10. **끌어 놓기**(개정 20 — 2026-12-23): Asset Browser에서 끌어 온 에셋을 Inspector 에셋 칸에 놓는다.
   - 끌기 연산은 EditorFramework 공개 `DragDrop/AssetDragOperation`이다(22.5절 ST8a5c 1 — SoundGraph 편집기와 같이 쓴다). 칸은 경로가 아니라 끄는 항목의 에셋 id로 판정한다. id가 없는 항목(폴더)은 세지 않는다.
   - 에셋 하나를 끌 때만 받는다(UE와 같다 — `SAssetDropTarget`은 여럿이면 모른 척한다). 함께 끈 폴더는 세지 않는다. 칸이 받는 형이면 놓을 곳 테두리를, 아니면 거부 테두리를 보인다(`EditorDropHint`). 거부한 놓기는 값을 바꾸지 않는다. 읽기 전용 칸은 받지 않는다.
   - 놓기는 Transaction 하나다. AssetId·Soft·에셋 객체 참조·struct 에셋 칸이 모두 같다.
11. **struct 에셋 칸**(개정 20): 에셋 id와 형 이름을 담은 struct(`MaterialAssetReference` 등)를 에셋 칸 하나로 보인다.
   - 공개 `Inspector/InspectorAssetReferenceCell.h`의 `MakeAssetReferenceCell`이 칸을 만들고, 두 멤버를 Transaction 하나로 쓴다. 에셋을 지우면 형 이름도 None이다.
   - `InspectorValueEditors::RegisterStruct`에 선택 인자 `InspectorStructCellOptions`를 더했다: `showMembers`(거짓이면 펼칠 멤버 행이 없다)와 `valueWidth`(비우면 struct 기본 폭)다.
   - 시험: `InspectorAssetRef_Drop`, `InspectorAssetRef_StructCell`, `MaterialReferenceCell_*`.

### 33.14 ST8d6 세부(Reference Viewer, 개정 14)

1. **확인한 사실**(UE 5.8, `Plugins/Editor/AssetManagerEditor/Source/AssetManagerEditor/`):
   - 명령은 `FAssetManagerEditorCommands::ViewReferences` "Reference Viewer..."·"Launches the reference viewer showing the selected assets' references", Shift+Alt+R(`Private/AssetManagerEditorCommands.cpp` 23행)이다. Content Browser 에셋 메뉴에 이 명령 항목을 더한다(`AssetManagerEditorModule.cpp` 1289행 `CreateAssetContextMenu` — 같은 묶음에 Size Map...). 고른 에셋 전부가 뿌리다(`OpenReferenceViewerUI(PackageNames)`).
   - 기본값(`Config/BaseEditorPerProjectUserSettings.ini` 989–1008행 `ReferenceViewerSettings`): 참조자·의존 표시 켬, 깊이 각 1, 폭 20, Soft·Hard·EditorOnly 켬, Management 끔.
   - 노드 두 번 누르기는 그 노드로 다시 가운데 두기(`SReferenceViewer::OnNodeDoubleClicked` 845행 — Re-Center), 넘친 노드("+N")를 두 번 누르면 그 부모의 폭을 늘려 펼친다(`ExpandNode`). 노드 메뉴에 Edit...(Ctrl+E)·Re-Center Graph·경로 복사가 있다(`AssetManagerEditorCommands.cpp` 29·77·74행).
   - 거르기는 토글 명령 "Show Hard References"·"Show Soft References"·"Show EditorOnly References"·"Show Management References"다.
2. **단계**:

| 단계 | 내용 | 확인 |
|---|---|---|
| ST8d6a | 모델 `ReferenceViewerModel`(AssetBrowser private `ReferenceViewer/`) | EditorTests `ReferenceViewerModel_*` |
| ST8d6b | 패널 `ReferenceViewerPanel`, 열기 연결(`ShellExtensions::RegisterReferenceViewer`·`ShellAssetBrowsing::ShowReferences`), 명령·항목 메뉴 Reference Viewer... | EditorTests, AssetBrowser CheckSelf, self-test 캡처 |

3. **ST8d6a — 모델**(UI 없는 색인 읽기, 시험 대상):
   - 쪽 둘(`ReferenceViewerSide::Referencers`·`Dependencies`)이 같은 뿌리를 가진다. 뿌리는 고른 에셋들이다(UE처럼 여럿 — 고른 순서, 겹친 id는 한 번).
   - 마디(node)는 뿌리·에셋·Missing·More다. 키는 마디 번호 + 1이다(같은 에셋이 여러 자리에 나와도 키가 다르다 — 트리 키는 유일). 다시 만들기 전까지 같다.
   - 마디의 이음(edge) 목록은 마디를 만들 때 한 번 읽는다(펼침 화살표에 개수가 필요하다). 자식 마디는 펼칠 때 만든다(`Expand(key)` — 깊이 1이면 뿌리만 펼친 채 시작).
     - 의존: `AssetIndex::Dependencies(id, kinds)`의 저장 순서, 같은 대상은 한 이음으로 합치고 종류 bit를 모은다. 자기 자신은 뺀다. 색인에 없는 대상은 Missing 마디다(자식 없음).
     - 참조자: `AssetIndex::Referencers(id, kinds)`의 경로 키 순이다. 이음 종류는 참조자의 의존 목록에서 이 id를 가리키는 항목들의 종류다.
   - 폭: 마디마다 처음 20개(`ReferenceViewerBreadthStep`)만 자식으로 두고 남으면 끝에 More 마디("{Count} more")다. `ShowMore(moreKey)`가 그 부모의 폭을 20 늘린다(UE 넘친 노드 두 번 누르기와 같다).
   - 거르기: 종류 bit 묶음, 기본 Hard·Soft·EditorOnly(UE 기본값 — Build·ImportOwner는 UE Management처럼 끔). `SetKinds`는 다시 만든다.
   - 다시 만들기(`Rebuild`): 거르기·뿌리 바꿈·색인 Revision 바뀜. 펼친 마디는 뿌리부터의 에셋 id 사슬로 기억했다가 같은 사슬을 다시 펼친다(폭도 같은 사슬로 지킨다). 사라진 사슬은 버린다.
   - 행 정보 `ReferenceViewerRow`: 마디 종류, 에셋 id, 색인 항목(없으면 null), 이음 종류 bit, More 남은 수.
   - 오류: 할당 실패는 그 오류이고 모델은 비운다(반쯤 만든 트리를 보이지 않는다).
4. **ST8d6b — 패널과 열기**:
   - 패널 `ReferenceViewerPanel`(id "ReferenceViewer", 표시 이름 "Reference Viewer", AssetBrowser 모듈 등록, 처음엔 닫힘 — UE 기본 배치에 자리가 없어 열면 새 창 1000×600, 20.12절 STD167)이다.
     - 윗줄: 뿌리 이름(여럿이면 "{Count} assets"), 오른쪽에 "Filters" 메뉴 콤보(`ui::ComboButton` — 체크 항목 "Show Hard References"·"Show Soft References"·"Show Editor Only References"·"Show Build References"·"Show Import Owner References").
     - 본문: 왼쪽 "Referencers"·오른쪽 "Dependencies" 머리글 + `ui::TreeView`, 가운데 나눔(UE 그래프의 왼쪽 참조자·오른쪽 의존 배치와 같은 방향).
     - 행: [아이콘(종류 등록부 아이콘·색) | 이름 | 이음 종류 글("Hard"·"Soft"·"Editor Only"·"Build"·"Import Owner" — 여럿이면 ", ")]. Missing 행은 경고색 "Missing: {Id}", More 행은 흐린 "{Count} more"다. 뿌리 행은 종류 글 없음.
     - 뿌리가 없으면 가운데 안내 "Select assets and choose Reference Viewer..."다.
     - 두 번 누르기: 에셋 행은 그 에셋을 뿌리로(Re-Center), More 행은 폭 늘리기. Enter: 에셋 행은 종류로 열기(`AssetKindRegistry::Open`), More 행은 폭 늘리기.
     - 행 메뉴(오른쪽 누름): "Edit..."(종류로 열기 — 열 수 있을 때), "Browse to Asset"(`ShellAssetBrowsing::ShowAsset`), "Make Root"(뿌리로).
     - 배치 때 색인 Revision이 바뀌었으면 모델을 다시 만든다.
   - 열기 연결: `ShellExtensions::RegisterReferenceViewer(ReferenceViewerExtension{show, lease}) → Result<ShellExtensionToken>`(하나 — 두 번 AlreadyExists, 빈 함수 InvalidArgument), `ShellExtensions::ShowReferences(Span<const AssetId>)`(없으면 NotFound). `ShellAssetBrowsing::ShowReferences(Span<const AssetId>)`가 그것을 부른다(셸 확장 등록부는 `SetPickerSource`로 받은 것). AssetBrowser 모듈의 show는 패널을 열고(`OpenPanel`) 살아 있는 패널에 뿌리를 준다. 빈 목록은 InvalidArgument다.
   - 명령: AssetBrowser 명령 셋 "Strata.AssetBrowser"(범주 "Asset Browser", AssetBrowser 모듈이 등록)의 `AssetBrowserReferenceViewerCommand` "Reference Viewer..."·"Launches the reference viewer showing the selected assets' references", Shift+Alt+R. Asset Browser 보기가 이 셋 목록을 하나 더 쥔다(키는 Generic 다음에 본다). 켜짐은 에셋을 하나 이상 골랐고 열기 연결이 있을 때다.
   - 항목 메뉴: Explore 묶음 Copy Reference 뒤 "Reference Viewer..."(단축키 표시 Shift+Alt+R).
   - 문구: `ReferenceViewer.Panel.Name` "Reference Viewer", `ReferenceViewer.Referencers` "Referencers", `ReferenceViewer.Dependencies` "Dependencies", `ReferenceViewer.Filters` "Filters", `ReferenceViewer.ShowHard`·`ShowSoft`·`ShowEditorOnly`·`ShowBuild`·`ShowImportOwner`, `ReferenceViewer.Kind.Hard`·`Soft`·`EditorOnly`·`Build`·`ImportOwner`, `ReferenceViewer.Missing` "Missing: {Id}", `ReferenceViewer.More` "{Count} more", `ReferenceViewer.RootCount` "{Count} assets", `ReferenceViewer.Empty`, `ReferenceViewer.Menu.Edit` "Edit...", `ReferenceViewer.Menu.BrowseToAsset` "Browse to Asset", `ReferenceViewer.Menu.MakeRoot` "Make Root"(툴팁 `ReferenceViewer.Menu.MakeRoot.ToolTip` "Shows the referencers and dependencies of this asset instead"), `ReferenceViewer.Kind.Join` "{Left}, {Right}"(이음 종류 글 잇기 — 번역에서 구분자를 바꿀 수 있게), `AssetBrowser.Commands.ReferenceViewer`(+ToolTip), `AssetBrowser.Commands.Category` "Asset Browser".
5. **시험**:
   - `ReferenceViewerModel_*`(SessionScene 원본 Base·Derived·Hero·Villain·Leaf — Hero가 Base·Derived를, Villain이 Hero를 참조): 뿌리 Hero의 의존 둘·참조자 하나, 펼치기(Villain의 참조자 없음, Base의 참조자 Hero), 폭 1로 낮춘 모델의 More 행과 ShowMore, 종류 끄기(Hard 끔 → 의존 빔), Missing 행(대상 패키지 지운 뒤 다시 만들기), 펼침 사슬 유지, 여러 뿌리·겹친 id.
   - `ShellExtensions_ReferenceViewer`: 등록·AlreadyExists·InvalidArgument·없음 NotFound·토큰 놓기.
   - AssetBrowser CheckSelf: 항목 메뉴에 Reference Viewer... 항목, 명령 단축키 Shift+Alt+R.
   - Strata self-test: 엔진 머티리얼(`M_DefaultSurface`)을 `ShowReferences`로 열어 패널이 열리고 뿌리 행이 그려졌는지 보고 `ReferenceViewer.ppm`에 쓴다.
6. **한계**: 그래프 보기·경로 찾기·깊이 숫자 설정·거르기 저장(UE는 설정 저장)·검색은 없다. 트리라 같은 에셋이 여러 줄에 나온다(UE 그래프는 한 노드 — Show Duplicates 켬과 같다).
7. **ST8d6b 구현 기록 — 패널과 열기 연결**(개정 15):
   - 파일은 AssetBrowser private `ReferenceViewer/`의 `ReferenceViewerPanel`·`ReferenceViewerTreeSource`(쪽마다 하나 — 모델에 위임하는 `TableRowSource`)·`ReferenceViewerTreeRow`(펼침 화살표·아이콘·이름·종류 글, 높이 22)·`ReferenceViewerRowLook`·`ReferenceViewerTexts`다.
   - 트리 펼침은 모델이 기준이다. 모델을 다시 만들면 키가 바뀌므로 배치 때(`IsStale`) 다시 만든 뒤 두 트리를 접고 `ExpandedKeys`를 다시 펼친다(그동안 펼침 알림은 무시). 트리 펼침이 모델 `Expand`에 실패하면 트리를 되돌린다.
   - 고름은 한 쪽만 남는다(다른 쪽 트리를 누르면 먼저 쪽 고름을 지운다). Enter는 마지막에 고른 쪽 행을 연다.
   - 오른쪽 누름은 그 행을 고르고 행 메뉴를 연다(More 행은 메뉴 없음). Edit 아이콘은 `Common/Edit`(33.13절 9와 같다).
   - AssetBrowser 모듈 show는 받은 뿌리를 모듈이 기억하고(패널이 아직 없을 때 — 만들 때 넘긴다) `OpenPanel` 뒤 살아 있는 패널(WeakPtr)에 준다. 패널은 처음엔 닫힘(`openOnRegister=false`)이고 배치가 없어 새 창으로 열린다.
   - self-test는 패널 selfCheck(셸이 열고 닫는다)가 빈 안내 → `ShowReferences({M_DefaultSurface})` → 뿌리·펼침·의존 트리의 뿌리 행 이름 → `ReferenceViewer.ppm` → Filters 메뉴 열고 닫기 → 행 메뉴 만들기를 본다.
8. **ST8d6b 구현 기록 — 명령과 항목 메뉴**(개정 16):
   - 문구·기본 chord는 AssetBrowser private `AssetBrowserCommands.h`다(모듈이 정의, 보기가 메뉴 글에 쓴다). 툴팁 키는 `AssetBrowser.Commands.ReferenceViewerToolTip`이다(셸 `Shell.Commands.*ToolTip`과 같은 꼴).
   - 모듈은 패널·열기 연결 다음에 셋을 올린다(패널 내용은 열 때 지으므로 보기가 범위 목록을 만들 때 이미 있다 — 사용자 단축키 파일은 모든 기능 모듈 셋 뒤에 켜진다).
   - 보기는 셋 목록을 따로 쥐고(`BuildBrowserCommands` — 셋이 없으면 Warning 뒤 목록 없이) 키는 Generic 목록 다음에 본다. 메뉴 단축키 표시(`ShortcutOf`)는 정의가 있는 목록에서 읽는다.
   - 셸 self-test 명령 검사는 "셸 셋 셋만"에서 "셸 셋 셋이 먼저(기능 모듈 셋은 뒤)"로 바뀌었다.
   - AssetBrowser CheckSelf(종류 검사)는 종류 메뉴의 Reference Viewer... 줄, 단축키 Shift+Alt+R, 열기 연결이 있을 때 켜짐, 폴더 카드만 고르면 꺼짐을 보고 항목 메뉴를 `AssetBrowserItemMenu.ppm`에 찍는다(표시는 공용 chord 글 순서 "Alt+Shift+R" — UE 표시 순서와 같다).

### 33.15 에셋 창 닫기 물음(MXR13, 개정 19)

메시 편집기는 빌드 설정을 모았다가 "Apply Changes"로 적용한다(MeshEditor 9장). 모은 값은 문서를 dirty로 만들지 않으므로 Save Content 물음(33.10절 10)에 나오지 않는다. 창을 닫거나 에디터를 끝내면 조용히 사라진다. 그래서 창 내용이 닫기 전에 물을 수 있게 한다(UE `FStaticMeshEditor::OnRequestClose`).

1. **내용의 연결점.** `AssetEditorContent`에 둘을 더한다. 둘 다 비거나 둘 다 있어야 한다(하나만 있으면 창 열기가 InvalidArgument).

   | 멤버 | 뜻 |
   |---|---|
   | `Delegate<bool()> hasUnapplied` | 적용하지 않은 값이 있나. 아무것도 바꾸지 않는다. |
   | `Delegate<Result<void>(AssetEditorCloseReply&&)> confirmClose` | 물음을 연다. `AssetEditorCloseReply`는 `Delegate<void(bool)>`다. |

   - `confirmClose`가 성공하면 내용은 답이 정해졌을 때 reply를 **한 번** 부른다. 참은 "닫아도 된다"다. 물을 것이 없어졌으면 물음 없이 바로 참을 부를 수도 있다. 실패하면 reply를 부르지 않는다. host는 Warning을 남기고 닫지 않는다.
   - 내용은 창을 닫는 중인지 에디터를 끝내는 중인지 모른다. "No"는 값을 버리지 않고 참만 답한다. 창이 정말 닫히면 값도 사라지고, 뒤 물음에서 끝내기가 취소되면 값이 남는다. 값이 문서 안에 있어 실행 취소로 되살릴 수 있으면 바로 버려도 된다(머티리얼 창).
   - `release` 뒤에는 열린 물음을 닫고 reply를 부르지 않는다.
2. **창 닫기**(`ShellAssetEditors`):
   - `OnWindowClosing(window, closeRequested = true)`에서 그 창의 초점을 먼저 비운다. 치던 칸이 확정돼 `hasUnapplied`에 들어간다. `hasUnapplied`가 참이면 닫기를 취소하고 그 자리에서 `confirmClose`를 부른다. 창 집합은 입력 콜백처럼 이 자리에서도 새 모달을 열 수 있다(바로 참을 답하면 이번에 닫는다).
   - 답이 참이면 `closing`을 켠다(다음 Step에 닫힌다). 거짓이면 창이 그대로 남는다.
   - 묻지 않는 길: 이미 `closing`인 창(`RequestClose`·패키지 닫힘·등록 해제), `closeRequested`가 거짓인 셸 끝, `confirmClose`가 없는 내용이다.
   - 물음은 셸에 하나다. 다른 창 물음이나 끝내기 사슬이 열려 있으면 Info를 남기고 닫기를 취소한다.
   - 주 창도 닫기 요청을 받은 상태면(앱 전체 끝내기 — `WM_QUIT`·Mac Quit은 모든 창에 요청한다) 이 창에서 묻지 않고 닫기만 취소한다. 바로 뒤 주 창 guard의 사슬이 묻는다. 여기서 먼저 물으면 끝내기가 "이미 묻는 중"으로 버려진다.
   - `UiWindowSet::Step`은 listener가 닫기를 막으면 참을 돌려준다. 그 자리에서 연 물음 창이 다음 입력을 기다리지 않고 보인다.
3. **끝내기 사슬**(`ShellExitPrompts`): 에셋 창 → 레벨 → Save Content 순서다. 에셋 창이 먼저여야 Yes로 적용한 값이 Save Content 목록에 나온다.
   - `SetAssetEditors(ShellAssetEditors*)`로 단다(host가 사슬보다 나중에 생긴다). host가 먼저 부서지므로 그 앞에 null로 뗀다.
   - `RequestExit()`는 `ShellAssetEditors::HasUnapplied()`도 본다. 이 함수는 연결점이 있는 창마다 초점을 비운 뒤 본다. 치던 값이 확정돼 문서가 dirty가 될 수 있으므로 레벨·패키지의 dirty 검사보다 먼저 부른다.
   - `ShellAssetEditors::ConfirmClose(next)`: 물을 창을 연 순서로 하나씩 앞으로 가져와(`ShowAndActivate`) 묻는다. 한 사슬에서 같은 창은 한 번만 묻는다. 모두 참이면 `next`를 부른다. 하나라도 거짓이거나 묻지 못하면 멈춘다.
   - 기다리던 창이 다른 까닭으로 없어지면(패키지 닫힘·등록 해제) 사슬을 멈춘다. 끝내려면 다시 닫기를 누른다.
   - 사슬이 끝나 확인 표지가 켜진 뒤 주 창이 닫힐 때는 `closeRequested`가 거짓이라 다시 묻지 않는다.
4. **저장만 묻는 길.** `ShellExitPrompts::ConfirmSave(next)`는 레벨 → Save Content만 거친다. `ConfirmDiscard(next)`는 에셋 창 물음 뒤 `ConfirmSave`를 부른다.
   - 창을 닫지 않는 `ShellFolderSaving::ConfirmSaveDirty`(36장 36.3절 23)는 `ConfirmSave`를 쓴다. 나가기·프로젝트 바꾸기·다시 띄우기는 `ConfirmDiscard`다.
   - 사슬이 이미 열려 있나는 세 물음 모두로 본다(에셋 창·레벨·Save Content).
5. **저장 물음.** `AssetEditorContent::confirmSave`는 이 창의 Save 전에 묻는다. 다른 둘과 따로 줄 수 있다. 답과 실패의 규칙은 `confirmClose`와 같다.
   - `ShellAssetEditors::Save`가 부르고, 참이면 저장한다. 물을 것이 없으면 내용이 바로 참을 답한다.
   - 묻지 못하면 저장하지 않고 Error 로그와 알림을 남긴다. 닫기 물음이나 다른 저장 물음이 열려 있으면 Info를 남기고 무시한다. 창이 닫힌 뒤 온 답은 버린다.
   - Save All과 Save Content는 묻지 않는다. 여러 에셋을 저장하는 중에 창마다 물으면 저장이 중간에 멈춘다.
6. **공개 상태(self-test·시험):** `ShellAssetEditors::IsPrompting()`(물음을 연 때부터 답까지, 사슬이면 끝까지 참).
7. **시험**(EditorTests, 가짜 창 공장·가짜 내용):
   - 창 닫기: 물을 것 없음 → 바로 닫힘, 있음 → 닫히지 않고 한 번 물음, 바로 참 → 닫힘, 나중에 참 → 닫힘, 거짓 → 남고 다시 닫으면 다시 물음, `confirmClose` 실패 → Warning과 남음, 연결점 하나만 → 열기 InvalidArgument.
   - 치던 칸: 초점 비우기로 확정된 값이 `hasUnapplied`에 들어간다.
   - 묻지 않는 길: `RequestClose`, 패키지 닫힘, 등록 해제, Detach.
   - 사슬: 창 둘을 차례로 물음, 둘째 거짓 → `next` 없음, 두 번째 요청은 첫 창부터 다시 물음, 기다리던 창이 없어짐 → 멈춤과 다음 요청 가능, 열린 동안 온 요청은 무시, 적용으로 dirty가 된 패키지가 Save Content 행에 나옴, `ConfirmSave`는 에셋 창을 묻지 않음, dirty 없이 적용하지 않은 값만 있어도 끝내기가 물음, 치던 칸의 확정으로 dirty가 된 문서를 그 끝내기에서 물음, 앱 전체 끝내기는 사슬이 물음(`ShellExitPrompts_*`). self-test는 메시 창으로 에셋 창 물음 → Save Content와 창 닫기 요청을 본다(MeshEditor 9.11절 — 그때 열린 레벨은 없다).
8. **UE와 다른 점:** UE `UAssetEditorSubsystem::CloseAllAssetEditors`(`AssetEditorSubsystem.cpp` 466행)는 편집기마다 물으며 바로 닫고, 하나가 거절해도 나머지를 계속 닫는다. Rocks는 모두 물은 뒤에 닫으므로 취소하면 창이 모두 남는다.
