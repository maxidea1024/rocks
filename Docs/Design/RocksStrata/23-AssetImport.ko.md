## 23. 임포트·재임포트(ST8c 상세 설계)

ST8c(09장)의 기준이다. Asset Browser(22장)에서 OS 파일을 프로젝트 콘텐츠로 임포트하고, 임포트한 에셋을 원본에서 다시 임포트한다. 진입점은 셋이다: 도구 막대 Import 단추(OS 파일 열기 대화상자), 탐색기에서 끌어 놓기, 문맥 메뉴(Import·Reimport·Reimport with New File). 진행 표시는 SP-AP3을 기다린다(23.7절). 상태: 개정 4(2026-12-08 — DesktopDialogs API 세부). 개정 3(임포트 undo 전 닫기). 개정 2(교차검증 반영). 개정 1(설계).

### 23.1 확인한 사실

설계 시점(1fc83f1e3) 코드 기준이다.

| 사실 | 근거 | 설계에 주는 영향 |
|---|---|---|
| `AssetService::Import(lock, path, sources, importer, assignments, diagnostics, result, warnings, failure, ids)`가 원본을 읽고 임포터로 출력을 만들어 ImportRecord와 함께 저장한다. 임포터 이름이 비면 첫 원본 확장자의 기본 임포터다. 저장 전에 실패하면 아무것도 쓰지 않는다. 출력은 주 출력과 `<path>_<key>` 추가 출력이고, 결과(`AssetImportResult`)에 id·경로가 모두 있다. 점유된 경로(색인·별칭·디스크·새 패키지)는 `DuplicatePath` / `AlreadyExists`다 | `AssetDatabase/AssetService.h` | 새 임포트 하나 = 서비스 `Import` 한 번. 만든 패키지 목록은 결과에서 얻는다(되돌리기 단계) |
| `Reimport(lock, path, overrides, assignments, …, replaceSources)`는 소유 기록의 임포터로 출력을 제자리 갱신한다(id 유지). `replaceSources`면 overrides가 새 원본 전체다(역할 없는 원본 하나는 유일한 고정 역할). 기록이 없거나 참조 기록이면 `InvalidArgument`, 출력이 열려 있으면 `Busy`다. 이미 저장한 기존 출력은 실패해도 새 내용으로 남는다(다시 하면 수렴) | 같은 곳 | 재임포트·"새 파일로 재임포트"·충돌 시 Overwrite가 모두 이 연산이다. 열린 출력은 먼저 닫아야 한다 |
| `ImportStatus(target, out)`가 패키지를 열지 않고 ImportRecord를 읽어 임포터·원본 상태(None·SourceChanged·MissingSource·InvalidSource)를 준다. 원본마다 크기를 보고 같으면 SHA-256을 센다(디스크 읽기). 잠금을 잡지 않는다 | 같은 곳 | 메뉴를 열 때마다 부르기엔 무겁다 — 판정은 색인 요약으로(아래), 상태 표시가 필요할 때만 |
| 색인 항목에 ImportRecord 요약 `AssetIndexImportSummary{present, owner, importerId, importerName, importerVersion, outputs}`가 있다(소유 기록이면 owner = 항목 id, outputs = 출력 id). `AssetIndex::FindByOwner(owner, out)`가 참조 기록 항목(추가 출력)을 준다 | `AssetDatabase/AssetIndex.h` | Reimport 켜기·충돌의 "같은 임포터" 판정·재임포트 전 닫을 출력 목록을 디스크 읽기 없이 정한다 |
| `AssetImporterTable`은 `FindById`·`FindByName`·`FindByExtension`(기본 확장자, ASCII 대소문자 무시)과 `Count`만 있다. 등록 임포터를 하나씩 볼 수단이 없다 | `AssetDatabase/AssetImporter.h` | 파일 열기 대화상자의 형식 필터를 만들려면 열거 API가 필요하다(23.3절) |
| 서비스 설정(`AssetServiceConfig`)에는 임포터 표만 있다. 예약 인자 번역기(`AssetImportTranslator`)는 명령 문맥(`AssetCommandContext`)에만 있고 명령이 직접 불러 임포터 이름·원본·옵션 대입을 얻은 뒤 `Import`에 넘긴다. 텍스처 번역기 `TranslateTextureImportArguments`는 예약 인자가 없어도 원본 하나가 DDS면 머리의 차원으로 임포터를 고른다(큐브 DDS → `texture_cube_file`) | `AssetDatabase/AssetImportArguments.h`, `AssetCommandlets/AssetEditCommandlet.cpp`, `TextureTools/TextureImport.h` | 세션도 번역기를 직접 부른다(서비스에 넘기지 않는다) |
| 제품 임포터 묶음(`ProductImporters` — 텍스처 9·사운드·임펄스 응답·커브 5·머티리얼 텍스트, 교환 임포터)과 `RegisterProductImporters`는 `Programs/Commandlet/Private/Common/CommandletHost.cpp` 안에 있다 | `CommandletHost.cpp` | 에디터와 명령 도구가 같은 묶음을 쓰도록 공용 모듈로 옮긴다(STD42와 같은 까닭) |
| Unreal 교환 임포터는 플러그인 모듈(`Engine/Plugins/Importers/UnrealExchange`)이고 기본 확장자가 없다(이름으로만 고른다 — 교환 명령이 묶음 단위로 부른다). 엔진 모듈은 플러그인에 의존할 수 없다 | `UnrealExchange.Build.cs`, 빌드 대상 BD39 | 공용 묶음에 넣지 않는다. 끌어 놓기·파일 열기로는 어차피 고를 수 없다(23.7절) |
| 에디터 에셋 세션은 임포터 표 없이 서비스를 연다(`EditorAssetSession::Open` 주석 "임포터 없음 — ST8c") | `EditorBackend/AssetEditing/EditorAssetSession.h` | 세션 설정에 임포터 표·번역기를 더한다 |
| 되돌리기 기록 단계는 Move·Duplicate·Delete 셋이다. 복제 되돌리기는 사본을 휴지통으로(같은 기록의 사본 id를 peers로), 다시 하기는 휴지통에서 되살리기다. 종류를 가르는 곳: 세션 `UndoStep`·`RedoStep`·`CollectPeers`·`TouchedPath`·undo의 "휴지통 파일 없는 사본 단계 빼기", 기록부의 redo 목록 정리·상한 때 휴지통 지우기(`AssetOperationHistory.cpp`), 화면 `OperationText`·`HistoryLabel`·`CollectReplaySelect`·`Classify`(undo ReferencedBy → ReferencedSince) | `AssetOperationStep.h`, `EditorAssetOperations.cpp`, `AssetOperationHistory.cpp`, `AssetBrowserActions.cpp` | 임포트로 만든 패키지도 같은 방식으로 되돌린다(새 종류 Import — 위 자리 모두) |
| OS 파일 끌기는 `UiWindowSet::SetOsFileDragEnabled(true)`로 켜야 창마다 처리기가 걸리고, 요소는 `OsFileDragOperation`을 `OnDragOver`·`OnDrop`에서 받는다. Strata 셸은 아직 켜지 않는다(UiDemo만 켠다). `OleInitialize`는 Win64 창이 OS 끌기를 켤 때만 부른다 | `UiWindowHost/Window/UiWindowSet.h`, `PlatformWindow/Private/Win64/Win64Window.cpp` | 셸이 끌기를 켠다. 파일 열기 대화상자는 COM 초기화를 끌기에 기대지 않는다 |
| 엔진에 OS 파일 열기 대화상자가 없다(검색: `IFileOpenDialog`·`GetOpenFileName`·`FileDialog` 없음). `PlatformWindow`는 창 OS 핸들(`NativeHandle`)을 준다 | `PlatformWindow/Window.h` | 새 Developer 모듈로 만든다(STD55) |
| 논리 경로 구성 요소 규칙은 Core `ValidateNameComponent`(1–64 byte NFC, L*·N*·M*·'_'·'-', 첫 문자 L*·N*, Windows 예약 이름 거부)다. 규칙에 맞게 이름을 고치는 함수는 UnrealExchange 비공개 `AppendCleanComponent`(받지 않는 문자 '_', 첫 문자 접두, 예약 이름 접두, NFC, 길이 넘거나 규칙 때문에 바뀌면 해시 접미 — NFC만 달라진 것은 바뀜이 아니다)뿐이다 | `Core/Text/NameComponent.h`, `UnrealExchange/Private/ExchangePaths.cpp` | 파일 이름 → 에셋 이름 정리를 Core로 올려 둘이 함께 쓴다(공용 유틸리티를 두 번 만들지 않는다) |
| 원본 루트(프로젝트 원본 폴더 표) 밖의 절대 경로 원본은 기록에 절대 경로로 남고 서비스가 경고 `AbsoluteSourcePath`를 낸다 | `AssetService.h` Import 주석 | 탐색기에서 넣는 흔한 경우라 매번 Warning이면 로그가 쌓인다(STD56) |
| UE: Content Browser Import 단추는 `ImportAssetsWithDialog` — 팩토리 확장자로 "All Files (…)" + 형식별 필터를 만들고 `IDesktopPlatform::OpenFileDialog`(여럿 고르기, 부모 창, 마지막 임포트 폴더)를 연다. 끌어 놓기는 놓은 폴더(빈 자리면 지금 폴더)로 임포트한다. 같은 이름 에셋이 있으면 팩토리가 그 클래스를 받을 때 "Do you want to overwrite the existing asset?"(Yes·No·Yes All·No All — 제자리 덮어쓰기), 아니면 "Do you want to replace the existing asset?"(지우고 새로 임포트)를 묻는다. 같은 일괄 안의 같은 이름은 고유 이름으로 바꾼다. 재임포트는 문맥 메뉴 Reimport·Reimport With New File(`FReimportManager`). 임포트는 Transaction으로 되돌릴 수 없다 | UE 5.8 `AssetTools.cpp` 4150–4250·6492–6560행 | 충돌 묻기·같은 일괄 고유 이름·진입점을 따른다. 되돌리기는 UE보다 낫게 새 임포트를 되돌린다(STD51) |
| self-test(`RocksStrata --self-test`)는 프로젝트 없이(엔진 전용) 돌고 세션이 엔진 전용인지 단언한다(22.4절 8). 22장 self-test(트리·보기·동작 검사)는 엔진 콘텐츠를 전제하고 엔진 콘텐츠를 바꾸지 않는다. 프로젝트가 열리면 Show Engine Content 기본이 꺼짐이라 `/Engine`이 숨는다(UE 기본과 같다) | 22.4·22.7절, `AssetBrowserView.cpp` | 임포트 실행 확인에는 쓰기 가능한 프로젝트가 필요하고, 그때 22장 검사는 엔진 콘텐츠를 켜고 돌아야 한다(STD58) |

### 23.2 결정

| ID | 결정 | 대안 | 상태 |
|---|---|---|---|
| STD50 | **제품 임포터 묶음을 공용 Developer 모듈 `ProductAssetImporters`로 옮긴다.** `ProductImporterSet`(텍스처·사운드·임펄스 응답·커브·머티리얼 텍스트 임포터를 소유)과 `RegisterProductImporters(void* state, AssetImporterTable&, Array<AssetImporterRegistration>&)`(AssetImporterSetup 칸 모양). RocksCommandlet은 이 묶음을 부른 뒤 교환 모듈이 시작했으면 교환 임포터를 따로 더 건다(지금과 같은 순서·결과). 에디터 셸(`ShellAssets`)은 이 묶음만 건다 — 교환 임포터는 플러그인이고(BD39) 기본 확장자가 없어 화면에서 고를 수 없다 | 셸이 Commandlet 코드를 복사 — 두 곳이 어긋난다. `ProductAssetHooks`에 합침 — hook만 필요한 곳이 임포터 의존까지 끈다 | 확정(권장안) |
| STD51 | **세션 임포트 연산과 되돌리기.** `EditorAssetSessionConfig`에 `importers`(`AssetImporterTable*` — 서비스 설정에 넘긴다)·`importTranslator`(`AssetImportTranslator` — 세션이 쥐고 직접 부른다)를 더한다. 임포터 선택(`FindImporter`·`Import` 공통): 번역기가 있으면 예약 인자 없이 원본 하나로 불러 임포터 이름·원본·옵션 대입을 얻고, 이름이 비면 확장자 기본. 세션 연산: `Import(sourceFile, targetPath, report)`(새 임포트 — 쓰기 구간, 성공하면 만든 패키지마다 단계 Import 하나를 기록 하나에 남긴다), `Reimport(path, newSource, discardChanges, report)`(newSource가 비면 기록 원본, 아니면 원본 바꾸기 — `replaceSources`. 색인 요약의 출력과 `FindByOwner` 항목 중 열린 것을 먼저 닫는다 — dirty인데 버리기 아님이면 `Busy`와 `report.unsavedEdits`, closer가 있으면 그것으로), `ImportStatus(path, out, report)`(통과). 새 종류 `AssetOperationKind::Import`: before = 원본 OS 경로(표시용 — 논리 경로가 아니다), after = 만든 패키지 경로, id = 그 id. 되돌리기는 복제와 같다 — 기록의 Import·Duplicate id 모두를 peers로 휴지통 삭제, 다시 하기는 휴지통에서 되살리기. 단 undo는 단계 전에 아직 되돌리지 않은 Import 단계 id 중 열린 패키지를 모두 먼저 닫는다(`ClosePackages` — 재임포트와 같은 닫기: dirty인데 버리기 모드가 아니면 아무것도 하지 않고 `Busy`와 `report.unsavedEdits`). 열린 주 출력이 추가 출력을 메모리로 참조하면 서비스 삭제는 force여도 거부하기 때문이다(끊긴 참조가 저장되지 않게). 복제 단계는 사본끼리 참조하지 않으므로 22.5절 그대로(단계마다 닫기 — dirty 사본에서 멈추고 남은 단계부터 다시)다. 종류를 가르는 모든 자리(23.1절 표)를 "패키지를 만든 단계"(`CreatesPackage` — Duplicate·Import)로 바꾼다. 재임포트(덮어쓰기 포함)는 기록하지 않는다 — 제자리 갱신이라 옛 내용이 남지 않고(UE도 되돌리지 않는다) 지금 제품 임포터는 주 출력 하나만 만들어 경로·id가 그대로라 다른 기록을 깨지 않는다(추가 출력을 새로 만드는 임포터의 한계는 23.7절) | 임포트도 기록하지 않음(UE) — 잘못 놓은 파일을 지우려면 삭제 흐름을 따로 밟아야 한다. 재임포트 전 파일을 휴지통에 복사해 되돌림 — 추가 출력·EditAsset으로 고친 다른 에셋까지 묶어야 해 범위가 크다(23.7절 후속) | 확정(권장안) |
| STD52 | **대상 경로.** 대상 폴더는 Import 단추·빈 자리 문맥 메뉴면 지금 폴더, 끌어 놓기면 놓은 폴더(폴더 카드·트리 폴더 행, 빈 자리면 지금 폴더)다. `/Game` 아래만 받는다 — All·`/Engine` 아래에서는 Import가 꺼지고 놓기를 거부한다(엔진 콘텐츠는 엔진 작업자가 명령 도구로 넣는다). 이름은 파일 이름에서 마지막 확장자를 뗀 줄기를 Core `AppendCleanNameComponent`(23.3절, 접두 `ImportNamePrefix = "Asset"`)로 정리한 것이다(64 byte를 넘으면 code point 경계에서 자른다 — 해시 접미는 교환 경로 대응만 쓴다). 같은 일괄 안에서 이미 고른 이름과 비교 키가 같으면 복제 이름 규칙(22.3절 — `Rock` → `Rock1`)으로 바꾼다(UE `MakeUniqueObjectName`) | 사용자에게 이름을 먼저 묻기 — UE도 묻지 않는다, 바꾸려면 이름 바꾸기가 있다 | 확정(권장안) |
| STD53 | **이미 있는 이름.** 대상 경로가 색인 에셋이면 묻는다(UE 두 물음을 한 대화상자로). 판정은 색인 요약이다: 소유 기록(`present`, owner = 자기 id)이고 `importerId`가 이 파일이 고를 임포터(STD51 선택 — DDS 큐브도 바르게)의 id와 같으면 [Overwrite](새 원본으로 재임포트 — id·참조 유지, 대화상자에 "되돌릴 수 없다" 한 줄), 아니면 [Replace](세션 `Delete` Normal 뒤 새 임포트, 둘이 같은 묶음 기록). 둘 다 [Keep Both](같은 폴더 고유 이름 — 22.3절 복제 규칙)·[Skip]·[Cancel](남은 파일 모두 건너뜀 — 이미 한 것은 남는다)이 있고, "Apply to all remaining"(남은 충돌에 같은 답 — UE Yes All·No All) 체크가 있다. Overwrite·Replace 대상(그리고 Overwrite가 닫을 출력)에 열린 dirty가 있으면 실행 전에 편집 버리기를 한 번 묻는다(삭제·재임포트와 같은 물음). Replace의 새 임포트가 실패하면 같은 묶음 안에서 지운 에셋을 휴지통에서 되살리고 그 삭제 단계를 대기 기록에서 뺀다(옛 에셋만 사라지지 않게 — 되살리기도 실패하면 Error와 실패 목록에 "휴지통에 남음"과 휴지통 경로). 색인 에셋이 아닌 점유(별칭·디스크의 색인 밖 파일·저장하지 않은 새 패키지)는 덮을 대상이 없으므로 묻지 않고 Keep Both로 간다(Info 로그) | 충돌이면 늘 고유 이름 — 같은 원본을 다시 놓아 갱신하는 흔한 흐름이 막힌다 | 확정(권장안) |
| STD54 | **진입점.** (1) 도구 막대 Import 단추(경로 줄 왼쪽, UE 순서 — `/Game` 폴더일 때만 켜짐). (2) 빈 자리 문맥 메뉴 "Import to '<폴더>'..."(같은 조건). (3) 에셋 문맥 메뉴 "Reimport"(고른 에셋이 모두 색인 요약상 소유 기록일 때 — 디스크를 읽지 않는다, 여럿이면 하나씩)와 "Reimport with New File..."(하나만 골랐을 때 — 파일 열기 대화상자, 고르기 하나). (4) 탐색기에서 빈 자리·폴더 카드·트리 폴더 행에 끌어 놓기: 기본 임포터가 있는 파일이 하나라도 있으면 받고(놓을 곳 표시 — 22.5절 ST8a5c 힌트와 같은 모양, "Import 3 files"), 없으면 거부한다. 놓을 곳 판정은 확장자만 본다(번역기는 놓을 때 — 끄는 동안 파일을 읽지 않는다). 폴더(디렉터리) 놓기는 받지 않는다(UE는 폴더를 재귀로 임포트 — 23.7절 후속) | 메뉴를 열 때 `ImportStatus` — 오른쪽 클릭마다 원본 SHA-256 | 확정(권장안) |
| STD55 | **OS 파일 열기 대화상자 = 새 Developer 모듈 `DesktopDialogs`.** `ShowOpenFileDialog(allocator, args, paths) → Result<bool>`(참 = 골랐음, 거짓 = 취소). args: 부모 창 OS 핸들, 제목(Text), 시작 폴더, 형식 필터 목록(이름 Text + 확장자), 여럿 고르기. Windows는 `IFileOpenDialog`: 부르는 동안 `CoInitializeEx(APARTMENTTHREADED)`를 짝 맞춰 부른다(S_OK·S_FALSE면 끝에 `CoUninitialize`, `RPC_E_CHANGED_MODE`면 이 스레드가 이미 MTA라 대화상자를 열 수 없으므로 Warning과 `Unsupported`). 대화상자는 자기 메시지 루프를 돌리므로 그동안 Strata 창 메시지(그리기·크기)는 OS가 창 프로시저로 보내고 셸 프레임은 돌지 않는다(UE와 같다 — 끌기 modal 루프와 같은 상태). 다른 플랫폼은 `Unsupported`(Mac `NSOpenPanel`·Linux portal은 23.7절 후속 — 단추를 누르면 Warning과 실패 대화상자, 끌어 놓기는 된다). 필터는 "All Import Files (*.png;*.wav;…)" 다음 임포터마다 "<출력 형식 표시 이름> (*.ext;…)"(UE `GenerateFactoryFileExtensions`). 마지막 임포트 폴더는 Asset Browser 패널이 실행 동안 기억한다(저장은 후속). 런타임 모듈에 넣지 않는다 — 게임에는 필요 없다. **API 세부(개정 4):** 제목·필터 이름은 부르는 쪽이 Text를 푼 문자열로 넘긴다(모듈은 Localization에 기대지 않는다 — 대화상자 경계는 OS 문자열). 필터는 `FileDialogFilter{name, extensions}`(확장자는 점 없이). `AppendFileDialogPattern(extensions, out)`은 `*.png;*.wav`(ASCII 대소문자 무시로 겹친 확장자는 처음 것만, 빈 목록은 `*.*`), `AppendFileDialogLabel(filter, out)`은 `<이름> (<패턴>)`이다. 빈 확장자·`. ; * ? / \ |`·공백·제어 문자가 든 확장자와 빈 이름은 `InvalidArgument`(대화상자를 열기 전에). 결과 경로는 OS가 준 형태(UTF-8) 그대로 넣는다. 시작 폴더를 쓸 수 없으면 Warning을 남기고 OS 기본 폴더로 연다. 취소는 성공(거짓), 그 밖의 COM 실패는 Warning과 오류(메모리 부족 `OutOfMemory`, 나머지 `IoError`)다. 대화상자 옵션: 파일 시스템 항목만, 있는 파일만, 작업 디렉터리를 바꾸지 않음 | PlatformWindow에 넣음 — 게임 실행 파일에 에디터 전용 코드. 자체 그린 파일 탐색기 — 사용자가 익숙한 OS 대화상자(바로가기·최근 폴더)를 잃는다 | 확정(권장안) |
| STD56 | **결과 알림.** 성공한 주 출력들을 고르고(대상 폴더가 지금 폴더가 아니면 그 폴더로 간다), 실패·건너뜀이 있으면 오류 대화상자 하나에 파일마다 한 줄(원본 파일 이름 — 사유: 기본 임포터 없음·원본 읽기 실패·임포터 실패(진단 코드)·덮어쓰기 대상이 열려 있음 등, 20줄 넘으면 "외 N개" — 22.5절 참조자 목록 상한과 같은 수)로 알린다. 서비스 경고는 Output Log에 한 줄씩(코드·경로)이다 — `AbsoluteSourcePath`는 Info(탐색기에서 넣는 보통 경우 — 원본이 프로젝트 원본 루트 밖이라는 사실), 그 밖(`OrphanedOutput`·`NotDurable`·임포터 경고)은 Warning. 끝은 Info(파일마다 "Imported '{Source}' to '{Path}'") | 파일마다 대화상자 — 여러 파일 실패에 대화상자가 줄줄이 | 확정(권장안) |
| STD57 | **동기 실행, 진행 표시 없음.** 임포트는 게임 스레드에서 파일 하나씩 동기로 한다(서비스·세션이 게임 스레드 전용). 그동안 창이 멈춘다 — 진행 창·취소는 SP-AP3(진행 보고 PG5·PG6)을 기다린다. 한 동작 안 여러 파일은 세션 묶음 하나다(되돌리기 한 번에 모두 — 기록하지 않는 Overwrite만 있으면 기록이 없다) | 작업 스레드 — 서비스 계약이 막는다 | 확정(권장안) |
| STD58 | **self-test 프로젝트.** `RocksStrata --self-test`에 프로젝트를 주지 않으면 호스트가 `Saved/RocksStrata/SelfTestProject`(앞 실행 것을 지우고 새로 — 최소 `.rocksproject`와 빈 `Content`)를 만들어 그 프로젝트로 연다(Info). 22.4절 8의 "엔진 전용" 단언은 "self-test 프로젝트로 열렸고 `/Engine`도 마운트됨"으로 바꾼다(사람 없는 실행이 사용자 프로젝트를 찾지 않는다는 규칙은 그대로 — self-test 프로젝트는 사용자 것이 아니다). Asset Browser self-test는 시작할 때 Show Engine Content를 켜고(22장 검사가 엔진 콘텐츠를 본다) 끝에 원래 값으로 되돌린 뒤, `/Game`에 임포트·되돌리기·다시 하기·재임포트를 실제로 한다. 엔진 콘텐츠는 그대로다. 엔진 전용 열기는 EditorTests(`EditorAssetSession` 엔진 전용 시험)와 셸 열기 시험이 덮는다. 프로젝트를 주면 그 프로젝트로 돌고 임포트 실행 확인은 건너뛴다(사용자 콘텐츠를 바꾸지 않는다 — Info) | 엔진 전용 self-test에서는 실행 확인 없이 계획만 봄 — 쓰는 길이 기계 확인 없이 남는다 | 확정(권장안) |

### 23.3 공용 기반(ST8c1)

1. **Core `AppendCleanNameComponent`**(`Core/Text/NameComponent.h`): `Result<bool> AppendCleanNameComponent(StringView original, StringView prefix, StringBuilderBase& out)` — NFC 정규화, 받지 않는 code point(Default_Ignorable 포함)는 `_`, 정리한 첫 문자가 L*·N*가 아니면 prefix를 앞에 붙임, Windows 예약 이름이면 prefix를 앞에 붙임, 다시 NFC. 참 = 문자 바꾸기·prefix 붙이기를 했다(NFC 정규화만으로 달라진 것은 거짓 — 교환의 "바뀜" 판정과 같다). 길이는 자르지 않는다. 빈 입력은 prefix만이다(교환은 입력 검사가 빈 구성 요소를 먼저 막아 차이가 없다). prefix가 규칙에 맞지 않으면 `InvalidArgument`. UnrealExchange `AppendCleanComponent`는 이 함수 + 자기 해시 접미(4단계)로 바뀐다(결과 byte가 같다 — NFD golden을 포함한 교환 경로 시험이 그대로 통과).
2. **`AssetImporterTable::ImporterAt(index)`**(등록 순서). 필터·시험용.
3. **`ProductAssetImporters` 모듈**(Developer): `ProductImporterSet`·`RegisterProductImporters`. 의존: Core·AssetDatabase·TextureTools·AudioTools·CurveAssetTools·MaterialCook(공개 — 묶음 멤버가 헤더에 있다). `Programs/Commandlet`은 `HostImporters{ProductImporterSet, UnrealExchangeImporterSet}`로 바뀐다.
4. **세션**(EditorBackend): `EditorAssetSessionConfig::importers`·`importTranslator`, `CanImport`·`Importers`·`FindImporter`·`Import`·`Reimport`·`ImportStatus`, 보고 `imported`(만든·고친 패키지 경로 — 주 출력 먼저). `AssetOperationKind::Import`와 `CreatesPackage`로 바꿀 자리: `UndoStep`·`RedoStep`·`CollectPeers`(Duplicate·Import id)·`TouchedPath`·undo의 "휴지통 파일 없는 단계 빼기"(Warning 문구는 종류에 맞게)·`AssetOperationHistory`의 redo 정리·상한 휴지통 지우기. `Record`는 before를 논리 경로로 풀므로 Import는 따로 `RecordImport(source, ids, report)`가 남긴다. 열린 패키지 닫기는 `ClosePackages(ids, discard, report)` 하나를 재임포트(`CloseForReimport`가 닫을 id를 모은다)와 임포트 undo가 같이 쓴다.
5. **화면 동작**(AssetBrowser — ST8c3에서): `OperationText`·`HistoryLabel`은 Import 단계의 이름을 after의 마지막 마디로 쓴다("Undo Import 'Rock'"·"Undo Import 3 Items"), `CollectReplaySelect`는 Import를 복제처럼 다룬다(undo는 고를 것 없음, redo는 after), `Classify`의 undo ReferencedBy → ReferencedSince는 Import에도.
6. **셸**(`ShellAssets`): 타입 hook 다음에 `RegisterProductImporters`로 세션 표를 채우고(실패하면 Error와 열기 실패 — 조용히 임포트 없는 세션으로 가지 않는다) 번역기 `TranslateTextureImportArguments`를 건다.

### 23.4 흐름 `AssetBrowserActions`(ST8c3)

- `Import(Span<const StringView> files, StringView targetFolder, onDone)`: 파일마다 (1) 임포터 선택(세션 `FindImporter` — 없으면 "no importer" 실패 목록), (2) 이름 정리·같은 일괄 고유 이름, (3) 대상 점유 판정(색인 에셋이면 색인 요약으로 Overwrite·Replace를 가르고 prompter `ResolveImportConflict(prompt, callback)` — 답 Overwrite·Replace·KeepBoth·Skip·Cancel + applyToAll), (4) 답이 Overwrite·Replace이고 대상에 열린 dirty가 있으면 편집 버리기를 한 번 묻기(동작 안에서 한 번 — 예면 그 뒤로 버린다), (5) 세션 연산. 모두 세션 묶음 하나 안이다. 한 파일 실패는 목록에 더하고 다음 파일로 간다(22장 조작과 다르다 — 서로 독립한 파일이라 앞 실패가 뒤를 막을 까닭이 없다, UE와 같다). 결과 select는 성공한 주 출력들, `failures`는 실패·건너뜀 줄 목록이다.
- `Reimport(Span<const StringView> paths, onDone)`·`ReimportWithFile(path, file, onDone)`: 열린 dirty 출력이 있으면 편집 버리기를 한 번 묻는다. 실패는 목록에 모아 한 번 알린다.
- prompter에 `ResolveImportConflict`·`ShowImportFailures`를 더한다(화면은 CustomDialog — 대상 경로·기존 형식·새 파일, Overwrite면 "This cannot be undone." 한 줄, 단추 [Overwrite|Replace][Keep Both][Skip][Cancel] + 체크. 시험 가짜는 정해 둔 답을 준다).
- 파일 열기 대화상자는 동작이 아니라 보기(view)가 연다(창 핸들이 필요하다) — 고른 경로를 `Import`에 넘긴다.

### 23.5 화면(ST8c4)

- 도구 막대 Import 단추(아이콘 + "Import", 툴팁 "Import files into the current folder"), 빈 자리 메뉴 "Import to '{Folder}'...", 에셋 메뉴 "Reimport"·"Reimport with New File...". 모든 문구는 `Loc`.
- OS 끌어 놓기: 셸이 `SetOsFileDragEnabled(true)`. 빈 자리·폴더 카드·트리 폴더 행이 `OsFileDragOperation`을 받는다(받는 파일 수로 힌트 — `AssetBrowserDropHint` 재사용, Loc "AssetBrowser.Drop.Import" `{Count, plural, one {Import # file} other {Import # files}}`). 받지 못하는 곳(All·`/Engine`·받을 파일 없음)은 거부 표시다.
- 끝나면 모델을 다시 만들고 select를 고른다(22장 동작 완료와 같은 길).

### 23.6 시험

- FoundationTests(Core): `NameComponentClean_RewritesToTheRules`(규칙마다 양성·음성 — 공백·기호·ZWSP·CGJ·결합 문자 시작의 합성·숫자 시작·예약 이름·빈 입력·NFC 아닌 입력은 거짓·이미 맞는 이름은 거짓·잘못된 prefix·잘못된 UTF-8·64 byte 넘는 결과·기존 내용 뒤 붙이기).
- EngineTests: UnrealExchange 경로 시험 그대로 통과(NFD golden 포함), `AssetImporterTable_RegisterAndFind`에 열거(등록 순서·해제 뒤 당겨짐).
- Commandlet 시험(Rocks.Commandlet.Tests): 기존 asset-import 시험이 공용 묶음으로 그대로 통과.
- EditorTests(EditorBackend): 시험 임포터(AssetTestFixtures)로 `EditorAssetSession` 임포트 — 성공·기록 단계(주 출력 + 추가 출력)·undo가 모두 휴지통·redo가 되살림, redo 목록 정리·상한 때 Import 단계 휴지통 지우기, `/Engine` 대상 거부, 표 없는 세션 거부, 번역기 선택(시험 번역기가 고른 이름이 확장자 기본을 이긴다), 재임포트(기록 원본·새 원본·열린 dirty 출력 `Busy`와 버리기·추가 출력 닫기·기록 없는 에셋 실패), `ImportStatus` 통과.
- EditorTests(AssetBrowser): `AssetBrowserActions` 임포트 — 이름 정리·같은 일괄 고유 이름, 기본 임포터 없는 파일 실패 목록, 충돌 답마다(Overwrite·Replace·Keep Both·Skip·Cancel·applyToAll), Overwrite·Replace 대상 dirty면 버리기를 한 번 묻기, Replace에서 새 임포트가 실패하면 옛 에셋이 되살아나고 기록에 삭제 단계가 없음, Replace가 참조로 실패하면 새 임포트를 하지 않음, 별칭 점유는 묻지 않고 Keep Both, 여러 파일 한 묶음(undo 한 번), Import 단계의 되돌리기 문구("Undo Import 'Rock'")와 고를 경로.
- `RocksStrata --self-test`(STD58 프로젝트): Show Engine Content를 켜고 22장 검사, 작은 TGA 원본을 만들어 `/Game`에 OS 놓기 → 에셋 생김 → undo → 없어짐 → redo → 다시 생김 → Reimport → 성공, 모르는 확장자 놓기는 거부, Import 단추·메뉴 켜짐 상태(`/Game`·`/Engine`·All), 끝에 Show Engine Content 원래 값.
- 화면: `--snapshot`으로 도구 막대 Import 단추 확인(push 전). 파일 열기 대화상자·실제 탐색기 끌기는 사람 확인.

### 23.7 한계와 후속

- 임포트 옵션 창이 없다 — 기본 옵션으로 임포트한다(옵션 편집은 Inspector ST6 뒤, UE 임포트 옵션 대화상자).
- 진행 창·취소가 없다(SP-AP3 — 진행 보고 PG5·PG6). 큰 파일은 창이 멈춘다.
- 원본 여럿을 받는 임포터(Cube 6면·배열·Volume)는 화면에서 고를 수 없다 — 명령 도구(`asset-import --cube=` 등)로 한다.
- Unreal 교환 임포터는 에디터에서 부를 수 없다(플러그인 — 교환 명령으로). 교환 화면은 교환 설계의 몫이다. 그런 임포터(재임포트가 새 추가 출력을 만든다)가 화면에 붙으면: 새 출력의 ImportOwner 참조가 옛 Import 기록의 peers 밖이라 그 undo·owner 삭제의 redo가 ReferencedBy로 실패하고, 추가 출력을 가진 owner의 Replace는 자기 출력 참조 때문에 Normal 삭제가 실패한다 — 그때 기록·삭제 규칙을 넓힌다.
- 폴더 놓기(재귀 임포트), 원본이 바뀌면 자동 재임포트(UE Auto Reimport), 재임포트 되돌리기, 마지막 임포트 폴더 저장, Mac·Linux 파일 열기 대화상자, `/Engine` 임포트는 후속이다.

### 23.8 단계

| 단계 | 내용 | 완료 기준 |
|---|---|---|
| ST8c1 | Core `AppendCleanNameComponent`(교환 정리 이전), `AssetImporterTable::ImporterAt`, `ProductAssetImporters` 모듈·Commandlet 전환, 세션 `Import`·`Reimport`·`ImportStatus`·단계 Import(23.3절 4의 자리 모두), 셸 임포터 등록 | FoundationTests, EngineTests, EditorTests |
| ST8c2 | `DesktopDialogs` 모듈(Windows `IFileOpenDialog`·COM 짝, 다른 플랫폼 `Unsupported`) | 빌드, 필터 문자열 시험(EngineTests), 사람 확인 |
| ST8c3 | `AssetBrowserActions` 임포트·재임포트 흐름, prompter 충돌·실패 목록, Import 단계의 화면 동작(23.3절 5) | EditorTests |
| ST8c4 | 화면(단추·메뉴·OS 놓기·셸 끌기 켜기), self-test 프로젝트(STD58 — 22.4절 8 고침), self-test 임포트 확인 | self-test, snapshot |

### 23.9 개정 이력

| 개정 | 날짜 | 내용 |
|---|---|---|
| 4 | 2026-12-08 | DesktopDialogs API 세부(STD55): 제목·필터 이름은 푼 문자열, 필터 패턴·레이블 함수와 확장자 규칙, 취소·실패·시작 폴더 처리, 대화상자 옵션 |
| 3 | 2026-12-08 | ST8c1 구현 중 발견: 임포트 undo는 열린 출력을 먼저 모두 닫는다(STD51 — 열린 주 출력의 메모리 참조가 추가 출력 삭제를 막음, 복제는 그대로), `ClosePackages` 공유(23.3절 4) |
| 2 | 2026-12-08 | 교차검증 반영: 필수 — STD58 self-test 프로젝트에서 Show Engine Content를 켜고 되돌림·22.4절 8 단언 고침, Core 정리 함수의 "바뀜"을 규칙 바꾸기로 정의(NFC만은 거짓 — 교환 byte 유지). 권장 — 메뉴 켜기·충돌·닫을 출력은 색인 요약(`ImportStatus`는 디스크 SHA-256), 번역기는 세션이 직접 부름(서비스 설정에 없다), Import 종류가 들어갈 자리 목록(23.3절 4·5), Replace의 새 임포트 실패 시 되살리기·dirty 한 번 묻기, DesktopDialogs가 COM을 짝 맞춰 초기화, `AbsoluteSourcePath`는 Info, 시험 보강, 추가 출력 임포터의 한계(23.7절), Overwrite "되돌릴 수 없음" 표시 |
| 1 | 2026-12-08 | 설계(ST8c — STD50–STD58) |
