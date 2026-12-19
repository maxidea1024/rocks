## 11. UE와 다른 점

| 항목 | UE 5.8 | Rocks | 이유 |
|---|---|---|---|
| 독·탭 관리 | 런타임 `Runtime/Slate`(`Framework/Docking/TabManager.h`) | Developer `ToolElements` | 출시 게임이 쓰지 않는다. Release 배제를 빌드 규칙으로 보장한다(5.2절) |
| 색 선택기 | 런타임 `Runtime/AppFramework`(`Widgets/Colors/SColorPicker.h`) | Developer `ToolElements` | 같다 |
| 도구용 위젯 | `Developer/ToolWidgets` | Developer `ToolElements` | 같은 자리. Rocks는 독·색·차트까지 한 모듈에 모은다 |
| 메뉴 등록 | `Developer/ToolMenus`(Object 의존) | Editor `EditorFramework`의 `MenuRegistry` | [UI 툴킷](../UiToolkit/06-EditorFramework.ko.md) 6장 결정 그대로 |
| 편집 기반 | `Editor/UnrealEd` 한 모듈에 에디터 엔진·Transaction·viewport client·에디터 안 실행·Toolkits | `EditorBackend`(UI 없음)·`EditorFramework`(셸)·`EditorViewport`·`LevelEditor`로 나눔 | 화면 없는 시험과 commandlet, 순환 의존 방지 |
| 에디터 엔진 객체 | `UEditorEngine`·`UUnrealEdEngine`이 `UEngine`을 상속(`LaunchEngineLoop.cpp:4787-4792`) | 엔진 객체를 상속하지 않는다. 호스트가 엔진을 띄우고 에디터 모듈이 그 위에 선다 | 엔진과 에디터의 수명·책임 분리 |
| 에디터 진입 | `Runtime/Launch`가 `WITH_EDITOR`에서 `EditorInit`·`EditorExit`를 부른다(`Launch.cpp:164-201`) | 호스트 실행 파일 모듈 `Programs/RocksStrata`가 순서를 쥔다. `Launch`는 에디터를 모른다 | 런타임 모듈이 에디터 모듈을 참조하지 않게 한다 |
| Program의 에디터 모듈 | `EditorAndProgram` type은 모든 Program에 들어간다 | `CompileWithEditor`를 켠 Program에만([빌드 타깃](../BuildTargets/03-Design/03.03-ModuleTypes.ko.md) 3.3절) | 기존 결정 |
| 런타임 모듈의 에디터 참조 | `Runtime/Engine`이 `bBuildEditor`일 때 `UnrealEd`·`ToolMenus` include 경로를 참조한다(`Engine.Build.cs:404-411`) | Runtime·Developer 모듈이 Editor 모듈을 참조하면 규칙 로드 오류다 | 층 방향을 예외 없이 지킨다 |
| 갤러리 | `SStarshipGallery`가 `AppFramework`(런타임) 안에 있고 에디터 Debug 메뉴에서 연다 | 별도 프로그램 UiDemo + Strata 안 부품 갤러리 패널 | 게임 조합과 에디터 조합을 각각 확인한다 |
| 배치 저장 | 프로젝트 `Saved/Config/<플랫폼>Editor/EditorLayout.ini`(또는 JSON), 판은 배치 이름에(`LevelEditor_Layout_v1.8`), 바뀔 때마다 저장 요청 | 사용자 폴더 `<UserData>/RocksStrata/Config/Layouts/<이름>.json`(프로젝트 무관), 판은 파일 안, 종료·메뉴 저장, 거부한 원본은 `.rejected.json`으로 남김 | 배치가 사람을 따라가고 옛 판 파일이 쌓이지 않는다(20장 STD32–STD35) |
| Outliner 초점의 viewport 키 | Q·W·E·R·Space는 viewport 목록에만 있어 Outliner에 초점이 있으면 듣지 않는다(F만 레벨 에디터 범위) | F·Q·W·E·R·Space·Ctrl+`를 지금 viewport가 받는다(37.17절 STD276) | 사용자 요청: 더블클릭 포커스 뒤 viewport를 다시 누르지 않고 바로 변환 |

같은 점: `Runtime`·`Developer`·`Editor` 그룹과 폴더가 곧 규칙이라는 점, 타깃 규칙 위치(`Engine/Source/<이름>.Target.cs`), Editor 타깃의 Modular 링크와 공유 빌드 환경, 플러그인·게임의 `<이름>Editor` 모듈, 에디터 전용 콘텐츠·설정 폴더, 에디터 전용 엔진 루프를 두지 않는 점.
