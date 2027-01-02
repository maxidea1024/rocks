## 22. Asset Browser(ST8a 상세 설계)

ST8a(09장)의 기준이다. 셸에 Asset Browser 패널(UE Content Browser)을 더해 프로젝트·엔진 콘텐츠를 실제 색인으로 탐색하고, 이름 바꾸기·이동·삭제·복제를 하고 되돌린다. 상태: 개정 37(2027-01-03 — 22.5.3절). 개정 35(2027-01-02 — 22.5.2절 Favorites). 개정 34(2027-01-02 — 22.5.1절 도구 막대와 소스 패널). 개정 32(2026-12-23 — 끌기 연산을 EditorFramework 공용 `AssetDragOperation`으로). 개정 31(2026-12-20 — STD43 프로젝트 없는 사람 실행은 홈 창, 43장). 개정 30(2026-12-17 — 22.4절 4 `Attach` 게시 순서는 배치 기준 순, 모듈 시작 순서와 무관 — 41장 41.6절 3 WSP1d3). 개정 29(2026-12-14 — 폴더 지우기 단계 `RemoveFolder`, ST8a5a 7). 개정 28(2026-12-13 — 폴더 트리 메뉴·임시 새 폴더·폴더 삭제는 36장 STD182·STD183·STD185로). 개정 27(2026-12-11 — 갤러리 쪽 확장, 29장 ST6e1). 개정 26(2026-12-11 — 열지 않는 확장의 셸 검사·검사 문맥 등록부, 29장 ST6d3b). 개정 25(2026-12-11 — 확장 `openOnRegister`, 29장 ST6d3b). 개정 24(2026-12-11 — Show in Folder 단일 고름, 셸 에셋 브라우저 연결 29장 ST6b3d3). 개정 22(2026-12-08 — ST8a6 리뷰 반영). 개정 21(ST8a6 견본 삭제), 개정 20(ST8a5c 리뷰 반영), 개정 19(ST8a5c 구현), 개정 18(ST8a5b 리뷰 반영), 개정 17(ST8a5c 설계 보강), 개정 16(ST8a5b 구현), 개정 15(ST8a5a 리뷰 반영), 개정 14(ST8a5 설계 교차검증 반영), 개정 13(ST8a4 리뷰 반영), 개정 12(ST8a5 설계), 개정 11(ST8a4 구현), 개정 10(ST8a4 설계 교차검증 반영), 개정 9(ST8a3 리뷰 반영), 개정 8(ST8a4 설계), 개정 7(ST8a3 구현), 개정 6(ST8a2 리뷰 반영), 개정 5(ST8a2 구현), 개정 4(ST8a1 리뷰 반영), 개정 3(ST8a1 구현), 개정 2(설계 교차검증 반영), 개정 1(설계).

### 22.1 확인한 사실

| 사실 | 근거 | 설계에 주는 영향 |
|---|---|---|
| `AssetService`가 색인·에디터 패키지 집합·별칭 표를 묶고 `Move`(패키지·논리 디렉터리, 옛 경로 별칭, 같은 에셋의 별칭으로 되돌아오면 별칭을 지움 — UE `TryMoveRedirector`, 열린 패키지는 Detach하고 경로 표를 고침)·`Delete`(디스크 참조자가 있으면 `force` 없이 거부, 대상을 가리키는 별칭 지움, **열린 패키지는 집합에서 Discard로 닫음 — 저장하지 않은 편집을 버림**)·`Duplicate`(원본을 열고 새 id로 씀, 사본은 열지 않음 — **원본은 열린 채 남음**)·`List`·`FlushCache`를 준다. 쓰기는 모두 쓰기 잠금 `AssetDatabaseLock`을 받는다 | `AssetDatabase/AssetService.h:334-366·516-527` | 조작은 서비스를 부르되 열린 패키지를 세션이 먼저 다룬다(22.3절 열린 패키지). 되돌리기는 역연산으로 만든다(22.6절) |
| 쓰기 잠금은 프로젝트 `Intermediate/AssetDatabase.lock` 파일 잠금(handle 단위 — 같은 프로세스의 다른 잠금 객체도 `Busy`)이다. 쿠킹·asset 명령이 쥔다. `/Engine` 쓰기는 서비스가 엔진 잠금(`EditorEngineWrite` — 엔진 폴더 `Intermediate`)을 따로 잡는다 | 에셋 시스템 8장, 4.7절 5, `AssetDatabaseLock.h` | 에디터가 잠금을 계속 쥐면 쿠킹·명령이 막힌다 — 조작마다 잡되, 프로세스 안 잠금 객체는 하나다(STD44) |
| `AssetIndexWatch`가 마운트 하나의 Content 변경 이벤트로 바뀐 파일·하위 트리만 다시 읽는다(쓰는 중 파일 대기, 루트 소실·재열기). 에디터 tick에서 `Pump`를 돌도록 만들어져 있다 | `AssetDatabase/AssetIndexWatch.h` | 마운트마다 감시 하나, 셸 프레임마다 `Pump` |
| `AssetIndex`에는 바뀜을 알리는 공개 수단이 없다. 안에 게시마다 오르는 세대 `revision_`(0부터 — 두 단계 갱신 plan 대조용, 모든 게시가 지나는 `CommitPublish`에서 오름)이 있지만 비공개이고, `Rebuild`가 시작할 때 비운 색인(실패하면 빈 채 남음)은 세대를 올리지 않는다. 항목 포인터는 색인이 바뀌면 무효다 | `AssetDatabase/AssetIndex.h:494`, `AssetIndex.cpp:610-630·1076-1127` | 세대를 공개한다(STD45) — 목록은 revision이 바뀌면 다시 모은다 |
| 에셋 명령 세션은 에셋 타입 모듈(`AssetTypeModules` — Animation·Mesh·Texture·AudioAssets·SoundGraph·CurveAssets·CurveAtlas, 의존 폐포로 Material 등도 등록 — Mesh가 Material에 공개 의존)을 시작해 세션 `TypeRegistry`·`NamePool`을 만들고(`AssetCommandTypes`), 제품 타입 hook(텍스처·애니메이션·메시·커브 atlas·머티리얼·레벨·프리팹 — 프리팹 복제 hook 포함)을 건다. 타입 쪽은 `AssetCommandlets`, hook 묶음은 `Programs/Commandlet`(`ProductAssetSetup`)에 있다. hook 모듈(TextureTools·MeshTools·LevelAssetsEditor·PrefabEditor·MaterialCook)은 AssetCooker에 공개 의존한다. LevelAssets·Prefab 타입 모듈은 목록에도 그 폐포에도 없다 | `AssetCommandlets/AssetCommandletSupport.h`, `Programs/Commandlet/Private/Common/ProductAssetSetup.h`, 각 `*.Build.cs` | Strata도 같은 타입·hook이 있어야 `Duplicate`가 명령과 같은 결과를 낸다. 공용 모듈로 옮기고, 레벨·프리팹 타입 등록 빈틈을 확인한다(STD42 — ST8a2에서 확인: 명령 실행 파일 `class-defaults-dump`에 LevelAssets·Prefab 타입이 없었다 → `AssetTypeModules`에 `LevelAssets`·`Prefab`을 더함, 더한 뒤 레벨·프리팹 타입이 나온다) |
| Strata 호스트에는 아직 `Engine` 객체(엔진 `TypeRegistry`)가 없다 | `Programs/RocksStrata/Private/Main.cpp` | 세션이 타입을 빌리게 만들어 두고, 지금은 셸이 타입 세션을 소유한다(편집 World가 생기면 엔진 것으로 바꾼다) |
| 프로젝트 찾기 `FindProjectFrom`(위로 `*.rocksproject`), 엔진 폴더 `FindEngineDirectory`, `ProjectLayout::Initialize(projectRoot, engineRoot)`(빈 projectRoot는 엔진 전용 배치 — `/Engine`만)가 있다 | `HostConfig/HostSettings.h`, `AssetDatabase/ProjectLayout.h` | 프로젝트 인자가 없으면 엔진 전용으로 연다(STD43) |
| UiDemo 견본 Content Browser(도구 막대·폴더 트리·타일/목록·검색·Filters·뒤로/앞으로·경로·바닥 줄, F2·Delete·문맥 메뉴)는 견본 모델 `BrowserModel`·갤러리 형식에 묶여 있다(약 5.7천 줄). UI 툴킷 26장 수명 규칙: ST8에서 실제 패널로 옮긴 뒤 갤러리에서 지운다 | `Programs/UiDemo/Private/Gallery/ContentBrowser/`, UI 툴킷 26장 | 옮겨 와 실제 모델에 붙이고, 끝에 견본을 지운다(ST8a6 — 지움, 개정 21) |
| 기능 모듈은 `Startup(ModuleStartContext&)`에서 `Loader()`로 다른 모듈을 찾고 `Lease()`(코드 매핑만 보존)를 복사해 둘 수 있다. 셸 패널 등록부 `PanelRegistry`는 셸 실행 안에서만 산다(독 영역이 그때 생긴다). 독 영역에는 spawner 등록 해제가 없다 | `ModuleLoader/ModuleStartContext.h`, `Core/Lifetime/ModuleLease.h`, 16.3절 5 | 셸에 패널 확장 등록을 두고, 독 영역 spawner는 셸 쪽 중계로 만들어 내려간 모듈 코드를 부르지 않게 한다(STD46) |
| UE는 에셋 이름 바꾸기·이동·삭제를 undo하지 않는다(삭제는 확인 대화상자와 참조자 목록, Force Delete·Replace References). 복제 이름은 원래 이름부터 시도해 끝 숫자를 올린다(`CreateUniqueAssetName` — 자릿수 0 채움, 숫자만인 이름은 `_2`부터). Show Engine Content(`UContentBrowserSettings::DisplayEngineFolder`)는 기본 꺼짐이다 | UE 5.8.4 `AssetTools.cpp:3122-3190`, `SDeleteAssetsDialog`, `ContentBrowserSettings.h` | Rocks는 되돌린다(09장 완료 기준, STD49). 이름 규칙·엔진 콘텐츠 기본값은 UE를 따른다 |

### 22.2 결정

| ID | 결정 | 대안 | 상태 |
|---|---|---|---|
| STD41 | **세션은 EditorBackend `EditorAssetSession`.** 프로젝트 배치·`AssetService`·마운트별 감시·잠금 규칙·조작·되돌리기 기록을 묶는 창 없는 객체다. 타입(`TypeRegistry`·`NamePool`)과 hook 표는 소유자가 빌려준다. 세션의 에디터 패키지 집합은 프로세스에 하나다 — 셸의 에셋 문서(`AssetEditing`)·자동 저장(`AutosaveService`)도 이 집합 위에 만든다. EditorTests가 창 없이 시험한다 | 셸(EditorFramework) 안에 직접 — 시험에 창이 필요하다 | 확정(권장안) |
| STD42 | **타입·hook 준비를 공용으로 옮긴다(둘로 나눔).** `AssetCommandTypes`를 AssetDatabase `AssetTypeSession`으로(목록 `AssetTypeModules`와 시험 fixture용 모듈 인자 — 비면 목록 전부 — 포함, AssetDatabase가 ModuleLoader에 공개 의존), `RegisterProductTypeHooks`를 `Programs/Commandlet`에서 새 Developer 모듈 `ProductAssetHooks`로 옮긴다. `AssetCommandlets`는 `AssetTypeSession`만, RocksCommandlet·에디터 셸은 둘 다 쓴다(쿠킹 처리기 묶음은 제품 실행 파일에 남는다). 나눈 까닭: hook 모듈이 AssetCooker·도구 모듈에 의존하므로 한 모듈에 두면 `AssetCommandlets`와 그 소비자(UnrealExchange 등)가 hook 도구 전부를 끌어온다. 에디터가 피하는 것은 명령 호스트 코드(출력·옵션·명령 함수)다. ST8a1에서 레벨·프리팹 패키지를 세션 `TypeRegistry`로 열 수 있는지 확인하고, 안 되면 `LevelAssets`·`Prefab`을 목록에 더한다(명령도 같이 고쳐진다 — 에셋 세션에 알림) | EditorFramework가 `AssetCommandlets`에 의존 — 명령 코드를 끌어온다. 에디터에 따로 구현 — 중복(공용 모듈 규칙 위반) | 확정(권장안) |
| STD43 | **프로젝트는 위치 인자, 없으면 엔진 전용.** `RocksStrata [<프로젝트 폴더 또는 .rocksproject>]`(06장 6.3절 명령줄). 호스트가 폴더로 풀어 `EditorShellArgs::projectDirectory`로 넘긴다. 비면 엔진 전용 배치(`/Engine`만)로 열고 Info를 남긴다 — 사람 없는 실행(self-test·snapshot)만이고, 사람 실행은 홈 창이다(43장 STD259, 개정 31). 준 프로젝트를 열지 못하면 Error와 종료 코드 `ProjectOpenFailed`(12) — 엔진 전용으로 조용히 넘어가지 않는다. 프로젝트 선택 화면·최근 프로젝트는 ST7c다 | 프로젝트 없으면 Asset Browser를 닫음 — `/Engine`을 볼 길이 없다 | 확정(권장안) |
| STD44 | **잠금은 조작마다 잡고, 프로세스 안 잠금 객체는 하나.** 세션이 `AssetDatabaseLock` 하나를 쥐고 쓰기 구간 `EditorAssetSession::BeginWrite() → AssetWriteScope`(깊이 계수 RAII — 바깥 구간이 `Acquire(layout, 0)`로 잡고 마지막 구간이 놓는다)를 준다. 조작·되돌리기·뒤에 붙을 에셋 문서 저장이 모두 이 구간으로 잠금을 얻는다(같은 프로세스에서 다른 잠금 객체로 잡지 않는다). 기다리지 않는다 — 못 잡으면 `Busy`, 화면은 "다른 프로세스(쿠킹·명령)가 프로젝트를 잠갔다" 오류를 보인다. 바깥 구간을 열 때 감시를 한 번 `Pump`해 쌓인 변경을 반영하고, 닫을 때 `FlushCache`(실패는 경고) | 세션 동안 계속 쥠 — 에디터를 켜 둔 동안 쿠킹·명령이 못 돈다. 기다림 시간 — 시간에 기대는 동작 | 확정(권장안) |
| STD45 | **색인 revision.** `AssetIndex::Revision()`으로 게시 세대를 공개한다(0은 아직 게시 없음). 오르는 곳은 확정 함수 `CommitPublish` 하나다 — Rebuild·RebuildMount·Refresh·RefreshPaths·CommitRefresh·MarkRootLost와 서비스 조작의 색인 갱신이 모두 그것을 지난다. `Rebuild`가 색인을 비울 때도 올린다(실패해 빈 채 남는 것도 바뀜이다). 실패한 준비는 올리지 않는다. 감시는 `EditorAssetSession::Tick`이 셸 프레임마다 돌고, 화면 모델은 revision이 바뀌면 목록을 다시 모은다(항목 포인터를 프레임 너머로 쥐지 않는다) | 통지 구독자 — 색인 확정 경로에 hook을 넣어야 하고, 화면은 어차피 프레임마다 그린다 | 확정(권장안) |
| STD46 | **기능 패널은 셸 확장으로 등록.** EditorFramework 공개 `ShellExtensions`(`EditorShell::Extensions()`): 기능 모듈이 `Startup`에서 패널 확장(`PanelDesc` + 그 모듈 lease 사본)을 등록하고 `Shutdown`에서 토큰을 놓는다. 셸은 실행할 때 확장을 `PanelRegistry`에 올린다. 등록부 항목은 lease 사본을 쥐고, 독 영역 spawner는 셸 쪽 중계(id로 등록부 항목을 찾아 그 내용 함수를 부름)다 — 토큰을 놓으면 항목을 등록부·Window 메뉴에서 빼고 열린 패널을 닫으므로, 남은 spawner로 다시 열어도 `NotFound`이고 내려간 모듈 코드를 부르지 않는다. 패널 내용 함수는 `PanelContext`(allocator, 셸 셰이퍼, 셸 글꼴 문맥, 에셋 세션 — 없을 수 있음)를 받는다. 호스트는 기능 모듈 목록 `StrataFeatureModules`(지금은 `AssetBrowser`)을 셸 모듈 뒤·셰이더 호스트 `Freeze` 앞에 적재한다(기능 모듈은 셸 모듈에 의존해 어느 순서든 셸이 먼저 서지만, 셸 적재 실패를 따로 알리려고 뒤에 둔다) | 셸이 기능 모듈을 직접 링크 — 모듈 경계가 무너진다(06장 6.3절 4: 각 모듈이 Startup에서 등록) | 확정(권장안) |
| STD47 | **화면은 견본을 옮겨 실제 모델에 붙인다.** `Engine/Source/Editor/AssetBrowser` 모듈, 패널 ID `AssetBrowser`, 표시 이름 "Asset Browser"(02장 용어). 구조는 견본과 같다: 도구 막대(뒤로·앞으로·경로·Settings) / 왼쪽 폴더 트리 | 오른쪽 자산 보기(Filters·검색, 타일 또는 목록 + 열 머리 Name·Type·Path, 바닥 줄). 폴더는 색인 항목 경로에서 만든다(마운트 뿌리 `/Game`·`/Engine` + 에셋이 하나라도 있는 논리 디렉터리). 형식 필터는 색인에 있는 대표 타입에서 만든다(고정 목록 없음). 프로젝트가 열려 있으면 `/Engine`은 Settings의 Show Engine Content(기본 꺼짐 — UE와 같다)일 때만 보인다 | 새로 그림 — 견본에서 이미 다듬은 동작(이력·이름 편집 미룸·열 정렬)을 다시 만든다 | 확정(권장안) |
| STD48 | **조작 네 가지.** 이름 바꾸기(F2·문맥 메뉴 — 같은 폴더 안 `Move`, 이름 검사는 논리 경로 규칙), 이동(자산·폴더를 폴더 트리·폴더 카드에 끌어 놓기 — `Move`, 마운트를 넘는 이동은 거부), 삭제(Delete·문맥 메뉴 — 확인 대화상자에 색인의 디스크 참조자 목록, 참조되면 Force Delete 단추, 대상을 가리키는 별칭이 지워져 옛 경로 참조는 되돌린 뒤에도 끊긴다는 경고), 복제(Ctrl+D·문맥 메뉴 — 같은 폴더에 UE 이름 규칙의 새 이름, 만든 뒤 이름 편집). 여러 개 고르면 이동·삭제·복제는 하나씩 차례로 하고 실패하면 거기서 멈춘다(앞의 것은 남는다 — 되돌리기 항목도 하나씩). 폴더 이름 바꾸기·이동은 논리 디렉터리 `Move`이고, 폴더 삭제는 ST8a에 없다(36장 STD185가 더한다 — 개정 28). 열린 패키지의 처리는 22.3절 | UE처럼 폴더 삭제 포함 — 여러 패키지의 참조 판정·부분 실패를 한 번에 정해야 한다(뒤로 미룸) | 확정(권장안) |
| STD49 | **되돌리기는 에셋 조작 기록부 `AssetOperationHistory`.** 객체 Transaction 기록부와 따로 둔다(파일 조작은 문서 하나에 속하지 않고, 문서 undo가 디스크를 건드리면 안 된다). 역연산: 이동 ↔ 되돌아오는 `Move`(별칭이 지워진다), 복제 ↔ 사본 `Delete`(force 없이 — 그 사이 참조가 생겼으면 실패), 삭제 ↔ 휴지통에서 되살리기. 삭제는 파일을 지우지 않고 그 마운트 뿌리의 실행별 휴지통으로 옮기고(`AssetService::Delete`의 휴지통 선택 — AssetDatabase에 더함, 22.6절), 되살리기는 `AssetService::Restore`다. 되살리는 것은 디스크 파일뿐이다 — 지운 별칭과 삭제 때 버린 저장하지 않은 편집은 돌아오지 않는다(확인 대화상자가 알린다). 기록 상한 `AssetOperationHistoryLimit` 100, 밀려난 삭제 항목의 휴지통 파일은 지운다. 세션을 닫을 때 기록과 그 실행의 휴지통을 비운다(다음 실행에는 되돌릴 수 없다). 실패한 undo·redo는 항목을 제자리에 둔다(원인을 고치고 다시 할 수 있다). 단축키는 Asset Browser에 초점이 있을 때 Ctrl+Z·Ctrl+Y이고, Edit 메뉴 전역 경로는 ST5d다 | UE처럼 되돌리지 않음 — 09장 완료 기준 위반. 객체 기록부에 구조 단계로 넣음 — 문서 기록과 섞인다 | 확정(권장안) |

### 22.3 `EditorAssetSession`(EditorBackend 공개)

`EditorBackend/AssetEditing/EditorAssetSession.h`. 게임 스레드 전용이다.

```cpp
struct EditorAssetSessionConfig {
    StringView projectRoot{};   // 비면 엔진 전용 배치
    StringView engineRoot{};    // 비면 FindEngineDirectory
    TypeRegistry* types = nullptr;   // 필수 — 세션보다 오래 산다
    NamePool* names = nullptr;       // 필수
    const AssetTypeHookTable* hooks = nullptr;   // 필수 — 집합의 저장·복제가 표를 요구한다(시험은 빈 표)
    // 파일 시스템은 언제나 실제 파일 시스템이다(휴지통 잠금이 OS 파일 잠금이라 — ST8a2 리뷰에서 files 칸을 뺐다)
    // 마운트별 변경 소스다(자리는 AssetMountIndex). 짧거나 null이면 PlatformAssetChangeSource(시험은 가짜)
    Span<AssetChangeSource* const> sources{};
    AssetClock* clock = nullptr;
    WorkerScheduler* scheduler = nullptr;
    EngineVersion engineVersion{};             // 비면 build::CurrentEngineVersion(시험은 시험 패키지 버전)
};

class EditorAssetSession {
public:
    Result<void> Open(const EditorAssetSessionConfig& config) noexcept;
    bool IsOpen() const noexcept;
    void Tick() noexcept;                       // 마운트별 감시 Pump
    uint64 Revision() const noexcept;           // 색인 revision
    const ProjectLayout& Layout() const noexcept;
    bool IsEngineOnly() const noexcept;
    bool IsWatching(AssetMount mount) const noexcept;
    AssetService& Service() noexcept;
    EditorPackageSet& Packages() noexcept;      // 프로세스의 집합(STD41)
    StringView TrashDirectory(AssetMount mount) const noexcept;   // 이 실행 휴지통(22.6절)
    Result<AssetWriteScope> BeginWrite() noexcept;   // STD44
    uint32 WriteDepth() const noexcept;
    void SetPackageCloser(AssetPackageCloser* closer) noexcept;   // 열린 패키지 닫기(아래)
    Result<void> Rename(StringView path, StringView newName, AssetOperationReport& report) noexcept;
    Result<void> Move(StringView source, StringView target, AssetOperationReport& report) noexcept;
    Result<void> Delete(StringView path, AssetDeleteMode mode, AssetOperationReport& report) noexcept;
    Result<void> Duplicate(StringView source, AssetOperationReport& report) noexcept;   // 새 이름은 세션이 고른다
    AssetOperationHistory& History() noexcept;   // ST8a5
    void Close() noexcept;
};
```

- 공개 헤더는 클래스마다 하나다: `EditorAssetSession.h`, `AssetWriteScope.h`(깊이 계수 RAII — 옮길 수 있음, `End`로 일찍 닫음), `AssetPackageCloser.h`(닫는 쪽 interface), `AssetOperationReport.h`(`AssetDeleteMode`·`DiscardsChanges`·`ForcesDelete`와 보고). 조작은 `EditorAssetOperations.cpp`, 수명은 `EditorAssetSession.cpp`다. 세션 Registry 문맥은 `EditorAssetContext`다.
- `Open`: 배치 → 서비스(`useCache` 켬, 임포터 없음 — ST8c) → `Initialize` → 실행별 휴지통 준비(22.6절) → 색인 캐시 쓰기(쓰기 잠금을 기다리지 않고 잡을 수 있을 때만 — `Initialize`는 캐시를 읽기만 하므로 쓰지 않으면 감시 시작이 지난 flush 뒤 바뀐 파일·첫 실행의 모든 파일을 한 번 더 읽는다. 못 잡으면 Info와 옛 캐시) → 마운트마다 감시 `Start(&cache)`(그 캐시를 읽어 그 마운트 재검색이 바뀌지 않은 파일을 재사용 — 못 읽으면 Warning과 전체 읽기). 감시 시작 실패는 Warning이고 그 마운트는 자동 갱신 없이 남는다(`IsWatching`으로 보인다 — 조용히 넘어가지 않는다). 주 마운트(프로젝트면 `/Game`, 엔진 전용이면 `/Engine`)의 휴지통 준비 실패는 열기 실패다(삭제가 되돌릴 수 없게 되므로). 프로젝트가 있을 때 `/Engine` 휴지통 실패(읽기 전용 엔진 설치)는 Warning이고 그 마운트 삭제만 `NotReady`로 거부한다(`HasTrash` — ST8a2 리뷰).
- 쓰기 구간은 연 세션 세대를 쥔다 — `Close` 뒤 다시 연 세션에서 옛 구간이 끝나도 새 깊이를 줄이지 않는다. 바깥 구간을 닫을 때의 `FlushCache`는 마지막으로 쓴 revision과 같으면 건너뛴다(여러 개를 차례로 다루는 조작의 비용).
- 조작 하나의 순서: `BeginWrite`(바깥이면 잠금 + `Pump`) → 열린 패키지 처리(아래) → 서비스 호출 → 구간 닫기(바깥이면 `FlushCache` + 잠금 놓기) → (성공이면) 되돌리기 항목 기록.
- `AssetOperationReport`: 서비스 진단(`AssetDiagnostic`)·경고 목록·결과 경로(이름 바꾼 뒤·복제한 새 경로)·삭제 참조자 경로·버린 편집 여부. 화면은 이것으로 문구를 만든다.
- `Tick`의 `Pump` 오류는 Warning(같은 오류는 바뀔 때까지 한 번)이고 다음 tick이 다시 한다.

**열린 패키지**(교차검증 필수 1)
- 삭제: 대상 패키지가 집합에 열려 있으면 서비스 `Delete` 전에 세션이 닫는다.
  - 닫는 쪽 `AssetPackageCloser`(셸이 건다 — 에셋 문서가 생기면 `AssetEditing::ClosePackage(id, discard)` 뒤 `AutosaveService::ForgetPackage`)를 `discard = (mode == DiscardChanges)`로 부른다. 닫지 못하면(열린 Transaction·끌기 `Busy`, dirty인데 버리기 아님) 삭제를 거부한다.
  - `AssetDeleteMode`: `Normal`(dirty면 `Busy` — 화면이 "저장하지 않은 편집이 있다"고 묻고 `DiscardChanges`로 다시 부른다), `DiscardChanges`, `Force`·`ForceDiscardChanges`(참조자 무시를 더한 것).
  - 닫는 쪽이 없으면(ST8a — 셸에 에셋 문서가 아직 없음) 집합 상태로 본다: dirty면 `DiscardChanges` 계열일 때만 진행하고, 세션이 집합 `Close`로 닫는다(서비스 전에 — 닫는 쪽이 있든 없든 같은 순서).
  - 닫기 전에 서비스가 거부할 조건을 먼저 본다(ST8a2·리뷰) — 서비스가 거부할 삭제 때문에 편집을 버리지 않는다: Force가 아니면 색인의 디스크 참조자(`ReferencedBy` / `InvalidArgument`, 보고에 참조자), `/Engine` 패키지는 늘 Force(서비스 4.7절 5 규칙 — `ReferencedBy` / `InvalidArgument`), 다른 열린 패키지의 메모리 참조(Force여도 `ReferencedBy` / `Busy`), 휴지통 자리 `<휴지통>/<id>.rasset` 점유(`AlreadyExists`). 휴지통이 없는 마운트는 `NotReady`다.
  - 그래도 닫은 뒤 서비스가 실패할 수 있다(`/Engine` 엔진 잠금 `Busy` — 다른 프로세스가 쥠). 보고 `closedPackage`가 닫힌 문서를 알린다(실패한 삭제에서도 참).
  - 닫은 것이 저장하지 않은 새 패키지나 색인 항목이 없는 missing 패키지면 닫는 것으로 끝난다(디스크 파일이 없다 — 휴지통 파일 없음, 서비스 삭제를 부르지 않는다). missing 표지는 파일이 돌아와도 남으므로(19.6절) 색인 항목이 있는 missing 패키지는 서비스가 지운다(리뷰 필수 1 — 성공을 보고하고 파일을 남기지 않게). 닫기로 끝난 패키지를 가리키던 별칭은 남는다(별칭 정리 대상).
  - 닫는 쪽이 성공을 돌려주고도 패키지가 남아 있으면 계약 위반 Error와 `Busy`다.
  - 결과 경로·휴지통 경로는 바꾸기 전에 담거나 할당 없이 옮긴다(바꾼 뒤 할당 실패로 성공한 조작을 실패로 보고하면 ST8a5 기록부가 항목을 만들지 않아 휴지통 파일을 잃는다).
  - 시험: 열린 dirty 패키지 `Normal` 삭제 → `Busy`·파일 그대로, `DiscardChanges` → 삭제·패키지 닫힘, 닫는 쪽이 거부 → 삭제 거부.
- 복제: 원본이 호출 전에 열려 있지 않았으면 끝난 뒤 닫는다(`Close` — 깨끗한 패키지라 버릴 편집이 없다). 열려 있었으면 그대로 둔다.
- 이동: 서비스가 열린 패키지를 Detach하고 경로 표를 고친다 — 패키지는 열린 채 새 경로를 쓴다(문서는 닫지 않는다). 시험: 열린 패키지 이동 뒤 집합의 경로가 새 경로.

**복제 새 이름**: UE `CreateUniqueAssetName` 규칙 — 원래 이름부터 시도하고, 끝 숫자를 떼어 그 수부터(없으면 1부터, 숫자만인 이름은 `_`를 붙여 2부터) 올리며 자릿수를 0으로 채운다. 후보는 색인·별칭 표·집합 경로 표(저장하지 않은 새 패키지)·디스크 파일 어디에도 없어야 한다. 그래도 서비스가 `DuplicatePath`로 실패하면(검사와 쓰기 사이 외부 변경) 다음 후보로 다시 한다. 시도 상한 `MaxDuplicateNameAttempts`(1000 — 넘으면 `AlreadyExists`). 원본 경로 키가 색인에 둘이면 후보를 돌지 않고 바로 `DuplicatePath`다(어느 후보도 같은 실패). 끝 숫자는 상한 10^18로 본다(넘치지 않게).

### 22.4 셸 연결

1. `EditorShellArgs`에 `StringView projectDirectory`(빈 값 = 엔진 전용). 호스트 대신 Launch가 위치 인자(`--`로 시작하지 않는 인자 — 둘 이상이면 Error와 12)를 Projects `ResolveProjectArgument`로 푼다(30장 STD120, 앱 기술 `opensProject` — 호스트는 `ApplicationContext::Project()`를 읽는다): `.rocksproject` 파일이면 그 폴더, 폴더면 그 폴더(그 안에 `*.rocksproject`가 있어야 함 — 위로 올라가지 않는다). 풀지 못하면 Error와 `ProjectOpenFailed`(12 — EditorShellApi `ShellProjectOpenFailedExitCode`, 셸과 호스트가 같이 쓴다)다. 기술자 확장자 비교는 대소문자를 가린다(`.RocksProject`는 기술자가 아니다 — Windows 탐색기 이름과 다를 수 있다, 22.8절). Mac Finder가 붙이는 `-psn_` 인자는 위치 인자가 아니어야 한다 — Mac 단계에서 거른다(22.8절).
2. `RunShell`: `ShellAssets`(셸 비공개 — 타입 세션 `AssetTypeSession`·hook 표 `RegisterProductTypeHooks`·`EditorAssetSession`·`ShellAssetEvents`)를 독 영역(셸 내용)·패널 등록부·창 집합보다 먼저 만들고 연다(패널 내용이 세션·알림을 쥐고, 독 영역이 탭 내용을 쥔다 — 나중에 부서져야 한다). 실패하면 Error와 `ProjectOpenFailed`. 사람 없는 실행(`--self-test`·`--snapshot`)은 프로젝트 인자를 Info와 함께 무시하고 엔진 전용으로 연다.
3. 창 집합 background update(`UiWindowSet::SetBackgroundUpdate` — Step 맨 앞, 창 갱신 앞)가 `EditorAssetSession::Tick` 뒤 revision이 바뀌었으면 `ShellAssetEvents::Publish`한다. 패널은 만들 때 `Subscribe`하고 부서질 때 `Unsubscribe`한다(알리는 중 구독은 끝난 뒤 더한다).
4. 패널 확장(STD46): `ShellExtensions::RegisterPanel(PanelExtension&&) → Result<ShellExtensionToken>`. `PanelExtension`은 `PanelDesc`·기본 배치 `PanelPlacement{relativeTo, side, share}`·등록 모듈 lease·self-test 검사 `PanelSelfCheck`(없어도 됨 — 검사 문맥 `PanelSelfCheckContext`를 받는다, 23장 23.5절 세부 6)·`openOnRegister`(기본 참 — 거짓이면 등록부에만 올리고 열지 않는다, Window 메뉴로 연다: UE 탭 spawner처럼 기본 배치 밖의 탭 — 29장 ST6d3b Inspector 2–4)다. 확장은 셸 실행 전에 등록하고, 셸은 셸 패널을 연 뒤 `Attach`로 `PanelRegistry`에 올려 배치 자리에 연다(자리가 열려 있지 않으면 Warning과 따로 연다). `Attach`는 등록 순서가 아니라 배치 기준 순서로 올린다: `placement.relativeTo`가 아직 올리지 않은 다른 확장이면 그 확장을 올린 뒤에 올린다(기준이 열린 자리·닫힌 자리 모두 — 모듈 시작 순서가 의존 추가로 바뀌어도 같은 배치, UE 선언형 `FTabManager::FLayout`). 올리지 못한 확장(등록 실패)을 기준으로 하는 확장은 기다리지 않는다(자리가 없어 위 Warning). 기준이 순환하면 순환에 든 것 중 등록이 가장 앞선 하나만 올려 순환을 끊고 다시 기준 순서로 돈다(순환 밖 확장은 제자리). 실행 중 등록은 그 자리에서 바로 올린다(기준이 없으면 Warning). 토큰을 놓으면 그 패널을 닫고(띄운 창에 있으면 Warning — 그 창이 닫힐 때까지 남는다) 등록부·확장 목록에서 뺀다. 같은 id를 다시 등록하면 독 영역의 spawner를 그대로 쓴다(독 영역에는 spawner 해제가 없다). 등록부에 이 확장으로 올라간 항목만 표지(`published`)를 달고, 놓을 때 표지가 있는 것만 등록부에서 뺀다 — `Attach`에서 셸 패널과 id가 겹쳐 빠진 확장의 토큰을 놓아도 그 셸 패널은 그대로다(ST8a3 리뷰). 표지가 없는 확장은 self-test 실패다. 열지 않는 확장(`openOnRegister` 거짓)은 셸 self-test가 등록부에 있고 처음 닫혀 있는지만 보고 `selfCheck`를 부르지 않는다. 셸 검사는 `PanelSelfCheckContext::panels`(셸 패널 등록부 — 비었으면 붙은 등록부)를 채워 넘긴다(검사가 다른 패널의 등록·열림을 본다 — `PanelRegistry::IsRegistered`). 갤러리 쪽 확장 `RegisterGalleryPage(GalleryPageExtension{id, displayName, owner, makeContent, lease, selfCheck})`은 같은 토큰·오류 규칙으로 부품 갤러리 패널(ToolParts)에 쪽을 단다(29장 ST6e1 — 셸 self-test가 쪽마다 내용을 만들고 selfCheck를 부른다).
5. 패널 내용 함수는 `PanelContext{allocator, shaper(셸 글꼴 셰이퍼 — Output Log와 같이 쓴다), assets, assetEvents}`를 받는다(셸 문맥 `texts`는 현지화 LZ2d3에서 지웠다 — 글자를 받는 부품용 문구는 패널 요소가 붙은 창의 언어로 푼다). 셸 수명 재료는 등록부 생성 인자 `PanelServices`로 넘긴다.
6. 기본 배치: Asset Browser를 Output Log 탭 묶음에 더한다(UE 기본 배치처럼 아래 탭 — Content Browser와 Output Log가 같은 묶음). 셸 배치 판을 3으로 올린다(20장 STD32).
7. 호스트 종료 코드: 기능 모듈 적재 실패 25(Error — 기능 없이 조용히 열지 않는다).
8. self-test: self-test 프로젝트(23장 STD58 — `Saved/RocksStrata/SelfTestProject`를 새로 만든다, 사람 없는 실행은 사용자 프로젝트를 찾지 않는다)로 열고 세션이 열렸고 프로젝트가 있으며 `/Engine`도 마운트됐고 색인 revision이 0이 아니다, 셸 타입 세션 `TypeRegistry`에 레벨·프리팹 패키지 타입이 있다(STD42 확인 — EditorTests는 시험 Registry라 못 본다), 확장 패널이 하나 이상 등록됐고 확장마다 탭을 앞으로 해 내용을 만든 뒤 그 `PanelSelfCheck`가 통과한다. Asset Browser 검사: `/Engine` 폴더가 트리 뿌리로 있고 트리에 보인다, 모두 펼치면 폴더마다 트리 줄이 있다, 트리에서 폴더마다 골라(목록 부품 선택 → 선택 통지 — 사람 클릭과 같은 경로) 모델이 그 폴더를 고르고 목록 줄이 모델 에셋과 하나씩 맞는다(줄 수 = 에셋 수), 모든 색인 항목의 디렉터리가 폴더로 있다(보인 수 = 색인 수), 엔진 콘텐츠에 에셋이 하나 이상 있다. 끝나면 뿌리만 펼치고 원래 고른 폴더로 돌아간다. 확장 자리는 `relativeTo`를 앞으로 했을 때 확장이 뒤로 가는지(같은 탭 묶음)로 본다. 엔진 콘텐츠는 바꾸지 않는다(조작은 EditorTests가 시험 프로젝트로 본다). Asset Browser 검사는 Show Engine Content를 켜고 돌며 끝에 되돌린다. self-test 프로젝트의 `/Game`에서는 임포트 검사를 한다(23장 23.5절 세부 6).

### 22.5 화면 모델 `AssetBrowserModel`(AssetBrowser 비공개)

- 입력: 세션 색인(`ListUnder`)과 revision. revision이 바뀌면 폴더 표·지금 보기를 다시 만들고, 고른 항목·지금 폴더는 논리 경로로 다시 찾는다(사라졌으면 가장 가까운 남은 부모 폴더).
- 항목 키: 논리 경로 키(`LogicalPath::Key`)의 64비트 해시(`HashStringBytes`) + 충돌 시 순번(0은 쓰지 않는다). 목록 부품의 key로 쓴다(포인터를 프레임 너머로 쥐지 않는다). 폴더 키(`AssetBrowserFolder::viewKey`)는 ST8a3 리뷰에서 먼저 넣었다 — 모델 `FindFolderByViewKey`로 역조회하고 다시 만들어도 같은 폴더는 같은 키다(트리 펼침·선택 유지). 충돌 순번은 넣는 순서 기준이다(폴더는 뿌리 다음 색인 항목 순 — 충돌한 두 항목이 다시 만들 때 키를 맞바꿀 수 있으나 64비트라 받아들인다).
- 색인 계약: 항목의 첫 구성 요소가 배치의 마운트 뿌리가 아니면 새 뿌리를 만들지 않고 그 항목을 빼고 Error다(조용히 다른 뿌리로 보이지 않는다).
- 폴더: 마운트 뿌리와 에셋이 있는 논리 디렉터리(빈 폴더는 보이지 않는다 — 22.8절 한계).
- 형식 이름: 대표 타입 id를 `TypeRegistry`에서 이름으로 푼다(못 풀면 "Unknown" 표시와 형식 필터 "Unknown" 묶음). 아이콘은 형식별 표(ST8d 종류별 동작 등록 전까지 AssetBrowser 안 표 — 모르는 형식은 일반 아이콘).
- 검색: 이름 부분 일치(대소문자 무시) — 지금 폴더 아래 전부(견본과 같다).

**ST8a4 화면(견본 이전)** — UiDemo 견본(`Programs/UiDemo/Private/Gallery/ContentBrowser`, UI 툴킷 26.12절)의 보기 부분을 AssetBrowser 비공개로 옮긴다. 견본은 ST8a6까지 그대로 둔다(UI 세션 갤러리가 쓴다 — 옮긴 쪽만 고친다). 개정 10에서 교차검증(필수 1·권장 4)을 반영했고 개정 11에서 구현에 맞췄다.

1. 옮기는 것: 본체 `AssetBrowserView`(견본 `BrowserView` — 도구 막대·분할 막대·폴더 트리·자산 보기), 타일·목록 행(`AssetBrowserAssetRow` ← `BrowserAssetRow`), 폴더 트리 행(`AssetBrowserFolderRow` ← `BrowserFolderRow`), 행 원본 둘, 스크롤 판(`AssetBrowserScrollPanel` ← `BrowserScrollPanel`, OS 파일 끌기 부분 뺌), 보기 방식·정렬 열 열거. 도구 막대는 뒤로·앞으로·경로(Breadcrumb)·Settings(Tiles·List, Show Engine Content), 자산 보기 위는 Filters·검색, 아래는 바닥 줄이다. ST8a3 뼈대(`AssetBrowserPanel`·`AssetBrowserRow`·`AssetFolderSource`·`AssetListSource`)는 옮긴 것으로 바꾼다. 견본의 `GalleryContext`(갤러리 `FontText`·글꼴 상수)는 `PanelContext::shaper`와 Localization 묶음(`MakePlainLabel`·`BindPlainLabel` — 언어가 바뀌면 레이블이 스스로 다시 푼다)으로, 줄무늬·올림 불투명도는 AssetBrowser 이름 있는 상수로(견본과 같은 값 — 테마 키는 UI 세션이 목록 공용 값을 정할 때) 바꾼다.
2. 옮기지 않는 것(그 단계에서 붙인다): Add·Import·Save All 단추(ST8d·ST8c·저장 명령 — 자리도 두지 않는다, 안 되는 단추를 보이지 않는다), 이름 편집·F2·Delete·문맥 메뉴·끌기(ST8a5), OS 파일 놓기(ST8c), 견본 Details 패널(견본 전용 — Strata 상세 패널은 별도 단계). 이름 레이블은 `InlineEditableText`를 읽기 전용으로 둔다(ST8a5가 켠다).
3. 상태는 키다(교차검증 필수 1 — 모델 번호는 다시 만들 때마다 바뀐다): 지금 폴더와 이력은 폴더 비교 키 문자열이고(All은 빈 값) 쓸 때 `FindFolderByKey`(키 역조회)로 번호를 얻는다(이력 정리 `PruneHistory`의 "살아 있음"도 역조회). 보이는 목록·행 묶기·선택은 항목 키(`viewKey`)이고 모델 `FindEntryByViewKey`로 항목을 찾는다. 형식 필터는 켜진 형식 이름의 집합이다(상한 없음, 의미는 OR — 견본·UE와 같다). revision 뒤 색인에서 사라진 형식이 켜져 있으면 켠 채 둔다(UE처럼 필터 유지 — 결과에 기여하지 않는다). Filters 메뉴는 색인에 있는 형식과 켜 둔 형식을 보인다(켠 것을 끌 수 있게).
4. 모델(`AssetBrowserModel` 확장): `Rebuild(session, types)`가 모든 색인 항목을 에셋 표(이름·경로·폴더 번호·형식 칸·키)로 들고, `Collect(AssetBrowserQuery{folder, search, types, showEngine, sort, ascending}, out)`가 메모리에서 모은다(마운트 밖 항목은 Error와 건너뜀). 자산 보기 목록은 지금 폴더의 하위 폴더(먼저)와 바로 아래 에셋이다. 검색어나 형식 필터가 있으면 지금 폴더 아래 모든 에셋 중 맞는 것만이다(폴더는 빠진다 — UE `SAssetView` `bUsingFolders = IsShowingFolders() && !bRecurse`와 같다). 정렬은 Name·Type·Path(오름·내림, 폴더 먼저 유지, 이름·경로 끝의 숫자는 값 — Localization 5.11절 "이름 순서", 같은 값의 2차 키는 경로 비교 키 오름). 항목 키 공간은 둘이다(교차검증 권장 1): 폴더 카드는 트리와 같은 폴더 `viewKey`, 에셋은 비교 키 해시에 에셋 종류 값을 섞은 것(같은 비교 키의 폴더 `/Game/Props/`와 에셋 `/Game/Props`가 순번으로 갈리지 않는다)이고 두 공간을 한 역조회 표가 겹침 없이 쥔다. 항목 값은 표시에 쓰는 값만 복사한다(색인 포인터를 쥐지 않는다).
5. 형식: `PanelContext`·`PanelServices`에 `TypeRegistry* types`(셸 타입 세션)를 더한다. 형식 이름은 대표 타입 id를 `Acquire`해 도구 이름(없으면 C++ 이름)으로 푼다. 타입 id → 형식 칸(이름·아이콘) 캐시를 모델이 쥐어 다시 만들 때 같은 id를 다시 열지 않는다. 못 풀면 "Unknown"(형식 필터 "Unknown" 묶음)이고 원인 Warning은 캐시가 id마다 한 번 남긴다. 아이콘은 도구 이름 → 아이콘·색 표(AssetBrowser 비공개 `AssetTypeIcons` — ST8d 종류별 동작 등록 전까지)이고 모르는 형식은 일반 아이콘(`Common/File`)이다.
6. 아이콘 자리: 견본 아이콘(30개)을 `Engine/Content/Editor/Icons/AssetBrowser/`로 복사한다(키 `AssetBrowser/<이름>` — 콘텐츠 경로는 `/Engine/Editor/`라 에디터 전용 키 접두 `engine/editor/`와 맞다). 에디터 그림은 엔진 UI 그림(`Content/Ui/Icons` — 게임도 쓴다)과 나눈다(UE `Engine/Content/Editor/Slate`). 셸이 `RegisterEngineUiImages` 뒤에 UiWindowHost `RegisterEngineImageDirectory(atlas, "Content/Editor/Icons")`를 부른다(엔진 폴더 아래 폴더의 SVG 등록 — 엔진 UI 그림과 같은 함수를 쓴다, 공용 유틸 중복 금지. 실패하면 Warning — 아이콘 없이 연다). 견본 사본은 ST8a6에서 지운다.
7. 문구: 패널 문구는 `Loc("AssetBrowser.<키>", "원문")`이다(현지화 방향 — 원문 + 안정 키, 표시 문구는 전부 Text). 바닥 줄은 `{Count, plural, one {# item} other {# items}}` 꼴 서식 문구다(선택이 있으면 `({Selected} selected)`를 붙인 다른 문구 — UE `SAssetView::GetAssetCountText`와 같은 글). 마운트 뿌리 표시 이름은 `/Game` "Content", `/Engine` "Engine"이다(UE와 같다 — `AssetBrowser.Root.Game`·`.Root.Engine`). 풀지 못한 형식은 `AssetBrowser.Type.Unknown` "Unknown"으로 보인다(필터 정체성은 모델 이름 `UnknownAssetTypeName` 그대로 — `TypeText`·`TypeLabel`). 여러 파일이 쓰는 문구는 `AssetBrowserTexts.h` 하나에 둔다. 본체 `FolderText`가 폴더 행에 묶을 Text를, `FolderLabel`이 글자를 받는 부품(경로 막대·폴더 카드·열 폭 재기)용으로 지금 문맥에서 푼 글자를 준다.
8. All 뿌리(교차검증 권장 4 — UE 5.8 기본 `bShowAllFolder = true`): 트리 맨 위에 가상 폴더 "All"을 두고 그 아래 마운트 뿌리다. All은 모델 폴더 표에 없는 보기 전용 항목이다(고정 키 `AssetBrowserAllViewKey` — 해시가 이 값이면 순번으로 비킨다). All을 고르면 자산 보기는 보이는 마운트 뿌리 카드이고, All에서 검색·필터는 보이는 모든 마운트를 본다. 경로 막대 첫 칸은 All이다. 처음 폴더는 프로젝트가 열려 있으면 `/Game`, 엔진 전용이면 `/Engine`이다.
9. Show Engine Content: 프로젝트가 열려 있으면 기본은 끔이다(UE와 같다 — `/Engine` 뿌리를 숨긴다). 엔진 전용이면 늘 켬이고 메뉴 항목은 체크된 채 비활성이다. 끌 때 지금 폴더가 `/Engine` 아래면 `/Game`으로 가고(이력에 넣는다), 이력의 `/Engine` 항목은 이력 정리로 빠지고, 고른 `/Engine` 항목은 선택에서 빠진다. 설정 저장은 셸 설정 문맥이 붙을 때(지금은 실행마다 기본값).
10. revision 갱신: 지금 폴더는 비교 키로 다시 찾고(사라졌으면 남은 가장 가까운 부모, 뿌리까지 없으면 All — 바뀌었으면 이력의 지금 칸을 그 폴더로 바꾸고 그 폴더로 간 것과 같게 한다: 검색 힌트, 선택 비움, 맨 위 — ST8a4 리뷰), 모델 만들기가 실패하면 지금 폴더·이력을 건드리지 않고 빈 보기만 그린다(다음 revision에 되찾는다), 고른 항목은 키로 다시 고르고(사라진 것은 빠진다), 이력은 사라진 폴더를 빼고 이웃한 같은 폴더를 합친다(견본 `PruneHistory`). 스크롤 위치(교차검증 권장 2 — ListView 키 고정은 Measured 높이 방식만이고 Asset Browser 행은 Fixed라 픽셀 offset이 남는다): 다시 채우기 전에 보기가 맨 위 항목 키와 그 안 거리를 적어 두고, 채운 뒤 그 항목이 남아 있으면 그 자리로 offset을 되돌린다(없으면 offset을 범위 안으로 자르기만). 타일 줄의 항목 수는 UiFramework `ListView::ItemsPerLine()`(개정 11에서 더한 공개 조회 — 지금 행 영역 폭의 `Columns`, 1 이상)로 얻는다.
11. 미룬 일 없음: ST8a4에는 다음 프레임으로 미루는 일(견본 `ScheduleDeferred` — 이름 편집·확정 뒤 보이기)이 없다. 이동·필터·정렬은 그 자리에서 다시 채운다(폴더 이동은 선택을 비우고 맨 위로, 필터·정렬은 스크롤을 둔다). ST8a5의 미룬 일(보이기·이름 편집 시작)은 타이머 없이 본체 Arrange 끝에서 처리한다(22.5절 ST8a5b 7 — 개정 14).
12. self-test(엔진 전용 콘텐츠로 — 기대값은 색인에서 따로 센다, 교차검증 권장 3): 처음 상태(보기 방식·정렬·검색어·필터·지금 폴더·이력·고른 항목)를 적어 두고 끝에 되돌린다. 검사: Tiles·List 전환 뒤 항목 수(원본 RootCount·바닥 줄 — 만든 행 수가 아니다)가 같다, 형식을 푼 첫 색인 항목의 폴더로 가면 그 항목이 보이고 형식 이름이 "Unknown"이 아니며 아이콘이 일반 아이콘이 아니다, All에서 그 이름으로 검색한 수가 색인을 대소문자 무시 부분 일치로 직접 센 수와 같고 없는 이름은 0개, 그 항목 형식을 형식 필터로 켜면 보이는 항목이 모두 그 형식이고 수가 색인에서 그 타입 id로 센 것과 같다, Name 내림 정렬은 폴더 묶음·에셋 묶음 안에서 각각 오름의 역순이다(2차 키 경로), 뒤로·앞으로가 폴더를 되돌린다, 바닥 줄이 보이는 수와 고른 수를 말한다. 22.4절 8의 트리 검사(폴더마다 트리에서 골라 원본 줄 = 하위 폴더 + 바로 아래 에셋, 색인 수 대조)도 함께 돈다. 미룬 일이 없어 검사 사이에 프레임을 돌리지 않는다(행 묶기를 보는 검사는 배치를 한 번 돌린다).

**ST8a5 조작과 되돌리기** — 셋으로 나눈다: ST8a5a 기록부(EditorBackend), ST8a5b 조작 화면(이름 바꾸기·복제·삭제·되돌리기·문맥 메뉴·대화상자), ST8a5c 끌어 옮기기. 결정은 STD48·STD49, 휴지통은 22.6절이다.

ST8a5a — `AssetOperationHistory`(EditorBackend 공개, 클래스마다 헤더 — `AssetOperationKind.h`·`AssetOperationStep.h`·`AssetOperationRecord.h`·`AssetOperationHistory.h`·`AssetOperationGroup.h`):
1. 단계 `AssetOperationStep{kind, before, after, id, trashFile}`(종류 `AssetOperationKind{Move, Duplicate, Delete}`)와 기록 `AssetOperationRecord{steps, applied}`다. 사용자 동작 하나(여러 개 삭제·복제·이동)가 기록 하나다(교차검증 필수 2 — UE도 한 번의 삭제·이동이 transaction 하나다). `applied`는 지금 적용된 앞쪽 단계 수다(undo 목록의 온전한 기록은 단계 수, redo 목록은 0 — 사이 값은 중간에 실패한 기록이다). 이동(이름 바꾸기 포함 — 같은 폴더 안 `Move`)은 before = 원래 경로, after = 보고 `path`(새 경로), id = 패키지 id(디렉터리 이동은 null). 복제는 before = 원본, after = 사본, id = 사본 id. 삭제는 before = 지운 경로, after는 비고, id. 경로는 정규화한 논리 경로다.
2. 기록: 세션 공개 조작(`Rename`·`Move`·`Delete`·`Duplicate`)이 성공한 뒤 세션이 단계 하나를 기록한다(공개 조작 = 비공개 `MoveCore`·`DeleteCore`·`DuplicateCore`·`RestoreCore` + 기록 — 되돌리기는 Core만 불러 새 단계를 만들지 않는다, 교차검증 권장). 묶음: `session.BeginGroup()`이 RAII `AssetOperationGroup`을 주고, 열려 있는 동안의 단계는 대기 기록에 붙고 가장 바깥 묶음이 끝날 때 기록 하나로 들어간다(단계가 없으면 넣지 않는다 — 중간에 실패해 멈춘 동작은 성공한 단계만 남는다). 묶음 없이 조작하면 단계 하나짜리 기록이다. 보고에 `recorded`(단계를 남겼는지)를 더한다. 휴지통 파일이 빈 삭제(저장하지 않은 새 패키지 등)는 남기지 않는다(`recorded` 거짓 — 화면이 "되돌릴 수 없다"고 알린다). 기록 할당 실패는 Warning이고 조작은 성공 그대로다(`recorded` 거짓 — 휴지통 파일은 세션을 닫을 때 휴지통과 함께 지워진다). 묶음이 열린 동안 `Undo`·`Redo`는 `NotReady`다. 묶음은 세션 세대를 쥔다(Close 뒤 다시 연 세션에서 옛 묶음이 끝나도 새 묶음을 닫지 않는다 — 쓰기 구간과 같다).
3. 휴지통 파일: 단계는 그 파일이 지금 휴지통에 있을 때만 경로를 쥔다 — 적용된 삭제 단계와 되돌린 복제 단계다. 기록을 버릴 때(새 기록이 redo 목록을 비움, 상한 `AssetOperationHistoryLimit`(100 — 기록 수로 센다) 밀어내기, 영구 실패) 그 기록 단계들이 쥔 휴지통 파일을 모두 지운다. 파일 지우기 실패는 Warning이다(세션을 닫을 때 휴지통 폴더째 지워진다).
4. `EditorAssetSession::Undo(report, mode = Normal)`·`Redo(report, mode = Normal)`: 대상 기록은 중간에 실패한 기록이 있으면 그것(undo는 redo 목록 맨 위의 `applied` > 0, redo는 undo 목록 맨 위의 `applied` < 단계 수 — 한 번에 하나뿐이다), 없으면 undo·redo 목록 맨 위다. 시작 전에 반대 목록 자리를 하나 잡는다(할당 실패면 아무것도 하지 않고 `OutOfMemory` — 다 끝난 뒤 옮기기는 실패하지 않는다). undo는 `applied` − 1부터 거꾸로, redo는 `applied`부터 앞으로 단계마다 Core를 조작과 같은 순서(`BeginWrite` → 열린 패키지 처리 → 서비스 → 구간 닫기)로 부른다. undo — 이동: `Move(after, before)`, 복제: 사본을 mode로 휴지통 삭제(그 사이 참조됐거나 열린 dirty면 실패 — force는 mode가 줄 때만), 삭제: `Restore(trashFile, before)`. redo — 이동: `Move(before, after)`, 복제: `Restore(trashFile, after)`, 삭제: before를 mode로 휴지통 삭제(새 trashFile). 휴지통 삭제의 `peers`는 같은 기록에서 같은 쪽으로 지우는 단계 id다(undo는 복제 단계, redo는 삭제 단계 — 서로 참조하는 묶음을 다시 지울 수 있게). id 검사(교차검증 권장): 단계 전에 손댈 경로(undo 이동·복제는 after, redo 이동·삭제는 before)의 id(색인 또는 집합 경로 표)가 단계 id와 다르면(id가 null인 디렉터리 이동은 보지 않는다 — 경로가 비었으면 null이라 다르다) 그 단계를 하지 않고 `StaleHandle`(보고 `staleRecord`)이다. 되살리기 단계는 휴지통 파일이 있는지 먼저 보고 없으면 `NotFound`(보고 `staleRecord`)다. 단계가 성공하면 `applied`를 고치고 다음 단계로, 실패하면 멈추고 기록은 그 자리에 남는다(원인을 고치고 다시 하면 남은 단계부터 — 보고는 실패한 단계 것). 영구 실패는 `staleRecord`인 둘뿐이다(id 불일치, 휴지통 파일 없음 — 그 밖의 `NotFound`는 IO·감시 지연일 수 있어 기록을 남긴다, ST8a5a 리뷰 권장 1). 영구 실패는 그 단계만 기록에서 뺀다(Warning, 그 단계의 휴지통 파일만 지움, 보고 `droppedStep` — 다른 단계와 그 휴지통 파일은 남아 계속 되돌릴 수 있다, ST8a5a 리뷰 필수 1). 모든 단계를 하면 기록을 반대 목록 맨 위로 옮긴다(중간 실패 기록이 제 목록으로 돌아온 것이면 그 자리 그대로). 성공했는데도 다시 할 수 없는 단계는 기록에서 뺀다(Warning — 복제 undo가 휴지통 파일 없이 끝남, 삭제 redo가 휴지통 파일 없이 끝남, 둘 다 이미 디스크에 없던 파일). 단계가 하나도 남지 않으면 기록을 버린다(`droppedRecord`). 보고 `path`는 실패하면 그 단계가 손댄 경로다(undo 이동·복제는 after, 삭제는 before, redo 복제는 after, 이동·삭제는 before). 닫는 쪽(`AssetPackageCloser`)은 `ClosePackage` 안에서 세션 조작을 부르지 않는다(되돌리기 중 기록부 포인터 — 계약). 할 것이 없으면 `NotFound`(`droppedRecord` 거짓)다. 보고 `path`는 마지막으로 다룬 단계의 에셋이 지금 있는 경로다(되살리거나 옮긴 경로 — 삭제로 끝났으면 지운 경로).
5. 조회: `History()`가 `CanUndo`·`CanRedo`·`UndoCount`·`RedoCount`·`PeekUndo`·`PeekRedo`(다음 Undo·Redo가 다룰 기록 — 4의 대상 규칙, 없으면 null)를 준다(화면 메뉴 문구). 세션 `Close`는 기록과 열린 묶음의 대기 기록을 비운다(휴지통 폴더는 원래 지운다).
6. 시험(EditorTests): 종류마다 조작 → undo → redo의 경로·색인·파일, 이름 바꾸기 undo, 디렉터리 이동 undo, 새 기록이 redo를 비우고 복제 휴지통 파일을 지움, 상한 밀어내기가 삭제 휴지통 파일을 지움(기록 수로), 실패한 undo가 제자리(되돌아갈 경로를 다른 에셋이 차지 → `Move` 실패), 휴지통 없는 삭제는 기록 없음, 할 것 없는 undo `NotFound`, `Close`가 기록을 비움. 교차검증 보강: 묶음 하나가 기록 하나(단계 순서·거꾸로 undo), 묶음 중간 실패 뒤 다시 하면 남은 단계부터, 묶음이 열린 동안 Undo `NotReady`, 서로 참조하는 둘을 `peers`로 지우고 undo·redo, id 불일치 거부(`StaleHandle`·단계 뺌), 휴지통 파일이 사라진 undo 단계 뺌, 상한보다 큰 묶음 하나(단계 수는 상한과 무관). ST8a5a 리뷰 보강(`_PartialAndPermanent`): 묶음 중간 영구 실패 뒤 남은 삭제 단계를 계속 되돌림(휴지통 파일 남음), redo 중간 실패 기록을 새 기록이 앞쪽만 undo로 옮기고 뒤쪽 휴지통 파일을 지움.
7. 폴더 지우기 단계(개정 29 — 36장 36.3절 11): 단계 종류 `RemoveFolder`(before = 폴더 경로, id 없음)는 빈 폴더 하나를 지운 단계다. undo는 `AssetIndex::AddFolder`(이미 있으면 성공), redo는 같은 지우기다. 폴더 삭제 흐름은 에셋 삭제 단계 뒤에 폴더를 깊은 것부터 하나씩 남긴다(undo가 얕은 것부터 다시 만든다).

ST8a5b — 조작 화면(AssetBrowser 비공개):
1. 흐름 `AssetBrowserActions`(창 없는 클래스 — EditorTests가 시험한다): 세션 조작을 부르고 물음은 interface `AssetBrowserPrompter`(삭제 확인 → `{Cancel, Delete, ForceDelete}`, 편집 버리기 확인 → 예·아니오, 오류 알림)로 넘긴다. 물음은 콜백으로 답한다(대화상자는 모달이지만 비동기 — 시험 가짜는 바로 답한다). 수명: 동작은 시작할 때 본체가 준 수명 표지(`WeakPtr` 대상 — 본체가 쥐는 SharedPtr 토큰)를 쥐고, 콜백은 표지가 죽었으면 아무것도 하지 않는다(패널이 닫힌 뒤 대화상자가 답해도 — 교차검증 권장). 한 번에 동작 하나다(진행 중이면 새 동작은 무시). 여러 항목은 세션 묶음 하나 안에서 하나씩 차례로 하고 실패하면 거기서 멈춘다(앞의 것은 남고 되돌리기 기록은 하나 — STD48·ST8a5a 2). 결과는 고를 경로 목록이다. 화면 쪽 `AssetBrowserDialogPrompter`가 ToolElements `CustomDialog`·`MessageDialog`로 묻는다. 갱신: 묻기 전에 한 번(대화상자가 최신 색인을 보게), 동작이 끝난 뒤 한 번 모델을 다시 만든다(7).
2. 이름 바꾸기(F2·문맥 메뉴): 하나만 골랐을 때, 에셋·폴더 카드(마운트 뿌리·All 제외). 그 행의 `InlineEditableText`를 편집 상태로 둔다(읽기 전용은 편집 중인 행 말고는 그대로). 검사(`onVerifyTextChanged`): 비지 않음, '/' 없음, 부모 경로 + 이름이 `ParseLogicalPath`를 통과, 같은 폴더에 비교 키(`LogicalPath::Key` — 대소문자 무시)가 같은 이름 없음(자기 자신 제외) — 실패 문구는 Loc. 검사를 통과한 뒤 서비스가 거부하면(그 사이 외부 변경) 6의 오류 대화상자다. 확정(Enter·초점 잃음, `Cleared`는 취소)이고 이름이 같으면 아무것도 하지 않는다(대소문자만 바꾸기는 이동이다). 폴더 카드는 논리 디렉터리 `Move`다.
3. 복제(Ctrl+D·문맥 메뉴): 에셋만(폴더 카드가 섞이면 메뉴 꺼짐). 묶음 하나 안에서 하나씩 `Duplicate`하고 사본들을 고른다. 하나면 그 사본의 이름 편집을 시작한다(UE와 같다 — 7의 대기 동작. 그 이름 바꾸기는 기록이 따로다 — 22.8절).
4. 삭제(Delete·문맥 메뉴): 에셋만(폴더 삭제는 ST8a에 없다 — STD48). 먼저 고른 것 중 열린 dirty 패키지를 세서 하나라도 있으면 "저장하지 않은 편집 N개를 버리고 지울까" `MessageDialog`(YesNo)를 한 번 묻는다(교차검증 권장 — 항목마다 묻지 않는다, Yes면 `DiscardChanges` 계열로 진행, No면 취소). 다음 확인 대화상자(`CustomDialog`): "{Count} 개 에셋을 지운다" + 색인 디스크 참조자 목록(`AssetIndex::Referencers` — 고른 것끼리의 참조는 뺀다, 최대 `AssetBrowserReferencerListLimit`(20)줄 뒤 "외 N개") + 경고(대상을 가리키는 별칭이 지워져 되돌린 뒤에도 옛 경로 참조는 끊긴다, 저장하지 않은 편집은 돌아오지 않는다). 단추는 남은 참조자가 없으면 [Delete][Cancel], 있으면 [Force Delete][Cancel]이다. 고른 것에 `/Engine` 에셋이 하나라도 있으면 참조자가 보이지 않아도 [Force Delete][Cancel]이고 "엔진 콘텐츠는 다른 프로젝트가 쓸 수 있고 그 참조는 여기서 볼 수 없다" 줄을 더한다(개정 18 — ST8a5b 리뷰 필수 1: 서비스는 `/Engine` 삭제에 늘 Force를 요구한다, prompt `engine`·`RequiresForce`). 지울 순서는 참조자 먼저다(고른 것끼리 참조 그래프에서 다른 대상이 참조하지 않는 것부터 — 순환이 남으면 나머지는 고른 순서, ST8a5a 리뷰 권장 2: 중간에 멈춰도 끊긴 참조가 남지 않게). 묶음 하나 안에서 하나씩 세션 `Delete(path, mode, report, peers)`를 부른다 — `peers`는 고른 에셋 id들이라 고른 것끼리의 참조는 거부 사유가 아니다(교차검증 필수 1: 디스크 참조자가 모두 peers면 세션이 그 삭제를 force로 한다 — 같은 쓰기 구간 안 판정이라 경쟁이 없다. `/Engine`은 원래대로 Force가 있어야 한다 — 그래서 위 단추가 Force다). 그래도 `unsavedEdits`(사이에 dirty가 된 경우)면 같은 편집 버리기 물음을 그 항목에 한 번 더 한다. 기록되지 않은 삭제(`recorded` 거짓)는 Warning 로그만 남긴다(확인 대화상자가 되돌릴 수 없을 수 있다고 이미 알렸다).
5. 되돌리기: Asset Browser에 초점이 있을 때 Ctrl+Z(undo), Ctrl+Y·Ctrl+Shift+Z(redo) — 본체 `OnKeyEvent`(편집 중인 글자 상자가 먼저 받는다). 빈 자리 문맥 메뉴에 "Undo {Operation}"·"Redo {Operation}"(대상 기록 — 단계 하나면 종류와 이름, 같은 부모 폴더 안 이동은 "Rename", 여럿이면 "{Operation} {Count} Items" — 없으면 꺼짐)이 있다. undo·redo의 삭제 단계가 `unsavedEdits`로 멈추면 편집 버리기를 묻고 Yes면 `DiscardChanges`로 다시 부른다(남은 단계부터). Edit 메뉴 전역 경로는 ST5d다.
6. 오류: 실패는 `MessageDialog`(Ok, Error 범주) 하나로 알린다. 문구는 오류 코드별 Loc다: `Busy` 잠금(`BeginWrite` 실패) "다른 프로세스(쿠킹·명령)가 프로젝트를 잠갔다", 참조된 복제 undo "그 사이 참조가 생겨 되돌리지 못했다", 점유 `AlreadyExists` "그 자리에 다른 에셋이 있다", 영구 실패(`droppedStep`) "에셋이 바뀌어 그 단계는 되돌릴 수 없다 — 기록에서 뺐다", 그 밖은 "{Action} '{Path}' 실패: {Error}"(진단 문구가 있으면 붙인다). 같은 실패를 로그에도 Warning으로 남긴다.
7. 조작 뒤 갱신(개정 18 — ST8a5b 리뷰 권장 2: 본체 배치 중 행 회수가 이름 편집기 초점을 뺏어 확정하면 그 이름 바꾸기는 본체 Arrange 끝으로 미룬다 — 목록 배치 안에서 모델을 다시 만들면 목록이 미룬 `Refresh`가 보이기 요청을 지운다): 본체가 바로 모델을 다시 만든다(revision 알림을 기다리지 않는다 — 모델이 만든 revision을 기억해 같은 revision 알림은 건너뛴다). 결과 경로를 모델 `FindEntryByPath`(비교 키 → 항목 키)로 찾아 고르고, 지금 폴더에 없으면(검색 중이 아니면) 그 폴더로 가지 않고 고르기만 건너뛴다. 보이기·이름 편집 시작은 대기 동작이다: 본체가 대기 동작(보일 키·이름 편집 여부)을 적고 `ListView::ScrollIndexIntoView`(자체가 다음 배치로 미룬다)를 부른 뒤, 본체 `Arrange` 끝(행이 만들어진 뒤)에 그 행이 있으면 편집을 시작하고 대기 동작을 지운다(프레임 타이머 없음 — 교차검증 권장. 행이 없으면 다음 Arrange에서 다시 보되 `AssetBrowserRevealMaxArranges`(3)번 뒤 버린다).
8. 문맥 메뉴(오른쪽 단추 — 누른 항목이 선택돼 있지 않으면 그것만 고른다, 견본 `OnPointerEvent`): 항목 위 — Rename(F2)·Duplicate(Ctrl+D)·Delete(Delete)·구분선·Show in Folder(검색·필터 결과에서 그 폴더로 가 그 항목만 고름 — 29장 ST6b3d3의 Inspector 찾아가기도 이 경로)·Copy Path(논리 경로를 클립보드로). 마운트 뿌리·All 카드는 Rename·Delete가 꺼진다. 빈 자리 — Undo·Redo.
9. `/Engine`: 프로젝트가 열려 있어도 엔진 콘텐츠 조작은 허용한다(서비스가 엔진 잠금을 잡는다 — UE도 막지 않는다). 휴지통이 없는 마운트의 삭제는 세션의 `NotReady`를 오류 대화상자로 알린다.
10. 시험: EditorTests `AssetBrowserActions_*`(시험 프로젝트, 가짜 prompter): 이름 바꾸기·잘못된 이름 검사(비교 키 같은 이름), 여러 개 복제(고를 경로·기록 하나), 삭제 확인 취소·Delete·참조되면 ForceDelete만·서로 참조하는 둘은 Delete로 지워짐(peers)·편집 버리기 한 번 묻기·아니오면 취소, 여러 개 중간 실패에서 멈춤, undo·redo 경로와 메뉴 문구, 오류 알림 문구 코드, 수명 표지가 죽은 뒤 답한 콜백 무시. self-test는 엔진 콘텐츠를 바꾸지 않는다(22.4절 8) — 에셋 문맥 메뉴가 만들어지고 항목 켜짐이 맞는지, F2가 그 행을 편집 상태로 두고 Escape가 되돌리는지(배치를 한 번 돌림)만 본다.

ST8a5c — 끌어 옮기기(AssetBrowser 비공개):
1. 끌기 연산 `AssetDragOperation`(EditorFramework `DragDrop/AssetDragOperation.h` 공개 타입, `EditorDragOperation` 파생 — 개정 32): 끄는 항목(고른 것 — 누른 항목이 선택에 없으면 그것만)마다 논리 경로와 에셋 id·타입을 든다(폴더는 id와 타입이 0). 그래프 편집기처럼 에셋을 받는 다른 창은 id로 쓴다(AudioSystem 3.60a.8절). 자산 보기 행(에셋·폴더 카드 — 마운트 뿌리·All 카드는 끌 수 없다)의 `OnDragDetected`가 본체에 물어 만든다. 장식은 UiFramework `DragDecorator`로 이름 하나 또는 "{Count} items"이고, 놓을 곳 판정에 따라 확인·금지 아이콘이다(UE `FDecoratedDragDropOp`). 폴더 트리 행 끌기는 후속이다(22.8절). 목록 부품 지원(개정 17 — UE `STableRow::OnDragDetected`): UiFramework `ListView::SetOnRowDragDetected`를 묶으면 마우스 왼쪽 행 누름이 끌기 감지(`detectDrag`)를 원하고, 문턱을 넘으면 누른 항목 키로 그 delegate를 부른다(reply의 `beginDrag`로 시작). Multi 모드에서 여럿 고른 중 고른 항목을 수식 키 없이 누르면 선택 바꾸기를 놓을 때로 미룬다 — 끌기가 시작되면 고른 것을 그대로 끈다(UE `bChangedSelectionOnMouseDown`). 행 요소는 누름을 처리하지 않는다(목록이 올라온 누름으로 고른다). 구현(개정 19): 본체 `BeginAssetDrag`가 타일·목록 두 보기의 delegate다(보기 순서로 모으고, 마운트 뿌리 카드가 섞이거나 동작 진행 중이면 끌지 않는다). 여럿이면 장식 글자는 "{Count} items"(Loc 복수형)이고, 판정 없음(에셋 위·빈 자리)은 아이콘이 없다. 끄는 폴더 아래 항목(검색 보기에서 폴더와 그 안 항목을 같이 고름)은 싣지 않는다 — 폴더와 함께 옮겨진다(개정 20 — ST8a5c 리뷰 권장 3, UE도 뺀다). 목록은 미룬 누름을 놓기·Cancel·capture 잃음(`OnPointerCaptureLost`)에서 버린다(개정 20 — 리뷰 권장 1).
2. 놓을 곳: 폴더 트리 행과 폴더 카드(자기 자신·자기 아래·지금 부모·다른 마운트·All이면 거부 — Unavailable 커서, 비교는 비교 키). 받는 행은 놓기 표시(`DropHintPaint`)를 그린다. 구현(개정 19): 판정은 본체 `DragOverFolder`(Accept·Reject — 동작 진행 중도 Reject, 에셋 항목 위는 Unhandled로 목록에 올라간다)가 하고 끌기 장식 판정도 바꾼다. 행은 `AssetBrowserDropHint`(판정 → 활성·거부 표시, 테마 "DropTarget" 스타일, 행이 다시 묶이면 지움)를 쥐고 `OnPaintOverlay`로 그린다. 끌기 후보 등록(`RegisterDragCandidate`)은 쓰지 않는다 — 목록이 행을 다시 쓰고 후보 표시(끌기 시작 때 모든 받는 곳 강조)는 UE Content Browser에도 없다. 끌고 머무르면 펼치기는 후속이다(22.8절).
3. 놓으면 묶음 하나 안에서 하나씩 `Move`(대상 폴더 + 이름)하고 실패하면 멈춘다(ST8a5b 1 흐름 — 되돌리기 기록은 하나). UE는 놓을 때 Copy·Move 메뉴를 묻지만 ST8a는 이동만이다(22.8절).
4. 시험: EditorTests `AssetBrowserActions_MoveTo`(대상 검사 거부 조건, 여러 개 이동, 중간 실패 멈춤, undo), EngineTests(UiFramework) `UiFramework_ListRowDragKeepsMultiSelection`(감지·미룬 선택·끌기 뒤 선택 유지·끌기 없는 놓기의 선택 바꾸기). 끌기 화면은 사람 확인이다(self-test는 엔진 콘텐츠를 바꾸지 않는다 — 개정 19: self-test가 고른 에셋 끌기의 경로, 지금 폴더·All 거부, 조상 폴더 받음, 에셋 위 Unhandled, 나가면 판정 지움, 마운트 뿌리 카드 끌기 없음을 놓지 않고 본다).

#### 22.5.1 도구 막대와 소스 패널(개정 34)

UE 5.8 Content Browser의 배치와 수치를 그대로 쓴다(`SContentBrowser.cpp`·`SContentBrowserSourceTree.cpp`, `StarshipStyle.cpp`의 "ContentBrowser.ToolBar"). 길이는 배율 1의 픽셀이다.

1. **전체**: 맨 위에 두께 2의 줄, 그 아래 가로 분할 막대(손잡이 2). 왼쪽은 소스 패널(내용 크기 칸, 처음 폭 230, 최소 20), 오른쪽은 도구 막대 · 에셋 보기 · 아래 막대다.
2. **도구 막대**(`AssetBrowserViewToolbar.cpp`): 바탕 Panel, 여백 (3, 4). 서랍에서는 바탕을 칠하지 않는다. 안쪽 막대는 왼쪽 간격 5, 여백 (4, 2)이고 줄이 둘이다(줄 높이 24, 줄 사이 4, 부품 좌우 2).
   - 첫 줄: Add, Save All(바뀐 레벨과 에셋을 묻고 저장), 뒤로, 앞으로, 경로. 뒤로·앞으로의 툴팁은 갈 폴더를 말하고("Back to {Folder}"), 갈 곳이 없으면 없다.
   - 둘째 줄: 필터 단추(그림과 화살표만), 검색(최소 180, 남은 폭 전부), 잠금 단추.
   - 오른쪽 위: 서랍 도킹 단추(서랍일 때)와 Settings 단추(높이 24, 위 2, 왼쪽 간격 5).
   - Import 단추는 없앴다. 임포트는 Add 메뉴와 빈 자리·폴더 문맥 메뉴에 있다.
3. **아래 막대**: 위 간격 2, 바탕 Panel, 여백 3. 글은 도구 막대 안쪽과 같은 여백에 좌우 4를 더한다.
4. **소스 패널**(`AssetBrowserViewSources.cpp`, 영역은 `AssetBrowserSourceArea`): 바탕 Panel, 여백 2. 안은 세로 분할 막대(손잡이 2, 잡는 너비 8, 바탕 Recessed)이고 위가 Favorites(22.5.2절, 몫 0.2), 아래가 프로젝트 영역(몫 0.8)이다. 펼친 영역은 나눈 몫(최소 120)이고 접은 영역은 머리 높이만 쓴다. 머리는 높이 32, 제목(프로젝트 기술자의 이름, 엔진만 열었으면 "Engine")과 돋보기 단추이고, 돋보기를 누르면 머리 아래에 검색 상자가 나온다.
5. **폴더 검색**: 이름에 글이 든 폴더와 그 조상만 보인다(대소문자 무시). 거르는 동안 맞는 폴더를 모두 펼치고, 비우면 거르기 전의 펼침으로 돌아간다. 지금 폴더가 걸러지면 트리의 고름만 비우고 지금 폴더는 그대로다. 트리에서 새 폴더를 만들거나 이름을 바꾸면 검색을 비우고 소스 패널을 보인다.
6. **잠금**: 잠근 브라우저는 Browse to Asset의 대상에서 빠진다. 모두 잠겼으면 알림을 띄운다. 임포트는 잠금과 상관없다. 잠금은 저장하지 않는다. 도구 막대의 단추와 Settings 메뉴 Manage 묶음에서 바꾼다.
7. **Settings 메뉴 순서**: View Type, Thumbnails, Show(Sources Panel, Favorites), 구분선 뒤 Engine Content·Plugin Content, Search, Manage.
8. **저장**: 소스 패널 보이기, 폭(끌기를 놓을 때 한 번), 프로젝트 영역 펼침은 사용자 설정 `AssetBrowserUserSettings`다. 쓸 수 없는 폭은 저장하지 않고, 읽은 값이 그러면 230이다.
9. **UE와 다른 점**: 창이 아주 좁아도 도구 막대는 두 줄이다(UE는 부품을 더 잘게 다음 줄로 넘긴다). Collections 영역, 정렬 단추, 필터 줄은 다음 단계다.
10. **시험**: `UiFramework_SplitterChangesSlotSizing`, `UiFramework_ExpandableAreaFillsItsSlot`, `ToolElements_ActionButtonClicksOrOpensMenu`(아이콘 바꾸기), `AssetBrowserPreferences`의 새 설정, `ShellAssetBrowsing_LockedBrowserIsSkipped`, self-check `CheckSourcesPanel`(보이기, 폴더 검색, 잠금).

#### 22.5.2 Favorites 영역(개정 35)

UE `SFavoritePathView`와 같다. 소스 패널의 맨 위 영역이고 처음에는 접혀 있다.

1. 즐겨 찾는 폴더를 더한 차례로 늘어놓는다. 자식은 보이지 않는다. 행은 폴더 트리와 같은 행이라 끌어 놓기와 폴더 메뉴가 된다. 누르면 그 폴더로 가고, 지금 폴더가 즐겨찾기면 그 행도 골라진다.
2. 폴더 메뉴의 "Add To Favorites"·"Remove From Favorites"로 바꾼다. 여럿을 골랐으면 첫 폴더가 더할지 뺄지를 정한다. 영역을 감춘 채 더하면 영역이 보인다.
3. 하나도 없으면 높이 88의 안내("Right click a folder to add it to your favorites.", 기울임, 가운데, 여백 8)를 보인다. 영역 머리의 돋보기로 이름을 찾는다.
4. 목록은 사용자 설정 `AssetBrowserFavoriteSettings::folders`(논리 경로)다. 지금 없거나 숨긴 폴더는 보이지 않을 뿐 목록에 남는다. 목록 글은 EditorFramework의 `UserNameList`가 만든다(머티리얼 편집기의 즐겨 찾는 노드와 같이 쓴다). 보이기와 펼침은 `AssetBrowserUserSettings`다.
5. 다음 단계: 폴더를 옮기거나 이름을 바꾸면 목록이 따라가기(UE `FixupFavoritesFromExternalChange`), 끌어서 더하고 순서 바꾸기, Edit Favorite Item(별칭과 단축키).
6. 시험: `AssetBrowserFavorites_KeepsFoldersInOrder`, self-check `CheckFavorites`.

#### 22.5.3 UE 5.8과 맞춘 세부(개정 37)

근거는 UE 5.8의 `SAssetView.cpp`, `AssetViewWidgets.cpp`, `SourcesViewWidgets.cpp`, `SContentBrowser.cpp`, `ContentBrowserMenus.cpp`다.

- 목록 칸: 왼쪽 여백 8, 아이콘 뒤 6, 오른쪽 여백 없음. 이름은 Regular 9. 긴 이름·형식·경로는 가운데를 줄인다.
- 빈 폴더: 목록 가운데(위 여백 14, 둘레 8)에 "Drop files here or right click to create content."를 보인다. 검색어나 형식 필터가 있으면 그 위에 "No results, check your filter."를 더한다. 누름과 끌어 놓기는 아래의 판이 받는다.
- 경로 줄: 조각 뒤의 화살표를 누르면 보이는 하위 폴더의 메뉴가 열리고, 고르면 그 폴더로 간다. 마지막 조각 뒤에도 화살표가 있다.
- 검색 상자: 최소 180, 최대 640.
- 폴더 트리: 화살표 둘레에 여백이 없고 아이콘 뒤는 2다.
- Settings 메뉴: Thumbnails 묶음은 보이기 항목 뒤다.
- Add 툴팁의 둘째 줄은 Ctrl + 오른쪽 클릭을 알린다.
- 저장 안 된 표시: 타일은 썸네일 안쪽 왼쪽 아래(여백 4)에 상태 막대(안쪽 여백 2, 반경 2, Panel 0.75)와 별표 16을 겹친다. 목록은 아이콘 왼쪽 아래에 아이콘의 0.6배 별표다. 저장할 수 없는 패키지(`/Engine`)에는 달지 않는다(UE는 단다 — 우리는 그 패키지를 저장 대상으로 세지 않는다). 보기가 0.1초마다 보이는 행을 확인하고 바뀐 행만 다시 배치한다.
- 에셋 툴팁: 이름(흰색), 아이콘과 형식, 형식을 풀지 못한 까닭, 저장 안 된 상태, 구분선 1(#484848), "Hold Ctrl + Alt for more". 줄 사이는 6, 아이콘 뒤는 4다. Ctrl + Alt를 누르는 동안 안내 글 자리에 경로를 보인다. 폴더 툴팁은 이름, 아이콘과 "Folder", 구분선, 경로다. 바깥 상자는 다른 툴팁과 같은 테마 모양이다. UE의 경로 길이·쿠킹 길이·레지스트리 태그·소스 파일 줄은 아직 없다.

남은 차이: 목록의 크기 단계와 썸네일, 경로 줄의 상자 모양·경로 입력·기록, 에셋 툴팁의 나머지 줄, View Type의 Column(그때 List에서 Path 열을 뺀다), 뿌리 행 위의 여백 3.

### 22.6 되돌리기 `AssetOperationHistory`와 휴지통

- 기록: 단계 `{kind(Move·Duplicate·Delete), before 경로, after 경로, id, 휴지통 파일, force}`의 목록과 적용 수(22.5절 ST8a5a 1). `force`는 삭제 단계가 Force로 지워졌는지이고, redo는 받은 mode에 Force를 더해 사용자가 이미 한 결정을 다시 적용한다 — undo 뒤 새로 생긴 참조자도 묻지 않고 끊는다(개정 18 — ST8a5b 리뷰 필수 2: 참조된 에셋·`/Engine` 삭제의 undo 뒤 redo가 늘 실패하던 것. 편집 버리기 재시도도 Force가 유지된다). 세션이 조작 성공 뒤 단계를 남기고, 묶음이면 묶음 끝에 기록 하나로 넣는다. 새 기록은 redo 목록을 비운다(redo 목록의 되돌린 복제 단계가 쥔 휴지통 파일도 지운다 — 개정 14 정정: 삭제 단계가 아니다).
- `Undo(mode)`·`Redo(mode)`: 단계마다 위 역연산을 세션 조작과 같은 순서(`BeginWrite` → 열린 패키지 처리 → 서비스 → 구간 닫기)로 한다(id 검사, 중간 실패는 기록이 그 자리에 남음, 영구 실패는 버림 — 22.5절 ST8a5a 4). 결과는 `AssetOperationReport`(`staleRecord`·`droppedRecord`).
- **휴지통 자리**(교차검증 필수 2): 마운트 뿌리마다, 실행마다 따로 둔다 — `/Game`은 `<Project>/Saved/AssetTrash/<실행 guid>/`, `/Engine`은 `<Engine>/Saved/AssetTrash/<실행 guid>/`(같은 볼륨 안 이동이 되게). 실행 폴더에는 그 실행이 쥔 잠금 파일 `Session.lock`(`FileLock`)을 둔다. 시작 정리는 잠금 파일이 있고 그 잠금을 잡을 수 있는 옛 실행 폴더만 지운다(다른 Strata가 쓰는 휴지통은 건드리지 않는다 — 지운 수는 Info). 잠금 파일이 없는 폴더는 막 만들어져 아직 잠금을 잡지 않은 다른 실행의 것일 수 있어 남긴다(probe가 잠금 파일을 만들면 그 실행과 겹친다 — 엔진 휴지통 뿌리는 모든 프로젝트가 같이 쓴다). 자기 실행 폴더의 잠금이 `Busy`면 guid를 새로 뽑아 다시 한다(`MaxTrashRunAttempts` 4). 세션 `Close`는 자기 실행 폴더를 지운다.
- AssetDatabase 추가(에셋 세션들에 알림):
  - `AssetService::DeleteToTrash(lock, target, force, trashDirectory, result, warnings, failure)` — `Delete`와 같되 파일을 지우는 대신 `trashDirectory`(없으면 만든다)의 `<id>.rasset`으로 옮기고 `result.trashFile`에 그 경로를 둔다(호출자가 대상 마운트의 휴지통을 준다). 휴지통 자리가 차 있으면 바꾸기 전에 `AlreadyExists`, 빈 `trashDirectory`는 `InvalidArgument`. 저장하지 않은 새 패키지는 휴지통이 없다(닫기만 — 되돌리기 항목을 만들지 않고 그 사실을 보고에 싣는다). `/Engine`은 기존 삭제처럼 엔진 잠금 아래에서 옮긴다.
  - `AssetService::Restore(lock, trashFile, path, result, failure)` — 경로·id가 색인·별칭 표·집합(열린 패키지·저장하지 않은 새 패키지·missing 패키지 파일 이름 — `EditorPackageSet::FindPathOwner`)·디스크 어디에도 없을 때 휴지통 파일을 그 경로의 Content 파일로 옮기고 색인을 갱신한다. `/Engine`은 엔진 잠금 아래에서 한다. 오류: 점유 `DuplicatePath`·`DuplicateAssetId` / `AlreadyExists`, 휴지통 파일 없음 `NotFound`, 잠금 아님 `InvalidArgument`, IO 오류. `result`는 성공 때만 쓰고, 옮기기가 실패하면 만든 부모 디렉터리는 남는다.
  - 계약(ST8a1 리뷰): `trashFile`이 빈 성공은 되살릴 것이 없다는 뜻이다(새 패키지·이미 디스크에 없던 파일 — 되돌리기 항목을 만들지 않는다). 휴지통 이름이 id라 같은 id를 다시 지우려면 앞 휴지통 파일이 비어 있어야 한다 — 되살리기는 파일을 옮겨 오고(복사하지 않는다), 기록에서 밀려난 삭제 항목의 파일은 지운다. 휴지통 옮기기가 실패하면 디스크·색인·별칭은 그대로지만 열려 있던 대상 패키지는 이미 닫혔다(기존 `Delete`와 같다 — 세션은 열린 패키지를 서비스 전에 스스로 다루므로 이 상태를 보고에 싣는다). `Move` 대상 검사도 missing 패키지(그 아래 포함)를 점유로 본다(`Duplicate`는 원래 본다).
  - 의존 방향: `ProductAssetHooks` → 도구 모듈(TextureTools 등) → AssetCooker, AssetDatabase는 ModuleLoader에만 공개 의존한다(도구 모듈에 의존하지 않는다).

### 22.7 시험

- EngineTests(AssetDatabase): `AssetIndex_Revision`(Rebuild·RebuildMount·Refresh·RefreshPaths·RootLost·Rebuild 비우기마다 오름, 실패한 준비는 그대로), `AssetService_DeleteToTrash`·`_Restore`(점유 거부 — 색인·별칭·열린 패키지·새 패키지·디스크, 같은 id 거부, `/Engine` 엔진 잠금, 별칭 경고) — ST8a1.
- EngineTests(AssetCommandlets): 기존 명령 시험이 `AssetTypeSession`으로 그대로 통과 — ST8a1.
- EditorTests(EditorBackend): 시험 에셋으로 만든 임시 프로젝트에서 `EditorAssetSession` 열기(프로젝트·엔진 전용), 감시 가짜 원천 이벤트 → `Tick` → revision 오름, 조작 넷의 성공·실패(다른 잠금 객체가 쥠 → `Busy`, 겹친 쓰기 구간은 잠금 하나, 참조된 삭제 거부·force), 열린 패키지(22.3절 시험 셋 + 복제 원본 닫기 + 이동 경로), 복제 이름 규칙(`Rock`→`Rock1`, `Rock9`→`Rock10`, `Rock007`→`Rock008`, `123`→`123_2`, 디스크에만 있는 후보 건너뜀), 휴지통 실행 폴더(다른 실행의 잠긴 폴더를 지우지 않음) — ST8a2(EditorTests `EditorAssetSession_Opens`·`_TickAppliesChanges`·`_WriteScopes`·`_Operations`·`_OpenPackages`·`_DuplicateNames`·`_TrashRuns`·`_DeleteChecks`·`_TrashFailures`, 디스크 임시 프로젝트 — 휴지통 잠금이 OS 파일 잠금이라. 리뷰 보강: 복제 후보 별칭·새 패키지·missing 자리와 `Rock0`→`Rock1`·`Rock99`→`Rock100`, 잠금 파일 없는 옛 폴더 보존, 닫기 전 거부(참조된 dirty 패키지 — 열린 채 dirty, 휴지통 자리 점유, `/Engine` Force), 닫는 쪽 계약 위반, missing 둘(파일 없음 → 닫기만, 색인 항목 있음 → 휴지통), 휴지통 준비 실패(엔진 Warning·게임 열기 실패 뒤 다시 열기), `/Engine` 삭제는 엔진 휴지통, 디렉터리 이름 바꾸기 id 없음, 닫고 다시 연 세션의 옛 쓰기 구간. 검사와 쓰기 사이 외부 점유의 재시도·시도 상한·원본 경로 키 둘·`Pump` 오류 한 번 경고는 장면을 만들 수 없어 코드 검토로만 본다). 되돌리기 왕복(이동·복제·삭제 undo → redo, 실패한 undo가 기록을 남김, 상한에서 휴지통 정리, 묶음·peers·id 검사·영구 실패 버림 — 22.5절 ST8a5a 6) — ST8a5a(EditorTests `AssetOperationHistory_*`).
- EditorTests(EditorFramework·AssetBrowser — ST8a3 리뷰): `ShellAssetEvents_PublishesOnChange`·`_ChangesDuringPublish`(알리는 중 구독 빼기·더하기, 대기 구독 빼기, 다시 들어온 `Publish` 무시), `ShellExtensions_AttachAndRelease`(잘못된 등록·같은 id, 실행 전 등록부에 없음, `Attach` 뒤 같은 탭 묶음, self-test 통과·실패, 놓으면 닫고 빼며 남은 spawner로 열어도 내용 함수를 부르지 않음, 실행 중 재등록), `_AttachFailures`(셸 패널과 겹친 id는 빠지고 self-test 실패·놓아도 셸 패널 그대로, 배치 자리 없음 따로 열기), `AssetBrowserModel_BuildsFolders`(뿌리 순서·이름, 대소문자만 다른 폴더 하나, 자식 정렬, 폴더 목록 하위 폴더 먼저, All은 뿌리, 두 키 공간, 형식 등록부 없으면 Unknown, 조상·경로, 모르는 번호)·`_CollectQueries`(검색 대소문자 무시·아래 전부·에셋만, 형식 필터 OR, Name 내림 묶음별 역순, Path 정렬, Show Engine Content)·`_TypesAndEngine`(형식 등록부 이름·일반 아이콘, 같은 이름 2차 키 경로 오름, 필터 모드 엔진 숨김, Type 정렬)·`_RebuildKeepsKeys`(revision 뒤 폴더·에셋 키 유지, 형식 수, 사라진 폴더·에셋 키, 모두 지우면 뿌리 둘) — ST8a4. 세션 장면은 `EditorBackend/Tests/EditorAssetSessionTestSupport.h`로 나눠 같이 쓴다.
- `RocksStrata --self-test`: 22.4절 8 — ST8a3·ST8a4. FoundationTests `HostSettings_ProjectDirectoryAndUserData`가 `ResolveProjectArgument`(파일·끝 '/' 폴더·기술자 없는 하위 폴더 `NotFound`·없는 기술자·다른 파일·빈 인자·구분자 없는 상대 기술자 → ".")를 본다 — ST8a3.
- 화면: `--snapshot`으로 Asset Browser 모양 확인(push 전). 조작 화면 흐름은 사람 확인 목록에 둔다.

### 22.8 한계와 후속

- 목록 보기 행 교대 바탕(UiDemo 견본 self-test 274가 보던 것)은 기계 확인이 없다 — 사람 확인 항목이다(ST8a6 리뷰).
- 빈 폴더는 보이지 않고 새 폴더 만들기가 없다(색인은 패키지만 안다 — 폴더 경로 캐시는 ST8d와 함께).
- 폴더 삭제, 삭제 대화상자의 Replace References(참조 대체 — UE `SDeleteAssetsDialog`)는 뒤로 미룬다(STD48). 여러 패키지 삭제의 고른 것끼리 참조는 세션 `Delete`의 `peers`로 판정한다(개정 14).
- 이동·이름 바꾸기가 남기는 별칭은 쌓인다(UE Fix Up Redirectors에 해당하는 별칭 정리 화면은 후속 — 같은 에셋으로 되돌아오는 이동은 서비스가 별칭을 지운다).
- Force 삭제여도 다른 열린 패키지가 대상을 참조하면 `Busy`로 거부한다(UE는 메모리 참조를 null로 바꾸고 지운다 — 끊긴 참조가 저장되지 않게 하는 쪽을 골랐다).
- 되돌리기 기록은 둘이다: 객체 Transaction 기록부(문서 편집)와 에셋 조작 기록부. 하나의 Edit 메뉴 순서로 합치는 것은 ST5d다.
- OS 경로 길이 한도는 미리 막지 않는다 — 서비스·파일 시스템이 보고한 오류를 6의 대화상자로 알린다.
- 복제 하나 뒤 바로 이름을 바꾸면 되돌리기 기록이 둘이다(복제·이름 바꾸기 — UE는 하나다. 묶음을 이름 편집 끝까지 여는 것은 편집 취소·초점 이동과 엮여 후속).
- 끌어 옮기기(ST8a5c): 폴더 트리 행 끌기, 마운트 뿌리·All 끌기, 끌고 머무르면 펼치기는 후속이다.
- 저장하지 않은 새 패키지는 목록에 보이지 않는다(색인 항목만 — 에셋 생성 화면 ST8d 때).
- 지운 별칭과 삭제 때 버린 편집은 되살리지 않는다. 되돌리기 기록은 실행이 끝나면 사라진다.
- 썸네일은 ST8b(SP-RN4), 임포트·재임포트는 ST8c, 에셋 선택기·종류별 동작·참조 찾기는 ST8d.
- 조작 직전 `Pump`로도 아직 오지 않은 외부 변경(이벤트 지연)은 서비스 자체 검사(디스크 점유 확인)에 맡긴다. 다른 프로세스가 막 만든 참조자는 삭제 확인 목록에 없을 수 있다.
- 감시 `Start`는 마운트마다 `RebuildMount`라 `Initialize`의 열거·Stat을 한 번 더 한다(바뀌지 않은 파일은 Open이 쓴 캐시로 다시 읽지 않는다). 지금 색인을 지문 원천으로 쓰는 감시 시작(디스크 캐시 없이)은 큰 프로젝트에서 열기 시간을 재고 정한다(ST8a2 리뷰 권장 5).
- Filters 메뉴는 색인에 있는 형식(과 켜 둔 형식)만 보인다(UE는 등록된 형식 범주 전부 — 종류별 동작 등록 ST8d 때 범주 메뉴로). 이력은 폴더만 되돌린다(UE `FHistoryData`는 선택도 되돌린다 — ST8a5 뒤 후속). 끌어 놓기는 36장 STD189(PA1d)부터 UE처럼 Move Here·Copy Here 메뉴를 묻는다(Advanced Copy Here는 PA1f).
- 닫은 뒤 서비스가 실패하는 `/Engine` 엔진 잠금 `Busy`는 세션이 미리 볼 수 없다(잠금을 잡아야 안다) — 보고 `closedPackage`로만 알린다.
- 확장 lease는 `ShellExtensions` 항목이 쥔다. 실행 중 기능 모듈 내리기를 더하면 패널 내용 Element(띄운 창에 남을 수 있다)도 lease 사본을 쥐어야 한다(ST8a3 리뷰 — 지금은 모듈을 셸이 끝난 뒤에만 내린다).
- 의존 방향: EditorShellApi `EditorShell::Extensions()`가 EditorFramework 형식(`ShellExtensions`)을 앞 선언으로 돌려준다(STD46 — 기능 모듈은 두 모듈에 모두 의존한다). 확장 등록 면을 EditorShellApi 쪽 인터페이스로 옮길지는 두 번째 기능 모듈 때 정한다.
- 띄운 창에 있던 확장 패널을 놓으면 그 창이 닫힐 때까지 남고, 같은 id를 다시 등록하면 독 영역 spawner의 옛 표시 이름이 남는다(독 영역에 spawner 해제·이름 바꾸기가 없다 — 독 영역 보강 때).
- `ResolveProjectArgument`의 `.rocksproject` 비교는 대소문자를 가린다(UE는 `.uproject`를 가리지 않는다 — 사람 확인 때 다시 본다). Mac `-psn_` 인자 거르기는 Mac 단계 몫이다.

### 22.9 단계

| 단계 | 내용 | 완료 기준 |
|---|---|---|
| ST8a1 | AssetDatabase `AssetIndex::Revision`·`DeleteToTrash`·`Restore`·`AssetTypeSession`(`AssetTypeModules` 포함 — AssetCommandlets에서 이전), Developer 모듈 `ProductAssetHooks`(`RegisterProductTypeHooks` 이전), AssetCommandlets·RocksCommandlet 전환, 에셋 세션 알림. 레벨·프리팹 타입 확인은 ST8a2에서 명령 실행 파일 `class-defaults-dump`로 했다(EditorTests는 시험 타입 Registry를 써서 확인하지 못한다 — 셸 세션 `TypeRegistry`에 레벨·프리팹 타입이 있는지는 ST8a3 self-test가 본다) | EngineTests 바뀐 시험, RocksCommandlet 빌드 |
| ST8a2 | EditorBackend `EditorAssetSession`(열기·감시 Tick·쓰기 구간·조작 넷·열린 패키지·복제 이름·실행별 휴지통) | EditorTests |
| ST8a3 | `EditorShellArgs::projectDirectory`·호스트 위치 인자·`ProjectOpenFailed`, 셸 타입 세션·에셋 세션, `ShellExtensions`·`PanelContext`·spawner 중계, 호스트 기능 모듈 적재, AssetBrowser 모듈 뼈대(폴더 트리 + 목록, 읽기만), 기본 배치 판 3 | `RocksStrata --self-test`, snapshot |
| ST8a4 | 화면 완성(견본 이전 — 타일·목록·열 정렬·검색·형식 필터·이력·경로·바닥 줄·Show Engine Content), revision 갱신 | self-test, snapshot |
| ST8a5a | `AssetOperationHistory`(단계·묶음 기록)·`AssetOperationGroup`·세션 Core 분리·`Undo`·`Redo`(mode·id 검사·영구 실패 버림)·`Delete` peers·보고 `recorded`·`staleRecord`·`droppedRecord` | EditorTests |
| ST8a5b | `AssetBrowserActions`·prompter·이름 바꾸기·복제·삭제 확인·편집 버리기·오류 대화상자·Ctrl+Z·Ctrl+Y·문맥 메뉴 — 삭제 화면은 되돌리기와 함께 나간다 | EditorTests, self-test, snapshot |
| ST8a5c | 끌어 옮기기(`AssetDragOperation`, 트리 행·폴더 카드 놓기) | EditorTests, snapshot |
| ST8a6 | UiDemo 견본 Content Browser 삭제(UI 세션과 맞춤), 문서 정리 | UiDemo 빌드·self-test |

### 22.10 개정 이력

| 개정 | 날짜 | 내용 |
|---|---|---|
| 36 | 2027-01-03 | 22.5.3절: 목록 칸, 경로 줄의 하위 폴더 메뉴, 빈 폴더 안내, 트리 간격을 UE 5.8 값으로 |
| 37 | 2027-01-03 | 22.5.3절: 저장 안 된 표시, 에셋과 폴더의 툴팁 |
| 35 | 2027-01-02 | 22.5.2절: Favorites 영역과 폴더 메뉴 |
| 34 | 2027-01-02 | 22.5.1절: 도구 막대·아래 막대·소스 패널을 UE 5.8 배치와 수치로, 폴더 검색, 잠금, Save All |
| 33 | 2026-12-24 | 지형 TN8c2: `EditorAssetSession::CreateAssetFrom(source, path, init, report)`. `CreateAsset`과 같지만 새 에셋이 `source`의 사본에서 시작한다. 복제, 채우기, 저장이 한 쓰기 구간이고 기록은 `Create` 단계 하나다. 채우기나 저장이 실패하면 사본을 휴지통으로 보낸다. 복제의 안쪽(`CopyLocked`)을 `Duplicate`, `Copy`와 함께 쓴다 |
| 32 | 2026-12-23 | ST8a5c 1: 비공개 `AssetBrowserDragOperation`을 EditorFramework `DragDrop/AssetDragOperation.h`의 공용 `AssetDragOperation`으로 옮기고 항목에 에셋 id·타입을 더했다(그래프 편집기가 에셋을 받는다 — AudioSystem 3.60a.8절) |
| 31 | 2026-12-20 | STD43: 프로젝트 없는 사람 실행은 홈 창이다(43장) |
| 30 | 2026-12-17 | 22.4절 4: `Attach` 게시 순서는 배치 기준 순(relativeTo가 아직 올리지 않은 확장이면 그 뒤, 순환은 하나씩 끊음) — LevelEditor가 SettingsEditor에 의존해 Inspector가 먼저 시작해도 Outliner 옆 배치가 같다(41장 41.6절 3 WSP1d3) |
| 29 | 2026-12-14 | ST8a5a 7: 폴더 지우기 단계 `RemoveFolder`(36장 36.3절 11 — undo는 AddFolder, redo는 지우기) |
| 28 | 2026-12-13 | 36장으로 넘김: 폴더 트리 문맥 메뉴(STD182), New Folder 임시 항목(STD183 — 바로 만들고 이름 바꾸던 흐름을 바꿈), 폴더 삭제(STD185 — STD48의 "폴더 삭제 없음"을 바꿈) |
| 27 | 2026-12-11 | 22.4절 4: 갤러리 쪽 확장 `RegisterGalleryPage`(29장 ST6e1 설계) |
| 26 | 2026-12-11 | 22.4절 4: 열지 않는 확장의 셸 검사(처음 닫힘, selfCheck 안 부름), `PanelSelfCheckContext::panels`·`PanelRegistry::IsRegistered`(29장 ST6d3b 구현) |
| 25 | 2026-12-11 | 22.4절 4: `PanelExtension::openOnRegister`(거짓이면 등록만 — Window 메뉴로 연다, 29장 ST6d3b Inspector 2–4 탭) |
| 24 | 2026-12-11 | 22.4절 8: Show in Folder는 이전 선택을 지우고 그 항목만 고른다(UE `SyncToItems`). 셸 에셋 브라우저 연결(29장 ST6b3d 세부 5 — `AssetBrowsingProvider`·`CheckBrowsing` self-test) |
| 23 | 2026-12-09 | 22.4절 8: self-test 프로젝트로 열기(23장 STD58), `PanelSelfCheckContext`, Show Engine Content 켜고 검사 |
| 22 | 2026-12-08 | ST8a6 리뷰 반영: 열 머리 두 번 누르기 맞춤의 폭 질의 연결을 `HeaderRowTests`에 더함(견본 검사가 덮던 것), 보기 전환 뒤 선택 유지를 `CheckViewFeatures`로 옮김(견본 273), 행 교대 바탕은 사람 확인(22.8절), UI 툴킷 16·26·35·36·39장의 지운 견본 서술 정리 |
| 21 | 2026-12-08 | ST8a6: UiDemo 견본 Content Browser 삭제(UI 세션 조율 — Strata 쪽에서 지움). 갤러리 탭·Main 배치 파일(`ContentBrowserLayout.json`)·`--snapshot-asset`·View 메뉴 항목·self-test Browser 검사 제거, 갤러리 배치 판 6, 견본 아이콘은 Project Settings가 쓰는 `UiDemo/Level`만 남김. 옮길 확인은 없었다(일반 부품은 EngineTests·다른 갤러리 검사가 덮는다 — UI 툴킷 26.12절 머리), OS 파일 놓기 실행 창 확인은 ST8c 임포트 self-test로 |
| 20 | 2026-12-08 | ST8a5c 리뷰 반영(권장 3): ListView 미룬 누름·클릭 누름을 capture 잃음에서 버림, 끄는 폴더 아래 항목은 싣지 않음, 시험 보강(`UiFramework_ListRowDragDeferredPressEnds` — Cancel·capture 잃음·거절한 끌기·Single, `AssetBrowserActions_MoveTo` 점유 실패), Force redo가 새 참조자도 끊는다는 문장 |
| 19 | 2026-12-08 | ST8a5c 구현: 연산 `AssetBrowserDragOperation`(경로 복사·장식 판정 아이콘), 본체 `BeginAssetDrag`·`DragOverFolder`·`LeaveFolder`·`DropOnFolder`(`AssetBrowserViewDrag.cpp`), 행 놓기 표시 `AssetBrowserDropHint`(후보 등록 없음), self-test 끌기 판정 |
| 18 | 2026-12-08 | ST8a5b 리뷰 반영(필수 2·권장 3): `/Engine` 삭제는 참조자와 무관하게 [Force Delete]와 엔진 콘텐츠 경고 줄(prompt `engine`·`RequiresForce`), 세션 단계 `force`(redo가 Force를 다시 적용 — 참조된·`/Engine` 삭제의 redo), prompter `ConfirmDiscard`는 앞 대화상자를 먼저 닫고 콜백을 둔다(앞 닫힘 처리가 새 콜백을 먹던 것), 본체 배치 중 이름 확정은 Arrange 끝으로 미룸, 시험 보강(Force 삭제 undo·redo, `/Engine` 삭제 Force만·redo, redo 중 dirty의 편집 버리기 아니오·예, 확인 뒤 dirty 재질문) |
| 17 | 2026-12-08 | ST8a5c 설계 보강: 목록 행 끌기는 UiFramework `ListView::SetOnRowDragDetected`(행 누름 감지·고른 항목 누름의 선택 바꾸기를 놓을 때로 미룸 — UE `STableRow`), 장식은 `DragDecorator`(판정 아이콘), 시험 `UiFramework_ListRowDragKeepsMultiSelection` |
| 16 | 2026-12-08 | ST8a5b 구현: 메뉴 문구는 흐름 `AssetBrowserActions::HistoryLabel`(시험이 본다), 메뉴 켜짐은 `AssetBrowserMenuState`(메뉴·self-test 공용), prompter는 대화상자 하나 — 열린 채 새로 물으면 앞 것을 Cancel로 닫고 Warning, 열지 못하면 Warning과 Cancel·아니오(편집은 버리지 않는다). Show in Folder는 검색을 비우고 그 항목을 숨기는 형식 필터도 끈다(UE `SyncToItems`). 빈 자리 오른쪽 단추는 선택을 비운다. self-test는 배치 전이면 시험 크기로 배치해 F2 행 편집을 본다. 글자 부품 클립보드는 `AssetBrowserClipboard` 하나 |
| 15 | 2026-12-08 | ST8a5a 리뷰 반영(필수 1·권장 3): 영구 실패는 그 단계만 뺌(`droppedStep` — 다른 단계 휴지통 보존), 영구 판정을 `staleRecord`(id 불일치·휴지통 파일 없음 확인)로 좁힘, 삭제 순서 참조자 먼저(ST8a5b 4), 시험 `_PartialAndPermanent`. 참고: 실패 보고 경로는 손댄 경로, `AssetPackageCloser` 재진입 금지 계약 |
| 14 | 2026-12-08 | ST8a5 설계 교차검증 반영(필수 2·권장 9): 필수 — 여러 개 삭제의 고른 것끼리 참조는 세션 `Delete` `peers`(디스크 참조자가 모두 peers면 같은 쓰기 구간에서 force), 사용자 동작 하나 = 기록 하나(단계 목록·적용 수·`AssetOperationGroup`, 상한은 기록 수, 중간 실패 기록은 그 자리에 남아 이어서). 권장 — 단계 전 id 검사(`StaleHandle`), 영구 실패(id 불일치·`NotFound`) 기록 버림(`droppedRecord`), `Undo`·`Redo` mode, 반대 목록 자리 먼저, 공개 조작 = Core + 기록(재진입 깃발 없앰), prompter 수명 표지·동작 하나씩, 편집 버리기 한 번 묻기, 묻기 전·끝 갱신, 이름 비교 키, 프레임 타이머 대신 Arrange 끝 대기 동작, 22.6절 휴지통 문구 정정, 성공해도 빼는 단계 목록, "Rename" 문구 규칙. 22.8절 한계 여섯 |
| 13 | 2026-12-08 | ST8a4 리뷰 반영(권장 4): revision 뒤 지금 폴더가 바뀌면 이력 칸·힌트·맨 위·선택을 Navigate와 같게, 모델 실패 때 위치 보존, "Unknown" 현지화(`TypeText`·`TypeLabel`, 공용 문구 `AssetBrowserTexts.h`), 모델 시험 `_TypesAndEngine`(형식 등록부 이름·Type 정렬·같은 이름 2차 키·필터 모드 엔진 숨김). 참고 반영: 에디터 그림 등록을 UiWindowHost `RegisterEngineImageDirectory`로(중복 제거), 폴더 자식 수 한 번 훑기, 앞 이력 자르기 한 번 |
| 12 | 2026-12-08 | ST8a5 설계(22.5절): ST8a5a 기록부(`AssetOperationRecord`·상태별 휴지통 파일·세션 `Undo`·`Redo`·보고 `recorded`), ST8a5b 조작 화면(`AssetBrowserActions`·prompter·이름 검사·복제 뒤 이름 편집·삭제 확인 참조자 목록·편집 버리기·오류 문구·단축키·문맥 메뉴·조작 뒤 즉시 갱신), ST8a5c 끌어 옮기기(이동만 — 22.8절), 22.9절 단계 셋으로 |
| 11 | 2026-12-08 | ST8a4 구현: `Collect(AssetBrowserQuery)`, 지금 폴더는 `FindFolderByKey`, 뿌리 이름 Loc(`FolderText`·`FolderLabel`), UiFramework `ListView::ItemsPerLine`, 폴더 이동은 맨 위로, self-test 형식 필터는 첫 풀린 항목의 형식, 모델 시험 셋 |
| 10 | 2026-12-08 | ST8a4 설계 교차검증 반영(22.5절): 상태는 키(지금 폴더·이력 = 폴더 비교 키, 목록·선택 = 항목 키, 형식 필터 = 켜진 형식 이름 집합 OR·사라진 형식 유지), 에셋 키 공간 분리, 스크롤 위치는 맨 위 항목 키로 되돌림, self-test 기대값은 색인에서 셈·처음 상태 되돌림, All 뿌리(UE `bShowAllFolder`), Show Engine Content 끌 때 이동·이력·선택, 글자는 shaper·`Loc`, 형식 칸 캐시, 미룬 일 없음, 한계(Filters 범위·이력 선택) |
| 9 | 2026-12-08 | ST8a3 리뷰 반영: 폴더 목록 부품 키를 모델 `viewKey`(해시 + 순번, 역조회)로, 마운트 밖 색인 항목은 Error와 뺌, 확장 `published` 표지(빠진 확장 토큰이 같은 id 셸 패널을 빼던 결함), self-test가 선택 통지 경로·목록 줄·확장 자리를 실제로 봄, `ShellProjectOpenFailedExitCode` 공유, 시험(22.7절 — 셸 알림·확장·모델, 세션 장면 공용 헤더), 한계(22.8절 — lease 자리·의존 방향·띄운 창·확장자 대소문자·Mac `-psn_`) |
| 8 | 2026-12-08 | ST8a4 설계(22.5절): 견본 보기 이전 범위·미루는 것, 모델 목록 규칙·해시 키, `PanelContext::types`와 형식 이름·아이콘 표·Filters는 색인 형식만, 에디터 아이콘 `Engine/Content/Editor/Icons`, 문구 표, Show Engine Content 기본, revision 갱신 규칙, self-test 항목 |
| 7 | 2026-12-08 | ST8a3 구현: 호스트 위치 인자를 HostConfig `ResolveProjectArgument`로(위로 올라가지 않음), 호스트 종료 코드 24·25, 기능 모듈은 셸 뒤·`Freeze` 앞 적재, `ShellAssets`를 독 영역보다 먼저(탭 내용이 세션을 쥔다), 사람 없는 실행은 프로젝트 인자 무시, Tick은 창 집합 background update와 `ShellAssetEvents`, `PanelPlacement`·`PanelSelfCheck`·`PanelServices`, 같은 id 재등록은 spawner 재사용, AssetBrowser 뼈대 검사(폴더마다 `ListUnder` 수) |
| 6 | 2026-12-08 | ST8a2 리뷰 반영(필수 1·권장 6·참고 8): 색인 항목이 있는 missing 패키지는 서비스로 지움, `/Engine` 휴지통 실패는 Warning과 그 마운트 삭제 `NotReady`(`HasTrash`), 옛 실행 폴더 정리는 잠금 파일이 있는 것만·자기 잠금 Busy면 다시, 닫기 전 거부 넓힘(`/Engine` Force·메모리 참조·휴지통 자리)과 보고 `closedPackage`, 결과 문자열을 바꾸기 전에 담거나 할당 없이 옮김, Open이 감시 전에 색인 캐시를 씀(잠금을 잡을 수 있을 때), 쓰기 구간 세대·`FlushCache` revision 건너뛰기, 설정 `files` 칸 제거(실제 파일 시스템만), 원본 중복 검사를 구간 뒤로·재시도 때 원본 다시 확인, `FindByPath`의 다른 오류는 실패로, 시험 보강 |
| 5 | 2026-12-08 | ST8a2 구현: `EditorAssetSession`·`AssetWriteScope`·`AssetPackageCloser`·`AssetOperationReport`(클래스마다 헤더), hook 표 필수, 마운트별 원천 배열·엔진 버전 설정, 휴지통 준비를 감시 앞에(실패는 열기 실패), 삭제 전 디스크 참조자 선검사·파일 없는 패키지는 닫기로 끝·닫는 쪽 계약 위반 처리, 복제 원본 경로 키 둘 즉시 거부, `AssetTypeModules`에 LevelAssets·Prefab |
| 4 | 2026-12-08 | ST8a1 리뷰 반영: `Restore`·`Move` 대상 점유에 missing 패키지(`FindPathOwner` 공개, 그 아래 선택), 휴지통 계약(빈 `trashFile`·id 이름·옮기기 실패 상태)·의존 방향 명시, 시험 보강(옮기기 실패·낡은 색인·missing·감시 revision — 할당 실패 시험은 AssetDatabase 시험에 실패 주입 allocator가 없어 뒤로) |
| 3 | 2026-12-08 | ST8a1 구현: STD42를 둘로 나눔(`AssetTypeSession`은 AssetDatabase, hook 묶음은 `ProductAssetHooks`), 휴지통 삭제는 별도 함수 `DeleteToTrash`(기존 `Delete` 그대로), `Restore` 인자에서 경고 목록을 뺌 |
| 2 | 2026-12-08 | 설계 교차검증 반영(필수 2·권장 6·참고 3): 열린 패키지 처리(삭제 전 닫기·`AssetDeleteMode`·닫는 쪽, 복제 원본 닫기, 이동), 휴지통을 마운트 뿌리·실행별로(잠금 파일, 엔진 잠금), `Restore` 점유에 집합 포함, STD42 근거 정정·레벨·프리팹 타입 확인, 프로세스 안 잠금 하나(`BeginWrite` 깊이 계수), revision은 `CommitPublish`에서, 확장 lease·spawner 중계·세션 선언 순서, 단계 재배치(AssetDatabase 몫 ST8a1, 삭제 화면은 되돌리기와 함께 ST8a5, 견본 삭제 ST8a6 — 여섯 단계), 복제 이름 점유 넓힘·재시도, Replace References 한계, 별칭 경고 |
| 1 | 2026-12-08 | 설계(STD41–STD49)와 단계 ST8a1–ST8a7 |
