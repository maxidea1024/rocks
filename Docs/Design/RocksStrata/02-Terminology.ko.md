## 2. 이름과 용어

| Rocks | 뜻 | UE 5.8 대응 |
|---|---|---|
| Rocks Strata | 제품 이름. 화면 표시와 문서에서 쓴다. strata는 지층을 뜻한다. 2026-12-02 사용자 결정으로 Rocks Studio에서 바꿨다 | Unreal Editor |
| `RocksStrata` | 실행 파일·타깃·호스트 모듈 이름 | `UnrealEditor` |
| Editor | 코드 층 이름. 폴더 `Source/Editor`, 모듈 type `Editor`, 타깃 종류 `Editor`, 매크로 `ROCKS_WITH_EDITOR`·`ROCKS_WITH_EDITOR_DATA`, 모듈 이름 접두·접미 | Editor |
| `EditorBackend` | UI 없는 편집 기반: Transaction, 선택, 편집 명령, 문서 | `UnrealEd`의 `UTransactor`·`USelection`·`GEditor` 명령 부분 |
| `EditorFramework` | 셸과 확장점: 주 창, 패널 등록, 메뉴 등록, 에셋 편집기 host, 에디터 스타일 | `MainFrame`·`EditorFramework`·`EditorStyle`·`StatusBar`·`Developer/ToolMenus`·`UnrealEd`의 Toolkits |
| `ToolElements` | 도구 화면용 Element 모음(Developer). Object 모델에 닿지 않는다 | `Developer/ToolWidgets` + `Runtime/AppFramework` + `Runtime/Slate`의 독 |
| 패널 | 독 탭 하나에 들어가는 에디터 화면 단위(Outliner, Inspector 등) | 탭(nomad·panel tab) |
| Inspector | 선택한 객체의 속성 편집 패널 | Details 패널(`SDetailsView`) |
| Outliner | World의 객체 계층 패널 | `SSceneOutliner` |
| Asset Browser | 에셋 탐색 패널 | Content Browser |
| Tryout | 편집 World를 복제해 에디터 안에서 실행 | Play In Editor |
| 에셋 편집기 | 에셋 종류 하나를 여는 전용 화면(머티리얼, Widget, 곡선 등) | Asset Editor Toolkit |

- 제품 이름과 층 이름을 나눈 이유: 빌드 도구·매크로·기존 문서가 이미 Editor를 쓰고(`TargetType.Editor`, `ROCKS_WITH_EDITOR`), 게임·플러그인의 에디터 모듈도 `<이름>Editor`가 가장 읽기 쉽다. Strata는 실행 파일과 화면 표시에만 쓴다(STD2).
- 폴더 이름은 모듈 이름과 같다. 모듈 폴더는 `<계층>/Source/<그룹>/<모듈>`로 계산된다(`SourceModuleRules.cs:137`). 전체 계획 3.2절의 `Backend`·`Framework` 표기는 `EditorBackend`·`EditorFramework`로 읽는다(STD6, 12장).
- 패널·화면 이름은 [UI 갤러리 이름 규칙](../UiToolkit/16-Gallery.ko.md)처럼 Rocks 이름만 화면에 보인다.
