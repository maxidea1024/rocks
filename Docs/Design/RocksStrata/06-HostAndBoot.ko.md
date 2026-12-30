## 6. 실행 파일·타깃·부트

### 6.1 타깃

| 항목 | 값 | 근거 |
|---|---|---|
| 타깃 규칙 | `Engine/Source/RocksStrata.Target.cs`(STD9) | UE `Engine/Source/UnrealEditor.Target.cs`와 같은 자리. VS `Rocks` 프로젝트에 `<구성>_Editor` 구성으로 나온다 |
| 종류 | `TargetType.Editor` | 네 매크로(`ROCKS_WITH_EDITOR`·`_EDITOR_DATA`·`_SERVER_CODE`·`_CLIENT_CODE`)가 모두 1 |
| 링크 | `Modular`(Editor 기본값) | 게임·플러그인 모듈을 실행 중에 적재하려면 엔진 모듈이 공유 라이브러리여야 한다([빌드 타깃](../BuildTargets/03-Design/03.08-LinkType.ko.md) 3.8절) |
| 구성 | Debug·Development | Modular 제약. Release Editor는 두지 않는다 |
| 플랫폼 | Windows, macOS | Editor 타깃 허용 플랫폼. 첫 구현은 Windows다(STD14) |
| 실행 파일 모듈 | `Programs/RocksStrata`(`Kind = Executable`) | 실행 프로그램은 모두 `Programs/`에 둔다([저장소 구성](../../Guides/RepositoryLayout.ko.md)) |
| 모듈 적재 | 호스트 모듈 `RocksStrata`의 `DynamicModules`에 에디터 모듈과 그래픽 backend를 적는다 | 모듈 표의 행은 실행 파일의 링크 폐포와 `DynamicModules`에서만 나온다(`ModuleTables.cs:334-337`). 타깃 모듈 목록에만 적으면 manifest에 행이 없어 적재되지 않는다. 동적 모듈은 호스트가 import하지 않으므로 실행 중 해제(모듈 로더 ML6)도 할 수 있다 |
| 호스트 모듈 이름 | 실행 파일 모듈 자신이 호스트 모듈이다. 따로 이름 지은 모듈을 두지 않는다 | [모듈 로더](../ModuleLoader/03-Design/03.14-ML4bExecutableLink.ko.md) 3.14절 |
| 선행 타깃 | `ShaderCompileWorker` | UiDemo·Sandbox와 같다. 동반 타깃은 Modular에서 쓸 수 없다 |
| 공개 헤더 검사 | 끔 | Modular에서 쓸 수 없다(`Rocks.Build.Cli/Program.cs:435`). 에디터 모듈의 공개 헤더 검사는 `EditorTests`(Monolithic)가 맡는다 |
| VS 프로젝트 | `Programs/RocksStrata` 소스는 정의 디렉터리가 없어 알림과 함께 `Rocks` 프로젝트에 들어간다 | `IntelliSenseModel.cs:225-233` |

- 타깃 규칙을 `Programs/RocksStrata/`에 두는 대안(Sandbox와 같은 방식, VS에 별도 프로젝트)은 채택하지 않는다. 에디터 모듈 소스가 모두 `Engine/` 아래라 어차피 `Rocks` 프로젝트 소유이고, 엔진 타깃의 `<구성>_Editor` 구성이 UE 사용자에게 익숙하며 이미 구현돼 있다.
- Editor 조합은 엔진 모듈 전체를 한 번 더 컴파일한다(매크로 값이 달라 object를 공유하지 못한다). CI 시간이 늘어나는 만큼 Editor 타깃의 CI 범위는 ST3에서 정한다(Development 한 구성부터).

### 6.2 빌드 타깃 BS5를 둘로 나눈다

[빌드 타깃](../BuildTargets/06-Stages.ko.md)의 BS5("Editor 타깃 첫 실행 파일")는 설치 SDK Editor 변형과 게임 Editor 타깃까지 묶여 있다. Strata 뼈대는 그 전에 띄울 수 있으므로 나눈다(STD10).

| 단계 | 내용 | 완료 기준 | 이 문서 단계 |
|---|---|---|---|
| BS5a | 엔진 저장소의 Editor 타깃: `RocksStrata.Target.cs`, Modular로 엔진·에디터 모듈과 그래픽 backend 링크, 정책 목록 갱신, `EditorTests` | `RocksStrata`가 프로젝트 없이 부트해 빈 셸을 띄우고 종료한다(Windows) | ST1·ST3 |
| BS5b | 설치 SDK Editor 변형(Modular), 게임 Editor 타깃(`<게임>Editor.Target.cs`), 공유 빌드 환경 검사, 모듈 로더 ML5b와 함께 프로젝트·플러그인 모듈 적재 | `RocksStrata`가 게임·플러그인 모듈이 있는 프로젝트를 열고 닫는다(Windows·macOS) | ST7 |

### 6.3 부트

UE처럼 에디터 전용 엔진 루프를 따로 두지 않는다. 호스트는 게임 실행 파일과 같은 `Launch` 진입점(`ROCKS_IMPLEMENT_APPLICATION`)을 쓰고, 에디터에만 있는 단계를 더한다.

1. `Launch` 부트: 명령줄, 로그, 크래시 수집, 설정, 모듈 로더([실행 진입점](../CrashHandlingAndLaunch.ko.md)).
2. 시작 화면: Strata 변형([시작 화면](../SplashScreen/04-Visibility.ko.md) 4장 표의 Rocks Strata 행).
3. 엔진 모듈 묶음 시작(`StartEngineGroup`), 그래픽 장치, 엔진 셰이더 호스트.
4. 에디터 모듈 시작: `EditorBackend` → `EditorFramework` → 기능 패널 모듈. 각 모듈이 Startup에서 패널·메뉴·에셋 편집기를 등록한다. Engine 계층 모듈의 기본 시작 단계는 `PreDefault`(그래픽 장치보다 앞)이므로, Editor 그룹 모듈은 규칙에서 시작 단계를 명시한다: `EditorBackend`는 기본 그대로, 화면을 쓰는 모듈은 `PostEngineInit`([모듈 로더](../ModuleLoader/README.ko.md) 3.11절). Editor 그룹의 기본값 자체를 `PostEngineInit`으로 둘지는 ST1c에서 정한다(13장 SO11).
5. 프로젝트 열기(ST7부터): 프로젝트 기술자와 플러그인 조건으로 켤 모듈을 정하고 적재한다(모듈 로더 ML5b, MD19). 실패는 report와 함께 "다시 빌드" 안내 화면으로 간다.
6. 셸 구성: 주 창, 저장된 배치 복원, 패널 생성.
7. 주 루프: 입력 → 편집 World tick → UI → 렌더 제출. Tryout session이 있으면 그 World도 tick한다.
8. 종료: 저장 확인 → 패널·에셋 편집기 닫기 → 배치 저장 → 에디터 모듈 역순 Shutdown → 엔진 종료 순서([전체 계획](../EngineImplementationPlan.ko.md) 3.2절).

- 실행 종류: ST3은 `HostKind`에 기대지 않는다. `HostKind`는 아직 코드에 없고(`Launch`의 `ApplicationKind`뿐), [시작 화면](../SplashScreen/04-Visibility.ko.md) 4장은 "에디터는 게임 호스트이고 `SplashKind`로 구분한다"로 정했다. [빌드 타깃](../BuildTargets/03-Design/03.01-TargetTypes.ko.md) 3.1절은 "Editor 타깃이 생길 때 `HostKind`에 `Editor`를 더한다"로 적어 두 문서가 어긋난다. 어느 쪽으로 맞출지는 [앱 정보](../AppInfoCommandLine/README.ko.md) 구현 때 정한다(13장 SO9, 12장).
- 명령줄: `RocksStrata [<프로젝트>.rocksproject] [옵션]`. 프로젝트 없이 실행하면 ST3–ST6에서는 빈 셸을, ST7부터는 프로젝트 선택 화면을 연다.
- self-test: `RocksStrata --self-test`가 부트·셸 구성·패널 열기·화면 캡처·종료를 사람 없이 돈다(UiDemo 방식). 오류 대화상자 없이 종료 코드로 알린다.
- 호스트 모듈은 순서만 쥔다. 편집 기능은 모듈에 있고, 호스트에 기능 코드를 넣지 않는다.

### 6.4 시험 타깃

- **`EditorTests`**: `Programs/FoundationTests`의 Program 타깃(`EditorTestsTarget`, 시험 모듈 `EditorTests` — `TestLayer.Editor`). `CompileWithEditor => true`, Monolithic, 공개 헤더 검사 켬. **Core 층 시험과 Editor 그룹 모듈의 `Tests/`**를 모은다(STD11). Core 층 시험이 들어가는 까닭은 공용 러너(`Programs/FoundationTests/Private/Main.cpp`)가 그 시험 파일의 negative control·process probe를 직접 부르기 때문이다(빼면 링크가 안 된다). Object·Engine 층 시험은 넣지 않는다. 에디터 조합에서 걸리던 `Core/Tests/BuildInfoTests.cpp`의 `ROCKS_WITH_EDITOR == 0`은 "에디터 코드가 켜지면 에디터 데이터도 켜진다"로 바꿨다(ST1b, 구현 2026-12-04). 시험 묶음 include 범위는 `TestGroupModules["EditorBackend"] = [ObjectSerialization, ReflectionTestFixtures]`다. 이 타깃이 `CompileWithEditor`의 첫 사용처다.
- 비용: `EditorTests`는 Monolithic이라 Modular인 `RocksStrata`와 object를 나누지 못하고 에디터 조합을 한 번 더 컴파일한다. CI에 넣을 범위는 13장 SO3에서 정한다.
- `EditorBackend`의 시험은 창·GPU 없이 돈다. Transaction·선택·명령은 전부 이 타깃에서 검증한다.
- `ToolElements`의 시험은 Developer 모듈이라 기존 `EngineTests`에 들어간다.
- 화면이 필요한 확인은 `RocksStrata --self-test`의 캡처와 기준 그림 비교로 한다.
