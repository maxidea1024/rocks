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
| 편집 viewport의 디버그 글자 | `DrawDebugString`은 HUD가 그려 게임 화면에만 보인다. 편집 viewport에는 `UDebugDrawService`의 글자만 나온다 | 레벨 viewport가 편집 World의 디버그 글자를 모두 보인다(37.19절 STD377) |
| Show 메뉴의 Navigation | viewport마다 따로 켜는 show flag다 | 셸 설정의 CVar `navigation.draw` 하나라 모든 레벨 viewport가 함께 바뀐다(37.19절 STD378) |
| 홈 화면 웹 구획 | News·Getting Started·Sample Projects·Resources & Community·소셜 링크와 구획 체크 행 | 없다. 오른쪽 아래는 빈 바탕, 오른쪽은 늘 Recent Projects(43장 STD260) | Epic 웹 콘텐츠이고 Rocks에는 웹 보기·사이트가 없다 |
| 홈 타일 그림자·기본 그림 | `ProjectTile.DropShadow` 그림, 기본 그림 `UnrealDefaultThumbnailRounded` 래스터 | 그림자 자리만 비운다. 기본 그림은 `#474747` 칸 가운데 Rocks 로고 SVG 64×64(43.4.1절 6) | 그림자 그림이 없다. 벡터 로고라 크기를 정한다 |
| 홈 타일 정사각형이 아닌 그림 | 칸에 맞춰 늘린다(가로세로 비율이 깨진다) | 가운데 정사각형을 잘라 보인다(43.4.5절 5) | 찌그러진 그림을 보이지 않는다 |
| 홈 타일 없는 경로 | 없는 프로젝트는 나열하지 않는다 | 흐리게 나열하고 열지 않는다(Remove from List로 정리 — STD261) | 최근 목록 규칙(STD125) |
| 홈 타일 툴팁 | 검정 바탕·GroupBorder 두 칸(이름 / Description·Path·Engine·플랫폼 아이콘) | 공용 툴팁 모양(제목 이름, 설명 Description·Path·Engine 줄), 플랫폼 줄 없음(43.4.1절 6) | 모든 툴팁은 한 모양(UI 통일), 기술자에 대상 플랫폼이 없다 |
| Home 탭에서 이미 연 프로젝트 열기 | 에디터를 다시 띄운다 | 다시 띄우지 않고 레벨 탭으로 간다(43.4.4절 3) | 열려 있는 프로젝트로 돌아가려는 조작이다 |
| 새 판 프로젝트 열기 | 메시지 대화상자 | Warning과 실패 알림(43.4.1절 5) | 홈 창 흐름을 막지 않는다 |
| 새 프로젝트 창의 모드 | 열린 창을 앞으로 가져오기만 한다. New Project를 눌러도 Open Project 창이 남는다 | 다른 모드로 열면 창을 닫고 새 모드로 연다(STD388) | 누른 메뉴와 다른 창이 남지 않게 한다 |
| 새 프로젝트의 고를 것 | BLUEPRINT/C++, Target Platform, Quality Preset, Variant | 없음 | 템플릿이 모두 C++ 모듈과 Sparks를 함께 쓰고, 나머지 설정은 Rocks에 없다 |
| 새 프로젝트 만들기 | UI를 막는 진행 창 | 창 안에서 진행 줄을 보이고 취소할 수 있다(STD390) | 처음 빌드는 몇 분이 걸린다 |
| 새 프로젝트를 만든 뒤 IDE | C++ 프로젝트면 Visual Studio를 연다(`OpenCodeIDE`) | 열지 않는다. 솔루션은 프로젝트 폴더에 만들어 둔다 | 에디터가 새 프로젝트로 바뀐 뒤 필요할 때 연다 |
| 새 프로젝트의 기본 위치 | 창을 열 때 `Unreal Projects` 폴더를 만든다 | 프로젝트를 만들 때 생긴다 | 열어 보기만 한 사용자의 문서 폴더를 건드리지 않는다 |
| 새 프로젝트 창이 좁을 때 | 위치 칸이 595로 고정이라 이름 칸이 잘린다 | 위치 칸이 줄어든다 | 잘린 칸은 쓸 수 없다 |
| 만들기 실패 창의 크기 | 글에 맞춘다 | 출력 칸 800×400 고정 | 긴 도구 출력도 스크롤로 읽는다 |

같은 점: `Runtime`·`Developer`·`Editor` 그룹과 폴더가 곧 규칙이라는 점, 타깃 규칙 위치(`Engine/Source/<이름>.Target.cs`), Editor 타깃의 Modular 링크와 공유 빌드 환경, 플러그인·게임의 `<이름>Editor` 모듈, 에디터 전용 콘텐츠·설정 폴더, 에디터 전용 엔진 루프를 두지 않는 점.
