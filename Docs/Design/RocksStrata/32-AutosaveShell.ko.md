## 32. 자동 저장 셸 연결(ST5h 상세 설계)

ST5h(09장)의 기준이다. 31장 STD134가 미룬 자동 저장의 셸 연결을 정한다. 백엔드 `AutosaveService`(19장 19.7절, ST4e4)는 끝났지만 셸이 만들지도 부르지도 않는다. 이 장은 설정(주기 등), 셸 수명·프레임 Tick, 경고 알림, 시작 때 복구 창을 정한다. 상태: 개정 9(2027-01-02 — 쓸 것이 없으면 알리지 않음).

### 32.1 확인한 사실

- UE 5.8(로컬 클론 `C:\github\UnrealEngine`, 경로는 `Engine/Source/Editor/UnrealEd/` 아래):
  - **수명.** `UUnrealEdEngine` 초기화가 `PackageAutoSaver->LoadRestoreFile()`(`Private/UnrealEdEngine.cpp` 105행)를 부르고, 에디터 초기화 끝(`FUnrealEdMisc::OnInit`, `Private/UnrealEdMisc.cpp` 376행)이 `OfferToRestorePackages()`를 부른다. 엔진 Tick이 남은 시간을 센다.
  - **복구 묻기**(`Private/PackageAutoSaver.cpp` 673–697행).
    - 자동화 시험·unattended 실행은 묻지 않는다(`HasPackagesToRestore` 거짓). 그때도 복구 파일은 "복구 꺼짐"으로 다시 쓴다(지난 사본을 버린다).
    - 복구에 실패하면 복구 파일을 남긴다(`PR_Failure`). 고르기·건너뛰기는 복구 파일을 끈다.
  - **복구 창**(`Private/PackageRestore.cpp`).
    - 모달 창 "Restore Packages"(1000×550)다. 안내 "Unreal Editor detected that it did not shut-down cleanly and that the following packages have auto-saves associated with them.\nWould you like to restore from these auto-saves?"(354행)가 위에 있다.
    - 목록 열은 고르기 칸·"Package Name"·"Package File"·"Autosave File"이다. 고르기는 처음에 켜져 있다. 사본이 원래 파일보다 오래되면 경고 그림과 툴팁 "The auto-saved file is older than the file it restores. You could lose work if the file was updated or modified after the crash but before the Editor was restarted."(209행)를 단다.
    - 단추는 "Restore Selected"·"Skip Restore"(377·386행)다.
    - 복구는 사본을 원래 파일 위에 복사하고, 열린 패키지는 내렸다가 다시 읽는다. 실패한 패키지는 메시지 창 "Failed to restore packages!"에 "The following packages could not be restored:" 목록으로 보인다(730–734행).
  - **경고 알림**(`PackageAutoSaver.cpp` 1240–1430행).
    - 남은 시간이 `AutoSaveWarningInSeconds`보다 작으면 알림을 띄운다. 켜짐·데모·PIE 조건을 보고, 저장할 것이 없거나(`DoPackagesNeedAutoSave`) 저장할 수 없는 상태(메뉴·모달·느린 작업)면 띄우지 않고 남은 시간을 경고 시간으로 늦춘다.
    - 글은 "Autosave in {TimeInSecondsUntilAutosave} seconds"(대상 하나), "Autosave in {TimeInSecondsUntilAutosave} seconds for {DirtyPackagesCount} items"(그 밖)다. 마감이 지나면 "Autosave pending"이다. 프레임마다 글을 고친다.
    - 단추 "Cancel"(툴팁 "Postpone Autosave" — 타이머를 처음으로)과 "Save Now"(툴팁 "Force Autosave" — 바로 저장)를 단다. 폭은 240, fire-and-forget 아님, 큰 글꼴·throbber·성공/실패 그림 없음, 상태는 Pending이다.
    - 닫을 때 글과 상태: 저장 "Saving"(Success), 미룸 "Autosave postponed"(None), 실패 "Auto-save failed. Please check the log for the details."(Fail), 할 것 없음 "Already auto-saved."(None)이다. 그 뒤 사라진다.
  - **설정**(`Classes/Settings/EditorLoadingSavingSettings.h` 94·170–199행).
    - `UEditorLoadingSavingSettings`(config `EditorPerProjectUserSettings` — 사용자·프로젝트별), 범주 AutoSave다.
    - 필드: "Enable AutoSave"(`bAutoSaveEnable`), "Save Maps", "Save Content", "Frequency in Minutes"(ClampMin 1), "Interaction Delay in Seconds"(ClampMin 15), "Warning in seconds"(ClampMin 0, UIMax 20), "Maximum number of AutoSaves"(BackupAndRestore 방식 — 고급).
- Rocks:
  - `AutosaveService`(EditorBackend `Documents/`)는 시각을 넘겨받는 `Tick(now)`, `NoteInteraction`·`NoteWarningShown`·`SetShellBusy`, `IsWarningDue`·`NextDue`, `LoadRestoreTable`·`Restore`·`Discard`, `ForgetPackage`, `Shutdown(clean)`을 가진다(19.7절).
    - 복구는 원래 파일을 덮지 않는다. 사본에서 같은 id 패키지를 열어(`EditorPackageSet::OpenFromCopy`) dirty로 두고, 사용자가 저장한다. 원래 파일이 바뀌었으면 `StaleAutosave`로 거부한다.
    - 고르지 않은 항목은 `pending`으로 남는다(ST4e4c 리뷰 — 정상 종료 뒤에도 다음 세션이 다시 묻는다).
  - `AutosaveSettings`는 반사 없는 plain struct다(초 단위 `intervalSeconds`). 설정 화면에 보이지 않는다.
  - 셸(`RunWindows`, `EditorFrameworkModule.cpp`)은 에셋 재료(`ShellAssets`)·레벨 재료(`ShellLevels`)를 만들고, 레벨 세션을 에셋 세션 closer로 건다(`ShellLevels.cpp` 76행). 프레임마다 background update(설정 Sync·에셋 감시·레벨)와 frame update(진행 창·다시 빌드 창)를 부른다.
  - 자동 저장 참여자는 `AssetEditing::Autosave()`와 `WorldDocument::Autosave()`다. 셸에 `AssetEditing` 소유자는 없다(에셋 편집기 전). 레벨 문서는 `EditorLevelSession::Document()`가 연 동안 준다.
  - 입력 전처리기 `ui::Application::AddInputPreprocessor`(UI 툴킷 44.2절)가 라우팅보다 먼저 모든 포인터·키 사건을 본다.
  - 사람 없는 실행(self-test·snapshot)은 사용자 파일을 쓰지 않는다(20장 STD36). self-test는 사용자 프로젝트를 주면 콘텐츠를 바꾸지 않는다(23장 STD58).

### 32.2 결정

| ID | 결정 | 이유 |
|---|---|---|
| STD140 | **설정은 Editor Preferences "Loading & Saving" 절이다.** `AutosaveSettings`를 설정 struct로 바꾼다(`Settings(Branch = "Editor", Section = "LoadingSaving")`, 범주 "Auto Save", 모든 멤버 `UserConfig`). 필드와 표시 이름은 UE와 같다. 주기는 분 단위 `intervalMinutes`(Min 1)로 바꾼다(UE "Frequency in Minutes"). 조작 미룸은 Min 15, 경고는 Min 0·SliderMax 20이다(UE UIMax). Maximum number of AutoSaves는 두지 않는다(Rocks는 패키지당 사본 하나 — 31.6과 같은 한계 목록) | UE 대응, 사용자 층(사용자·프로젝트별)이 UE `EditorPerProjectUserSettings`와 같다 |
| STD141 | **셸 자동 저장 재료 `ShellAutosave`(EditorFramework private `Shell/`)를 둔다.** 프로젝트가 열린 사람 실행만 서비스를 만든다. 엔진 전용·사람 없는 실행은 만들지 않는다(복구 표도 읽지 않는다 — UE unattended처럼 버리지도 않는다: self-test 프로젝트는 새로 만들고, snapshot은 엔진 전용이다) | 사용자 파일 불변(STD36·STD58) |
| STD142 | **Tick은 frame update에서 부른다**(background update는 live resize 바로 그리기에서도 불린다 — 사본 쓰기를 그 안에서 하지 않는다). 시각은 `DateTime::UtcNow()`다. 조작은 주 창 입력 전처리기가 `NoteInteraction`으로 알린다(소비하지 않는다). 바쁨은 모달 창이 있거나 진행 창이 열렸거나 팝업(메뉴)이 열린 프레임이다 | UE `CanAutoSave`와 같은 조건 |
| STD143 | **경고 알림은 UE와 같다.** `IsWarningDue`가 참이 된 첫 프레임에 띄우고 `NoteWarningShown`을 부른다. 단추 Cancel(미룸 — 서비스 `Postpone(now)`)과 Save Now(바로 — 서비스 `RequestNow()`)를 단다. 대상 수는 세지 않는다(서비스가 Tick 전에 대상을 확정하지 않는다 — 참여자 미룸): 글은 "Autosave in {Seconds} seconds"(복수 규칙)와 마감 뒤 "Autosave pending"이다. 닫기 글·상태는 UE와 같고, 저장 성공 글은 "Autosaved"다(Rocks는 Tick 안에서 쓰기를 끝낸다 — "Saving"은 진행 중이라는 뜻이라 맞지 않다) | UE 대응, Rocks 동기 쓰기 |
| STD144 | **복구 창은 UE 구조를 따르되 Rocks 복구 의미를 보인다.** 모달 창 "Restore Assets"(Rocks 용어 — 에셋)에 안내, 고르기 목록(에셋 경로·자동 저장 시각·상태), Restore Selected·Skip Restore다. Restore Selected는 고른 항목을 `Restore`하고 고르지 않은 항목을 `Discard`한다. Skip Restore는 모두 `Discard`한다(UE와 같다 — 다음 세션에 다시 묻지 않는다). 실패한 항목은 남기고(다음 세션이 다시 묻는다 — UE `PR_Failure`와 같다) 메시지 창으로 알린다 | UE 대응, 서비스의 pending 의미를 UI가 정한다 |
| STD145 | **복구한 레벨은 레벨 편집기로 연다.** 복구 항목 중 레벨이 있으면 첫 레벨(복구 순서)을 `ShellLevels::OpenLevel`로 연다(편집 레벨은 하나다). 나머지 레벨·에셋은 집합에 열린 dirty 패키지로 남는다(Asset Browser가 dirty로 보인다 — 저장은 사용자 몫) | 사용자가 복구한 작업을 바로 본다 |

### 32.3 구조

- EditorBackend:
  - `AutosaveSettings`(설정 struct — STD140). 서비스가 받는 값은 그대로 이 struct다. 기본값 상수는 분·초 이름으로 바꾼다(`AutosaveDefaultIntervalMinutes` 10).
  - `AutosaveService` 보강: `Postpone(now)`(다음 마감 = now + 주기, 경고 표지 지움 — UE `ResetAutoSaveTimer`), `RequestNow()`(다음 Tick이 마감으로 본다 — 조작 미룸 없음, 바쁨 미룸은 그대로 — UE `ForceAutoSaveTimer`), `CarriedEntries(Array<const AutosaveEntry*>&)`(복구 창 목록).
- EditorFramework 모듈: `RegisterSettings`가 `AutosaveSettings`를 등록한다(셸이 자동 저장을 소유한다).
- 셸 `ShellAutosave`(`Shell/ShellAutosave.h/.cpp`).
  - 재료: 에셋 세션 집합·layout·파일 시스템, 레벨 세션(없을 수 있다 — 시험), 알림, 설정 문맥(없을 수 있다).
  - 수명: `RunWindows`가 레벨 재료 뒤에 만든다. 창 집합이 부서지기 전에 창과 끊는다. 정상 끝(`windows.Run` 반환)에서 `Shutdown(true)`다. 비정상 끝(오류 반환)은 `Shutdown`을 부르지 않는다(표가 복구 켜짐으로 남는다 — 다음 실행이 묻는다). 어느 쪽이든 서비스를 부수기 전에 레벨 세션에서 뗀다(`SetAutosave(nullptr)`).
  - 참여자·정리(개정 2): `EditorLevelSession::SetAutosave(AutosaveService*)`가 맡는다. 레벨 문서 수명을 아는 곳이 레벨 세션뿐이기 때문이다(관찰자 `OnLevelChanged`는 문서를 부순 뒤에 불린다 — 셸이 세대를 보고 떼면 그 사이 서비스가 부서진 문서를 가리킨다). 레벨 세션은 문서를 시작·등록한 뒤 `Autosave()`를 걸고, 문서를 부수기 전에 뗀다. 레벨 저장 성공 뒤와 패키지를 닫은 뒤(`Close`·`ClosePackage` — 레벨이든 다른 패키지든) `ForgetPackage`를 부른다(표를 바로 맞춘다 — Tick 정리 단계를 기다리지 않는다). `ForgetPackage` 오류는 Warning이다(서비스가 시작 전·Shutdown 뒤면 부르지 않는다). 셸 closer는 그대로 레벨 세션이다.
  - 설정: 시작 때 config의 `AutosaveSettings`를 읽어 `SetSettings`, 설정 Sync 알림(`OnSynced`)에 그 형식이 있으면 다시 읽는다. config 값이 없으면(형식 미등록) Warning과 기본값이다.
  - 알림: 경고·닫기(STD143). 쓰기 실패는 닫기 글 Fail이고 원인은 서비스 Warning 로그다.
- 셸 `AutosaveRestoreWindow`(`Shell/AutosaveRestoreWindow.h/.cpp` — 모달 창 내용, 다시 빌드 창과 같은 틀).
  - 첫 프레임 뒤(창을 보인 뒤) `LoadRestoreTable`이 참이면 연다.
  - 목록 행: 고르기 칸(처음 켜짐), 논리 경로, 자동 저장 시각(지역 시각을 UI 언어 표기로 — Projects 패널과 같은 공용 표기 `MakeShellTimeText`, 30장 세부), 상태 글("New asset" — 원래 파일 없음).
  - 창은 행 목록(`AutosaveRestoreRow` — id·경로·시각·새 에셋)만 그린다. 복구·버리기는 `ShellAutosave::ApplyRestore(고른 id)`(고른 항목 `Restore`, 나머지 이어받은 항목 `Discard`, 실패 행·첫 복구 레벨 보고)와 `SkipRestore()`(모두 `Discard`)가 한다(창 없이 EditorTests가 시험한다, 개정 4).
  - 창 X·Escape는 결정 미룸이다: 아무것도 부르지 않는다(항목은 pending으로 남아 다음 실행이 다시 묻는다 — 사본을 잃지 않는 쪽. UE는 창 닫기를 `PR_Declined`로 보고 복구 파일을 지운다 — `PackageRestore.cpp` 660행·`PackageAutoSaver.cpp` 683–694행).
  - 단추 결과로 `Restore`·`Discard`를 부르고 창을 닫는다. 실패 목록은 `MessageDialog`(Ok, Warning) "Failed to restore assets"에 "The following assets could not be restored:" + 경로와 원인 이름이다.

### 32.4 세부

1. **설정 struct.** `AutosaveSettings` 필드는 `enabled`("Enable AutoSave"), `levels`("Save Maps" — UE 이름), `assets`("Save Content"), `intervalMinutes`("Frequency in Minutes"), `interactionDelaySeconds`("Interaction Delay in Seconds"), `warningSeconds`("Warning in seconds")다. 새 `ROCKS_PROPERTY`·`ROCKS_STRUCT`는 안정 ID를 등록한다(RMC2100). 서비스의 `intervalSeconds` 사용처는 `intervalMinutes * 60`으로 바꾼다(시험 포함 — 하위 호환 없음).
2. **Postpone·RequestNow.** `Postpone(now)`: 켜졌으면 다음 마감 = now + 주기, 경고 표지·RequestNow 표지를 지운다. `RequestNow()`: 표지를 켠다. Tick은 표지가 켜져 있으면 마감 판정을 참으로 보고 조작 미룸을 건너뛴다(바쁨·참여자 미룸은 그대로 — 표지는 쓰기를 마친 Tick에서 지운다). Start 전·Shutdown 뒤는 아무것도 하지 않는다.
3. **셸 Tick 순서**(frame update): `SetShellBusy` → 경고 알림(띄우기·글 고치기·마감 뒤 pending 글) → `Tick(now)` → 결과로 알림 닫기(Ran: 실패 수 > 0 Fail, 쓴 수 > 0 Success "Autosaved", 둘 다 0 "Already auto-saved."; Disabled: 알림이 있으면 미룸 글로 닫음). Tick 오류(NotReady 아님)는 Error 로그다.
4. **조작.** 전처리기는 모든 포인터 사건(이동·누름·뗌·휠)과 키 사건을 조작으로 센다. UE `FSlateApplication::SetLastUserInteractionTime`도 키 Down·Up, 마우스 누름·뗌·두 번 누름·휠, 합성이 아닌 마우스 이동, 창 활성화에서 부른다(`Runtime/Slate/Private/Framework/Application/SlateApplication.cpp` 4989–7147행).
5. **복구 창 흐름.** 항목이 0이면 열지 않는다. 열린 동안 자동 저장은 바쁨이다(모달). Restore Selected 뒤 레벨이 있으면 STD145. `Restore`·`Discard`의 오류(OutOfMemory 등)는 Error 로그와 실패 메시지 창이다. 고른 항목이 없는 Restore Selected는 Skip Restore와 같다. 레벨 판정은 복구한 패키지 대표 객체가 `LevelAsset`인지다(`Resolve<LevelAsset>` — TypeMismatch면 레벨 아님).
6. **self-test.** 셸 self-test가 서비스 없는 실행임을 보고(STD141), 복구 창을 시험 항목(가짜 항목 둘 — 원래 파일 있음·새 에셋)으로 만들어 캡처 `AutosaveRestore.ppm`을 남긴 뒤 Skip으로 닫는다(서비스를 부르지 않는 보기 시험 모드). 경고 알림은 시각을 넘기는 EditorTests가 본다.

### 32.5 시험

- EditorTests:
  - `AutosaveService_PostponeAndRequestNow`: Postpone이 마감을 미루고 경고 표지를 지움, RequestNow가 조작 미룸을 건너뜀·바쁨은 미룸.
  - `AutosaveService_*` 기존 시험을 분 단위로.
  - `ShellAutosave_WarningAndClose`: 시각을 넘겨 경고 알림이 뜨고 글이 줄고, Cancel이 미루고(Postponed 글), Save Now가 다음 Tick에 쓰고(Success 글), 실패는 Fail 글.
  - `ShellAutosave_SettingsFollowConfig`: 사용자 층 값 바꾸기 → Sync → 서비스 설정.
  - `EditorLevelSession_AutosaveParticipant`(개정 2 — 레벨 세션 시험): 레벨 열기·닫기에 참여자가 걸리고 떨어짐(닫은 뒤 Tick이 레벨 사본을 쓰지 않음), 저장 뒤·버리고 닫은 뒤 ForgetPackage, `SetAutosave(nullptr)`가 뗌.
  - `ShellAutosave_RestoreChoices`(개정 5 — 창은 모달 host가 있어야 해 창 없이 `ShellAutosave`로): 지난 세션 사본으로 행, 미루기는 버리지 않음, 고른 항목 Restore·나머지 Discard, 사본이 사라진 항목은 실패로 남음, Skip은 모두 Discard.
- Strata self-test: 세부 6, 캡처 직접 확인.

### 32.6 한계·UE와 다른 점

- 복구는 원래 파일을 덮지 않고 dirty 패키지로 연다(19.7절). UE는 사본을 원래 파일 위에 복사한다.
- 패키지당 사본 하나다(UE BackupAndRestore 방식의 여러 판 보관 없음).
- 경고 글에 대상 수가 없다(STD143).
- 버전 관리 checkout은 없다(31.6과 같다).
- 조작은 주 창 입력만 센다(띄운 독 창의 입력은 세지 않는다 — 창마다 Application이 따로다).
- 에셋 편집기가 없어 복구한 에셋은 Asset Browser의 dirty 표시로만 보인다(에셋 편집기 단계에서 연다).

### 32.7 단계

| 단계 | 내용 | 시험 |
|---|---|---|
| ST5h1 | 백엔드: `AutosaveSettings` 설정 struct(분 단위)·`Postpone`·`RequestNow`·`CarriedEntries`, EditorFramework `RegisterSettings` — 끝(EditorBackend 안정 ID manifest 새로) | EditorTests(`AutosaveService_*` 12·`WorldDocument_AutosavesLevelCopies`), Strata self-test |
| ST5h2 | 레벨 세션 `SetAutosave`(참여자·ForgetPackage), 셸 `ShellAutosave`: 수명·Tick·조작·바쁨·설정 따르기·경고 알림 — 끝 | EditorTests(`ShellAutosave_*`·`EditorLevelSession_AutosaveParticipant`), Strata 빌드 |
| ST5h3 | 복구 창 `AutosaveRestoreWindow`·첫 프레임 열기·레벨 열기 — 끝 | EditorTests(`ShellAutosave_RestoreChoices`), Strata self-test |
| ST5h4 | self-test(세부 6)·캡처 확인 — 끝 | Strata self-test |

### 32.8 개정 이력

| 개정 | 날짜 | 내용 |
|---|---|---|
| 1 | 2026-12-11 | 설계: UE PackageAutoSaver·PackageRestore·LoadingSaving 설정 확인 사실, STD140–STD145, 구조·세부·시험·한계, 단계 ST5h1–ST5h4 |
| 2 | 2026-12-11 | 참여자 걸기·떼기와 `ForgetPackage`를 `EditorLevelSession::SetAutosave`로 옮김(문서를 부순 뒤 불리는 관찰자로는 늦다), 셸 closer 감싸기 없앰, 레벨 참여자 시험을 레벨 세션 시험으로 |
| 3 | 2026-12-12 | ST5h2 구현 기록(32.9절), 한계에 팝업 바쁨·주 창 조작 |
| 4 | 2026-12-12 | ST5h3 세부: 창은 행 목록만, 복구·버리기는 `ShellAutosave::ApplyRestore`·`SkipRestore`, 창 X는 결정 미룸, 시각은 지역 시각 공용 표기(Core `DateTime::TryToLocal` 새로), 고른 것 없는 Restore는 Skip |
| 5 | 2026-12-12 | ST5h3 구현 기록(32.9절), 복구 시험을 `ShellAutosave_RestoreChoices`로 |
| 6 | 2026-12-12 | ST5h4 구현 기록(32.9절) |
| 7 | 2026-12-12 | 열린 메뉴 바쁨(STD142 그대로): UiFramework `UiWindowSet::AnyMenusOpen`(UE `AnyMenusVisible`, UiToolkit 44.6절)이 생겨 한계에서 뺐다. 트리를 순회하므로 서비스 `IsDue(now)`가 참인 프레임에만 묻는다 |
| 8 | 2026-12-14 | 38장 STD205: `AutosaveSettings`를 `LoadingSavingSettings`로 이름을 바꾸고 Startup 범주(`loadLevelAtStartup`)를 더한다(`lastLevel`은 별도 struct `EditorStartupSettings` — 38장 개정 3)(UE `UEditorLoadingSavingSettings` 한 클래스 — 같은 `LoadingSaving` 섹션을 둘로 등록할 수 없다). 이 장의 `AutosaveSettings`는 그 struct의 Auto Save 범주를 뜻한다. 시작 레벨은 자동 저장 복구가 끝난 뒤 연다(38장 세부 1) |
| 9 | 2027-01-02 | 고친 것이 없어도 주기마다 "Autosave pending" 알림이 뜨던 결함을 고침. 쓸 것이 있을 때만 알린다(19.7절 `IsWarningDue`) |

### 32.9 구현 기록

- **ST5h2**(2026-12-12):
  - `EditorLevelSession::SetAutosave`: 열린 문서가 있으면 새 서비스에 먼저 걸고 앞 서비스에서 뗀다(걸기 실패는 그대로 둔다). `Open`은 문서 등록 뒤 걸고(실패하면 열기 실패 정리), `Teardown`과 열기 실패 정리는 문서를 부수기 전에 뗀다. `Save` 성공, `Teardown`의 패키지 닫기 성공, `ClosePackage`의 다른 패키지 닫기 성공 뒤 `ForgetAutosaved`(서비스가 시작 전·Shutdown 뒤면 않는다, 오류는 Warning).
  - `ShellAutosave::Start`는 복구 표를 먼저 읽는다(`LoadRestoreTable` — Start 뒤에는 부를 수 없고, 읽지 않고 시작하면 다음 표 쓰기가 지난 세션 표를 덮는다). 결과는 `HasPendingRestore`이고 복구 창은 ST5h3이다. 그다음 설정 읽기 → `OnSynced` 구독 → 레벨 세션 걸기 → 서비스 Start 순이다(시작한 서비스는 되돌릴 수 없어 마지막에 둔다 — 실패하면 앞의 것을 뗀다).
  - 경고 글은 남은 초(올림)가 바뀔 때만 고친다. Cancel은 마지막 Tick 시각으로 `Postpone`한다(단추 콜백에는 시각이 없다 — 한 프레임 차이). 소멸자는 떠 있는 경고를 None 상태(단추 숨김)로 사라지게 한다(설정 화면 재시작 알림과 같은 방식).
  - `RunWindows`: 프로젝트가 열린 사람 실행만 만든다. 시작 실패는 Error와 자동 저장 없이 계속이다. frame update에서 Tick(바쁨 = 모달 창 또는 진행 창), 주 창 입력 전처리기가 조작, `windows.Run` 정상 반환 뒤 `Shutdown`이다.
  - 시험: `ShellAutosave_WarningAndClose`·`ShellAutosave_SettingsFollowConfig`(EditorFramework 시험 묶음이 AssetTestFixtures를 보게 `FoundationTests.Build.cs` 시험 묶음 표에 더함), `EditorLevelSession_AutosaveParticipant`. 실제 실행(프로젝트 인자)에서 "Autosave started (every 10 minutes, enabled)" 확인.
- **ST5h3**(2026-12-12):
  - `ShellAutosave::RestoreRows`·`ApplyRestore`·`SkipRestore`·`DeferRestore`가 결정을 맡는다. `ApplyRestore`는 고른 이어받은 항목을 `Restore`, 나머지 이어받은 항목을 `Discard`하고 실패(다음 실행이 다시 묻는다)는 Warning 한 줄씩, 요약은 Info다. 첫 레벨은 연 패키지의 대표 객체를 `Resolve<LevelAsset>`로 본다.
  - `AutosaveRestoreWindow`(`Shell/`): 첫 프레임 Tick이 `HasPendingRestore`면 행을 읽어 CustomDialog(Restore Selected·Skip Restore)를 연다. 행은 체크 상자(경로, 기본 켬)·자동 저장 지역 시각·"New asset"이다. 닫힘: Restore → `ApplyRestore` 뒤 첫 레벨을 `ShellLevels::OpenLevel`, 실패 항목은 Warning MessageDialog(경로·오류·진단 코드), Skip → `SkipRestore`, X·Escape·창 떼기 → `DeferRestore`. 행 읽기·창 열기 실패는 Error와 미룸이다.
  - 지역 시각 표기 `MakeShellTimeText`(`Shell/ShellTimeText` — 현지화 5.7절 LZ8)를 Projects 목록과 같이 쓴다(지역 변환 실패는 Warning과 UTC + " UTC").
  - 시험: `ShellAutosave_RestoreChoices`(사본이 사라진 항목은 NotFound·MissingFile로 실패). Strata 빌드·self-test 통과. 창 화면 확인은 ST5h4 self-test 캡처다.
- **ST5h4**(2026-12-12):
  - `CheckAutosaveRestoreWindow`(셸 self-test): self-test에 자동 저장이 없음을 보고(`RunShellSelfTest`가 `ShellAutosave*`를 받는다), 보기 시험 행 둘(레벨·새 에셋)로 창을 열어 모달·행·고르기 풀기·범위 밖 NotFound·단추 둘을 본 뒤 캡처 `AutosaveRestore.ppm`을 쓰고 Skip Restore로 닫는다. 캡처를 직접 확인했다(제목·안내 글·열 머리·행 둘의 지역 시각·"New asset"·단추).
  - 고친 것: 열 머리 행을 빈 asset id로 가리던 것을 명시 인자(null 행)로 바꿨다(보기 행은 id가 없다). 빈 상태 글은 빈 값 Text다(빈 `Text{}`는 레이블 묶기가 InvalidArgument로 거절한다).
- **열린 메뉴 바쁨**(개정 7, 2026-12-12): frame update의 바쁨은 모달 창, 진행 창, 그리고 마감이 된 프레임(`ShellAutosave::IsDue` — 켜짐이고 마감이 지났거나 Save Now 요청)의 `UiWindowSet::AnyMenusOpen()`이다(모든 창의 메뉴·콤보·하위 메뉴·오류 표지 — UE `AnyMenusVisible`). 순회 비용 때문에 마감 전 프레임은 묻지 않는다. 시험 `AutosaveService_IsDueFollowsDeadline`.
