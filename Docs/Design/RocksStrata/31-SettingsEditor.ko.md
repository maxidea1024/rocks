## 31. 설정 화면(ST5g 상세 설계)

ST5g(09장)의 기준이다. 28장 STD106이 막아 두었던 설정 화면은 선행이 모두 풀렸다(Inspector ST6 끝, Strata 설정 문맥 ST7e1). 이 장은 UE Editor Preferences·Project Settings에 대응하는 두 패널을 정한다. 자동 저장 복구 화면은 따로 장을 연다(STD134). 상태: 개정 25(2026-12-23 — 쓰기와 지우기가 섞인 편집이 실행 취소 기록을 지우던 것, 세부 10). 개정 24(2026-12-23 — 세부 17 다른 화면의 절 편집 `EditSection`). 개정 23(2026-12-19 — 아래 층 값으로 돌아온 필드는 층에서 지움, STD132·세부 3·31.6, Strata STD238). 개정 22(2026-12-17 — 세부 16 공개 프로젝트 설정 쓰기, 41.6절 3). 개정 21(2026-12-16 — 절 이름·설명은 타입 메타데이터 Text, 섹션 이름 낱말 나눔 없앰, 세부 1 — Localization LZ5a3c). 개정 20(2026-12-14 — 노출 필드 없는 설정 struct는 절을 만들지 않음, 세부 1). 개정 19(2026-12-12 — ST5g 교차 검증 반영: 파일 없는 프로젝트 Reset, 버린 편집의 대리 값, 쓰기 비교 실패·자기 쓰기 Sync의 바깥 변경, 주석 있는 섹션 접기, 재시작 알림 모듈 수명, 기본 범주 Loc, Inspector 사용자 층 없음 — 세부 3·4·7·10·14 c3, 31.6절). 개정 18(2026-12-11 — ST5g1–ST5g4 구현).

### 31.1 확인한 사실

- UE 5.8(로컬 클론 `C:\github\UnrealEngine`, 경로는 `Engine/Source/` 아래):
  - **절 모델.** 설정은 컨테이너(Editor·Project) → 범주 → 절(section) 세 단계다.
    - 절 interface는 `ISettingsSection`(`Developer/Settings/Public/ISettingsSection.h` 27–170행)이다. `CanEdit`·`CanResetDefaults`·`CanSaveDefaults`·`CanExport`·`CanImport`, `Save`·`SaveDefaults`·`ResetDefaults`·`Export`·`Import`, `GetSettingsObject`·`GetCustomWidget`·`GetStatus`를 가진다.
  - **자동 등록 규칙**(`Runtime/DeveloperSettings/Private/Engine/DeveloperSettings.cpp` 18–87행).
    - 컨테이너는 config 이름이 `EditorSettings`·`EditorPerProjectUserSettings`면 Editor, 그 밖은 Project다.
    - 범주는 따로 정하지 않으면 config 이름으로 정한다. Engine·Input은 Engine, Editor 계열은 General 또는 Editor, Game은 Game이다.
    - 절 이름은 클래스 이름, 표시 글자는 클래스 표시 이름, 설명은 클래스 툴팁이다.
  - **화면**(`Developer/SettingsEditor/Private/Widgets/SSettingsEditor.cpp`).
    - 96–118행: 디테일 보기 하나를 쓴다. 검색은 켜고, 이름 영역은 숨긴다. Show Only Modified·Differing 같은 보기 선택은 끈다.
    - 296–312행: 왼쪽 사이드바에 범주 트리 `SSettingsEditorCategoryTree`가 있다.
    - 위쪽 줄에는 검색 상자와 Import All·Export All 단추가 있다.
    - 540–590행: 5.8은 컨테이너의 모든 절 객체를 한 보기에 넣고 고른 절만 커스터마이즈로 걸러 보인다.
  - **저장은 바꿀 때마다 바로 한다**(같은 파일 366–470행 `NotifyPostChange`·`HandleSettingsPropertyChanged`).
    - Interactive(끌기 중) 변경은 건너뛴다.
    - 확정 변경마다 다음을 한다. 파일을 checkout하거나 쓰기 가능하게 만든다. `DefaultConfig` 클래스면 그 속성 하나만 `UpdateSinglePropertyInConfigFile`로 쓴다. 그 밖은 절의 `Save()`를 부른다.
    - 속성 메타 `ConfigRestartRequired`면 재시작 알림을 띄운다.
  - **재시작 알림**(`Developer/SettingsEditor/Private/SettingsEditorModule.cpp` 41–70행)은 "Restart required to apply new settings" 알림이다. 단추는 Restart Now·Restart Later다.
  - **절 머리**(`SSettingsSectionHeader.cpp` 138–173행)에는 단추 Set as Default·Import...·Export...·Reset to Defaults가 있다.
    - 48행: 파일 경로 알림에는 "Navigate to file" 링크가 붙는다.
    - 394–470행: Set as Default는 확인을 묻고 기본 설정 파일을 고친다.
  - 편집 기록: 디테일 보기는 CDO 편집을 transaction에 넣는다. `HandleObjectTransacted`(같은 파일 183행 구독)는 undo 뒤 다시 저장한다.
- Rocks 코드(`feature/rocks-strata` 2026-12-11):
  - **설정 struct.** `ROCKS_STRUCT(Settings(Branch=…, Section=…))`이 설정 struct를 정한다. 모듈이 `RegisterSettings` hook에서 `ConfigContext::RegisterSettings<T>()`로 등록한다.
    - 엔진의 예: `PhysicsSettings`·`CollisionSettings`·`NavigationSettings`·`CinematicCameraSettings`·`TraceSettings`·`DeviceProfileSettings`.
    - `PhysicsSettings`는 이미 `Edit`·`Category` 메타를 가진다. `CollisionSettings`는 메타가 없다.
    - branch `Editor`의 설정 struct는 아직 없다.
  - **등록된 설정 타입을 나열하는 API가 없다.** `ConfigContext.h`에는 `FindSettings(TypeId)`와 `Get<T>()`만 있다.
  - **값을 쓰는 길.**
    - `AddLayerText`·`AddAssignment`·`ReplaceLayerText`·`Unset(layer, tag)`는 큐에 넣고 `Sync`가 적용한다.
    - 사용자 층에는 `SetUserValue`(UserConfig 필드만)와 `SaveUserConfig`(`Config/UserConfig.h` — 아래 층과 다른 값만, 원자 교체)가 있다.
    - 프로젝트 층 파일(`<Project>/Config/<Branch>.json5`)을 쓰는 API는 없다.
    - 한 필드의 값을 층에서 지우는 API도 없다. `Unset`은 (층, 태그) 입력 전체를 뺀다.
  - **출처 조회.** `GetSources(branch, section, path, out)`는 필드 경로의 출처 스택을 약한 것부터 준다.
  - **재시작 대기.** `GetPendingRestarts`는 `RestartRequired`·`StartupOnly` 값의 대기를 준다(ConfigSystem 8절).
  - **Strata는 Sync를 부르지 않는다.** `HostSettings`는 ST7e1부터 있지만 셸 루프에 sync 지점이 없다. 파일 hot reload(`ConfigFileReloader`)도 켜지 않았다.
  - **사용자 층 경로는 프로젝트 이름에 묶인다.** `UserConfigDirectory`는 `<userDataDir>/<projectName>/Config`이다. 프로젝트 없이 띄운 Strata는 projectName이 비어 `Unsupported`다.
  - **Inspector는 객체 대상만 받는다.** `InspectorTargets`(`Inspector/InspectorTargets.h`)는 편집 문서 + 명령 + 객체 handle이다.
    - `FlattenStruct`는 struct 필드만 펼친다(`InspectorBuilder.cpp` 598–650행 `CollectEntry`).
    - InstancedStruct 필드는 머리 행 아래 자식으로 보인다(ST6b3c).
  - **재시작 기반은 있다.** `ShellRelaunch`(ST7c2)가 같은 인자로 Strata를 다시 띄운다.
  - Inspector 사용자 설정(`InspectorUserSettings` — 배율 잠금)과 보기 기억은 모듈 수명이다. 파일 저장은 "설정 단계"로 미뤘다(29.7절).
  - **형식 등록부(ST5g3 조사).**
    - Transaction 부분 기록 decode는 기록부 Registry의 형식 등록부에서 struct 형식을 찾는다(`ObjectSerialization/Private/PartialRecord.cpp` 296행 `transaction_.Registry().Types().AcquireValueType`). 대리 객체 Registry의 등록부에 설정 struct가 없으면 struct 멤버 undo가 NotFound다.
    - `HostSettings`의 형식 등록부는 private이고 설정 모듈 closure만 담는다(`RegisterSettingsModuleTypes`). 셸 `PanelContext::types`는 에셋 형식 세션이라 설정 모듈이 closure에 없을 수 있다.
    - 시작한 모듈의 형식을 자기 등록부에 붙이는 표준 길은 `ModuleLoader::AttachTypeRegistrar` + `ModuleTypeRegistrations`다(Engine·AssetTypeSession·WorldBench가 쓴다).
    - 설정 값의 Name은 문맥 Registry pool의 것이다(`ConfigContext::Names`). `ExportJson`은 대상 Registry pool과 다른 names 옵션을 거부한다.
  - **셸 재료.** `EditorShellArgs`에는 `modules`(ModuleLoader)·`settings`(ConfigContext)가 있다. `PanelContext`에는 둘 다 없다.
  - **Core 빈 곳.** `SettingsTypeInfo`에 설정 지정자 표(`SettingsSchema` — UserConfig·RestartRequired)가 없다. 문맥의 프로젝트 폴더를 읽는 API가 없다. `UserConfigDirectory`는 export되지 않았다(모듈 경계 밖에서 링크할 수 없다).

### 31.2 결정

| 결정 | 내용 | 버린 안 | 상태 |
|---|---|---|---|
| STD128 | **두 패널, 컨테이너 규칙은 branch로.** 패널 Editor Preferences와 Project Settings를 둔다(UE 두 탭). branch `Editor`의 설정 struct는 Editor Preferences, 그 밖은 Project Settings다(UE `GetContainerName`이 config 이름으로 고르는 것과 같다). 범주 기본은 branch 이름이다: Engine·Input·Render·Physics 계열 → Engine, Game → Game, Editor → General. 절 글자는 struct 타입 표시 이름(EditorMetadata), 설명은 타입 툴팁이다. 편집기 모듈은 `SettingsSectionDesc`로 범주·표시 글자를 덮어쓸 수 있다(UE `ISettingsModule::RegisterSettings`) | 런타임 `Settings(...)` 지정자에 범주·표시 글자 더하기(Runtime 메타에 편집기 글자가 섞인다) | 확정(권장안) |
| STD129 | **대리 객체로 Inspector를 그대로 쓴다.** 설정 문서 `SettingsDocument`(EditDocument)가 자기 ObjectRegistry에 절마다 대리 객체 `SettingsSectionObject` 하나를 둔다. 그 객체의 필드 `value`(InstancedStruct, `Edit`·`FlattenStruct`)가 설정 struct 값 사본을 담는다. Inspector는 `FlattenStruct`를 InstancedStruct 필드까지 넓힌다(멤버가 자기 범주에 보인다 — UE에서 CDO를 디테일 보기에 넣는 것에 대응) | Inspector에 struct 값 대상(UE `SetStructureData`) 더하기 — 읽기·쓰기·Transaction 경로를 둘로 나눈다 | 확정(권장안) |
| STD130 | **확정 변경마다 바로 쓰고 저장한다**(UE와 같다). 설정 문서가 Transaction 단계 기록을 받으면 다음을 한다. 바뀐 대리 객체마다 맨 위 필드 단위로 지금 config 값과 비교한다. 다른 필드만 대상 층에 쓴다. 이어 `Sync`하고 파일을 저장한다. 끌기 중(열린 끌기)은 쓰지 않는다(UE Interactive와 같다). undo·redo도 같은 길을 지난다(UE `HandleObjectTransacted`) | 패널에 Save 단추 두기(UE에 없다) | 확정(권장안) |
| STD131 | **대상 층.** Editor Preferences는 사용자 층이다(`<UserData>/<Project>/Config/<Branch>.json` — UE `EditorPerProjectUserSettings`). `UserConfig`가 아닌 필드는 읽기 전용이다. Project Settings는 프로젝트 층 파일 `<Project>/Config/<Branch>.json5`다(UE `DefaultConfig` 파일). 이 파일은 사람이 고치는 JSON5이므로 바꾸는 필드의 값 글자만 바꾸고 주석·나머지 글자는 그대로 둔다(STD133). 프로젝트 없이 띄운 Strata는 두 패널 모두 읽기 전용이다. 절 머리에 "Open a project to change settings"를 보인다 | 프로젝트 없을 때 `<UserData>/RocksStrata/Config`에 쓰기(이름이 "RocksStrata"인 프로젝트와 겹친다) | 확정(권장안) |
| STD132 | **필드 되돌리기는 층에서 지우기다.** 절 머리 Reset to Defaults와 행별 되돌리기는 그 필드를 대상 층에서 지운다. 그러면 아래 층 값이 드러난다(UE는 ini에서 키를 지운다). 코어에 `ConfigContext::ClearPath(layer, target)`를 더한다(그 층 모든 입력에서 그 경로를 빼는 큐 연산). 행의 "다름"은 그 필드가 대상 층에 값을 가지는지로 정한다(`GetSources`의 출처 가운데 대상 층이 있음 — 더 강한 층에 가려져도 다름이다, 세부 4). Inspector 기본값 화살표는 이 판정을 원본 hook으로 받는다 | 대리 객체 class 기본값과 비교(설정에는 맞지 않다 — 아래 층 값이 기본이다) | 확정(권장안) |
| STD133 | **JSON5 부분 고치기는 Core 공용이다.** `Core/Text`에 `Json5Edit`를 둔다. 경로의 멤버 값 바꾸기·넣기·빼기를 하고, 나머지 byte(주석·공백·순서)는 그대로 둔다. 값 글자는 canonical JSON으로 쓴다. 고친 결과를 다시 읽어 검사한 뒤 원자 교체한다 | 파일 전체를 canonical JSON으로 다시 쓰기(주석이 사라진다 — JSON5 결정 위반) | 확정(권장안) |
| STD134 | **자동 저장 복구 화면은 이 장 밖이다.** AutosaveService(ST4e4)는 있지만 셸 연결(주기·복구 표 읽기·고르기 창)은 따로 장을 연다(ST5h). ST5g 다음 차례다 | 이 장에 함께 넣기(장이 500줄을 넘는다) | 확정(권장안) |
| STD135 | **Strata 셸 프레임마다 Sync.** 셸 갱신 hook이 프레임마다 `ConfigContext::Sync`를 부른다(sync 지점 — ConfigSystem 1절 "프레임 시작"). 프로젝트 `Config/`의 hot reload(`HostSettings::StartHotReload`)는 사람 실행에서 켠다. 바깥 변경이 들어오면 설정 문서가 대리 값을 새로 읽고 자기 편집 기록을 비운다(UE 패키지 다시 읽기와 같다) | 설정 화면만 Sync(다른 소비자가 바뀐 값을 못 본다) | 확정(권장안) |
| STD136 | **재시작 알림.** 쓰기 뒤 `GetPendingRestarts`가 늘었으면 알림 "Restart required to apply new settings"를 띄운다. 링크는 Restart Now(`ShellRelaunch`)와 Restart Later다(UE와 같다). 절 머리에도 대기 수를 보인다 | 행마다 표시(UE에 없다) | 확정(권장안) |
| STD138 | **대리 객체는 설정 전용 형식 등록부 위에 둔다.** 설정 세션이 `TypeRegistry` 하나를 두고 프로세스 모듈 로더에 등록기(`ModuleTypeRegistrations`)를 붙인다. 그러면 시작한 모든 모듈의 형식이 등록된다(대리 클래스와 모든 설정 struct — Engine·AssetTypeSession과 같은 길). Name pool은 config 문맥의 pool을 그대로 쓴다(사본 Name이 같은 pool이라야 비교·쓰기가 맞다). 형식을 찾지 못한 설정 struct(모듈이 시작하지 않았다)의 절은 읽기 전용이고 "Settings type is not available"을 보이며 Warning을 남긴다 | HostSettings 등록부에 대리 클래스 넣기(런타임 등록부에 편집기 형식과 모듈 lease 수명이 엉킨다), 셸 에셋 형식 등록부 쓰기(설정 모듈이 closure에 없으면 undo decode가 NotFound) | 확정(권장안) |
| STD139 | **셸 재료와 설정 세션.** `PanelContext`에 `settings`(ConfigContext)·`modules`(ModuleLoader)를 더한다(셸 인자를 그대로 넘긴다). SettingsEditor 모듈이 설정 세션(`SettingsSession`)을 둔다. 첫 설정 패널이 열 때 만들고 마지막 패널이 닫히면 버린다. 세션은 형식 등록부·설정 문서·자기 `EditDocuments`·`EditCommands`를 가진다. 편집 기록은 셸 레벨 문서와 따로다(Inspector 갤러리 ST6e2와 같다). 패널 Undo·Redo 연결은 ST5g4다 | 셸 전역 편집 기록에 넣기(설정 쓰기는 파일 저장까지 가므로 레벨 undo와 섞이면 레벨 문서 닫기·저장 규칙이 설정 파일까지 번진다) | 확정(권장안) |
| STD137 | **첫 Editor 설정은 Inspector 사용자 설정이다.** `InspectorUserSettings`를 `Settings(Branch="Editor", Section="Inspector")`로 바꾸고 필드는 `UserConfig`로 둔다. Inspector가 config에서 읽는다. 다른 편집기 사용자 설정(단위 표시·보기 기억)은 각자 단계에서 같은 길로 옮긴다 | 빈 Editor Preferences로 시작 | 확정(권장안) |

### 31.3 구조

```text
Engine/Source/Editor/SettingsEditor/          (새 Editor 모듈 — UE Developer/SettingsEditor)
  Public/SettingsEditor/
    SettingsSectionDesc.h      범주·표시 글자 덮어쓰기(편집기 모듈이 등록)
    SettingsEditorModuleApi.h  RegisterSection·Find
  Private/
    SettingsCatalog            config 타입 목록 + 덮어쓰기 → 컨테이너·범주·절 트리
    SettingsTypes              설정 전용 형식 등록부 + 모듈 로더 등록기(STD138)
    SettingsSectionObject      대리 객체(ROCKS_CLASS, value: InstancedStruct)
    SettingsDocument           EditDocument — 대리 객체 Registry·기록부, 다름 판정·되돌리기 hook
    SettingsTarget             층별 쓰기(사용자: AddLayerText+SaveUserConfig, 프로젝트: Json5Edit+원자 교체+ReplaceLayerText)
    SettingsSession            형식 등록부·문서·EditDocuments·EditCommands, 기록부 통지 → 쓰기 반영(STD130), 바깥 변경(STD135)
    SettingsView               왼쪽 범주 트리 + 절 머리 + Inspector 보기
    SettingsPanels             패널 둘 등록·Edit 메뉴 항목·self-check
Core: Config  ConfigContext::GetSettingsTypes·ClearPath, SettingsTypeInfo::schema, ConfigContext::ProjectDirectory, UserConfigDirectory export
      ObjectRuntime  TypeDisplayNameSource·TypeHelpSource(EditorDisplayText 공용화), InstancedStruct::Data
      Core/Text Json5Edit, Core `WriteFileAtomically`(AssetDatabase에서 옮김 — 사용자 설정 저장·설정 화면 프로젝트 파일·AssetDatabase가 같은 원자 쓰기를 쓴다)
Editor: Inspector  FlattenStruct InstancedStruct, 다름·되돌리기 원본 hook
        EditorFramework  PanelContext settings·modules, 프레임 Sync, hot reload 켜기
Developer: WorldTestFixtures  SettingsEditorFixture.h(Editor·Game branch 시험 설정 struct — Edit·Category 메타)
```

- 패널 이름은 `SettingsEditor.EditorPreferences`·`SettingsEditor.ProjectSettings`이다. 메뉴는 Edit › Editor Preferences...·Project Settings...다(UE 자리). 기본 배치에는 넣지 않는다.
- 왼쪽 트리는 범주 → 절이다. 범주가 하나뿐이어도 트리를 보인다(UE 5.8은 절이 하나면 사이드바를 접는다 — 차이 31.6).
- 오른쪽은 고른 절 하나다(UE 5.8은 모든 절을 한 보기에 넣고 거른다. Rocks는 대리 객체 하나만 대상으로 둔다 — 같은 화면이 된다).
- 절 머리는 세 줄이다.
  - 제목·설명.
  - 저장 위치 글("Saved to <파일 경로>")과 Show in Explorer 링크.
  - 단추 Reset to Defaults와 재시작 대기 표시. Set as Default·Import·Export는 후속이다(31.6).

### 31.4 세부

1. **목록(ST5g1).** `ConfigContext::GetSettingsTypes(Array<SettingsTypeInfo>&)`는 등록 순서로 `{TypeId, branch, section}`을 준다. 카탈로그는 이 목록에 덮어쓰기 표를 합쳐 트리를 만든다.
   - 같은 (컨테이너, 범주) 안 절 순서는 표시 이름 순(화면 언어의 순서 — Localization 5.11절 LZ13c)이다. UE category tree는 현지화된 표시 Text 순이다(`SSettingsEditorCategoryTree.cpp` 129–147행) — Rocks도 목록을 만들 때의 화면 언어(`CurrentTextContext()`)로 정렬하고, 언어를 바꾸면 다음에 만들 때 새 순서다(Localization 6.2절 LZ5a3c, 개정 21).
   - 절 이름은 타입 표시 이름 Text(`TypeDisplayName`), 설명은 타입 도움말 Text(`TypeHelp`)다(UE `GetSectionText`·`GetSectionDescription`). 표시 이름이 없는 타입은 타입 이름의 기본 표시 이름이다 — 섹션 이름 낱말 나눔은 번역할 id가 없어 없앴다(개정 21, Localization 6.2절 LZ5a3c). 형식 등록부에 없는 절만 섹션 이름 낱말 나눔을 값으로 보인다.
   - 노출(Edit·DisplayOnly) 필드가 하나도 없는 설정 struct는 절을 만들지 않는다(개정 20). 사용자 상태만 담는 struct(예: 36장 `PlacementUserSettings`의 최근 배치 목록)는 config에 등록해 저장하지만 설정 화면에는 보일 것이 없다. UE도 RecentlyPlaced 같은 per-project 사용자 상태는 설정 화면에 두지 않는다. 형식 등록부에 없는 절(available 거짓)은 필드를 알 수 없으므로 그대로 둔다(Warning·안내 글 — STD138).
2. **대리 객체.** 문서는 절을 고를 때 대리 객체를 만든다(늦게 만들기).
   - `FindSettings(type)` 값을 InstancedStruct에 복사해 넣는다. 이것은 Transaction 밖이다(문서 기준값).
   - 대리 객체는 문서가 닫힐 때 함께 버린다. 설정 패널이 모두 닫히면 문서도 닫는다.
3. **쓰기 반영(STD130).** 문서는 `TransactionListener`로 단계 기록·undo·redo 적용을 받는다.
   - 바뀐 대리 객체마다 맨 위 필드를 config 값과 비교한다(필드 정규 JSON 비교 — `WriteUserConfig`와 같은 비교).
   - 다른 필드는 `{"<Section>": {"<field>": <값>}}` 입력으로 만들어 대상 층에 쓴다.
   - 사용자 층: `AddLayerText(User, UserChangeTag, …)` → `Sync` → `SaveUserConfig`.
   - 프로젝트 층: 파일을 `Json5Edit`로 고친다 → 원자 교체 → `ReplaceLayerText(Project, "<Branch>.json5", …)` → `Sync`.
   - 쓰기나 저장에 실패하면 Fail 알림(Show Log)을 띄우고 대리 값을 config 값으로 되돌린다. 되돌리기는 기록 없이 하고 편집 기록을 비운다(조용한 대체 금지). 비교 단계 실패(값 내보내기·기준 읽기·할당)도 같다 — Error를 남기고 대리 값을 다시 읽기 대기에 두며 Fail 알림을 띄운다(개정 19).
   - undo·redo도 값 쓰기다. **확정 값이 대상 층 아래 값(`ConfigContext::ExportBelowLayer` — 대상 층보다 약한 층만 합친 값)과 같아진 필드는 쓰지 않고 대상 층에서 지운다**(개정 23 — 2026-12-19 사용자 보고 "Preferences 값을 되돌려도 되돌리기 화살표가 남는다"). 체크를 다시 끄거나 undo로 처음 값에 돌아오면 행의 다름(대상 층에 값이 있음)도 함께 사라져, 화살표가 값 비교와 맞는다(UE Inspector·Preferences 화살표는 기본값과 값을 견준다). 사용자 층은 메모리 입력과 파일 모두에서 빠지고, 프로젝트 층은 그 멤버를 파일에서 뺀다(`Json5Edit` — 주석 보존 규칙은 되돌리기와 같다). 한 확정에 쓰는 필드와 지우는 필드가 함께 있으면 쓰기 다음 지우기이고 알림도 둘이다(지우기 알림은 `cleared`). 지우기는 더 강한 층의 가림(WeakWrite) 알림을 내지 않는다 — 대상 층에 값이 남지 않으므로 가릴 것이 없다.
   - 새 입력이 더 강한 층에 가려졌으면(진단 `WeakWrite`) Warning 알림 "<field> is overridden by <층> (<출처>)"를 띄운다.
4. **되돌리기(STD132).**
   - `ClearPath(layer, target)`는 그 층의 모든 입력에서 target 경로를 빼는 큐 연산이다. 다음 Sync에 적용된다. 빈 섹션은 입력에서 지운다.
   - 사용자 층은 이어 `SaveUserConfig`가 파일에서도 뺀다. 프로젝트 층은 `Json5Edit`로 멤버를 뺀다. 파일이 없거나 공백뿐이면 뺄 것이 없어 성공이다(파일을 만들지 않는다 — 개정 19). 멤버가 빠져 빈 섹션은 섹션째 빼되, 섹션 안이나 키와 값 사이에 주석이 있으면 주석과 빈 객체를 남긴다(STD133 주석 보존 — 개정 19).
   - 절 Reset to Defaults는 확인 대화상자("Reset all settings in <절> to their defaults?") 뒤에 절의 모든 필드를 지운다. 이것은 편집 기록에 넣지 않는다(UE `ResetDefaults`도 transaction 밖이다). 그래서 문서 편집 기록을 비운다.
   - 행 되돌리기 화살표는 그 필드가 대상 층에 값을 가질 때만 보인다. 누르면 그 필드만 지운다(기록 밖, 편집 기록 비움).
5. **Inspector 변경(ST5g2).**
   - `FlattenStruct`를 InstancedStruct 필드에 허용한다. 모든 대상이 같은 형으로 차 있을 때만 담긴 멤버가 범주 자리에 선다(비었거나 대상마다 다르면 행이 없다). 펼친 멤버의 경로는 InstancedStruct 행 자식과 같은 안 경로다. 자기 마디가 없으므로 표가 지을 때 모양을 기록하고(`InspectorFlatShape`), 다시 읽기가 형 바뀜을 구조 바뀜으로 본다.
   - MetaCompiler 검사(FlattenStruct는 struct 필드만)를 InstancedStruct까지 넓힌다.
   - 원본 hook `InspectorDefaultsProvider`를 더한다(`Differs(target, path)`·`Reset(targets, path)` — `InspectorViewArgs::defaults`로 준다). 이것이 있으면 기준 객체 비교와 `ResetToDefault` 명령 대신 hook을 쓰고, 되돌리기 뒤 값을 다시 읽는다. hook 실패는 Warning이다. Show Only Modified도 같은 판정을 쓴다.
6. **읽기 전용 판정.** 행이 읽기 전용이 되는 경우는 다음과 같다.
   - 프로젝트 없음이면 패널 전체가 읽기 전용이다(문서 `IsReadOnly`).
   - Editor Preferences의 UserConfig 아닌 필드는 읽기 전용이다. 문서가 `CanEditTargets` hook으로 막고, 행 툴팁은 "Not a user setting"이다.
   - 출처 맨 위가 대상 층보다 강한 층(세션 `--set`·콘솔 등)인 필드는 쓸 수 있다. 다만 행 툴팁에 가린 층을 보인다.
7. **바깥 변경(STD135).** `OnSynced`의 바뀐 섹션이 열린 대리 객체의 섹션이면 처리가 둘로 나뉜다.
   - 자기 쓰기가 낳은 Sync면 무시한다(쓰기 중 표지).
   - 그 밖이면 대리 값을 다시 복사하고 편집 기록을 비운다.
8. **저장 위치 글.**
   - 사용자 층: `UserConfigDirectory` + `<Branch>.json`.
   - 프로젝트 층: `<Project>/Config/<Branch>.json5`.
   - 파일이 아직 없으면 "(created on first change)"를 붙인다.
9. **설정 세션(STD138·STD139).**
   - 세션 인자는 config 문맥, 형식 등록부(대리 클래스와 설정 struct가 있어야 한다), 쓰기 규칙(프로젝트 폴더·파일 시스템)이다. Strata는 `SettingsTypes`(로더 등록기)를 넘기고, 시험은 자기 등록부를 넘긴다.
   - 대리 Registry의 Name pool은 `ConfigContext::Names()`다. 없으면 세션 시작이 InvalidArgument다(조용한 대체 금지).
   - 값 비교는 `ExportJson`(Edit 용도)이다. 대리 값과 config 값을 같은 등록부 lease로 내보내고, 맨 위 멤버마다 compact JSON 글자를 비교한다. 다른 멤버의 글자가 층 입력·`Json5SetMember`의 값 글자다.
   - 쓰기는 기록부 통지 Finalized·UndoApplied·RedoApplied·Canceled(내용이 바뀐 것만)에서 한다. 끌기 갱신은 Transaction을 닫지 않으므로 끌기 중에는 쓰지 않는다. 끌기 확정의 Finalized는 끌기 수가 아직 1일 때 온다(`EditCommands`가 범위를 닫은 뒤 끌기를 지운다) — 그래서 쓰기는 끌기 수를 보지 않는다. 비교 기반이라 같은 값을 두 번 보아도 다시 쓰지 않는다.
   - 쓰는 필드는 Editor Preferences면 UserConfig 멤버만, Project Settings면 모든 맨 위 멤버다. 다름·되돌리기 hook은 맨 위 멤버 단위다(안쪽 struct 행도 그 맨 위 멤버의 대상 층 값 유무를 쓴다).
   - Editor Preferences 대상 필드 판정은 `SettingsTypeInfo::schema`의 UserConfig 비트다. 재시작 표시는 RestartRequired 비트다.
   - 프로젝트 폴더는 `ConfigContext::ProjectDirectory()`(비면 프로젝트 없음)다. 사용자 층 폴더는 `UserConfigDirectory`다(Unsupported면 사용자 층 없음 — 읽기 전용).
   - 대리 값 사본은 `InstancedStruct::Data()`(값 주소 — ReflectionExtensions 11절 추가)에 `RuntimeStructOps::copy`로 넣는다. 복사할 수 없는 struct(copy가 null)의 절은 열 수 없다(`Open` Unsupported — Warning "could not be shown", 보기는 "The settings could not be opened" 안내).
10. **갱신 시점(ST5g3b).** 기록부는 통지 발행 중 `Reset`이 Busy다. 그래서 일을 둘로 나눈다.
    - 쓰기는 기록부 통지 콜백 안에서 바로 한다(층 입력·Sync·저장은 기록부 연산이 아니다).
    - 기록 비우기·화면 갱신은 세션 `Flush()`가 한다. 패널이 프레임마다 부르고(ST5g4), 시험은 직접 부른다. 쓰기 실패 뒤 되돌린 대리 값과 바깥 변경으로 다시 읽은 값은 `Flush`가 기록을 비우고 `NoteUnrecorded`로 문서 revision을 올려 Inspector가 다시 읽게 한다.
    - 바깥 변경(`OnSynced`, 자기 쓰기 Sync가 아님)은 다시 읽기 대기로 둔다. 기록부가 한가하고 끌기가 없으면 그 자리에서 `Flush`한다. 자기 쓰기 Sync에 함께 들어온 다른 섹션 변경도 대기로 둔다. 같은 섹션의 바깥 변경은 쓰기 전·뒤 config 값을 견주어 찾는다: 쓰지 않은 멤버의 값이 바뀌었으면 그 섹션을 대기에 둔다(개정 19 — 프로젝트 층 쓰기는 디스크 원문을 읽어 아직 Sync되지 않은 바깥 고침이 함께 들어간다). 편집 하나가 어떤 멤버는 쓰고 어떤 멤버는 층에서 지우면 Sync가 두 번이다. 두 번 모두 그 편집의 멤버 전부를 자기 변경으로 본다(개정 25).
    - 다시 읽기 대기 중에 온 확정 통지는 쓰지 않는다(바깥 값이 이긴다 — 끌기 중 파일이 바뀌면 끌기 값을 버리고 Warning을 남긴다). 버린 편집은 대기한 섹션이 아닌 다른 섹션에 있을 수 있으므로 쓸 수 있는 대리 객체를 모두 다시 읽기 대기에 둔다(개정 19 — 남기면 그 절의 다음 편집 때 버린 값이 함께 쓰인다).
    - 사용자 층 저장 실패는 Sync한 메모리 값을 두고 Error로 알린다(다음 저장이 다시 쓴다). 층 입력 거부·프로젝트 파일 쓰기 실패는 대리 값을 config 값으로 되돌린다.
    - 프로젝트 층 쓰기 순서: 파일 원문 읽기(없으면 빈 객체) → `Json5SetMember` → `ReplaceLayerText`(검사·큐) → 임시 파일 쓰기와 원자 교체 → `Sync`. 파일 교체가 실패하면 옛 원문으로 `ReplaceLayerText`(원문이 없었으면 `Unset`)해 큐를 되돌린다.
11. **셸 재료·프레임 Sync·hot reload(ST5g3c).**
    - `PanelServices`·`PanelContext`에 `settings`(`config::ConfigContext*`)·`modules`(`ModuleLoader*`)를 더한다. 셸은 `EditorShellArgs`의 두 값을 그대로 넘긴다. 시험 셸·부품 갤러리에서는 없을 수 있다.
    - 셸은 프레임 맨 앞(백그라운드 갱신, 에셋 감시 앞)에서 `settings`를 Sync한다(`ShellSettingsSync`). hot reload가 표시한 파일과 다른 스레드 쓰기가 이 지점에 적용되고, `OnSynced`가 설정 세션의 바깥 변경 처리를 부른다.
    - Sync 호출 오류는 처음 한 번과 오류 코드가 바뀔 때만 Error로 남긴다(프레임마다 같은 줄을 찍지 않는다 — 조용히 버리지도 않는다). 다시 성공하면 Info를 한 번 남긴다.
    - Strata는 사람 실행(Standard)에서 설정 부팅 뒤 `HostSettings::StartHotReload`를 부른다. 출시 규칙의 Unsupported는 Info "Settings hot reload is off (release rules)"다. 그 밖 오류는 HostSettings가 기록하고 실행은 계속한다(hot reload만 꺼진다). 사람 없는 실행(Sealed)은 켜지 않는다(파일 감시가 결정적 검사를 흔들지 않게).
    - 형식 등록부 `SettingsTypes`는 `TypeRegistry`와 `ModuleTypeRegistrations`를 가진다. 로더는 Load 중 `AttachTypeRegistrar`가 Fatal이므로 모듈 Startup이 아니라 세션을 만들 때(첫 설정 패널 열기) 붙인다. 떼기는 세션을 부순 뒤, 등록부 Shutdown 앞이다. 붙이기 report가 실패면 Error와 함께 세션을 만들지 않는다.
    - 세션 수명은 SettingsEditor 모듈의 `SettingsSessionHost`가 맡는다. `Acquire(PanelContext)`는 첫 호출에 형식 등록부를 붙이고 세션을 시작한 뒤 참조 수를 센다. `Release`가 0이 되면 세션 → 형식 등록부 순으로 내린다. `settings`·`modules`가 없으면 NotFound다(패널이 안내 글자를 보인다 — ST5g4). 모듈 Shutdown 때 남은 세션은 같은 순서로 내린다.
12. **Inspector 사용자 설정(STD137, ST5g4a).** UE는 배율 잠금을 행을 만들 때 `GConfig`에서 읽고(`ComponentTransformDetails.cpp` 158행) 누를 때 바로 쓴다(781행 — `SelectionDetails.PreserveScaleRatio`, `GEditorPerProjectIni`). Rocks도 읽기·쓰기를 config로 한다.
    - `InspectorUserSettings`는 `ROCKS_STRUCT(Settings(Branch="Editor", Section="Inspector"), DisplayName="Inspector")`다. 필드 `preserveScaleRatio`는 `Edit`·`UserConfig`·범주 "Transform"이다. Inspector 모듈 수명 클래스의 `static RegisterSettings`가 등록한다(HostSettings가 모듈 표 순서로 부른다). Inspector 모듈은 이것으로 처음 리플렉션 생성(`Inspector.rocksids.json`)을 갖는다.
    - 값 접근은 공개 클래스 `InspectorPreferences`다. 모듈이 하나 쥐고 보기·원본은 `InspectorViewArgs::preferences`(옛 `settings`)로 받는다.
      - `Values()`는 config가 붙었으면 config의 지금 값(`FindSettings` — Sync가 바꾸면 칸은 다음 다시 보이기에 따른다), 아니면 자기 값이다.
      - `SetPreserveScaleRatio(bool)`는 config가 붙었으면 사용자 층 입력 `{"Inspector":{"preserveScaleRatio":<값>}}`을 `AddLayerText(User, UserChangeTag, "Editor", …)` → `Sync` → `SaveUserConfig`로 쓴다. 층 거부·Sync 실패는 Error와 함께 실패다(값은 그대로). 저장 실패는 Error와 함께 실패이고 Sync한 메모리 값은 남는다(다음 저장이 다시 쓴다 — 세부 10과 같다).
      - config가 붙지 않았으면 자기 값만 바꾼다(시험·단독 갤러리 — 저장하지 않는 것이 계약이다).
      - 설정 화면이 열려 있으면 이 Sync가 설정 세션에 바깥 변경으로 들어가 대리 값을 다시 읽는다(세부 7).
    - 붙이기는 패널 수명이다. Inspector 탭·갤러리 쪽 내용을 만들 때 `PanelContext::settings`가 있으면 `Attach(settings, files)`, 내용이 부서질 때 `Release`다. 참조 수가 0이 되면 config의 마지막 값을 자기 값으로 옮기고 뗀다.
      - 이유: Strata의 `HostSettings`는 셸 실행 함수의 지역이라 모듈 Shutdown(프로세스 끝 로더 종료)보다 먼저 사라진다. 모듈 수명으로 붙들면 매달린 포인터가 된다.
      - 다른 config 문맥을 붙이려 하면 InvalidArgument와 Error다(셸 문맥은 하나다).
      - config에 `InspectorUserSettings`가 등록되지 않았으면 NotFound와 Warning이다. 패널은 자기 값으로 계속한다.
      - 파일 시스템은 `platform::PhysicalFileSystem()`이다(SettingsEditor 모듈과 같다).
13. **설정 보기·패널(ST5g4b).** UE는 Edit 메뉴 "Configuration" 묶음에 Editor Preferences...·Project Settings...를 둔다(`MainFrame/Private/Menus/MainMenu.cpp` 224–250행).
    - 셸 공개 보강.
      - 주 메뉴·묶음 이름을 공개 헤더 `EditorFramework/Shell/ShellMenuNames.h`로 옮긴다(지금은 EditorFramework private이라 기능 모듈이 쓸 수 없다). 셸은 Edit에 묶음 `EditConfiguration`(머리 글 "Configuration")을 기록 묶음 뒤에 올린다.
      - `ShellExtensions::OpenPanel(id)`를 더한다(붙은 패널 등록부의 `Open` — 붙기 전 NotReady, 그 밖은 등록부 오류). 메뉴 항목이 패널을 연다.
    - SettingsEditor 모듈 Startup.
      - 패널 둘을 등록한다(`openOnRegister` 거짓 — Window·Edit 메뉴로 연다, 자리 없음이라 독 영역에 따로 열린다).
      - 메뉴 소유자로 Edit › Configuration에 Action 항목 둘을 더한다. 글·도움말은 UE와 같다("Editor Preferences..." / "Configure the behavior and features of this editor", "Project Settings..." / "Change the settings of the currently loaded project"). 누르면 `OpenPanel`이고 실패는 Warning이다.
    - 패널 내용 `SettingsPanel`(컨테이너 하나).
      - 만들 때 `SettingsSessionHost::Acquire(settings, modules)`, 부서질 때 `Release`다. Acquire 실패면 안내 글 "Settings are not available in this run"만 보인다(NotFound Warning은 host가 남겼다).
      - 프레임 타이머(트리에 붙은 동안)가 `HasPending()`이면 세션 `Flush()`를 부른다(세부 10).
      - 범위 명령 목록: 셸 Generic 셋·바인딩으로 `ui::CommandList`를 만들어 Undo·Redo를 세션 문서 기록부(`History().Undo()`·`Redo()`)에 매핑하고 `OnKeyEvent`에서 `Process`한다(26장 STD88 — Asset Browser와 같다). 켜짐은 늘 참이다(설정 기록이 비어도 레벨 기록부로 넘기지 않는다). Undo 실패는 Warning이다. Generic 셋이 없으면 목록 없이 Warning이다.
    - 보기 `SettingsView`.
      - 가로 분할: 왼쪽 범주 트리(`TreeView` — 범주 마디 아래 절, 모두 펼침), 오른쪽 세로 쌓기(절 머리 제목·설명, 안내 줄, Inspector 보기).
      - 트리 키: 범주는 `SettingsTreeCategoryBit | 범주 번호`, 절은 카탈로그 번호 + 1이다(카탈로그는 세션 시작 때 짓는다 — 다시 열면 다시 짓는다).
      - 처음에는 그 컨테이너의 첫 절을 고른다. 절이 없으면 안내 "No settings in this container"다.
      - 절을 고르면 `session.Open(type)` 뒤 Inspector `SetTargets({document, commands, objects})`다. 쓸 수 없는 절(`writable` 거짓)과 형식 없는 절은 commands를 비워 읽기 전용으로 보인다. 안내 줄: 프로젝트 없음·사용자 층 없음은 "Open a project to change settings"(STD131), 형식 없음은 "Settings type is not available"(STD138). Open 실패는 Warning과 안내 "The settings could not be opened"다.
      - Inspector 보기 인자: `defaults` = 세션(STD132), viewId = 패널 ID, 사용자 설정·배치 등록부 없음.
    - Editor Preferences의 UserConfig 아닌 멤버 행 읽기 전용(세부 6)은 Inspector 행 단위 hook이 필요해 ST5g4c로 옮긴다(지금은 쓰기가 `CheckEdit` PermissionDenied로 거부되고 Warning이 남는다).
14. **행 상태·절 머리·알림·재시작(ST5g4c).** 셋으로 나눈다.
    - **c1 행 hook(세부 6).** Inspector에 공개 hook `InspectorEditGate`(`EditState(target, path)` → `InspectorEditState{readOnly, note}`)를 더한다. `InspectorViewArgs::editGate`·`InspectorSinglePropertyArgs::editGate`로 준다.
      - 원본은 값 읽기(`ReadValues`)마다 필드 마디(경로 단계 하나 이상 — 설정 대리 객체의 필드는 둘 이상이고, 하나인 `value` 마디에는 세션이 빈 상태를 돌려준다)에 대상마다 hook을 부른다. 한 대상이라도 readOnly면 행이 읽기 전용이다. note는 첫 대상의 것을 마디에 복사한다(hook 글자는 다음 호출까지만 유효하다).
      - 격자 항목에 `toolTipNote`(Text)를 더한다. 행은 툴팁을 "도움말 + 빈 줄 + note"로 짓는다(서식 Text — 창 언어로 풀린다). 도움말이 없으면 note만이다.
      - 설정 세션이 hook을 구현한다. Editor Preferences의 UserConfig 아닌 맨 위 멤버(안쪽 행 포함)는 readOnly와 "Not a user setting"이다. 출처 맨 위 층이 대상 층보다 강하면 쓸 수 있고 note는 "Overridden by {Layer} ({Source})"다(`ConfigLayerName`·출처 이름).
      - 문서 `CheckEdit` 거부는 그대로 둔다(행이 막지만 명령 경로도 막는다 — 이중 방어).
    - **c2 절 머리.** 제목·설명 아래에 저장 줄과 단추 줄을 둔다(31.3).
      - 저장 줄: "Saved to {Path}"(`SettingsTarget::FilePath`)와, 파일이 없으면 "(created on first change)". 링크 단추 Show in Explorer(UE "Navigate to file")가 파일(없으면 폴더)을 OS 파일 관리자에서 보인다. 층이 없는 절(프로젝트 없음)은 저장 줄을 숨긴다. 쓰기·되돌리기 뒤(세션 쓰기 수가 바뀐 프레임) 다시 본다.
      - OS 호출은 Platform 공용 `platform::RevealInFileManager(path)`다(UE `FPlatformProcess::ExploreFolder` — Windows `explorer.exe /select,`, macOS `open -R`, Linux `xdg-open` 폴더). 실패는 Warning이다. 지금은 Windows만 구현하고 Posix는 Unsupported다(Mac·Linux 빌드 확인 때 채운다 — 31.6).
      - 단추 Reset to Defaults: 쓸 수 있는 절에서만 켠다. 누르면 `MessageDialog`(YesNo, Warning) "Reset all settings in {Section} to their defaults?"를 묻고 Yes면 `ResetSection`이다. 묻기와 적용을 나눈다(`RequestReset`·`ApplyReset` — 시험은 적용을 바로 부른다). 실패는 Warning과 c3 Fail 알림이다.
    - **c3 알림·재시작(STD136).** 세션이 층 쓰기·되돌리기마다 결과 대리자(`OnWritten` — 절 형식·`SettingsWriteReport`)를 부른다. 알림은 세션 수명 객체 `SettingsNotices`(host가 세션과 함께 만든다 — 패널 둘이 함께 써도 알림은 한 번)가 맡는다. 재시작 알림만 모듈 수명 객체 `SettingsRestartNotice`(host 멤버)가 띄운다 — 마지막 설정 패널을 닫아 세션이 내려가도 남는다(UE 알림은 SettingsEditor 모듈이 쥔다 — 개정 19). 알림 서비스·셸 확장은 모듈 Startup이 `SettingsSessionHost::SetShellServices(셸 Notifications, 셸 Extensions)`로 준다(세션보다 먼저 있고 Shutdown에서 비운다). 없으면 알림 없이 로그만 남는다.
      - 쓰기 실패: Fail "The setting could not be changed" + 부제 오류 이름 + Show Log.
      - 저장 실패: Fail "The setting was applied but could not be saved" + 부제 파일 경로 + Show Log.
      - 가려진 쓰기: 알림 "{Field} is overridden by {Layer} ({Source})"(보고서가 첫 가린 필드·층·출처를 싣는다).
      - 재시작: 쓰기 전후 `GetPendingRestarts` 수가 늘면 알림 "Restart required to apply new settings"에 단추 Restart Now·Restart Later(UE와 같다)를 단다. Restart Now는 `ShellExtensions::RequestRestart()`다. 셸은 바뀐 레벨을 묻고(`ConfirmDiscard`) 같은 인자로 다시 띄운 뒤 닫는다(프로젝트 바꾸기와 같은 길 — 실행 경로가 없으면 Unsupported와 Fail 알림). 절 머리 단추 줄에도 대기 수 "{Count} changes need a restart"와 Restart Now 링크를 보인다.
      - 비교 기준(구현 중 고침): 쓰기는 대리 값을 "그 절에 마지막으로 쓴 대리 값"(compact JSON 사본 — `SettingsSession` 절 형식별 기준)과 견준다. 처음과 다시 읽은 뒤(`Flush`)는 config 값이다. config 값과 견주면 더 강한 층에 가려진 멤버·재시작 대기 멤버는 config 값이 바뀌지 않아 다른 필드를 쓸 때마다 다시 쓰이고 가려짐 알림이 되풀이된다.
15. **self-test(ST5g4d).** 셸 확장 검사로 설정 패널 둘을 열어 본다.
    - 셸: `ShellExtensions::RunSelfChecks`는 열지 않는 확장 중 selfCheck가 있는 것을, 처음 닫혀 있는지 본 뒤 등록부 `Open`(메뉴 항목 `OpenPanel`과 같은 길)으로 열어 앞으로 하고 selfCheck를 부른 다음 탭을 닫는다(`DockManager::CloseTab` — 뒤 검사는 기본 배치를 본다). selfCheck가 없는 확장(Inspector 2–4)은 지금처럼 닫혀 있는지만 본다.
    - 설정 모듈이 패널 둘에 selfCheck를 단다(`SettingsPanel::SelfCheck` — 파일 `SettingsPanelSelfTest.cpp`). 메뉴 등록부는 모듈이 쥔 셸 `Menus()`를 넘긴다.
      - 공통: 세션을 쥐었고 보기가 있다. Edit › Configuration 묶음에 그 패널 항목(이름 = 패널 ID)이 있다(`MenuRegistry::Outline`).
      - Project Settings: 카탈로그의 Engine.Physics 절을 고른다(`Select`). 행 `defaultGravityZ` 값이 세션 `ExportConfigValue`(그 절 config 값의 Edit 용도 JSON)의 값과 같다. 캡처 `ProjectSettings.ppm`.
      - Editor Preferences: Editor.Inspector 절을 고르고 행 `preserveScaleRatio` 값이 config 값과 같은지 본다. 캡처 `EditorPreferences.ppm`.
      - 두 패널 모두: 쓸 층이 없으면(구현 중 확인 — 사람 없는 실행은 Sealed라 사용자 층이 없고, 설정은 self-test 프로젝트를 열기 전에 시작해 프로젝트 층도 없다, STD36) 보기가 읽기 전용이고 안내 줄이 보이며 저장 줄이 숨고 Reset·행 편집이 꺼진다. 그래서 self-test는 쓰지 않는다 — 쓰기·Reset 흐름은 EditorTests(`SettingsSession_*`·`SettingsView_*`)가 본다.
    - 세션 공개: `ExportConfigValue(type, JsonDocument&)` — 연 절(대리 객체가 있는 절)의 지금 config 값이다. 오류: 시작 전 NotReady, 열지 않은 절·config 값 없음 NotFound, 내보내기 오류.
16. **공개 프로젝트 설정 쓰기(41장 41.6절 3 WSP1d3 — UE `UGameMapsSettings::SetGlobalDefaultGameMode` + `ISettingsSection::Save`).** 다른 편집기 모듈이 설정 화면 밖에서 프로젝트 설정 필드 하나를 쓴다(Sparks 콤보 Project Settings 절).
    - `SettingsEditorModuleApi::CanWriteProjectSettings(const config::ConfigContext&)` — 프로젝트 층이 있는지다(`SettingsTarget::CanWrite(ProjectSettings)`와 같은 판정 — 프로젝트 폴더). UE는 설정 파일이 읽기 전용·체크아웃 필요면 끈다(`CanSelectGameModeBlueprint`) — Rocks는 소스 관리 연동이 없어 층 유무만 보고, 파일 쓰기 실패는 쓰기 오류로 돌려준다.
    - `SettingsEditorModuleApi::WriteProjectSetting(config::ConfigContext&, TypeId type, StringView field, StringView jsonValue)` → `Result<ProjectSettingWrite>`(`shadowed` — 더 강한 층에 가려 값이 바뀌지 않음. 이 필드의 출처 스택 맨 위가 프로젝트 층보다 강한지로 본다 — 같은 값을 다시 써 파일이 그대로여도 본다). type의 branch·section은 `GetSettingsTypes`에서 찾고, 프로젝트 층 파일 `<Project>/Config/<Branch>.json5`에 `{"<Section>": {"<field>": <jsonValue>}}`를 쓰고 Sync한다(설정 화면 쓰기와 같은 `SettingsTarget::Write` 길 — Json5Edit·원자 교체). 열린 설정 세션은 이 Sync를 바깥 변경으로 받아 그 절을 다시 읽는다(STD135). 기록부 밖이다(UE도 Transaction이 없다).
    - 오류: 등록되지 않은 type NotFound, Editor branch(사용자 층 — 설정 화면 길) InvalidArgument, 빈 field·jsonValue InvalidArgument, 프로젝트 층 없음 PermissionDenied, 층 입력 거부 InvalidArgument, 파일 읽기·쓰기 오류. 실패면 config 값은 그대로다. 파일·층 오류와 가려진 멤버는 SettingsEditor가 남긴다(`SettingsTarget` — LogSettingsEditor Error·Warning, 설정 화면 쓰기와 같다). 부르는 쪽은 자기 동작의 결과(쓰지 못함·가려짐)만 남긴다.
    - 공개 헤더 `SettingsEditor/ProjectSettingWrite.h`(결과 struct). 구현은 모듈이 부를 때마다 `SettingsTarget`을 만들어 `Prepare` 뒤 쓴다(층 폴더는 config 문맥의 지금 값).

17. **절 하나를 다른 화면에서 고치기(MeshEditor 13.7절 — UE `SAdvancedPreviewDetailsTab`이 설정 객체를 직접 고치는 자리).** 다른 편집기 모듈이 자기 화면에서 설정 struct 하나를 고친다. 저장·실행 취소·바깥 변경 처리를 다시 만들지 않고 이 장의 세션을 빌린다.
    - `SettingsEditorModuleApi::EditSection(config::ConfigContext&, ModuleLoader&, TypeId type)` → `Result<UniquePtr<SettingsSectionEditing>>`. 세션을 하나 쥐고(`SettingsSessionHost::Acquire`) 그 절의 대리 객체를 연다. 객체가 부서지면 세션을 놓는다. 열린 설정 화면과 같은 세션이라 값과 기록이 하나다.
    - `SettingsSectionEditing`은 문서, 편집 명령, 대리 객체 handle, 행 편집 hook(`InspectorEditGate`), 쓸 수 있는지, 지금 값(`const void*` — 요청한 type의 struct), `Flush`, Undo·Redo 명령 목록 만들기를 준다. 쓰는 쪽은 프레임마다 `Flush`를 부른다(세부 10).
    - 대리 객체의 필드 경로는 `value.{멤버}`다. 값을 고치는 길은 편집 명령뿐이다.
    - 오류: 세션을 시작하지 못함은 `Acquire`의 오류, 카탈로그에 없는 type은 NotFound다. 원인은 이 모듈이 로그로 남긴다.
    - 공개 헤더 `SettingsEditor/SettingsSectionEditing.h`. 설정 화면의 Undo·Redo 범위 명령도 같은 함수로 만든다.
18. **절 하나를 바로 열기(MaterialEditor 12.5c절 MED58 — UE `ISettingsModule::ShowViewer(container, category, section)`).** 다른 편집기 모듈의 "Settings" 항목이 자기 설정으로 데려간다.
    - `SettingsEditorModuleApi::ShowSection(config::ConfigContext&, TypeId type)` → `Result<void>`. 그 type의 설정 화면(branch가 `Editor`면 Editor Preferences, 아니면 Project Settings)을 앞에 세우고 절을 고른다.
    - 오류: 등록되지 않은 설정이나 화면에 서지 않는 절 NotFound, 패널을 열지 못함은 그 오류다. 원인은 이 모듈이 로그로 남긴다.

### 31.5 시험

- EditorTests `SettingsSectionEditing_*`(세부 17): 편집이 config 값·사용자 층에 가고 새 세션이 다시 읽음, 설정 화면과 같은 대리 객체, 마지막 것을 놓으면 세션이 내려감, 없는 절 NotFound, 명령 목록의 Undo·Redo.

- EditorTests `SettingsProjectWrite_*`(세부 16): 프로젝트 층 필드 쓰기(파일·config 값·다른 멤버 그대로, 파일이 없으면 만든다), 더 강한 층에 가려지면 shadowed(같은 값을 다시 써도, 가리지 않은 멤버는 아님), 미등록 NotFound·Editor branch InvalidArgument·층 없음 PermissionDenied, 빈 인자·모르는 필드 InvalidArgument.
- Core(FoundationTests·CoreFoundationTests):
  - `GetSettingsTypes`의 등록 순서.
  - `ClearPath`(값 드러남·빈 섹션 지움·없는 경로 무동작·다른 층 무관·출처 스택 갱신).
  - `Json5Edit`: 바꾸기·넣기·빼기, 주석·후행 쉼표·따옴표 없는 키 보존, 중첩 경로, 없는 섹션 넣기, 결과 다시 읽기 실패 거부. C#과 함께 쓰는 대조 표는 두지 않는다(C++만 쓴다).
- EditorTests:
  - 카탈로그 트리(컨테이너 규칙·범주 기본·덮어쓰기), 노출 필드 없는 struct는 절이 없음(`SettingsCatalog_SkipsSectionsWithoutShownFields` — 개정 20).
  - 설정 문서: 필드 쓰기가 config 값·사용자 파일에 반영, undo가 되돌려 파일 반영, 끌기 중 쓰지 않음, 프로젝트 층 파일 주석 보존, 되돌리기가 층에서 지움, 가려진 쓰기 Warning, 바깥 변경이 편집 기록을 비움, 재시작 대기 알림, 프로젝트 없음 읽기 전용.
  - 개정 19: 프로젝트 층 Reset은 파일이 없어도 성공하고 파일을 만들지 않으며 주석 있는 섹션은 주석과 빈 객체를 남김(`SettingsSession_ProjectResetKeepsCommentsAndNeedsNoFile`), 다시 읽기 대기 중 버린 끌기 값이 다음 편집에 쓰이지 않음(`SettingsSession_DiscardedEditDoesNotLeak`), 자기 쓰기 Sync에 든 같은 섹션 바깥 변경을 다시 읽음(`SettingsSession_SelfWriteNoticesOutsideChange`), Json5Edit 빼기의 공백 원문·주석 있는 객체(`Json5Edit_RemoveMembers`).
  - 개정 25: 한 Transaction이 멤버 하나는 쓰고 하나는 아래 층 값으로 되돌려도 실행 취소 기록이 남음(`SettingsSession_MixedWriteKeepsHistory`).
  - Inspector: InstancedStruct FlattenStruct 행, 원본 hook 다름·되돌리기.
- self-test(scratch 프로젝트에서만 — STD58):
  - Edit 메뉴에 두 항목이 있고, 셸이 같은 길(`Open`)로 패널을 연다(세부 15).
  - Project Settings 트리에 Physics 절이 있고 행 값이 config 값과 같다.
  - Editor Preferences Inspector 절 행 값이 config 값과 같고, 쓸 층이 없는 실행에서 두 패널이 읽기 전용으로 보인다(세부 15).
  - 캡처 `ProjectSettings.ppm`·`EditorPreferences.ppm`을 직접 본다.

### 31.6 한계·UE와 다른 점

- Set as Default·Import·Export·Import All·Export All은 후속이다(파일 대화상자는 있다 — 27장).
- 절 하나만 보인다. 컨테이너 전체 검색(UE 5.8 모든 절 검색)은 후속이다. Inspector 검색은 고른 절 안에서만 된다.
- 행 되돌리기·Reset to Defaults는 편집 기록 밖이고 기록을 비운다(UE ResetDefaults도 transaction 밖이다).
- 설정 편집 기록은 설정 세션의 것이다(STD139). UE는 전역 transaction 버퍼에 넣어 레벨 편집과 한 undo 목록을 쓴다.
- 플랫폼 층(`<Project>/Config/<Platform>/`)·기기 프로필 값 편집은 없다(UE Per-Platform 설정 커스터마이즈 — 후속).
- 버전 관리 checkout은 없다(Rocks에 소스 관리 연결이 없다). 파일이 읽기 전용이면 Fail 알림이다.
- 쓰기·다름·되돌리기는 맨 위 멤버 단위다. struct 멤버 안 필드 하나를 바꿔도 그 멤버 전체를 층에 쓴다(UE도 `UpdateSinglePropertyInConfigFile`이 최상위 속성 단위다). 손으로 쓴 안쪽 경로 값(`Inner.x`)은 그 멤버의 다름으로 보이지 않는다.
- 엔진 설정 struct 중 편집 메타(`Edit`·`Category`)가 없는 것(`CollisionSettings` 등)은 행이 없다. 각 모듈이 메타를 붙이면 보인다(EditorMetadata 이전 작업).
- 재시작 대기 멤버는 config 값이 시작 때 값으로 남는다. 바깥 변경·실패로 절을 다시 읽으면 대리 값(행)이 쓴 값이 아니라 지금 적용된 값으로 돌아간다(파일에는 쓴 값이 있다). UE도 재시작 필요 속성은 CDO 값을 바로 바꾸고 다시 읽기가 없어 같은 상황이 없다 — 대기 값을 보일 길은 후속이다.
- 아래 층 값으로 돌아온 필드는 대상 층에서 지운다(세부 3, 개정 23). UE 프로젝트 설정은 기본 ini에 값을 다시 쓰므로 프로젝트 층은 UE와 다르다 — 화살표가 값 비교와 맞는 쪽을 골랐다. 아래 층 값이 나중에 바뀌어 대상 층 값과 같아져도 그 값은 남는다(다음 확정 때 정리된다).
- 두 패널(Editor Preferences·Project Settings)이 편집 기록 하나를 함께 쓴다: 한 패널에서 Ctrl+Z를 누르면 보이지 않는 다른 패널의 편집이 되돌려질 수 있다(UE 같음 — 전역 transaction 버퍼).
- hot reload가 꺼진 실행에서 디스크 값이 이미 편집 값과 같으면 프로젝트 층 쓰기는 파일·층 입력을 건드리지 않아 config 값이 옛 값으로 남는다(에디터는 hot reload를 켠다 — 후속으로 층 입력과 견줄 수 있다).
- 가려짐 알림·행 안내의 `{Field}`는 도구 이름, `{Layer}`는 층 식별자(`Session` 등)다(번역 주석에 적었다). 표시 이름·번역 층 이름은 후속이다. 같은 `GetSources` 실패 Warning은 읽기마다 되풀이될 수 있다.
- 사용자 층 되돌리기 중 OOM이면 앞서 큐에 넣은 `ClearPath`가 남아 다음 Sync가 적용한다(저장은 다음 쓰기 때). `ApplyClearPath`가 다시 쓸 수 없는 입력을 만나면 Error 진단만 남고 Reset은 성공으로 보인다. 원자 쓰기의 NotDurable(디렉터리 flush 실패)은 계약대로 무시한다.
- `platform::RevealInFileManager`는 Windows만 구현했다. Mac·Linux는 Unsupported Warning이다(Mac 빌드 확인 때 `open -R`·`xdg-open`).

### 31.7 단계

| 단계 | 내용 | 시험 |
|---|---|---|
| ST5g1 | Core: `GetSettingsTypes`·`ClearPath`·`Json5Edit` — 끝(6e39f194d·ST5g1b, 2026-12-11) | Foundation(`Config_ClearPath*` 5·`Config_GetSettingsTypesInRegistrationOrder`·`Config_UserClearPathRevealsProjectAndSaves`)·CoreFoundation(`Json5Edit_*` 4) |
| ST5g2 | Inspector: InstancedStruct FlattenStruct·MetaCompiler 검사, 원본 다름·되돌리기 hook — 끝(2026-12-11) | EditorTests(`InspectorInstanced_FlattenRows`·`InspectorDefaults_Provider`)·meta(`Meta.EditorFlattenStructAcceptsStructs`) |
| ST5g3a | Core 보강(`SettingsTypeInfo::schema`·`ProjectDirectory`·`UserConfigDirectory` export), SettingsEditor 모듈 뼈대(빌드·Strata·EditorTests 등록), `SettingsSectionDesc`·카탈로그, 시험 설정 struct — 끝(75f58b9d6·d6b2b0b0c) | EditorTests(카탈로그), Foundation(`Config_GetSettingsTypes*`) |
| ST5g3b | 대리 객체·설정 문서·층별 쓰기·되돌리기 hook·바깥 변경·세션, 원자 쓰기 Core 이동 — 끝(6f8fff81d·89b7804a5) | EditorTests(`SettingsSession_*` 9) |
| ST5g3c | 형식 등록부(`SettingsTypes` — 로더 등록기)·세션 수명(`SettingsSessionHost`), `PanelContext` settings·modules, 셸 프레임 Sync(`ShellSettingsSync`), Strata hot reload — 세부 11, 끝(680113c2e) | EditorTests(`ShellSettingsSync_*`·`SettingsSessionHost_*`), Strata 빌드 |
| ST5g4a | Inspector 사용자 설정을 Editor 설정으로(STD137 — 세부 12): `InspectorUserSettings` 설정 struct·모듈 `RegisterSettings`, `InspectorPreferences`(config 읽기·사용자 층 쓰기·패널 수명 붙이기) — 끝(19b0c1b4a) | EditorTests(`InspectorPreferences_*` 4·`InspectorScaleLock_*` 5), Strata self-test |
| ST5g4b | 세부 13: 셸 `ShellMenuNames.h` 공개·Edit Configuration 묶음·`ShellExtensions::OpenPanel`, 설정 보기(`SettingsView` — 범주 트리·절 머리 제목·Inspector 보기, defaults=세션), 패널 둘·Edit 메뉴 항목, 절 읽기 전용·안내, 패널 Undo·Redo, 프레임마다 세션 `Flush` — 끝(33c55775e) | EditorTests(`SettingsView_*` 3), Strata self-test |
| ST5g4c1 | 세부 14 c1: Inspector `InspectorEditGate`·격자 `toolTipNote`, 세션 hook(UserConfig 아닌 멤버 읽기 전용 "Not a user setting", 가린 층 note) — 끝(76747fd46) | EditorTests(`InspectorEditGate_*` 2·`SettingsSession_*` EditState 검사) |
| ST5g4c2 | 세부 14 c2: 절 머리 저장 줄·Show in Explorer(`platform::RevealInFileManager`), Reset to Defaults 확인 대화상자 — 끝(66506c6b4) | EditorTests(`SettingsView_HeaderShowsSaveLine`)·Foundation(`RevealInFileManager_*` 2) |
| ST5g4c3 | 세부 14 c3: 세션 `OnWritten`·`SettingsNotices`(쓰기·저장 실패·가려진 쓰기 알림), 재시작 알림·`ShellExtensions::RequestRestart`·절 머리 대기 수, 마지막 쓴 값 기준 비교 — 끝(929579256) | EditorTests(`SettingsSession_NoticesShadowAndRestart`), Strata self-test |
| ST5g4d | 세부 15: 셸이 열지 않는 확장의 selfCheck를 열어 부름, 설정 패널 selfCheck(메뉴 항목·Physics·Inspector 행 값·읽기 전용 상태), 캡처 `ProjectSettings.ppm`·`EditorPreferences.ppm` 직접 확인 — 끝(03f41d91d) | Strata self-test, EditorTests(`ShellExtensions_RegisterWithoutOpening`·`SettingsSession_StartTwiceAndUnknownSection`) |

### 31.8 개정 이력

| 개정 | 날짜 | 내용 |
|---|---|---|
| 1 | 2026-12-11 | 설계: UE SettingsEditor·DeveloperSettings 확인 사실, Rocks config·Inspector 사실, STD128–STD137, 구조·세부·시험·한계, 단계 ST5g1–ST5g4 |
| 2 | 2026-12-11 | ST5g1 구현 기록: Config `ClearPath`(대체 입력은 큐 항목이 소유하고 Sync 끝에 입력 목록으로 옮김, 다시 쓸 수 없는 입력은 Error 진단 뒤 그대로)·`GetSettingsTypes`, Core `Json5SetMember`·`Json5RemoveMember`(작은 span 스캐너, 결과 다시 읽기 검사) |
| 3 | 2026-12-11 | ST5g2 구현 기록: InstancedStruct FlattenStruct(같은 형으로 찬 경우만 행, 지을 때 모양 기록 `InspectorFlatShape`로 바깥 형 바뀜 감지), `InspectorDefaultsProvider`(`Differs`·`Reset`, `InspectorViewArgs::defaults`), MetaCompiler RMC3408 범위 확장 |
| 4 | 2026-12-11 | ST5g3 조사: 형식 등록부 사실(부분 기록 decode가 Registry 등록부를 쓴다), STD138(설정 전용 형식 등록부·config Name pool)·STD139(PanelContext settings·modules, 설정 세션), Core 빈 곳 보강 목록, 세부 9, ST5g3을 a·b·c로 나눔 |
| 5 | 2026-12-11 | ST5g3a 구현 기록(SettingsTypeInfo::schema·ProjectDirectory·UserConfigDirectory export, TypeDisplayName 공용화, 모듈 뼈대·카탈로그), ST5g3b 세부 10(쓰기 시점·Flush·바깥 변경·실패 처리), InstancedStruct::Data |
| 6 | 2026-12-11 | 세부 9 정정: 끌기 확정 Finalized는 끌기 수 1에서 오므로 쓰기는 끌기 수를 보지 않음(비교 기반), 쓰는 필드 범위, 다름·되돌리기 hook 단위(31.6) |
| 7 | 2026-12-11 | 원자 쓰기 `WriteFileAtomically`를 AssetDatabase에서 Core로 옮김(Config 사용자 저장의 자체 구현과 합침 — 중복 공용 함수 금지), 형식 등록부(`SettingsTypes`)를 ST5g3c로 옮김(로더를 받는 자리와 함께) |
| 8 | 2026-12-11 | ST5g3b 구현 기록: `SettingsSession`(맨 위 멤버 compact JSON 비교 → `SettingsTarget` 쓰기, 실패·바깥 변경은 다시 읽기 대기 → `Flush`), `SettingsDocument`(늦게 만드는 대리 객체, `CheckEdit` 규칙), `SettingsTarget`(사용자 층·프로젝트 파일 Json5Edit), 시험 9 |
| 9 | 2026-12-11 | ST5g3c 세부 11(셸 재료 settings·modules, 프레임 Sync와 오류 한 번 기록, Strata hot reload, 형식 등록부를 세션 만들 때 붙임, `SettingsSessionHost` 참조 수 수명) |
| 10 | 2026-12-11 | ST5g3c 구현 기록: 시험 `ShellSettingsSync_*` 3(OnSynced 안 다시 부르기 Busy로 오류 기록·회복)·`SettingsSessionHost_*` 2(형식 없는 모듈 하나의 로더 — 빈 표는 로더가 거부) |
| 11 | 2026-12-11 | 세부 12(Inspector 사용자 설정 — UE `GConfig` 읽기·바로 쓰기 확인, `InspectorPreferences` config 읽기·사용자 층 쓰기, 패널 수명 붙이기: HostSettings가 모듈 Shutdown보다 먼저 사라짐), ST5g4를 a–d로 나눔 |
| 12 | 2026-12-11 | ST5g4a 구현 기록: `InspectorPreferences`(쓰기 글자는 고정 두 글자라 allocator 없음, 붙인 채 부서지면 Fatal), 패널·갤러리 쪽이 `InspectorPreferencesUse`로 붙이고 놓음, 잠금 버튼 쓰기 실패 시 버튼을 설정 값으로 되돌림, 시험 4 |
| 13 | 2026-12-11 | 세부 13(ST5g4b — UE Edit Configuration 묶음 확인, 셸 메뉴 이름 공개·`OpenPanel`, `SettingsPanel`·`SettingsView` 구조, 범위 Undo·Redo, 프레임 Flush), 멤버 행 읽기 전용은 ST5g4c로 |
| 14 | 2026-12-11 | ST5g4b 구현 기록: 트리 행·출처(`SettingsTreeRow`·`SettingsTreeSource` — 범주 뿌리 key에 표지 bit), 범주 행을 고르면 첫 절, 형식 없는 절·열기 실패는 보기 안내 글, 패널 획득 실패는 패널 자리 글, 시험 `SettingsView_*` 3(Editor 첫 절·Project 범주와 고르기·프로젝트 없으면 읽기 전용) |
| 15 | 2026-12-11 | 세부 14(ST5g4c를 c1 행 hook·c2 절 머리·c3 알림·재시작으로 나눔 — `InspectorEditGate`, `RevealInFileManager`, Reset 묻기·적용 분리, `SettingsNotices`, `RequestRestart`) |
| 16 | 2026-12-11 | ST5g4c 구현 기록: c1 hook은 값 읽기 때 대상마다 부르고 행 툴팁에 note(`PropertyGridItem::toolTipNote`), c2 `RevealInFileManager`는 Windows만(Posix Unsupported), c3 알림 서비스는 모듈 Startup이 host에 줌(`SetShellServices`), 쓰기 비교 기준을 마지막 쓴 대리 값으로(가린·재시작 대기 멤버 되풀이 쓰기 막음), Config `ConfigLayerName` export, 재시작 대기 멤버 다시 읽기 한계(31.6) |
| 17 | 2026-12-11 | 세부 15(ST5g4d self-test — 셸이 열지 않는 확장의 selfCheck를 열어 부르고 닫음, 설정 패널 selfCheck, 세션 `ExportConfigValue`) |
| 18 | 2026-12-11 | ST5g4d 구현 기록: self-test 실행은 쓸 층이 없어(Sealed·프로젝트 전 시작) 설정 패널을 읽기 전용으로 확인하고 쓰기는 EditorTests에 맡김, 캡처 둘 직접 확인(절 머리·안내·꺼진 Reset·행 값), Physics Max Linear Velocity 기본값이 긴 소수로 보임(설정 기본값 표시 — 이 장 밖) |
| 19 | 2026-12-12 | ST5g 교차 검증 반영: `Json5RemoveMember` 공백 원문은 빈 객체(파일 없는 프로젝트 Reset 실패 수정)·주석 있는 객체는 접지 않음, 다시 읽기 대기 중 버린 편집은 쓸 수 있는 대리 객체 모두 다시 읽기, 쓰기 비교 실패는 다시 읽기 + Fail 알림, 자기 쓰기 Sync에 든 같은 섹션 바깥 변경 감지, 재시작 알림 `SettingsRestartNotice`(모듈 수명), 기본 범주 글 Loc, `InspectorPreferences` 사용자 층 없음은 Info 한 번, STD132 다름 문구·세부 9 copy null·세부 14 c1 경로 단계 정정, 31.6절 주의, EditorTests 3 더함 |
| 20 | 2026-12-14 | 세부 1: 노출 필드 없는 설정 struct는 절을 만들지 않음(36장 PA2b 리뷰 — `PlacementUserSettings`가 빈 절로 보였다), 시험 하나 |
| 21 | 2026-12-16 | 세부 1: 절 이름·설명은 타입 메타데이터 Text(`TypeDisplayName`·`TypeHelp`), `SettingsSectionDesc` 이름·설명은 Text, 섹션 이름 낱말 나눔 없앰(표시 이름 없던 엔진 설정 struct 8개에 `DisplayName`) — Localization 6.2절 LZ5a3c |
| 22 | 2026-12-17 | 세부 16: 공개 프로젝트 설정 쓰기 `CanWriteProjectSettings`·`WriteProjectSetting`(UE SetGlobalDefaultGameMode + Section Save — 41.6절 3 WSP1d3), 31.5 `SettingsProjectWrite_*` |
| 23 | 2026-12-19 | 세부 3·31.6: 확정 값이 대상 층 아래 값과 같아진 필드는 쓰지 않고 층에서 지움(Config `ExportBelowLayer` 더함) — 되돌리기 화살표가 값을 되돌리면 사라짐(Strata STD238 — 사용자 보고), 시험 `SettingsSession_UserFieldWritesAndUndoRestores` 늘림 |
| 24 | 2026-12-23 | 세부 17: 다른 편집기 화면이 설정 절 하나를 고치는 `EditSection`·`SettingsSectionEditing`(MeshEditor 13.7절 — 물리 세션 개정) |
| 25 | 2026-12-23 | 세부 10: 쓰기와 지우기가 섞인 편집에서 앞서 쓴 멤버를 바깥 변경으로 잘못 보아 실행 취소 기록을 비우던 결함을 고침, 시험 하나(MX5d 리뷰 — 물리 세션 개정) |
| 26 | 2026-12-25 | 세부 18: 다른 편집기가 설정 절을 바로 여는 `ShowSection`(MaterialEditor ME6e 요청) |
