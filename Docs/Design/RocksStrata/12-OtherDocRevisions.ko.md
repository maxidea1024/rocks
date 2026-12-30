## 12. 다른 문서 개정

### 12.1 이미 반영한 것(개정 2, 2026-12-02)

제품 이름을 Rocks Studio에서 Rocks Strata로 바꾸며 저장소 전체를 한 번에 고쳤다(사용자 지시 "한꺼번에 바꾸는 게 좋지").

| 범위 | 내용 |
|---|---|
| 문서 | `Docs/Design`·`Docs/Guides`·`Docs/Implementation`의 에디터 이름 표기(전체 계획, UI 툴킷, 빌드 타깃, 모듈 로더, 시작 화면, Sparks, 커브 에셋, 입력 액션 등). `Docs/Reviews`·`Docs/Releases`의 과거 기록은 그대로 둔다 |
| 코드 | `SplashKind::Studio` → `SplashKind::Strata`, CVar `ui.splash.studio.*` → `ui.splash.strata.*`, `SplashSettingsValues`의 `studioImage`·`studioCopyright` → `strataImage`·`strataCopyright`, 관련 시험, 빌드 도구 시험의 에디터 모듈 예시 이름 |
| 자원 | `Engine/Content/Splash/StudioSplash*.png` → `StrataSplash*.png`, 모의 화면 `strata-mock.png`(제목을 바꿔 다시 생성), `Assets/Branding/Splash`의 생성 스크립트 인자 `strata` |
| 산출물 | `Docs/Guides/RocksIntroduction.ko.pdf`를 고친 HTML에서 다시 생성(45쪽 그대로) |
| 그대로 둔 것 | Visual Studio·Android Studio, UE 자료의 고유 이름(Bend Studio, `TP_PhotoStudioBP`), 게임 회사 예시 "My Studio", 코덱 예시 이름 `studio.rle` |

### 12.2 ST0c에서 반영할 것

사용자 확인(ST0a) 전에는 고치지 않는다. 다른 세션이 맡은 문서는 그 세션에 알리고 그쪽 단계 경계에서 고친다.

| 문서 · 절 | 지금 | 바꿀 내용 | 맡은 쪽 |
|---|---|---|---|
| [UI 툴킷](../UiToolkit/02-LayersAndModules.ko.md) 2장 모듈 표 | `UiFramework` 책임에 "독 배치와 저장", `EditorFramework` 위치 `Engine/Source/Editor/Framework`와 책임(셸·Inspector·EditorViewport·곡선/타임라인까지 한 모듈), 끝 문단 "독·명령·layout 저장은 UiFramework" | `ToolElements` 행 추가(Developer). 독·메뉴 막대·색 선택·차트를 그 행으로. `EditorFramework` 위치를 `Engine/Source/Editor/EditorFramework`로, 책임에서 Inspector·EditorViewport를 빼고 4장 모듈 표를 가리킨다. 끝 문단을 5.2절 근거로 교체 | UI 세션 |
| [UI 툴킷](../UiToolkit/06-EditorFramework.ko.md) 6장 표·모듈 경계 문단 | 독 배치 "UiFramework 소속", "에디터 밖 도구는 UiFramework의 메뉴 구성 Element와 `CommandList`로 메뉴를 만든다" | 독은 `ToolElements` 소속. 메뉴 막대·툴바 빌더는 `ToolElements`, 지점 메뉴는 `UiFramework`. 명령은 감사 결과에 따라 | UI 세션 |
| [UI 툴킷](../UiToolkit/04-Style.ko.md) 4장 | 에디터 스타일 집합이 `UiCore` 기본 등록 | 도구 스타일 집합의 등록은 `ToolElements`. `StyleSet` 형식 확장 장치(SP-UI11)를 후속으로 | UI 세션 |
| [UI 툴킷](../UiToolkit/09-Stages.ko.md) 9장 UT3·UT4, 9.1절 UW4d1·UW4d3 | 독·명령이 UT3(표준 Element), 메뉴·툴바 빌더와 디테일 부품의 모듈 미지정 | UW4d1·UW4d3 산출물의 모듈을 `ToolElements`로 명시. UT4를 이 문서 ST3–ST9로 연결 | UI 세션 |
| [UI 툴킷](../UiToolkit/16-Gallery.ko.md) 16장, [26장](../UiToolkit/26-EditorSamples.ko.md) | 갤러리가 모든 부품을 보인다. Outliner·Content Browser 견본이 갤러리 탭 | Editor 모듈 부품은 Strata 부품 갤러리 패널(STD12). 견본은 ST8·ST9a에서 실제 패널로 옮기고 지운다 | UI 세션 |
| [전체 계획](../EngineImplementationPlan.ko.md) 3.1절 표 | `EditorBackend`·`EditorFramework / HostTools` 행 | `ToolElements` 행 추가, `EditorFramework` 의존에 `ToolElements`, 기능 패널 모듈 행 | 이 문서 세션 |
| 전체 계획 3.2절 배치도 | `Engine/Source/Editor/ Backend Framework Material` | 3.1절 배치도의 모듈 이름으로(`EditorBackend`·`EditorFramework`·`EditorMaterial` 등) | 이 문서 세션 |
| 전체 계획 22.1절 | "셸·독·Inspector·Asset Browser·전문 편집기는 … EditorFramework 모듈에 둔다" | 모듈 배정을 이 문서 4장으로 넘긴다 | 이 문서 세션 |
| [저장소 구성](../../Guides/RepositoryLayout.ko.md) 배치도·새 모듈 추가 | `Editor/ 에디터 모듈` 한 줄 | Editor 그룹 규칙(`Group => "Editor"`, 시작 단계), `RocksStrata.Target.cs`, `Programs/RocksStrata`, `EditorTests`, `Engine/Content/Editor` | 이 문서 세션 |
| [빌드 타깃](../BuildTargets/06-Stages.ko.md) 6장 BS5 | 한 단계 | BS5a·BS5b로 나눔(6.2절), 개정 기록 | 빌드 타깃 맡은 세션 |
| [빌드 타깃](../BuildTargets/03-Design/03.01-TargetTypes.ko.md) 3.1절 끝 문단과 [시작 화면](../SplashScreen/04-Visibility.ko.md) 4장 | `HostKind`에 `Editor`를 더한다 / 더하지 않고 `SplashKind`로 구분한다 | 둘 중 하나로 맞춘다(13장 SO9) | 앱 정보 맡은 세션 |
| [모듈 로더](../ModuleLoader/06-Stages.ko.md) ML5b | "BS4·BS5와 함께" | "BS5b와 함께(Rocks Strata ST7)" | 모듈 로더 맡은 세션 |
| [프로젝트 파일](../ProjectFiles.ko.md) 6.3절 | Editor 구성 "예정" | `RocksStrata` 타깃으로 생기는 `<구성>_Editor` 구성 설명(구현은 이미 있다) | 프로젝트 파일 맡은 세션 |
| [엔진 런타임](../EngineRuntime/README.ko.md) 14장, [에셋 시스템](../AssetSystem/README.ko.md) | 레벨 패키지는 뒤 단계 | Strata 선행으로 올린다: 레벨 패키지(SP-AS2), 객체 안정 ID(SP-WD1), 필드 편집 경로(SP-WD2) | 엔진 런타임·에셋 세션 |
| [노드 그래프](../NodeGraph/11-ModulesAndView/11.1-Modules.ko.md) 11절 | `GraphView` 의존 `EditorFramework`, 도메인 편집기 예 `EditorMaterial` | 변화 없음(STD16이 같은 이름 규칙을 쓴다) | 확인만 |
| [시작 화면](../SplashScreen/15-Stages.ko.md) SP4 | Strata 연결 미착수 | ST3d가 구현 | 확인만 |
| [진행 보고](../ProgressReporting/09-Consumers.ko.md) 9.4절 | Background 작업은 알림 | 상태 표시줄 진행 영역, 실패만 알림(28장 STD100·STD101 — UE 5) | 이 세션이 고침(진행 보고 개정 7) |
