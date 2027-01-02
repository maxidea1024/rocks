## 30. 프로젝트 열기(ST7 상세 설계)

ST7(09장)의 기준이다. 설치 SDK의 Rocks Strata가 게임 프로젝트를 열면 게임·프로젝트 플러그인 모듈을 적재한다. 그러면 게임 모듈의 리플렉션 타입이 Inspector·Asset Browser에 보인다. 빌드 목록이 다르면 `Incompatible`로 멈추고 "다시 빌드"를 안내한다. 상태: 개정 19(2026-12-20 — STD119·STD126 인자 없는 사람 실행은 홈 창, Project Browser owner는 홈 창일 수 있음, 43장). 개정 18(2026-12-12 — ST7a–ST7e 구현, 템플릿 World 타입은 30.7절 후속, 프로젝트 선택은 별도 창 ST7c4).

### 30.1 확인한 사실

- UE 5.8(로컬 클론 `C:\github\UnrealEngine`, 경로는 `Engine/Source/` 아래):
  - **프로젝트 바꾸기는 에디터 재시작이다.**
    - `GameProjectUtils::OpenProject`(`Editor/GameProjectGeneration/Private/GameProjectUtils.cpp` 739–805행)는 이름·확장자·경로를 검사한 뒤 `FUnrealEdMisc::SwitchProject`(`Editor/UnrealEd/Private/UnrealEdMisc.cpp` 2023행)를 부른다.
    - `SwitchProject`는 다음 명령줄에 프로젝트 경로를 넣고 `RestartEditor`(같은 파일 2088행)로 프로세스를 다시 띄운다.
    - 실행 중에 게임 모듈을 바꾸는 경로는 없다.
  - **모듈 호환 검사는 엔진 루프 PreInit이 모듈 적재 전에 한다**(`Runtime/Launch/Private/LaunchEngineLoop.cpp` 6680–6760행).
    - `PluginManager.CheckModuleCompatibility`가 빠졌거나 다른 엔진으로 빌드한 모듈 목록을 내고, 각 모듈을 `Warning`으로 남긴다.
    - 대화상자는 "The following modules are missing or built with a different engine version"과 목록(20개 넘으면 15개와 "+N others")을 보인다.
    - unattended·`-stdout`이면 묻지 않고 실패한다. 엔진 모듈이 섞였으면 "build through your IDE"로 끝낸다.
    - 그 밖에는 "Would you like to rebuild them now?"를 묻는다. 예면 `CompileGameProject`(UBT)로 빌드하고 이어 간다. 아니오면 "proceed anyway?"를 한 번 더 묻는다.
  - **켤 플러그인은 세 곳에서 온다**(`Runtime/Projects/Private/PluginManager.cpp` 1610–1680행). Modular 에디터는 `READ_TARGET_ENABLED_PLUGINS_FROM_RECEIPT`이므로 순서는 다음과 같다.
    1. 프로젝트 `Binaries`의 target receipt가 실은 `PluginNameToEnabledState`(타깃 규칙이 켜고 끈 플러그인)
    2. 프로젝트 기술자의 `Plugins`
    3. 기본으로 켜지는 플러그인
  - **공유 빌드 환경**: 설치 엔진의 Editor 타깃은 엔진 모듈을 공유하고 컴파일 환경을 바꾸지 못한다(`TargetRules.cs` 2859–2862행 — [빌드 타깃](../BuildTargets/03-Design/03.08-LinkType.ko.md) 3.8절이 인용).
- Rocks 코드(`origin/feature/engine-runtime` 2026-12-11):
  - **Launch의 Modular 진입**(`Core/Source/Runtime/Launch/Private/Application.cpp` 763–801행)은 실행 파일 폴더의 manifest 하나로 로더를 만든 뒤(`ModuleLoader::TryCreateFromManifest`) 호스트 모듈의 앱 기술을 읽는다.
    - 로더는 그 manifest의 `plugins` 목록이 가리키는 플러그인 manifest만 함께 읽는다([모듈 로더](../ModuleLoader/03-Design/03.15-ML5aEnginePlugins.ko.md) 3.15절).
    - 부트 뒤 manifest를 더하는 길은 없다.
  - **Strata의 프로젝트 인자는 늦게 풀린다.** `Programs/RocksStrata/Private/Main.cpp` 283–301행은 호스트 본문(`Run`)에서 위치 인자를 `ResolveProjectArgument`로 풀어 `EditorShellArgs::projectDirectory`로 넘긴다(22장 STD43).
    - 이때는 설정(`HostSettings`)이 이미 실행 파일 위쪽 기준(`FindProjectDirectory`)으로 읽힌 뒤다.
    - 그래서 인자로 준 프로젝트의 설정 층은 지금 읽히지 않는다.
  - **SDK에는 Editor 변형이 없다.** 게임 빌드의 `GamePlanning.Layout`(`Programs/Rocks.Build.Cli/Game/GamePlanning.cs` 80–85행)은 Game 매크로 조합이 아닌 타깃을 "SDK variant that is not shipped yet"로 거부한다.
    - SDK export(`SdkExportCommand.cs`)는 구성마다 엔진을 빌드해 `Configurations/<구성>/`에 모은다(BD5).
  - **템플릿은 실행 파일 모듈 하나다.** `Templates/Game/Foundation`의 `FoundationTemplate` 모듈은 `Kind = Executable`이다.
    - 그 모듈이 앱 진입(`Source/Main.cpp`)과 리플렉션 타입 `GameObject`(`ROCKS_CLASS`)를 함께 싣는다.
    - Editor 타깃이 적재할 라이브러리 모듈이 없다.
  - **기술자를 읽는 C++ 코드가 없다.** `.rocksproject`·`.rocksplugin`은 C# `DescriptorReader`(`Programs/Rocks.Build/Descriptors.cs` 264행)만 읽고, 플러그인 활성 조건 해석도 C# `DescriptorModuleSet`뿐이다.
  - **게임 빌드 출력**은 `<Project>/out/<호스트>-<타깃>-<구성>/`이다(`GameProjectLayout.cs` 40행).
  - **프로세스·대화상자 기반은 있다.** 프로세스 실행 `platform::Process`(`PlatformBase/Public/Platform/Process.h`)와 파일 열기 대화상자(`DesktopDialogs`, 27장)가 있다.

### 30.2 결정

| 결정 | 내용 | 버린 안 | 상태 |
|---|---|---|---|
| STD119 | **프로젝트는 프로세스마다 하나다.** 프로젝트를 여는 것은 그 프로젝트 인자로 Strata를 시작하는 것이다. 다른 프로젝트로 바꾸면 새 인자로 프로세스를 다시 띄우고 지금 프로세스는 끝낸다(UE `SwitchProject` → `RestartEditor`). 인자 없는 사람 실행은 홈 창이다(43장 STD259 — 개정 19, 엔진 전용 배치는 사람 없는 실행만) | 실행 중 게임 모듈 교체 — 모듈 내리기·타입 등록 되돌리기·에셋 다시 열기가 모두 얽힌다(모듈 로더 ML6·코드 다시 불러오기 범위) | 권장안 |
| STD120 | **프로젝트는 Launch가 안다.** 앱 기술(`ApplicationDescription`)에 `opensProject`를 더한다(Strata만 켠다). Launch는 그 앱이면 모듈을 하나도 시작하기 전에 일을 넷 한다. (1) 위치 인자를 `ResolveProjectArgument`로 푼다. (2) 프로젝트 manifest를 로더에 붙인다(`ModuleLoader::TryAttachManifest`, 30.4절 2). (3) `ApplicationContext::Project()`에 폴더·이름·적재 결과를 싣는다. (4) 엔진 호스트의 `HostSettings`는 그 프로젝트로 설정 층을 읽는다. 그래서 Strata `Main.cpp`의 인자 풀이는 Launch로 옮긴다 | 호스트 본문에서 풀기(지금) — 설정 층과 게임 모듈이 늦다. 진입 스텁에서 풀기 — 스텁은 부트 모듈만 import한다(MD21) | 권장안 |
| STD121 | **게임 Editor 타깃 출력과 manifest.** 프로젝트의 Editor 타깃 이름은 `<프로젝트>Editor`로 정해진다(UE `<Game>Editor.Target.cs` 관례). 다른 이름의 Editor 타깃은 게임 빌드 오류이므로 프로젝트당 하나다. 출력 폴더는 보통 게임 타깃 규칙 그대로 `<Project>/out/<호스트>-<프로젝트 소문자>editor-<구성>/`이다. 게임 모듈 라이브러리와 프로젝트 manifest `bin/RocksStrata[-<Platform>-<Configuration>].modules.json`(호스트 실행 파일 manifest와 같은 파일 이름 — UE `UnrealEditor.modules`)을 쓴다. Strata는 기술자 이름과 자기 구성으로 이 경로 하나만 본다(실행 중에 규칙을 읽지 못해도 된다) | 타깃 이름과 무관한 `<호스트>-editor-<구성>` 폴더(개정 3까지) — 게임 빌드·IDE 빌드·clean은 규칙을 읽기 전에 타깃 이름으로 출력 폴더를 정한다(규칙 컴파일이 그 폴더에 쓴다). 특수 규칙을 두면 그 셋이 갈린다. UE `Binaries/<Platform>` — Rocks 빌드 출력은 `out` 아래다 | 권장안 |
| STD122 | **SDK Editor 변형.** `sdk` export는 구성마다 Editor 변형을 `Configurations/<구성>/Editor/`에 싣는다. 싣는 것: `RocksStrata` 실행 파일·엔진·에디터 모듈 공유 라이브러리·manifest·import 라이브러리·메타데이터·Editor 조합 모듈 선언, 그리고 Editor 타깃이 켠 엔진 플러그인(UE 설치 엔진은 엔진 플러그인을 모두 미리 빌드한다 — Rocks는 Editor 타깃이 켠 것부터, 30.7절). 옵션 `--variants Game+Editor`(Editor는 Windows·macOS 호스트만)다. 빌드 CLI의 기본은 `Game`이다(통합 시험·CI의 SDK export가 엔진을 두 번 빌드하지 않게). 사람이 SDK를 만드는 진입(`Rocks.proj` `InstalledSdk`, 속성 `SdkVariants`)은 기본 `Game+Editor`다. SDK `ManifestVersion`을 올린다 | 별도 Editor SDK — 같은 버전의 헤더·도구를 두 벌 싣는다 | 권장안 |
| STD123 | **플러그인 목록 대조(MD19)는 C++ `Projects` 모듈이 한다.** Core의 새 모듈 `Projects`(UE `Projects`)가 `.rocksproject`·`.rocksplugin`을 읽고 활성 조건을 C#과 같게 푼다(타깃 종류 Editor, 이번 플랫폼·구성). 입력 순서는 UE와 같다. (1) 프로젝트 manifest의 `targetPlugins` — 빌드가 실은 타깃 규칙의 켜기·끄기, UE target receipt에 해당한다. (2) 프로젝트 기술자 `plugins`. (3) `enabledByDefault`. (4) 의존 폐포. 결과 중 모듈 있는 플러그인 집합이 manifest `plugins`와 다르면 `Incompatible`이다. C#·C++ 해석은 같은 fixture 표로 함께 시험한다 | 빌드가 낸 목록만 믿기 — 기술자를 고치고 다시 빌드하지 않은 상태를 잡지 못한다(MD19의 목적) | 권장안 |
| STD124 | **실패하면 엔진 전용으로 부트하고 Strata 화면에서 안내한다.** 붙이기·대조가 실패해도 Launch는 끝내지 않는다. report를 `Project()`에 싣고 엔진·에디터 모듈만으로 부트한다. 셸은 첫 화면에 "프로젝트 모듈 다시 빌드" 창을 띄운다: 실패 목록(20개 넘으면 15개 + 나머지 수 — UE 규칙)과 까닭, 단추 셋(다시 빌드 / 엔진 전용으로 열기 / 끝내기). 다시 빌드는 SDK 도구 `game build`를 자식 프로세스로 돌리고 진행·출력을 로그 패널에 보인다. 성공하면 같은 인자로 다시 띄운다(STD119). unattended(`--self-test`·`--snapshot`·`--unattended`)는 묻지 않고 종료 코드 `ProjectModulesIncompatible`(13)로 끝낸다. 엔진 모듈 불일치(SDK 손상)는 다시 빌드를 내지 않고 SDK 재설치를 안내한다(UE의 "build through your IDE") | Launch의 OS 대화상자(UE) — Strata UI로 더 잘 보일 수 있다(10장 "UE보다 나은 UI"). 게임 모듈 없이 프로젝트 열기 — 게임 타입을 쓰는 에셋이 깨진다 | 권장안 |
| STD125 | **최근 프로젝트는 사용자 파일이다.** `<UserData>/RocksStrata/RecentProjects.json`(도구가 쓰는 파일이라 `.json`)에 열기에 성공한 프로젝트 기술자 경로와 마지막으로 연 UTC 시각을 최근 순으로 둔다. 상한은 `MaxRecentProjects = 20`이다. 없는 경로는 목록에 흐리게 보이고 "목록에서 빼기"만 된다(조용히 지우지 않는다) | 프로젝트별 설정 층 — 프로젝트를 열기 전에 읽어야 한다 | 권장안 |
| STD126 | **프로젝트 선택은 별도 창이다(개정 17 — UE Project Browser 열기 모드).** 주 창을 owner로 한 비모달 창 "Open Project"다(UE `AddWindowAsNativeChild` — 주 창 위에 있고 작업 표시줄 단추가 없다). 하나만 연다. 이미 열려 있으면 앞으로 가져와 깜박인다(UE `BringToFront`·`FlashWindow`). 내용은 최근 목록과 단추 Browse...(`.rocksproject` 파일 대화상자)·Open·Cancel이다. File › "Open Project..."가 이 창을 연다(UE OpenProject). 홈 창의 My Projects·See all projects도 이 창을 열고 그때 owner는 홈 창이다(43장 43.4.1절 4 — 개정 19). File 메뉴 "Recent Projects"는 그대로다. 고르면 STD119로 다시 띄운다. 새 프로젝트 만들기는 이 창의 만들기 모드다(43장 STD265·STD388) | 독 탭 패널(개정 16까지 — UE에 없는 구성이고 Window 메뉴·배치 저장에 섞인다), 모달 창(UE는 비모달 — 창을 띄운 채 셸을 쓴다) | 사용자 결정 |
| STD127 | **템플릿은 게임 모듈과 실행 모듈을 나눈다.** `Templates/Game/Foundation`은 모듈 둘이 된다. 게임 모듈 `FoundationTemplate`(Runtime 라이브러리 — 리플렉션 타입·모듈 수명 객체)과 Game 타깃의 실행 모듈 `FoundationTemplateLaunch`(`Kind = Executable` — 지금 `Main.cpp`)다. Editor 타깃 `FoundationTemplateEditor.Target.cs`(`Type = Editor`, 모듈 `FoundationTemplate`)를 더한다. `new-project`가 이름을 바꿔 복사한다. 실행 파일 이름은 프로젝트 이름(`FoundationTemplate.exe`) 그대로다. 실행 모듈이 새 칸 `NativeModuleInput.ExecutableName`(없으면 모듈 이름 — UE도 실행 파일 이름은 모듈이 아니라 타깃 이름이다)으로 정한다. 폴더는 모듈마다 `Source/<모듈>/`이고 ID 명세(`<모듈>.rocksids.json`)는 그 폴더에 있다 | Editor 타깃이 실행 모듈을 라이브러리로 다시 빌드 — 앱 진입이 둘이 된다 | 권장안 |

### 30.3 구조

```text
RocksStrata.exe (SDK Configurations/<구성>/Editor/bin)
  Launch Modular 진입
    1. 실행 파일 manifest → 로더(엔진·에디터 모듈, 엔진 기본 플러그인)
    2. 앱 기술 opensProject → 위치 인자 → 프로젝트 폴더
    3. Projects: 기술자·플러그인 해석 → 목록 대조(STD123)
    4. TryAttachManifest(<Project>/out/<호스트>-<프로젝트>editor-<구성>/bin/RocksStrata….modules.json)
       ├ 성공: 게임·프로젝트 플러그인 행이 로더 표 뒤에 붙는다
       └ 실패: report만 남기고 엔진 전용으로 계속(STD124)
    5. ApplicationContext::Project() = {폴더, 이름, 적재 report}
  엔진 호스트: HostSettings(프로젝트 설정 층) → 단계 시작(게임 모듈 포함)
  셸: Project() 실패면 다시 빌드 창, 엔진 전용이면 Open Project 창
```

- 모듈 배치:
  - `Projects`는 Core/Source/Runtime의 새 모듈이다. Launch·HostConfig 옆 부트 기반이고, Launch가 의존한다. 기술자 읽기는 Core의 JSON5 해석기(`Core/Text/Json.h`)를 쓴다.
  - 모듈은 ST7b1에서 만든다(개정 5). Launch가 프로젝트 인자를 풀려면 `ResolveProjectArgument`가 필요한데 지금 HostConfig에 있다. Launch가 HostConfig(LogHost·TraceControl·Config 의존)에 의존하면 부트 모듈 폐포가 무거워진다. 그래서 `ResolveProjectArgument`·`FindProjectFrom`을 `Projects`로 옮기고 HostConfig가 `Projects`에 의존한다. 의존은 Core·PlatformBase뿐이다.
  - 최근 목록·Open Project 창·다시 빌드 창은 EditorFramework(셸)에 둔다.
  - 다시 빌드 실행(자식 프로세스·출력 수집)은 EditorBackend에 둔다. 셸 없이 시험하기 위해서다.
- 빌드 쪽(Rocks.Build):
  - SDK Editor 변형 export(STD122)
  - 게임 Editor 타깃 planning(Modular, 공유 환경 검사)
  - 프로젝트 manifest 쓰기(`targetPlugins`·`plugins` 뿌리 구분 — 30.4절 3)
  - 템플릿(STD127)

### 30.4 세부

1. **SDK Editor 변형(ST7a1 — STD122).**
   - 구성 하나마다 `BuildCommand`를 두 번 돈다: 지금의 Game 조합 SDK 빌드(`sdk`), 그리고 Editor 타깃의 보통 빌드(`build --target RocksStrata` — 선행 타깃 ShaderCompileWorker도 함께 빌드된다). Editor 타깃 이름은 옵션 `--editor-target`(기본 `RocksStrata`)이다. 받는 타깃은 Modular·Editor 조합·`LogCompiledMinimum` 없음이어야 한다(아니면 export 오류). Editor 변형은 Debug·Development 구성에만 싣는다(UE 에디터에도 Shipping이 없다 — Release 구성 항목의 `Editor`는 null).
   - 배치(빌드 출력과 같은 모양 — 실행 파일 manifest의 `../Plugins/…`와 엔진 폴더 찾기가 그대로 통한다):
     - `Configurations/<구성>/Editor/bin`: 빌드 출력 `bin` 전체(실행 파일·모듈 공유 라이브러리·PDB·manifest)와 선행 타깃 실행 파일(ShaderCompileWorker — 엔진 코드가 실행 파일 옆에서 찾는다)
     - `Configurations/<구성>/Editor/lib`: import 라이브러리·서드파티 정적 라이브러리
     - `Configurations/<구성>/Editor/Plugins`: 켠 엔진 플러그인의 binaries 폴더
     - `Configurations/<구성>/Editor/Metadata/<모듈>/`: descriptor·ID 명세
     - `Editor/Headers/<모듈>/<번호>/`: Editor 조합 모듈의 공개 헤더(생성 헤더 포함). 구성 사이에 같아야 하는 한 벌이다. Game 변형의 `Headers/`와 나눈다(생성 헤더가 조합마다 다를 수 있다)
     - 실행 중 자료: Editor 타깃 모듈이 선언한 `RuntimeDependencies`(UE `RuntimeDependencies` — 엔진 폴더 기준으로 읽는 자료 폴더, 저장소 상대 철자)를 SDK의 같은 상대 경로로 복사한다. `Engine/` 아래 있는 폴더여야 한다. ToolFontSet이 도구 글꼴·ICU 자료 폴더(`Engine/Source/ThirdParty/IcuData`·`TestFont*`)를 선언한다. 처음 SDK Strata 실행에서 ICU 자료가 없어 시작이 실패해 드러났다. 한 벌이다
     - 라이선스: Editor 모듈(서드파티 포함)과 폴더째 나른 자료 라이브러리의 원문을 `Licenses/<Lib>/`에 복사한다(`CopySdkLicenses`의 `runtimeLibraries`). Game 변형과 같은 원문은 합칠 때 한 벌이 된다
     - `Engine/Config`·`Engine/Content`·`Engine/Shaders`와 엔진 플러그인의 기술자·`Content`·`Config`·`Shaders`: 한 벌. Strata가 실행 파일 위쪽에서 `Engine/Config`를 찾으므로(`FindEngineDirectory`) SDK 뿌리의 `Engine`이 엔진 폴더가 된다
   - SDK manifest의 구성 항목에 `Editor`(없으면 null)를 더한다: 타깃 이름, 실행 파일·실행 파일 manifest 경로, `buildId`·엔진 버전·툴체인 지문·최대 `order`(실행 파일 manifest에서 읽음), 모듈 선언 목록(라이브러리는 Windows import 라이브러리·macOS 공유 라이브러리).
   - 실행 파일 manifest의 `plugins`는 Editor 타깃이 켠 엔진 플러그인이다(엔진 전용 시작에서 쓰는 목록).
   - 프로젝트 manifest는 그 플러그인 manifest를 `root: "Engine"`으로 가리킨다. SDK에 없는 엔진 플러그인을 켠 프로젝트는 게임 Editor 빌드 오류다(30.7절).
   - Editor 변형 항목에 `Plugins`(`[{ name, manifest }]`, 실행 파일 manifest `plugins` 그대로 — 경로는 실행 파일 manifest 폴더 기준)를 더한다(ST7a3). 게임 Editor 빌드가 이 목록으로 엔진 항목을 쓴다. SDK `ManifestVersion` 17이다.
   - 검증(`InstalledSdk.Verify`)은 Editor 변형 파일 목록·크기·manifest 머리를 대조한다.
   - 나를 수 있는 모듈 규칙은 두 변형이 같다. 외부 prebuilt 라이브러리와 원시 link 인자를 선언한 모듈은 거부한다(ABI·배포 규칙이 없다). 원시 compile 인자는 받는다. 그 모듈 자기 번역 단위에만 쓰이고 소비 모듈에 전파되지 않으므로(저장소 빌드와 같다) 이미 컴파일한 라이브러리를 나르면 된다. Editor 타깃이 닿는 서드파티 Sodium(`compileArguments`)이 그 경우다.
2. **로더 붙이기(ST7b1 — STD120).** 새 API는 `ModuleLoader::TryAttachManifest(StringView manifestPath, ModuleLoadReport&)`다.
   - 부를 수 있는 때: 로더 스레드에서, 어떤 모듈도 시작하지 않았을 때만이다. 아니면 `WrongThread`·`InvalidState` report다.
   - 해석은 3.15절과 같다(머리 → `plugins` → 플러그인 manifest). 붙이는 manifest의 `buildId`·엔진 버전·툴체인 지문이 실행 파일 manifest와 다르면 `Incompatible`이다(MD13).
   - 붙인 행은 기존 행 뒤에 자기 `order` 순서로 놓는다. 의존은 기존 행이나 앞선 붙인 행이어야 한다(아니면 `Incompatible`). 이름이 기존 행과 겹쳐도 `Incompatible`이다.
   - 붙인 행의 `order`는 모두 기존 행의 최대 `order`보다 커야 한다(빌드가 그 값 + 1부터 매긴다 — 아니면 `Incompatible`). 호스트 행이 있으면 `Incompatible`이다.
   - 프로젝트 manifest의 최상위 키는 실행 파일 manifest의 여섯 키에 `targetPlugins`를 더한 일곱이다. `targetPlugins`는 `{ name, enabled }` 배열이다(이름은 C 식별자, 겹치지 않음). 대조(ST7b2)가 읽기 전에도 모양은 붙이기가 본다.
   - `plugins` 항목은 키 셋 `{ name, manifest, root }`다(ST7a3). 경로 모양은 3.15절과 같다(`../Plugins/<폴더>/Binaries/<Platform>/<프로젝트 manifest 파일 이름>`).
     - `root: "Engine"`: 실행 파일 manifest `plugins`에 같은 이름·같은 `manifest` 문자열의 항목이 있어야 한다(아니면 `Incompatible` — SDK Editor 변형이 싣지 않은 엔진 플러그인). 파일을 읽지 않고 행을 더하지 않는다. 그 행은 이미 기존 표에 있다.
     - `root: "Project"`: 프로젝트 manifest 폴더의 부모에 `Plugins/…`를 붙여 플러그인 manifest를 읽는다. 플러그인 manifest 규칙은 3.15절과 같다(키 여섯, 빈 `plugins`, 호스트 행 없음, 머리 값이 프로젝트 manifest와 같음). 그 행도 붙인 행 규칙(order·이름·의존)을 따른다.
     - 실행 파일 manifest의 `plugins` 항목에 `root`가 있으면 `Incompatible`이다(키 둘).
   - report 코드 둘을 더한다: `InvalidState`(이미 시작한 모듈이나 발급한 lease가 있다 — 표를 바꾸면 기록 주소가 바뀐다), `NotSupported`(manifest 로더가 아니다 — 정적 표 로더·Monolithic).
   - `Prepare`는 붙인 행만 연다. 실패하면 붙이며 연 라이브러리를 모두 닫고 표를 붙이기 전으로 되돌린다(전부 또는 아무것도). 그래서 STD124의 엔진 전용 계속이 깨끗하다.
   - 설정 등록(MD22)은 `HostSettings::Initialize`가 표 전체를 돌므로 붙인 행도 들어간다. 붙이기가 Launch에서 그보다 앞서기 때문이다.
   - 앱 기술의 `opensProject`와 프로젝트 인자 규칙(위치 인자 하나, `--`로 시작하지 않는 것)은 22장 STD43을 Launch로 옮긴 것이다.
   - Monolithic(`opensProject` 앱이 Monolithic으로 빌드된 경우)은 붙이기 대신 `NotSupported` report를 남기고 엔진 전용이다. Strata는 Modular만이다.
3. **프로젝트 manifest(ST7a2·ST7a3 — STD121).** 형식은 실행 파일 manifest와 같다. 차이는 셋이다.
   - 호스트 행이 없다. 행은 게임 모듈과 프로젝트 플러그인 모듈의 합이다.
   - `plugins` 항목에 `root`(`"Engine"`·`"Project"`)를 더한다. `Engine`은 실행 파일 manifest 폴더의 부모(SDK `Configurations/<구성>/Editor/`)에 `Plugins/…`를 붙인다. `Project`는 프로젝트 manifest 폴더의 부모에 `Plugins/…`를 붙인다. 경로 모양 규칙은 3.15절과 같다.
   - 최상위 `targetPlugins`: 타깃 규칙의 `Plugins` 참조를 `{ name, enabled }`로 이름 순서로 싣는다(STD123 입력 1).
   - 행 `order`는 SDK 실행 파일 manifest의 최대 `order` + 1부터 매긴다. SDK manifest가 그 값을 싣는다.
   - 실행 파일 manifest를 쓰는 schema는 그대로이고, 프로젝트 manifest만 `root`·`targetPlugins`를 받는다. 실행 파일 manifest에 그 키가 있으면 오류다.
4. **게임 Editor 타깃(ST7a2 — STD121·STD127).**
   - `GamePlanning.Layout`이 Editor 조합을 받는다. 그 구성의 SDK에 Editor 변형이 없으면 오류이고, 문구가 `sdk --variants Game+Editor`를 안내한다. 받는 쪽은 SDK manifest 구성 항목 전체(`SdkConfiguration`)라, Editor 타깃이면 Editor 변형 모듈을, 아니면 Game 모듈을 고른다. 게임 빌드·IDE 계획·파일 하나 컴파일이 같은 함수다.
   - 이름 검사: `Type = Editor`인 타깃은 이름이 `<프로젝트>Editor`여야 한다(STD121, 대소문자 구분).
   - 확장 바탕은 SDK Editor 변형 값이다: `TargetName` = 변형 타깃(`RocksStrata`), `ModularBase` = `{ buildId, 엔진 버전, 툴체인 지문, 최대 order + 1, 타깃 규칙 Plugins }`. SDK Editor 변형 모듈 가운데 서드파티가 아니고 라이브러리가 있는 것이 `PrebuiltShared`다.
   - 게임 프로젝트 파일(IDE 계획)은 엔진과 같이 링크 방식이 지원하지 않는 구성(Modular의 Release)을 건너뛰고, Editor 타깃은 SDK에 그 구성의 Editor 변형이 있을 때만 계획한다(없는 구성은 VS 구성에서 빠진다).
   - `LinkType`은 `Modular`로 고정한다(규칙이 다른 값을 두면 오류). SDK 모듈은 Editor 변형 모듈 선언(import 라이브러리)으로 링크하고 다시 빌드하지 않는다.
   - 공유 빌드 환경 검사: 엔진 모듈 컴파일 환경을 바꾸는 타깃 설정은 규칙 로드 오류다. `TargetRules` 칸을 전수 확인한 결과, 엔진 컴파일 환경에 닿는 칸은 셋이다. `Type`·`CompileWithEditor`·`WithEditorData`는 매크로 조합으로 정해지고 SDK 변형 조합과 같아야 한다. `LogCompiledMinimum`은 지금처럼 SDK 게임 빌드 전체에서 거부한다. `LinkType`은 Modular 고정이다. 나머지(`Modules`·`Plugins`·`PrerequisiteTargets`·시험 칸)는 엔진 object에 닿지 않는다. 타깃 전역 정의·컴파일 옵션 칸은 `TargetRules`에 없다.
   - 게임 모듈 공유 라이브러리 이름은 엔진 규칙과 같다(`RocksStrata-<모듈>[-<Platform>-<Configuration>]` — 호스트 타깃 이름 접두, UE `UnrealEditor-<Module>`).
   - Editor 타깃이 둘 이상일 수 없다(이름이 하나로 정해진다 — STD121).
   - **Modular 확장 빌드(Rocks.Build).** 지금 Modular 빌드는 실행 파일 하나가 중심이다(manifest·빌드 정보·모듈 표가 그 실행 파일 몫이다). SDK 모듈의 Modular 링크는 입력 검사가 거부한다(`InputValidation.cs` "Modular linking of prebuilt (installed SDK) modules is not supported yet"). 게임 Editor 빌드는 실행 파일 없이 이미 있는 공유 라이브러리 묶음에 모듈을 더하는 빌드다. 요청 칸 둘을 더한다.
     - `NativeModuleInput.PrebuiltShared`: 미리 빌드한 공유 라이브러리 모듈(SDK Editor 변형 모듈 선언)이다. 소스가 없고 `PrebuiltLibraries`가 Windows import 라이브러리·macOS 공유 라이브러리다. 쓰는 쪽 compile의 API 매크로는 import 철자다(`LinkTypes.ApiDefine` — 지금은 코드 없는 모듈을 빈 값으로 둔다). 링크 액션·manifest 행을 만들지 않는다.
     - `NativeBuildRequest.ModularBase`: `{ BuildId, EngineVersion, ToolchainFingerprint, FirstOrder, TargetPlugins }`. `LinkType`이 Modular일 때만 받고, 대상(`Targets`)에서 닿는 실행 파일 모듈·플러그인 모듈이 있으면 입력 오류다(게임 Editor 요청에는 같은 프로젝트의 Game 타깃 실행 모듈도 들어 있지만 Editor 대상에서 닿지 않으므로 받는다). `PrebuiltShared` 모듈은 이 칸이 있을 때만 받는다(지금 거부를 이 경우만 푼다). 값 모양(32자 소문자 16진 `buildId`, `주.부.수` 엔진 버전, 64자 소문자 16진 지문, 1 이상 `FirstOrder`, 겹치지 않는 플러그인 이름)도 입력 검사가 본다.
     - 호스트 타깃 이름(SDK Editor 타깃, `RocksStrata`)은 `TargetName`에 둔다(필수 — 두 칸에 같은 값을 두지 않는다). 공유 라이브러리 이름과 manifest 파일 이름이 그것을 접두로 쓴다.
     - `PrebuiltShared` 모듈은 서드파티가 아니고, 소스(손으로 쓴·생성·리플렉션·ISPC)가 없으며, `PrebuiltLibraries`가 있어야 한다. 헤더만 있는 SDK 모듈(라이브러리 없음)은 `PrebuiltShared`가 아니다(API 매크로가 빈 값이다).
     - 프로젝트 플러그인 모듈(ST7a3)은 보통 Modular와 같이 플러그인 binaries 폴더(`<출력>/Plugins/<폴더>/Binaries/<Platform>/`)에 링크하고, 행은 플러그인마다 그 폴더의 같은 이름 manifest에 싣는다. 번호는 실행 파일 쪽 행과 이어서 `FirstOrder`부터 모듈 표 순서다. 프로젝트 manifest `plugins`에 `root: "Project"` 항목으로 가리킨다. 플러그인 manifest는 머리가 바탕 값이고 `targetPlugins`가 없다.
     - `ModularBase`에 `EnginePlugins`(`[{ Name, Manifest }]`)를 더한다. 프로젝트 manifest `plugins`에 `root: "Engine"` 항목으로 싣는다. 입력 검사: 이름이 겹치지 않고 빌드하는 플러그인 이름과도 겹치지 않으며, 경로는 3.15절 모양(`../Plugins/…/Binaries/<Platform>/<manifest 파일 이름>`)이다. 항목 순서는 이름 순서다(엔진·프로젝트를 합쳐).
     - 엔진 플러그인 해석(`GamePlanning.Layout`): SDK `Engine/Plugins`의 기술자를 프로젝트 플러그인과 함께 찾아 켤 플러그인을 푼다(입력 순서는 지금 규칙 — 타깃 참조, 프로젝트 기술자, `enabledByDefault`, 의존). 엔진 플러그인은 미리 빌드한 플러그인이다: 그 모듈은 규칙이 없어도 되고(SDK 모듈 선언이 대신한다) 빌드 대상에 더하지 않는다. 켠 엔진 플러그인 가운데 이번 문맥에 들어가는 모듈이 있는 것은 SDK Editor 변형 `Plugins`에 있어야 하고 그 모듈이 Editor 변형 모듈 선언에 있어야 한다(아니면 오류 — Editor 타깃에서 켜고 SDK를 다시 내보내라는 안내). 끈 엔진 플러그인의 모듈을 게임 모듈이 쓰면 지금처럼 "켜지지 않음" 오류다.
     - Game과 Server 타깃 게임 빌드도 같은 해석을 쓰고, 켠 플러그인의 모듈을 주 실행 파일에 링크한다([빌드 타깃](../BuildTargets/03-Design/03.14-SdkEnginePlugins.ko.md) 3.14절).
     - 빌드 정보 TU·모듈 표 TU는 만들지 않는다(실행 파일이 없다 — 빌드 정보는 SDK Core 공유 라이브러리의 것을 쓴다).
     - manifest는 확장 쓰기다. 경로는 `<출력>/bin/<TargetName 파일 이름>`, 머리는 `ModularBase` 값 그대로(재사용·새 GUID 없음)다. 행은 대상에서 닿는 진입점 모듈 중 `PrebuiltShared`가 아닌 것을 모듈 표 순서로 놓고 `FirstOrder`부터 번호를 매긴다. 의존에는 SDK 모듈 이름이 그대로 들어간다(로더가 합친 표에서 찾는다). 호스트 행은 없다. 최상위 `targetPlugins`를 싣는다.
     - macOS는 SDK 공유 라이브러리를 install name(`@rpath/<파일>`)으로 링크한다. 로더가 의존을 먼저 적재하므로 dyld가 이미 적재한 이미지로 맞춘다(3.15절과 같다). SDK 폴더 rpath는 넣지 않는다(프로젝트·SDK 위치가 서로 독립이어야 한다).
5. **플러그인 해석 C++(ST7b2 — STD123).** 하위 단계는 넷이다.
   - ST7b2a(이동): 엔진 폴더 찾기 `FindEngineDirectory`·`SetEngineDirectoryOverride`를 HostConfig에서 Projects(`Projects/EngineDirectory.h`)로 옮긴다. Launch가 엔진 플러그인 폴더(`<엔진>/Plugins`)를 찾아야 하는데 Launch는 HostConfig에 의존하지 않는다(부트 폐포를 가볍게 — 개정 5와 같은 이유). HostConfig는 이미 Projects에 의존한다. 쓰는 곳은 include만 바꾼다.
   - ST7b2b(기술자 읽기): C# `DescriptorReader`와 같은 키·값 규칙이다.
     - 값(`Projects/DescriptorValues.h`): `DescriptorTargetType { Game, Editor, Client, Server, Program }`, `DescriptorPlatform { Windows, MacOS, Android, IOS }`, `DescriptorConfiguration { Debug, Development, Release }`, `DescriptorModuleType { Runtime, Developer, Editor, ServerOnly, ClientOnly, UncookedOnly }`, `DescriptorLoadingPhase`(C#과 같은 일곱). 철자는 C# enum 이름 그대로이고 대소문자를 구분한다. 값 목록(조건·플랫폼)은 bit 집합과 "적었는가" 표시다. 빈 목록·중복·모르는 값은 오류다.
     - `ProjectDescriptor::TryRead(path)`: 키 `fileVersion`(=1)·`engineVersion`("주.부", 앞자리 0 없음, 각 0–65535)·`engineAssociation`(빈 값 오류)·`description`·`modules`·`plugins`(조건 칸 포함)·`targetPlatforms`(생략은 모두). 모르는 키는 오류다. 참조의 `platforms`는 `targetPlatforms` 안이어야 한다. 이름은 파일 이름(확장자 `.rocksproject`, 식별자 `^[A-Za-z][A-Za-z0-9_]{0,63}$`)이다. ST7b1의 모듈 이름 규칙도 이 식별자 규칙으로 맞춘다(지금은 길이·첫 글자가 C#과 다르다).
     - `PluginDescriptor::TryRead(path)`: 키 `fileVersion`·`version`(1 이상)·`versionName`·`friendlyName`(필수, 빈 값 오류)·`description`·`category`·`enabledByDefault`·`modules`·`plugins`(의존 — `{ name, enabled: true }`만, 조건 키 오류)·`platforms`. 파일 이름이 폴더 이름과 같아야 한다.
     - 모듈 항목: `name`·`type`(필수)·`loadingPhase`(기본 `Default`)·`platforms`·`requiresEditorData`(기본 거짓). 이름 중복은 대소문자 무시다.
     - JSON은 엄격하다(주석·끝 쉼표·중복 키 오류, 1 MiB, 깊이 16). 정수는 JSON 정수만 받는다.
     - 실패 이유는 `ErrorText()`(영어, 경로 포함)다. 모양 위반은 `CorruptData`, 1 MiB 넘음은 `CapacityExceeded`, 없음은 `NotFound`다.
   - ST7b2c(카탈로그·해석·fixture):
     - `PluginCatalog::TryDiscover(Span<const StringView> engineRoots, StringView projectRoot)`: C# `PluginCatalog.Discover`와 같다. `<이름>/<이름>.rocksplugin`을 찾으면 그 아래는 더 찾지 않고, `bin`·`obj`·`out`·`.git`·링크 폴더는 건너뛰며, 없는 뿌리는 건너뛴다. 같은 이름(대소문자 무시)이 둘이면 오류다. 결과는 이름 순이고 항목마다 출처(`Engine`·`Project`)를 싣는다. 기술자 탐색은 MD12의 "manifest를 훑지 않는다"와 다른 일이다.
     - `EnabledPluginSet::TryResolve(context, targetPlugins, project, catalog)`: 문맥은 `{ targetType, platform, configuration }`이다. 의미는 C# `DescriptorOwner.ForProject` + `PluginCatalog.ResolveEnabled`와 같다. 프로젝트 `targetPlatforms`에 이번 플랫폼이 없으면 오류다. 타깃 참조가 같은 이름의 프로젝트 참조를 이긴다. 기본 활성은 Program이 아닐 때만이다. 미지원 플랫폼은 기본 활성일 때만 조용히 빠진다. 결과는 의존 순서(의존하는 플러그인이 뒤)다. 오류 문구는 C#과 같은 영어 문장이다(fixture가 문구 일부를 함께 단언한다).
     - 결과마다 `HasIncludedModules(i)`: 이번 문맥에 들어가는 모듈이 있는가다. 모듈 type 규칙(BuildTargets 3.1절 `ModuleTypeRules`), `requiresEditorData`(Editor 타깃만), 모듈 `platforms`로 정한다. 프로젝트 manifest `plugins`(엔진·프로젝트 항목)는 이 집합이다(30.4절 3·4).
     - `EnabledPluginSet::DescribeDifference(built)`: 모듈 있는 플러그인 집합과 빌드 목록(built)이 같으면 빈 문구다. 다르면 "Project plugins differ from the build (only in the build: A, B; only in the descriptors: C); rebuild the project"다.
     - C# 정정: 게임 Editor planning이 `targetPlugins`에 조건을 평가한 값(`Enabled && Matches(Editor, 플랫폼, 구성)`)을 싣는다. manifest는 한 (타깃, 플랫폼, 구성)의 빌드이고 C++은 `{ name, enabled }`만 읽기 때문이다. 지금은 조건을 버리고 `Enabled`를 그대로 싣는다.
     - fixture: `Programs/Rocks.Build.Tests/Data/PluginResolution/`. 뿌리의 `Engine/Plugins/…`는 모든 경우가 함께 쓰는 엔진 플러그인이다. `Projects/<경우>/<경우>.rocksproject`와 그 `Plugins/…`가 경우별 프로젝트다. `Cases.json`은 `{ "cases": [{ "name", "project", "targetPlugins": [{ name, enabled }], "context": { "target", "platform", "configuration" }, "enabled": [의존 순서], "built": [이름 순] } 또는 "error": "문구 일부" }] }`이다. 기술자를 펼치지 않고 그 자리에서 읽는다. C# 시험(묶음 `descriptors`)은 저장소 뿌리에서, C++ 시험은 작업 폴더(저장소 뿌리 — `ShaderFormatDirectory`와 같은 관례)에서 찾고, 없으면 실패다.
   - ST7b2d(로더 검사 고리·Launch 대조):
     - 로더는 기술자를 모른다. `TryAttachManifest(path, report, ProjectManifestPluginCheck* check = nullptr)`가 프로젝트 manifest를 해석한 뒤, 라이브러리를 열기 전에 check에 `ProjectManifestPlugins{ plugins, targetPluginNames, targetPluginEnabled }`를 넘긴다(manifest 순서). check가 거부하면 report는 `Incompatible`·단계 `"Plugins"`·check의 문구이고 표는 그대로다.
     - `ModuleLoader::ManifestPluginCount()`·`ManifestPluginName(i)`: 실행 파일 manifest `plugins`의 이름이다(manifest 로더가 아니면 0).
     - Launch 문맥은 Editor, 호스트 플랫폼(`Windows`·`MacOS`), 빌드 구성(Debug·Development·Release — Asan·Coverage는 Debug)이다.
     - `Launch.Project`: 기술자를 읽고, 엔진 플러그인 뿌리 `<FindEngineDirectory>/Plugins`와 `<프로젝트>/Plugins`로 카탈로그를 만든다. 실패는 Error와 `projectOpenFailureExitCode`(12)다. 기술자 `modules`가 비면 타깃 참조 없이 해석한다(실패는 12). 모듈 있는 프로젝트 플러그인이 있으면 manifest가 필요하고, 없으면 `NoCodeModules`다.
     - 붙이기: check가 manifest의 `targetPlugins`로 다시 해석하고 manifest `plugins` 이름과 `DescribeDifference`로 대조한다. 해석 실패도 같은 거부다(문구는 해석 오류).
     - `NoCodeModules`: 모듈 있는 엔진 플러그인이 실행 파일 manifest `plugins`에 모두 있어야 한다. 빠지면 `Failed`(report `Incompatible`·단계 `"Plugins"`, "only in the descriptors" 문구)이고 붙이기 실패와 같이 처리한다(Warning, Strata unattended 13). 실행 파일에만 있는 엔진 플러그인은 대조하지 않는다(30.7절). Monolithic·내장 진입은 실행 파일 manifest가 없어(엔진 플러그인은 링크 때 정해진다) 대조하지 않고 Info 한 줄을 남긴다.
     - 시험: 로더 검사 고리는 해석만 한 실행 파일 manifest를 시험 접근점(`ModuleLoaderTestAccess::SetManifest`)으로 받은 로더로 본다(OS 적재 없음 — 검사는 Prepare 전이다). 완료 확인(2026-12-11): SDK `rocks-sdk-st7b2`에서 EdGame 기술자의 Water를 끄고 다시 빌드하지 않으면 `--self-test`가 13과 "only in the build: Water", 되돌리면 0이다.
   - 값 검사·조건 의미는 [빌드 타깃](../BuildTargets/03-Design/03.06-PluginConditions.ko.md) 3.6절과 같다.
6. **프로젝트 문맥(ST7b1).** `launch::ApplicationContext::Project()`는 `ProjectInfo{directory, name, modules}`를 돌려준다. `modules`의 상태는 넷이다.
   - `None`: 프로젝트 없음
   - `Attached`: 붙임
   - `NoCodeModules`: 기술자에 모듈이 없어 manifest가 필요 없음
   - `Failed`: report 포함

   이어지는 쓰임:
   - 엔진 호스트 `HostSettings`는 `Project()`가 있으면 그 폴더·이름으로 설정 층을 읽는다. 없으면 지금처럼 `FindProjectDirectory`다.
   - 셸 `EditorShellArgs::projectDirectory`는 `Project()`에서 온다.
   - 22장 STD43의 `ProjectOpenFailed`(12)는 기술자를 풀지 못한 경우로 남는다. Launch가 Error를 남기고 그 코드로 끝낸다.

   Launch 흐름(ST7b1):
   - 새 단계 `Launch.Project`를 `Launch.Modules` 앞에 둔다. `opensProject` 앱만 일한다. 위치 인자를 찾아 `ResolveProjectArgument`로 풀고, 기술자 `modules`를 읽는다. 실패(인자 둘 이상, 풀기·읽기 실패)는 Error 한 줄과 앱 기술의 새 칸 `projectOpenFailureExitCode`(Strata 12)로 끝난다. 인자가 없으면 `None`이다.
   - `Launch.Modules`가 부트 모듈(EarliestPossible)을 시작하기 전에 붙인다. 기술자 `modules`가 비면 `NoCodeModules`이고 manifest를 보지 않는다.
   - 프로젝트 manifest 경로는 `<프로젝트>/out/<호스트>-<프로젝트 소문자>editor-<구성 소문자>/bin/<실행 파일 manifest 파일 이름>`이다. 호스트는 `windows`·`macos`(빌드 CLI `GameProjectLayout.HostPlatformName`과 같다), 구성은 빌드 매크로(`ROCKS_BUILD_DEBUG`·`ROCKS_BUILD_DEVELOPMENT`)다.
   - 붙이기가 실패하면 `Failed`와 report를 싣고 Warning 한 줄을 남긴 뒤 엔진 전용으로 부트한다. 성공하면 Info 한 줄(붙인 모듈 수)이다.
   - Strata는 `Failed`일 때 unattended면 Error와 `ProjectModulesIncompatible`(13)로 끝난다. 사람이 보는 실행은 다시 빌드 창(ST7d)을 띄운다. `Attached`면 엔진 모듈 묶음을 시작한 뒤 붙인 모듈이 모두 시작했는지 보고 모듈마다 Info 한 줄을 남긴다(완료 확인 근거).
   - 인자 둘 이상은 지금 `ArgumentsInvalid`(24)였다. 프로젝트 인자 오류이므로 12로 합친다.
7. **다시 빌드(ST7d — STD124).** 하위 단계는 셋이다. UE는 모듈을 싣기 전에 같은 프로세스에서 UBT를 돌리고 이어서 싣는다. Rocks는 Launch가 이미 엔진 전용으로 부트했으므로 빌드 뒤 다시 띄운다(STD119).
   - ST7d1(분리 실행 — Platform): `platform::Process`는 자식·자손을 부모 수명에 묶는다(Windows job `KILL_ON_JOB_CLOSE`, macOS 프로세스 그룹). 다시 띄운 Strata가 부모와 함께 끝나지 않게 `platform::LaunchDetachedProcess(const ProcessStartInfo& info, DetachedProcess& launched)`를 더한다(UE `FPlatformProcess::CreateProc`의 `bLaunchDetached`).
     - 표준 스트림은 셋 다 `Null`만 받는다. `Pipe`·`Inherit`은 `InvalidArgument`다(부모가 끝난 뒤 읽을 쪽이 없고, 물려준 콘솔에 묶이지 않게). `priority`·`workingDirectory`는 `Start`와 같다.
     - 결과 `DetachedProcess{ processId, boundToParentJob }`. handle은 바로 놓는다(종료 코드를 보지 않는다).
     - Windows: `DETACHED_PROCESS | CREATE_NEW_PROCESS_GROUP`, 상속 handle 없음. 부모가 job 안이고 그 job이 breakaway를 허용하면 `CREATE_BREAKAWAY_FROM_JOB`이다. 허용하지 않으면 job 안에서 시작하고 `boundToParentJob`을 켠다(job 주인이 닫으면 함께 끝난다 — 부르는 쪽이 Warning).
     - macOS: `posix_spawn` + `POSIX_SPAWN_SETSID`(새 세션), 회수하지 않는다. 부모가 오래 살면 끝난 자식이 zombie로 남는다(Strata는 띄운 뒤 곧 끝난다 — 한계). Android는 `Unsupported`.
     - 시험(FoundationTests): 분리 자식이 부모 `Process`의 `Close` 뒤에도 산다(시험 자식이 분리 손자를 띄우고 그 PID를 출력, 부모가 자식을 Close한 뒤 `IsProcessRunning`, 끝은 손자가 입력 파일 삭제를 기다리는 명시 gate — 시간 의존 없음), Pipe·Inherit 거부.
   - ST7d2(EditorBackend `ProjectRebuild` — 셸 없이 시험):
     - `FindSdkBuildTool(executablePath, out)`: 실행 파일 폴더에서 위로 올라가며 `rocks-sdk.json`을 가진 첫 폴더(SDK 뿌리)를 찾고, `<SDK>/Tools/Rocks.Build.Cli/Rocks.Build.Cli.exe`(macOS `Rocks.Build.Cli`)가 있으면 그 경로와 SDK 뿌리를 준다. 없으면 `NotFound`다(엔진 저장소에서 빌드한 Strata).
     - 인자는 `game --sdk <SDK 뿌리> --project <프로젝트 폴더> --target <프로젝트>Editor --configuration <자기 구성>`이다. `--sdk`를 주어 지금 도는 SDK로 빌드한다(프로젝트의 `engineAssociation` 해석이 다른 SDK를 고르지 않게). Editor 타깃 이름은 기술자 이름으로 정해진다(STD121).
     - 실행은 interface `ProjectBuildProcess`(Start·ReadOutput·TryGetExit·Terminate)다. 진짜 구현은 `platform::Process`(입력 Null, 출력 Pipe, 오류를 출력에 합침, 우선순위 Normal)이고 시험은 가짜다.
     - `ProjectRebuild::Start(request)`·`Pump(listener)`·`Cancel()`. `Pump`는 셸 Tick(UI 스레드)이 부르고 기다리지 않는다(ReadOutput 시간 0). 쌓인 출력을 줄(LF, 끝 CR 제거)로 나눠 `listener.OnOutputLine`과 로그(`LogProjectBuild` Info)로 보낸다. 줄 상한 4 KiB를 넘으면 잘라 보내고 표시한다. 자식이 끝나고 출력이 EOF면 남은 조각을 한 줄로 보내고 `OnFinished(result)`다.
     - 결과: `ProjectRebuildState`(Idle·Running·Succeeded·Failed·Cancelled), 종료 코드, 마지막 출력 줄 최대 8줄(창 표시용). 성공은 종료 코드 0뿐이다. Cancel은 Terminate이고 `Cancelled`다. Start 실패(도구 실행 불가)는 `Failed`와 OS 원인 문구다.
     - 시험(EditorTests, 가짜 프로세스): 줄 나눔(조각 이어 붙이기·CRLF·긴 줄 자름), 종료 코드 성공·실패, 취소, Start 실패, 인자 목록, `FindSdkBuildTool` 양성·음성(임시 폴더).
   - ST7d3(셸 창·다시 띄우기):
     - Launch: `ProjectInfo::expectedModules`(`Span<const StringView>`) — 이 프로젝트 Editor 빌드가 만들 게임 모듈 이름이다. 기술자 `modules`, 그다음 켠 프로젝트 플러그인(의존 순서)의 이번 문맥 모듈이다. 타깃 참조 없이 푼 집합이다(창 표시용 — 대조는 붙이기 check가 한다). 해석이 실패했으면 기술자 `modules`만이다.
     - 보기 모델 `ProjectRebuildPrompt`(EditorFramework, 순수 계산 — EditorTests): 모듈 목록 줄(20개 넘으면 15개와 "and N more" — UE `FModuleManager` 대화상자 규칙), 까닭(report 문구), 단추 상태. 다시 빌드 단추는 도구가 없으면 꺼지고 까닭이 "This Rocks Strata is not part of an installed SDK; open the project with the SDK's Rocks Strata"다. 빌드 중에는 Cancel만 켜진다.
     - 셸 `ProjectRebuildWindow`: 셸 첫 프레임 뒤 `Project()`가 `Failed`면 시스템 모달 창(STD59)이다. 제목 "Rebuild Project Modules", 본문은 까닭·목록, 단추 Rebuild / Open Without Game Modules / Quit(문구는 Loc). 빌드 중에는 진행 줄(마지막 출력 줄)과 Cancel이다. 출력 전체는 Output Log 패널(`LogProjectBuild`)에 간다.
     - 성공: `LaunchDetachedProcess`로 자기 실행 파일을 원래 인자 그대로 띄우고(`boundToParentJob`이면 Warning) 셸 닫기를 요청한다(종료 0). 띄우지 못하면 창에 까닭을 보이고 Quit만 남긴다.
     - 실패·취소: 창이 남고 종료 코드와 마지막 줄을 보인다. 다시 Rebuild할 수 있다.
     - Open Without Game Modules: 창을 닫고 엔진 전용으로 계속한다(상태 표시줄에 "Game modules not loaded"). Quit: 셸 닫기, 종료 코드 13(`ShellProjectModulesIncompatibleExitCode`).
     - unattended(`--self-test`·`--snapshot`)는 지금처럼 창 없이 Error와 13이다. 문구 끝 안내("rebuild the project's Editor target")는 report 문구가 이미 안내하는 단계 `"Plugins"`에서는 붙이지 않는다.
     - self-test: 프로젝트 인자 없이 셸 self-test가 창을 가짜 report로 한 번 띄워 목록·단추를 그린 뒤 닫는다(픽셀 표본 — 제목 줄). 진짜 빌드·다시 띄우기는 완료 확인이 본다.
     - 구현 확인(개정 11):
       - Launch는 기술자에 모듈이 있어도 켠 플러그인을 늘 타깃 참조 없이 푼다(목록용). 모듈 있는 프로젝트의 해석 실패는 목록을 기술자 `modules`로 줄일 뿐이다(붙이기 check가 같은 이유로 거부한다). 모듈은 기술자·플러그인 모두 `IncludesModule`(이번 문맥)으로 거른다.
       - 단계 이름 `"Plugins"`는 `ProjectManifestPluginsStage`(ModuleLoader 공개 상수) 하나다. 로더·Launch·Strata가 같은 값을 쓴다.
       - 창은 `CustomDialog`(자동 닫기 끔, 스크롤 끔 — 목록은 최대 16줄이라 아래 진행·까닭 줄이 가려지지 않는다)다. 단추 순서는 Rebuild(Confirm·primary) / Open Without Game Modules / Quit / Cancel(Cancel 역할 — 빌드 중에만 보이고 켜진다)이다. 진행 줄은 본문 맨 아래 한 줄이다. 도구가 없으면 그 줄이 위 까닭 문구다.
       - 여는 때는 셸 프레임 갱신의 첫 호출이다(진행 창과 같은 자리 — 창 집합을 바꿔도 되는 곳). 빌드 출력도 같은 자리에서 Pump한다.
       - 창 X·Escape: Prompt면 Open Without Game Modules와 같다. 빌드 중이면 빌드를 취소하고 엔진 전용으로 계속한다(취소한 빌드는 창 없이 끝까지 회수한다). 다시 띄우기 실패 뒤면 Quit과 같다.
       - 빌드 구성 이름은 Strata의 빌드 매크로다(Asan·Coverage는 Debug). 다시 띄우기 인자는 Launch `ProcessCommandLine`의 실행 파일 경로와 `ApplicationContext::Arguments()` 그대로이고 표준 스트림은 셋 다 Null이다.
       - 셸 닫기(Quit·다시 띄우기 성공)는 창을 먼저 닫고 주 창 닫기를 요청한다. 모달이 열린 동안 막힌 창(주 창 포함)의 닫기 요청은 창 묶음이 지우기 때문이다(41.3절). 완료 확인 첫 회는 다시 띄우기 뒤 옛 Strata가 "restarting" 상태로 남았다.
   - 완료 확인(2026-12-11 통과): manifest를 지운 EdGame을 SDK Strata로 열면 창에 EdGame·EdGameLaunch·WaterRuntime이 보인다. Rebuild(Enter) 뒤 옛 프로세스는 0으로 끝난다. 새 프로세스는 `RocksStrata-EdGame.dll`·`RocksStrata-WaterRuntime.dll`을 싣고 창 없이 "Ready"로 뜬다.
   - 완료 확인 방법: EdGame의 프로젝트 manifest를 지운 뒤 SDK Strata를 사람 실행처럼 열어(인자 프로젝트) 창 → Rebuild → 빌드 출력이 Output Log에 → 다시 띄운 Strata가 게임 모듈을 붙임(로그 "attached"). 화면 조작은 computer use로 직접 한다.
8. **최근 목록·Projects 패널(ST7c — STD125·STD126).**
   - 저장소 `RecentProjects`: 읽기·추가·빼기를 맡는다. 원자적 쓰기, 형식 `{ "version": 1, "projects": [{ "path", "openedUtc" }] }`, 모르는 키는 Warning과 함께 버린다.
   - 열기에 성공한 프로젝트(셸 첫 프레임 뒤)를 맨 앞에 넣는다.
   - 패널 행은 이름·경로·마지막 연 때를 보인다. 두 번 누르기 = 열기다.
   - 다시 띄우기는 분리 실행 `LaunchDetachedProcess`(ST7d1)로 자기 실행 파일을 `<기술자 경로>`와 표시용이 아닌 원래 옵션(`--d3d12` 등 그래픽 선택)으로 띄운다. 그 뒤 셸 닫기 요청(저장 묻기 포함 — 19장)으로 간다. 저장을 취소하면 띄운 프로세스가 없게 순서를 묻기 → 띄우기 → 닫기로 둔다.
   - 착수 확인(개정 12) — 세 커밋으로 나눈다.
     - **ST7c1 저장소.** `RecentProjects`(EditorFramework 비공개 `Projects/`, 순수 데이터 — UI 없음)다.
       - 항목은 `{path, openedUtc}`이다. path는 절대 기술자 경로, 구분자 '/'다. openedUtc는 `DateTime`이고 파일에는 ISO 8601 UTC 문자열로 쓴다.
       - `Load(filePath)`: 파일이 없으면 빈 목록으로 성공한다. JSON 오류·`version`이 1이 아님·`projects`가 배열이 아님은 Warning과 함께 원본을 `RecentProjects.rejected.json`으로 남기고 빈 목록으로 시작한다(배치 파일과 같은 규칙 — 20장). 모르는 키는 Warning 한 줄과 함께 버린다. 항목 하나가 틀리면(경로가 빔·상대·시각 형식) 그 항목만 Warning과 함께 버린다. 상한을 넘는 항목은 뒤를 버린다(Warning).
       - `Add(path, openedUtc)`: 같은 경로가 있으면 빼고 맨 앞에 넣는다. 상한 `MaxRecentProjects = 20`을 넘으면 맨 뒤를 버린다. 경로 비교는 byte 비교다(Windows 드라이브 문자만 대소문자 무시 — `Path::IsUnder`와 같은 규칙).
       - `Remove(path)`: 있으면 빼고 참이다.
       - `Save()`: 원자적 쓰기(`WriteFileAtomically`)다. 들여 쓴 JSON이다.
       - 없는 경로(파일 없음)는 저장소가 판단하지 않는다. 화면이 그릴 때 본다(흐리게, 열기 꺼짐).
       - 파일 위치는 `<UserData>/RocksStrata/RecentProjects.json`이다. 사람 없는 실행(self-test·snapshot)은 사용자 파일을 읽지도 쓰지도 않는다(STD36과 같다). self-test는 자기 임시 파일로 저장소를 시험한다.
     - **ST7c2 다시 띄우기.** `ShellProjectSwitch`(셸 비공개)다.
       - `EditorShellArgs`는 늘 `executablePath`·`launchArguments`(Launch `ProcessCommandLine` 그대로)와 `projectName`을 싣는다. `ShellProjectRebuild`의 실행 파일·인자 칸은 이리로 옮긴다(하위 호환 없음).
       - 인자 짓기는 순수 함수 `BuildProjectSwitchArguments`다. `--`로 시작하는 원래 인자를 순서대로 두고 기술자 경로 하나를 끝에 더한다. 원래 위치 인자(지금 프로젝트)는 뺀다. Launch는 `--`로 시작하지 않는 인자를 프로젝트로 읽기 때문이다(옵션 값은 `--키=값` 한 칸이다).
       - `SwitchTo(path)`의 순서는 다음과 같다.
         - 기술자 파일이 없으면 Warning과 알림만 남긴다.
         - 지금 프로젝트와 같으면 Info만 남긴다.
         - 그 밖에는 레벨 저장 물음(`ShellLevels::ConfirmSwitch` — 묻고 고르면 나가기 확인을 세운다)을 거친다. 이어서 분리 실행하고, 성공하면 셸 닫기를 요청한다(열린 모달을 먼저 닫는다 — ST7d3과 같은 도움 함수).
         - 분리 실행이 실패하면 Error와 알림을 남기고 셸은 그대로다.
       - 최근 목록 넣기: 프로젝트 모듈이 붙었거나(`Attached`) 모듈 없는 프로젝트가 열리면 셸 첫 프레임 뒤 맨 앞에 넣고 저장한다. 실패는 Warning이다. 모듈 적재가 실패한 실행은 넣지 않는다. 다시 빌드 뒤 다시 띄운 실행이 넣는다.
     - **ST7c3 패널·메뉴.**
       - `Projects` 패널(id `Projects`)이다. 위는 최근 목록(ListView)이다. 행은 이름(기술자 이름), 경로, 마지막 연 때(지역 시각을 UI 언어 표기로 쓴 날짜와 시각)다. 없는 경로의 행은 흐리다.
       - 아래 단추는 Open(고른 행이 있고 경로가 있을 때), Browse...(`.rocksproject` 파일 대화상자), Remove from List(고른 행이 있을 때)다.
       - 두 번 누르기와 Enter는 Open과 같다. 처음 고른 행은 첫 행이다(키보드만으로 열 수 있다).
       - 지금 연 프로젝트의 행은 "(open)" 표지가 붙고 Open이 꺼진다.
       - 엔진 전용 시작(프로젝트 인자 없음, 사람 실행)은 패널을 연다.
       - File 메뉴: "Open Project..."(Browse와 같음)와 하위 메뉴 "Recent Projects"를 더한다. 하위 메뉴는 동적 묶음이다. 항목은 최근 순 전부이고, 없는 경로·지금 프로젝트는 꺼진다. 목록이 비면 하위 메뉴를 보이지 않는다(UE와 같음, 2027-01-03).
       - self-test: 임시 파일 저장소에 항목 셋(self-test 프로젝트, 없는 경로, 다른 있는 경로)을 넣고 패널 본체를 짓는다. 행 수, 흐린 행, 단추 켜짐, 메뉴 항목 켜짐을 본다. 패널 캡처는 `ProjectsPanel.ppm`이다. 다시 띄우기 자체는 시험하지 않는다(인자 짓기는 단위 시험, 실행은 완료 확인).
       - EditorFramework 비공개 의존에 `DesktopDialogs`를 더한다.
   - 구현 확인(개정 13) — 착수 확인과 달라진 점이다.
     - `RecentProjects::Load`는 파일이 아니라 폴더를 받는다(파일 이름은 저장소가 정한다). 기술자 이름은 `RecentProjects::NameOf`(마지막 '/' 뒤, `.rocksproject` 뺌) 하나로 패널·메뉴가 같이 쓴다.
     - 저장 물음은 `ShellLevels::ConfirmDiscard`(공개로 돌림)를 그대로 쓰고, 고른 뒤 `ConfirmExit`로 나가기 확인을 세운다. 따로 `ConfirmSwitch`를 두지 않았다.
     - 마지막 연 때는 지역 시각을 UI 언어 표기로 쓴 날짜와 시각이다(셸 공용 표기 `MakeShellTimeText` — 문구 `Shell.TimeFormat`, `DateTime::TryToLocal`이라 그 시각의 DST 포함). 변환이 실패하면 UTC 값에 " UTC"를 붙여 보인다(Warning — 조용히 바꾸지 않는다, Localization 5.7절).
     - 엔진 전용 시작 판정은 "사람 실행이고 프로젝트 폴더가 비었음"이다. 저장 배치가 패널을 이미 열었으면 그대로 둔다. 최근 목록에 넣은 뒤 열린 패널을 다시 묶어 "(open)"과 시각이 바로 보인다.
     - 패널은 기본 배치에 없다. Window 메뉴로 열고, 열린 채 닫으면 배치 저장이 다음 실행에도 연다.
     - 실패 알림 글은 넷이다: 기술자 없음, 다시 띄우기 실패, 다시 띄우기 꺼짐(실행 파일 경로 없음 — self-test·시험), 파일 대화상자 실패.
     - self-test는 최근 목록을 self-test 프로젝트 안 `Recent` 폴더로 읽는다(실행마다 지워진다). 항목은 둘이다(self-test 기술자, 없는 기술자 — 셋째 경로는 같은 경우라 뺐다). 메뉴는 File 맨 앞 묶음의 자리(Open Project...·Recent Projects 하위 메뉴)와 하위 메뉴의 동적 채우기 자리를 `MenuRegistry::Outline`으로 본다(동적 항목의 켜짐은 채우기에 위젯 builder가 필요해 완료 확인이 본다). Remove from List가 저장 파일에 남는지와 빈 목록 안내도 본다.
   - 완료 확인 방법(ST7c): SDK Strata로 EdGame을 한 번 연 뒤 인자 없이 SDK Strata를 띄운다. Projects 패널에 EdGame이 첫 행으로 보인다. Enter를 누르면 옛 프로세스는 0으로 끝나고 새 프로세스가 EdGame 게임 모듈을 싣는다.
     - 결과(개정 13): 통과했다. 인자 없는 실행이 Projects 패널을 열고 EdGame을 첫 행(고른 상태, Open 켬)으로 보였다. Enter로 "Restarted Rocks Strata with the project …" 뒤 옛 프로세스가 0으로 끝났다. 새 프로세스는 `RocksStrata-EdGame.dll`·`RocksStrata-WaterRuntime.dll`을 싣고 상태 "Ready", 행은 "EdGame (open)"에 Open이 꺼졌다.
   - **ST7c4 별도 창(개정 17 — 사용자 요청).** ST7c3의 독 탭 패널을 UE식 별도 창으로 바꾼다.
     - 확인한 UE 사실(`Editor/MainFrame/Private/Frame/MainFrameActions.cpp` 416–447·835–857행, `GameProjectGeneration/Private/SProjectDialog.cpp` 677–701행):
       - File › Open Project는 `FMainFrameActionCallbacks::NewProject(true, false)`다. 열린 창이 있으면 `ShowWindow`·`BringToFront`·`FlashWindow`만 하고 돌아간다.
       - 없으면 `CreateProjectBrowserWindow`(제목 "Open Project", 사용자 크기 조절, 최소화·최대화 없음, 최소 900×640)에 `SProjectDialog`를 담아 주 창의 native child로 더한다(`AddWindowAsNativeChild`). 모달이 아니다.
       - 열기 모드 단추는 Browse..., Open, Cancel이다.
     - `ProjectsWindow`(셸 비공개 `Shell/`, `UiWindowSetListener`):
       - `Open()`: 창이 없으면 OS 창을 만들어 `UiWindowSet::Add`로 더한다. owner는 주 창, owner 가운데, 직접 그린 테두리(지원하지 않는 플랫폼은 OS 테두리), 크기 조절 가능, 최소화·최대화 없음이다. 크기는 `ProjectsWindowWidth`×`ProjectsWindowHeight`(720×480 논리 픽셀 — 목록 하나라 UE 최소보다 작다)다. 창이 있으면 `ShowAndActivate`와 깜박임(UntilActivated)이다.
       - 내용 `ProjectsView`는 열 때마다 새로 짓는다(첫 Refresh 포함).
       - 닫기: OS 닫기, Cancel, Escape다. Cancel·Escape는 표지를 세우고, 다음 Step의 `ShouldCloseWindow`가 참을 돌려 집합이 뺀다. `OnWindowRemoved`가 창·내용을 놓는다. 셸 끝(Run 끝)에 남은 창은 집합이 닫는다.
     - 단추 줄은 [Remove from List] … [Browse...] [Open] [Cancel]이다. Remove from List는 UE에 없는 Rocks 단추(없는 경로 정리)라 왼쪽 끝에 둔다. Enter·두 번 누르기는 Open이다.
     - File › "Open Project..."는 창을 연다. 늘 켜져 있다(창 안의 Open·Browse...가 다시 띄우기 가능 여부를 따른다).
     - 엔진 전용 사람 실행은 주 창을 보인 뒤(시작 화면 뒤) 창을 연다. 최근 목록에 넣은 뒤 열린 창은 Refresh한다.
     - `Projects` 패널 등록(`ShellProjectsPanel`)과 패널 id를 지운다(Window 메뉴에서 빠진다). 저장 배치에 남은 `Projects` 탭은 등록되지 않은 패널로 처리된다(독 배치 규칙 — 하위 호환 없음).
     - self-test(self-test 프로젝트에서만): 창을 열면 창 수가 하나 늘고 모달이 아니다. 두 번째 Open은 창을 늘리지 않는다. 행·단추 규칙은 ST7c3과 같다. 캡처는 `ProjectsWindow.ppm`(`ProjectsPanel.ppm` 대체)이다. Cancel 뒤 다음 프레임에 창이 빠진다.
     - 구현 확인(개정 18):
       - 창 집합이 메뉴보다 늦게 만들어지므로 `ProjectsWindow`는 집합과 주 창을 `Attach(windows, primary)`로 받고 셸이 집합보다 먼저 `Detach`한다(scope exit — 복구 창과 같은 결).
       - 직접 그린 제목 막대가 창의 최소화·최대화 허용을 몰라 단추가 켜져 있었다. `platform::Window::IsMinimizable`·`IsMaximizable`(WindowDesc 값, Win64·Mac — 허용하지 않으면 `Minimize`·`ToggleMaximize`가 아무것도 하지 않고 Win64 최대화 단추 판정도 끈다)을 더하고, 창 집합 제목 막대가 이를 따라 단추를 끈다(UE `SWindowTitleBar` `IsEnabled(HasMinimizeBox)` — 숨기지 않고 끈다).
       - self-test는 Escape를 창 Application의 키 경로로 보내 목록 초점에서 `ProjectsView`까지 올라가 닫히는지 본다. 캡처를 직접 확인했다(제목 "Open Project", 행 둘, 단추 줄, 최소화·최대화 꺼짐).
       - 실제 엔진 전용 실행: 창이 열리고("The Open Project window is open with 1 recent projects") 목록에서 연 프로젝트로 다시 띄웠다("Restarted Rocks Strata with the project …").
       - 저장 배치에 `Projects` 탭이 있던 사용자 배치는 독 배치 복원이 NotFound로 통째로 거부해 기본 배치로 돌아갔다(원본은 `.rejected.json`). UE `FTabManager`는 등록되지 않은 탭만 빼고 나머지 배치를 살린다 — 독 영역이 모르는 탭만 빼고 복원하도록 고쳤다(UiToolkit 6.2절 DK1 — UI 작업, 20장 개정 3). 탭이 모두 모를 때만 거부한다.
9. **콘텐츠·설정(ST7e).**
   - `ProjectLayout::Initialize(projectRoot, engineRoot)`(22장)는 이미 프로젝트 마운트를 한다. ST7e는 세 가지를 확인하고 시험한다.
     - 게임 모듈 타입이 에셋 색인보다 먼저 등록된다(모듈 단계 — 게임 모듈 기본 `Default`, 셸 `PostEngineInit`).
     - 프로젝트 설정 층이 읽힌다.
     - 게임 타입 에셋이 열린다.
   - Inspector는 리플렉션 등록부에서 타입을 찾으므로 게임 타입이 따로 일하지 않고 보인다.
   - 착수 확인(개정 14) — 확인한 사실은 셋이다.
     - Strata에는 설정 문맥이 없다. `HostSettings`를 만드는 곳은 Commandlet·Sandbox·AudioBench뿐이고 Launch는 만들지 않는다(엔진 호스트 본문이 만든다). 그래서 30.4절 6 "HostSettings는 `Project()`로 설정 층을 읽는다"가 잇는 곳 없이 남아 있었다(개정 6).
     - 템플릿 게임 타입 `GameObject`는 `Object` 직속이라 레벨에 놓이지 않는다. Inspector는 레벨 문서의 Actor·Component를 보이므로 게임 타입이 Inspector에 보일 길이 없다. 게임 클래스 하나를 담는 에셋 종류(UE `UDataAsset`)도 아직 없다.
     - self-test에 프로젝트 인자를 주면 콘텐츠를 바꾸는 검사를 건너뛴다(23장 STD58). 게임 모듈은 프로젝트 인자가 있어야 실리므로, 게임 타입 검사는 콘텐츠를 쓰지 않아야 한다.
   - 두 커밋으로 나눈다.
     - **ST7e1 Strata 설정 문맥.** Strata 본문(`Run`)이 `HostSettings`를 만들어 셸보다 오래 살린다(UE 에디터도 프로젝트 `Config`를 읽는다).
       - 옵션: 사람 실행은 `Standard`, 사람 없는 실행(self-test·snapshot)은 `Sealed`다(사용자 층을 읽지 않음 — STD36). `engineDir`은 `FindEngineDirectory`, `projectDir`·`projectName`은 `Project()`(엔진 전용이면 빔 — 엔진 층만), `userDataDir`은 `UserDataDirectory`, `savedDir`은 프로젝트(없으면 엔진)의 `Saved`, `modules`는 `context.Modules()`다.
       - 순서는 1) Initialize → 2) LoadFiles → 4) ApplyCommandLine(Strata 인자 — `--set=`) → 5) CompleteStartup이다. 시작 화면보다 먼저 한다(시작 화면 `ui.splash.*`이 뒤에 읽을 자리).
       - 실패는 `HostSettings`가 기록하고 Strata는 새 종료 코드 `ShellSettingsFailedExitCode`(14)로 끝낸다(조용히 설정 없이 가지 않는다).
       - 셸에 `EditorShellArgs::settings`(`config::ConfigContext*`)로 넘긴다. 지금 셸 안 쓰는 곳은 self-test 하나다.
       - self-test: 셸 self-test 프로젝트(`--self-test`만)는 Strata 본문보다 늦게 만들어지므로 프로젝트 층 확인은 프로젝트 인자 self-test가 한다. 인자 프로젝트에 `Config/Engine.json5`가 있으면 그 파일이 프로젝트 층 출처로 들어갔는지(`ConfigContext::GetSources`) 본다. 셸 self-test는 엔진 층 값 하나(`TracePresets.default`)의 출처가 엔진 층인지 본다.
       - 완료 확인: EdGame `Config/Engine.json5`에 `TracePresets`의 시험 키 하나를 두고 SDK Strata `--self-test <EdGame>`가 그 키의 출처를 Project 층으로 본다(로그 Info 한 줄).
     - **ST7e2 게임 타입 Inspector.** 템플릿 게임 모듈에 Component 타입 `GameHealthComponent`(`ROCKS_CLASS` — `health` Edit 속성 하나, `GameObject` 대체)를 둔다. 게임 모듈은 World에 의존한다(게임 코드는 어차피 World를 쓴다).
       - self-test 인자 `--self-test-type=<도구 이름>`(30.5절)을 셸이 받아 `PanelSelfCheckContext::selfTestType`으로 확장 검사에 넘긴다.
       - Inspector 검사는 그 이름이 있으면 콘텐츠를 쓰지 않는 메모리 장면에서 본다. 프로세스 형식 등록부에서 `AcquireByToolName`으로 타입을 찾고(못 찾으면 검사 실패 — 게임 모듈 형식이 에셋 세션보다 먼저 등록됐는지가 여기서 드러난다), 메모리 World에 Actor 하나와 그 타입 Component를 더해 Inspector 보기에 놓은 뒤 그 타입의 Edit 속성 행이 하나 이상인지 본다.
       - 같은 장면을 레벨 직렬화로 메모리 안에서 쓰고 다시 읽어 게임 타입 Component가 값과 함께 돌아오는지 본다(게임 타입 에셋 열기 — 파일은 쓰지 않는다). 직렬화 API가 메모리 왕복을 주지 않으면 이 항목은 구현 확인에 적고 완료 확인에서 레벨을 저장·다시 여는 것으로 본다.
       - 프로젝트 설정 층·게임 타입 확인은 EdGame을 템플릿과 같게 고친 뒤 SDK Strata `--self-test <EdGame> --self-test-type=GameHealthComponent`로 끝낸다.
   - 구현 확인(개정 15) — 착수 확인과 달라진 점이다.
     - 설정 부트 실패의 종료 코드는 셸 공유 코드(12·13)가 아니라 호스트 코드 `SettingsFailed`(26)다. 셸에 닿기 전 실패이므로 다른 호스트 실패(20–25)와 같은 자리다.
     - 템플릿은 바꾸지 않는다. SDK Game 변형(`Engine` 타깃 — `ObjectSerialization`·`Localization`·`CoreTypeBindings`·`Launch`와 그 폐포)에 World가 없어, 게임 모듈이 World에 의존하면 Game 타깃이 "depends on unknown module 'World'"로 멈춘다(EdGame으로 확인). World는 SDK Editor 변형에만 있다. 템플릿 Component는 SDK Game 변형이 World를 실을 때 더한다(30.7절 후속).
     - 그래서 게임 타입 검사는 어떤 Component 타입에도 돈다. 완료 확인은 EdGame 게임 모듈에 `GameHealthComponent`(World 의존)를 더해 Editor 타깃만 빌드했다.
     - 레벨 세션에 타입 Registry 접근 `EditorLevelSession::Types()`를 더했다. Inspector는 그 Registry로 메모리 World를 만들고(자기 이름 pool), Inspector 보기를 잠시 그 문서에 놓았다가 `ForgetDocument` 뒤 레벨 선택으로 되돌린다.
     - 필드 행은 그 타입이 선언한 필드만 센다(스키마 필드는 상속 필드를 펼쳐 싣는다 — base 스키마에 같은 필드 ID가 있으면 뺀다). 레벨 본문 왕복은 Actor 하나와 Component 수가 같은지로 본다(모르는 타입이면 해석이 실패한다).
     - 확장 검사 문맥 복사(`ShellExtensions::RunSelfChecks`)도 `selfTestType`을 넘긴다. 셸 self-test는 타입 세션에 그 타입이 있는지도 본다.
     - 프로젝트 인자 self-test는 Projects 검사(ST7c3)를 건너뛴다. 그 검사는 self-test 프로젝트 폴더에 최근 목록을 쓰는데, 인자로 준 프로젝트면 그 폴더가 없다(STD58과 같은 규칙).
   - 완료 확인 결과(개정 15): 통과했다.
     - SDK Strata `--self-test <EdGame> --self-test-type=GameHealthComponent`가 0으로 끝났다. 설정은 sealed로 시작했고 `TracePresets.default`의 출처는 EdGame `Config/Engine.json5`(프로젝트 층)였다. Inspector는 `GameHealthComponent/Game/health` 행을 보였고 레벨 본문 왕복이 통과했다.
     - 개발 빌드 self-test에서 `--self-test-type=NoSuchType`은 타입 세션·Inspector 두 검사가 실패해 종료 코드 9였다(음성).
     - 인자 없는 사람 실행은 standard로 시작했다.

### 30.5 시험

- 빌드(C#, `Rocks.Build.Tests`·`IntegrationTests`):
  - Editor 변형 SDK 조립(파일 목록·manifest·`variants`, `--variants` 파싱·플랫폼 거부)
  - 게임 Editor 타깃 planning(Editor 변형 없음 오류, `LinkType` 고정, 공유 환경 위반 표, Editor 타깃 둘 오류)
  - 프로젝트 manifest(`root`·`targetPlugins`·`order` 시작값, 실행 파일 manifest에 새 키 거부)
  - 확장 빌드의 플러그인 모듈(ST7a3): 플러그인 binaries 폴더 링크, 플러그인 manifest(바탕 머리·이어지는 order·`targetPlugins` 없음), 프로젝트 manifest `plugins`의 `Engine`·`Project` 항목 이름 순서, `EnginePlugins` 입력 검사(중복·빌드 플러그인과 겹침·경로 모양)
  - 게임 Editor planning의 엔진 플러그인(ST7a3): 기본 활성 엔진 플러그인이 엔진 항목이 됨, SDK에 없는 엔진 플러그인을 켜면 오류, 끈 엔진 플러그인 모듈 사용 오류
  - 템플릿 복사(`new-project`가 모듈 둘·타깃 둘 이름을 바꿈)
  - 통합 시험 하나: Development SDK(Editor 변형) export → 템플릿 프로젝트 생성 → Editor 타깃 빌드 → SDK Strata `--self-test <프로젝트>` 통과. Windows 먼저, macOS는 CI 행렬에 같은 행.
- 로더(`ModuleLoaderTests`, manifest 파일 fixture):
  - 붙이기 양성
  - 음성: 시작 뒤 붙이기, 다른 스레드, `buildId` 불일치, 이름 겹침, 앞 행이 아닌 의존, `root` 경로 모양
  - `root`(ST7a3): `Engine` 항목이 실행 파일 manifest에 없거나 경로가 다름, `root` 값이 틀림·없음, 실행 파일 manifest 항목의 `root`, `Project` 플러그인 manifest의 머리 불일치·호스트 행·order 범위, 양성(엔진 항목은 행을 더하지 않고 프로젝트 플러그인 행은 그 폴더에서 연다)
  - 되돌리기: 붙이기 중 라이브러리 실패 뒤 표·열린 라이브러리가 붙이기 전과 같음
  - 설정 등록이 붙인 행까지 돈다
- `Projects`(C++):
  - 기술자 읽기 양성(모든 키)·음성(키·값·식별자·버전·조건·`targetPlatforms` 밖·의존 조건 키·폴더 이름)
  - 카탈로그(중첩 안 찾기·건너뛰는 폴더·이름 겹침·출처)
  - 활성 조건 fixture 표 공유(C#과 같은 기대 집합·오류 문구 일부)
  - 대조 문구(양쪽 이름)
- 로더: 검사 고리 거부가 `Incompatible`·`"Plugins"`이고 표가 그대로, check에 넘긴 목록, `ManifestPluginName`
- 완료 확인(EdGame): 기술자에서 Water를 끄고 다시 빌드하지 않으면 SDK Strata `--self-test`가 코드 13과 "only in the build: Water"다. 되돌리면 통과다.
- 셸(EditorTests):
  - `RecentProjects` 읽기·쓰기·상한·없는 경로 표시·모르는 키 Warning
  - Open Project 창 행·열기 명령이 띄울 명령줄(실제 띄우기는 가짜 launcher)
  - 다시 빌드 창 목록 줄임(20/15 규칙)과 단추 켜짐
  - `ProjectRebuild` 출력 줄 전달·실패 코드(가짜 프로세스)
- self-test:
  - 엔진 전용: Open Project 창(별도 창·하나만·행·캡처 — 개정 17)
  - 프로젝트 인자: 게임 타입 하나를 Inspector 대상으로 골라 행이 생김(게임 타입 이름을 셸이 모르므로 `--self-test-type=<이름>` 인자로 준다)
  - 실패 경로는 unattended 종료 코드 13(통합 시험에서 manifest를 지운 프로젝트로)

### 30.6 선행·다른 문서

- [빌드 타깃](../BuildTargets/06-Stages.ko.md) BS5 → BS5b(06장 6.2절)를 ST7a1–ST7a3으로 나눈다. 바꿀 곳:
  - BD5: 변형 옵션 `--variants`
  - 3.8절: 프로젝트 manifest 출력 위치·이름
  - 3.6절: C++ 해석과 fixture 공유
- [모듈 로더](../ModuleLoader/06-Stages.ko.md) ML5b를 ST7b1·ST7b2로 나눈다. 바꿀 곳:
  - 3.4절 API: `TryAttachManifest`
  - 3.5·3.15절: 프로젝트 manifest의 `root`·`targetPlugins`
  - MD19: 해석 입력 순서
- [실행 진입점](../CrashHandlingAndLaunch.ko.md): 앱 기술 `opensProject`와 `ApplicationContext::Project()`
- [설정 시스템](../ConfigSystem.ko.md) 5.4절: 프로젝트 폴더가 Launch에서 올 수 있음
- 22장 STD43: 인자 풀이 위치가 Launch로 옮김
- 위 문서는 각 하위 단계 착수 때 함께 고친다. 이 장은 그 단계의 계약만 정한다.
- 빌드(Rocks.Build)·Core(ModuleLoader·Launch)는 다른 세션도 고치는 곳이다. 착수 때 peer에 범위를 알린다.

### 30.7 한계와 후속

- 실행 중 프로젝트 바꾸기·게임 모듈 다시 불러오기는 없다(STD119, 모듈 로더 ML6·코드 다시 불러오기).
- 새 프로젝트 만들기 UI는 43장 43.4.3절(ST7f3)로 옮겼다.
- Editor 변형은 SDK export 시간을 구성마다 엔진 한 벌만큼 늘린다. CI는 Development 한 구성만 Editor 변형을 싣는다(06장 6.1절).
- 엔진 저장소에서 빌드한 Strata(SDK 아님)는 프로젝트의 게임 모듈을 적재하지 못한다. 프로젝트 manifest의 `buildId`가 SDK 것이기 때문이다. 이 경우 실패 창은 다시 빌드 대신 "SDK의 Strata로 여세요"를 보인다.
- `.rocksproject` 파일 연결(두 번 눌러 Strata로 열기 — `ShellRegistration.cs`)은 ST7c 뒤 후속이다.
- SDK Editor 변형은 Editor 타깃이 켠 엔진 플러그인만 싣는다(UE 설치 엔진은 모두 싣는다). 다른 엔진 플러그인을 쓰려면 Editor 타깃에서 켜고 SDK를 다시 내보낸다. 엔진 플러그인 전부를 싣는 변형은 후속이다.
- 해결됨(2026-12-31): SDK의 Game과 Server 변형도 엔진 플러그인을 싣고 게임 빌드가 켠 것을 링크한다([빌드 타깃](../BuildTargets/03-Design/03.14-SdkEnginePlugins.ko.md) 3.14절).
- SDK Game 변형(`Engine` 타깃)에 World가 없다(개정 15). 그래서 템플릿 게임 모듈은 Component 같은 World 타입을 둘 수 없고, 템플릿 게임 타입(`GameObject`)은 레벨에 놓이지 않아 Inspector에 보이지 않는다. Inspector에 보이는 게임 타입은 지금 Editor 타깃만 빌드하는 프로젝트에서만 된다(EdGame 완료 확인). `Engine` 타깃이 World를 싣게 하고(공개 헤더 검사 포함) 템플릿에 `GameHealthComponent`를 더하는 것이 후속이다(빌드 타깃 BS 후속 — ST7 완료 조건 "게임 모듈의 리플렉션 타입이 Inspector에 보인다"의 템플릿 쪽).
- 실행 파일 manifest가 실은 엔진 플러그인 가운데 프로젝트가 켜지 않은 것은 시작하지 않는다([빌드 타깃](../BuildTargets/03-Design/03.13-PluginExtensionPoints.ko.md) 3.13절). 공유 라이브러리는 열린 채로 둔다.
- SDK Strata는 SDK 안 `Engine/Saved`(엔진 마운트 `AssetTrash`, 엔진 전용 실행의 self-test 캡처)와 `Engine/Intermediate`(엔진 에셋 너겟 캐시·에셋 데이터베이스 잠금)에 쓴다. 프로젝트를 연 실행도 엔진 마운트 몫은 여기다(ST7d 완료 확인에서 확인 — 개정 11). UE 설치 엔진은 `Saved`를 사용자 폴더(`FPaths::EngineUserDir` — `%LOCALAPPDATA%/UnrealEngine/<버전>/Saved`)에 쓰고 `Intermediate`는 엔진 폴더(`FPaths::EngineIntermediateDir`) 그대로다. 설치 SDK 판정과 사용자 저장 폴더는 후속이다(엔진 휴지통이 엔진 콘텐츠와 같은 볼륨이어야 하는 규칙과 함께 정한다).
- 그래서 빌드 도구의 SDK 파일 목록 검사(`InstalledSdk` — manifest `Files`와 실제 파일이 같아야 함)는 실행 중 생기는 두 폴더 `Engine/Saved`·`Engine/Intermediate`를 보지 않는다(개정 11 — 전에는 SDK Strata를 한 번 돌리면 그 SDK로 게임 빌드가 "SDK file inventory changed"로 거부됐다). 두 폴더 밖의 추가·삭제는 지금처럼 거부한다. export는 이 두 폴더를 싣지 않는다.
- 셰이더 도구(DXC 등)는 지금처럼 사용자 third-party 저장소에서 찾는다. SDK를 다른 컴퓨터로 옮기는 배포 묶음은 SDK 배포 단계(ProjectFiles 10장)의 일이다.

### 30.8 단계

| 단계 | 내용 | 완료 기준 |
|---|---|---|
| ST7a1 | SDK Editor 변형 export(STD122): `--variants`·`--editor-target`, `Configurations/<구성>/Editor/`·`Editor/Headers`·엔진 데이터, SDK manifest 구성 항목 `Editor`(모듈 선언·`order` 최대값), 검증, `Rocks.proj` `SdkVariants` | Development SDK에 Editor 변형이 실리고 그 `RocksStrata`가 엔진 전용으로 부트·종료한다 |
| ST7a2 | 게임 Editor 타깃(STD121·STD127): 템플릿 분리, `<게임>Editor.Target.cs`, planning Editor 조합·Modular 고정·공유 환경 검사, 출력 폴더·프로젝트 manifest(`targetPlugins`) | 템플릿 프로젝트의 Editor 타깃이 빌드되어 프로젝트 manifest와 게임 모듈 라이브러리가 생긴다 |
| ST7a3 | 프로젝트 플러그인 Modular: `<Project>/Plugins` 모듈을 플러그인 binaries 폴더로, 프로젝트 manifest `plugins`의 `root` | 플러그인 하나 있는 시험 프로젝트의 manifest가 엔진·프로젝트 플러그인을 가리킨다 |
| ST7b1 | Launch 프로젝트(STD120): `opensProject`, `TryAttachManifest`(되돌리기 포함), `ApplicationContext::Project()`, HostSettings 프로젝트 층, Strata `Main.cpp` 인자 풀이 이동 | SDK Strata가 템플릿 프로젝트를 열어 게임 타입이 등록되고 닫힌다 |
| ST7b2 | `Projects` 모듈(STD123): a 엔진 폴더 찾기 이동, b 기술자 읽기, c 카탈로그·해석·fixture 공유, d 로더 검사 고리·Launch 대조 | 기술자를 고치고 다시 빌드하지 않은 프로젝트가 `Incompatible`(단계 `"Plugins"`)이다 |
| ST7c | 최근 목록·Projects 패널·File 메뉴·다시 띄우기(STD125·STD126) | 엔진 전용 시작에서 최근 프로젝트를 골라 그 프로젝트로 다시 뜬다 |
| ST7c4 | Open Project 별도 창(STD126 개정 17 — 패널 대체) | 엔진 전용 시작에서 창이 뜨고, File › Open Project...가 같은 창을 앞으로 가져온다. self-test 캡처 |
| ST7d | 다시 빌드(STD124): d1 분리 실행 `LaunchDetachedProcess`, d2 `ProjectRebuild`(빌드 CLI `game --sdk --target <프로젝트>Editor`), d3 창·다시 띄우기·`expectedModules` | manifest를 지운 프로젝트에서 다시 빌드 → 다시 띄우기로 열린다. self-test는 코드 13 |
| ST7e | 콘텐츠·설정 확인과 self-test 게임 타입(30.4절 9) | 09장 ST7 완료 기준 셋 |

순서는 ST7a1 → ST7a2 → ST7b1 → ST7a3 → ST7b2 → ST7d → ST7c → ST7e다. ST7b1은 플러그인 없는 프로젝트로 먼저 닫는다. ST7d가 ST7c보다 앞선다. 열지 못한 프로젝트의 안내가 선택 화면보다 먼저 필요하기 때문이다(자동 시험의 실패 경로).

### 30.9 개정 이력

| 개정 | 날짜 | 내용 |
|---|---|---|
| 1 | 2026-12-11 | 첫 설계. UE 프로젝트 전환·모듈 호환 검사·플러그인 입력 순서와 Rocks Launch·로더·SDK·템플릿 현황을 확인하고 STD119–STD127, 단계 ST7a1–ST7e를 정했다 |
| 2 | 2026-12-11 | ST7a1 착수 확인을 반영했다. CLI `--variants` 기본은 Game이고 `Rocks.proj`가 Game+Editor다(통합 시험 비용). Editor 타깃은 `--editor-target`으로 받아 보통 빌드(선행 ShaderCompileWorker 포함)로 만든다. 배치는 빌드 출력 모양(`bin`·`lib`·`Plugins`·`Metadata`)이고, Editor 헤더는 `Editor/Headers` 한 벌, 엔진 데이터는 SDK 뿌리 `Engine/`이다. 엔진 플러그인은 Editor 타깃이 켠 것만 싣는다 |
| 3 | 2026-12-11 | ST7a1 구현 확인을 반영했다. 엔진 SDK 타깃은 enabledByDefault 엔진 플러그인을 켜지 않는다(빌드 타깃 개정 42). SDK가 나르는 모듈 규칙에서 원시 compile 인자는 받는다. 실행 중 자료(`RuntimeDependencies`)와 Editor 모듈 라이선스를 나른다. Editor 변형은 Debug·Development만이다. ST7a2 Modular 확장 빌드 세부(`PrebuiltShared`·`ModularBase`, 호스트 이름은 `TargetName`)와 공유 환경 검사 결과를 적었다. 한계에 SDK 엔진 전용 실행의 저장 폴더를 더했다 |
| 4 | 2026-12-11 | ST7a2b 착수 확인을 반영했다. 게임 빌드·IDE 빌드·clean은 규칙을 읽기 전에 타깃 이름으로 출력 폴더를 정하므로, Editor 출력만 타깃 이름과 무관하게 두지 않는다. STD121을 고쳐 Editor 타깃 이름을 `<프로젝트>Editor`(UE 관례)로 정하고 출력은 보통 규칙을 따른다. 빌드 CLI `--editor`는 필요 없어 뺐다(다시 빌드는 `--target <프로젝트>Editor`). IDE 계획의 구성 거르기를 적었다. 템플릿 실행 파일 이름이 실행 모듈 이름(`…Launch`)으로 바뀌지 않게 `ExecutableName`을 더했다(STD127). 확장 빌드의 실행 모듈·플러그인 모듈 거부는 대상에서 닿는 모듈만 본다 |
| 5 | 2026-12-11 | ST7a2 완료와 ST7b1 착수 확인을 반영했다. 템플릿 Editor 빌드는 에디터 표기 검사(RMC3401)를 받으므로 템플릿 필드에 `Edit`을 둔다. `Projects` 모듈을 ST7b1에서 만들고 `ResolveProjectArgument`·`FindProjectFrom`을 HostConfig에서 옮긴다(Launch 부트 폐포를 가볍게). 붙이기의 `order`·호스트 행·`targetPlugins`·빈 `plugins` 규칙과 report 코드 `InvalidState`·`NotSupported`, Launch 단계 `Launch.Project`·`projectOpenFailureExitCode`·manifest 경로·실패 처리(unattended 13), 인자 둘 이상의 코드 12 통합을 적었다 |
| 6 | 2026-12-11 | ST7b1 구현 확인을 반영했다. 붙이기 해석은 `ParseModuleManifests`에 기존 표(base)를 주는 같은 경로다(머리 값·최대 `order`를 기존 표가 기억한다). 로더는 합친 표(기존 행 + 붙인 행)로 기록을 다시 만들고 `AttachedModuleCount()`로 붙인 행 수를 알린다. 붙이기는 한 번이고 단계를 돈 뒤·Load 중·엔진 묶음 사용 중도 `InvalidState`다. `ProjectDescriptor`는 모듈 기본 할당자를 쓰고(공개 인자 없음) 실패 이유를 `ErrorText()`로 준다(모양 위반은 `CorruptData`, 1 MiB 넘음은 `CapacityExceeded`, 이름 중복은 대소문자 무시 — C#과 같다). `ProjectInfo`에 `manifestPath`·`attachedModules`를 더했다. 종료 코드 13은 EditorShellApi `ShellProjectModulesIncompatibleExitCode`다. Strata는 `HostSettings`를 만들지 않으므로 "HostSettings 프로젝트 층"은 Strata가 설정 문맥을 가질 때 `Project()`로 잇는다(지금은 잇는 곳이 없다) |
| 7 | 2026-12-11 | ST7a3 착수 확인을 반영했다. 게임 빌드는 SDK 엔진 플러그인 기술자를 보지 않았고 SDK manifest에 엔진 플러그인 목록이 없었다. Editor 변형 항목에 `Plugins`를 싣고(SDK `ManifestVersion` 17), Editor 타깃 planning이 SDK `Engine/Plugins` 기술자를 미리 빌드한 플러그인으로 함께 풀어 엔진 항목을 정한다. 확장 빌드는 프로젝트 플러그인 모듈을 받아 플러그인 binaries 폴더와 플러그인 manifest로 내고, `ModularBase.EnginePlugins`를 더한다. 프로젝트 manifest `plugins` 항목은 `{ name, manifest, root }`이고, 붙이기는 `Engine` 항목을 실행 파일 manifest 목록과 대조만 하고 `Project` 항목의 플러그인 manifest를 읽는다. Game 타깃은 엔진 플러그인을 보지 않는다(한계) |
| 8 | 2026-12-11 | ST7b2 착수 확인을 반영했다. Launch는 HostConfig에 의존하지 않으므로 엔진 폴더 찾기를 Projects로 옮긴다(ST7b2a). 기술자 값 enum·모든 키 읽기·식별자 규칙 정렬(ST7b2b), 카탈로그·`EnabledPluginSet`·모듈 있는 플러그인 집합·대조 문구·저장소 안 fixture 폴더(ST7b2c), 로더 검사 고리 `ProjectManifestPluginCheck`·실행 파일 manifest 플러그인 이름·Launch 흐름(`NoCodeModules`의 엔진 플러그인 대조 포함, ST7b2d)을 정했다. 게임 Editor planning이 조건을 버리고 `targetPlugins`를 싣던 것을 평가값으로 고친다 |
| 9 | 2026-12-11 | ST7b2 구현 확인을 반영했다. Monolithic·내장 진입은 실행 파일 manifest가 없어 모듈 없는 프로젝트의 엔진 플러그인을 대조하지 않고 Info 한 줄을 남긴다. 로더 검사 고리 시험 방법과 EdGame 완료 확인을 적었다 |
| 10 | 2026-12-11 | ST7d 착수 확인을 반영했다. `platform::Process`는 자식을 부모 수명에 묶으므로 다시 띄우기에 분리 실행 `LaunchDetachedProcess`를 더한다(ST7d1). `ProjectRebuild`는 `--sdk`로 지금 SDK를 지정하고 셸 Tick에서 기다리지 않고 출력을 줄로 나눈다(ST7d2). 창 목록은 Launch가 푼 `expectedModules`(UE 20/15 규칙), 보기 모델은 순수 계산으로 시험한다. Quit은 13, 단계 `"Plugins"` 문구에는 다시 빌드 안내를 겹쳐 붙이지 않는다(ST7d3) |
| 11 | 2026-12-11 | ST7d 구현 확인과 완료 확인을 반영했다. Launch는 켠 플러그인을 늘 풀어 창 목록을 만들고, 단계 이름은 `ProjectManifestPluginsStage` 하나다. 창은 스크롤 없는 `CustomDialog`이고, 셸을 닫기 전에 창을 먼저 닫는다(모달 중 닫기 요청이 지워져 옛 Strata가 남던 문제). SDK Strata가 SDK 안 `Engine/Saved`·`Engine/Intermediate`에 쓰므로 SDK 파일 목록 검사는 두 폴더를 보지 않는다(UE 비교와 사용자 폴더 이동은 후속). 완료 확인 통과 |
| 12 | 2026-12-11 | ST7c 착수 확인을 반영했다. ST7c1 저장소(형식 오류는 rejected 사본과 빈 목록, 항목 단위 거부, 사람 없는 실행은 사용자 파일을 쓰지 않음), ST7c2 다시 띄우기(`EditorShellArgs`가 실행 파일·인자를 늘 싣고, 인자 짓기는 `--` 옵션 + 기술자 경로, 묻기 → 분리 실행 → 닫기), ST7c3 패널·File 메뉴(Enter로 열기, 지금 프로젝트 표지)로 나눈다 |
| 13 | 2026-12-11 | ST7c 구현 확인과 완료 확인을 반영했다. `Load`는 폴더를 받고 기술자 이름은 `NameOf` 하나로 쓴다. 저장 물음은 `ConfirmDiscard`·`ConfirmExit`를 쓴다. 마지막 연 때는 지역 시각 API가 없어 UTC로 보인다. 엔진 전용 사람 실행이 패널을 열고, 최근 목록에 넣은 뒤 열린 패널을 다시 묶는다. self-test는 항목 둘과 메뉴 자리(`Outline`)를 본다. 완료 확인 통과 |
| 14 | 2026-12-11 | ST7e 착수 확인을 반영했다. Strata에 설정 문맥이 없어 본문이 `HostSettings`를 만든다(사람 실행 Standard, 사람 없는 실행 Sealed, 실패는 종료 코드 14 — ST7e1). 템플릿 게임 타입을 Component(`GameHealthComponent`)로 바꾸고, `--self-test-type`으로 Inspector가 메모리 장면에서 게임 타입 행과 레벨 직렬화 왕복을 본다(ST7e2) |
| 15 | 2026-12-11 | ST7e 구현 확인과 완료 확인을 반영했다. 설정 부트 실패는 호스트 코드 26이다. SDK Game 변형에 World가 없어 템플릿 Component는 되돌리고 30.7절 후속으로 옮겼다. 게임 타입 검사는 레벨 세션 Registry(`EditorLevelSession::Types()`)로 메모리 World를 만들고 그 타입이 선언한 필드 행과 레벨 본문 왕복을 본다. 프로젝트 인자 self-test는 Projects 검사를 건너뛴다. 완료 확인 통과(EdGame 프로젝트 층·`GameHealthComponent` 행) |
| 16 | 2026-12-12 | Projects 패널의 마지막 연 때를 지역 시각으로 바꿨다(Core `DateTime::TryToLocal` 새로 — 변환 실패는 UTC 표기와 Warning). |
| 17 | 2026-12-12 | 사용자 결정: 프로젝트 선택을 독 탭 패널에서 UE식 별도 창 "Open Project"로 바꾼다(STD126, ST7c4). UE `NewProject`·`CreateProjectBrowserWindow` 확인 사실, 하나만 열기·앞으로 가져오기, 단추 줄, File 메뉴가 창을 엶, 패널 등록 삭제, self-test 캡처 `ProjectsWindow.ppm` |
| 19 | 2026-12-20 | 43장 홈 창(ST7f1): STD119 인자 없는 사람 실행은 홈 창, STD126 시작 때 여는 문장을 지우고 owner가 홈 창일 수 있음 |
| 18 | 2026-12-12 | ST7c4 구현 확인: `Attach(windows, primary)`·`Detach`, 플랫폼 창 `IsMinimizable`·`IsMaximizable`과 제목 막대 단추 끄기, self-test Escape 경로, 실제 실행 확인, 옛 배치 통째 거부(후속) |
| 20 | 2026-12-31 | 30.7절: 프로젝트가 켜지 않은 엔진 플러그인을 시작하지 않는다(빌드 타깃 3.13절). |
