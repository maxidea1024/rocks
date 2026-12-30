## 3. 폴더 구조

### 3.1 배치도

새로 생기는 것은 `+`, 내용이 옮겨 오는 것은 `>`로 표시한다. 괄호는 만드는 단계(9장)다.

```text
rocks/
  Engine/
    Source/
      Engine.Target.cs
+     RocksStrata.Target.cs            Editor 타깃(ST3)
      Runtime/                         출시 게임에 들어가는 모듈
        UiCore/ UiFramework/ ...       도구 부품을 덜어 낸다(ST2)
      Developer/                       도구 모듈(Program·Editor·Release가 아닌 Game)
+       ToolElements/                  도구 화면용 Element(ST2)
>         Public/ToolElements/Docking/ Colors/ Charts/ Menus/ ...
      Editor/                          에디터 모듈(Editor 타깃·CompileWithEditor Program)
+       EditorBackend/                 편집 기반, UI 없음(ST4)
+       EditorFramework/               셸·확장점·에디터 스타일(ST3)
+       Inspector/                     속성 편집(ST6)
+       AssetBrowser/                  에셋 탐색(ST8)
+       LevelEditor/                   Outliner·배치·주 편집 화면(ST9)
+       EditorViewport/                3D viewport·카메라·gizmo·picking(ST9)
+       GraphView/                     노드 그래프 화면(노드 그래프 NG5)
+       Editor<종류>/                  에셋 편집기, 종류마다 하나(ST12). 예: EditorMaterial
    Content/
      Ui/                              런타임 공용 UI 자원(지금 있음)
+     Editor/                          에디터 전용 자원: 아이콘·배치 기본값·견본(ST3)
    Config/
+     Editor*.json                     에디터 설정 기본값(ST5)
    Plugins/<분류>/<플러그인>/Source/
+     <플러그인>Editor/                플러그인의 에디터 모듈(type Editor)
  Programs/
+   RocksStrata/                       Strata 호스트 실행 파일 모듈(ST3)
    UiDemo/                            UI 갤러리(Runtime + ToolElements 부품만)
    FoundationTests/                   + EditorTests 타깃(ST1)
  Templates/Game/Source/
+   <게임>Editor.Target.cs             게임 Editor 타깃(ST7, 빌드 타깃 BS5b)
+   <게임>Editor/                      게임의 에디터 모듈(선택)
  Docs/Design/RocksStrata/             이 문서
```

### 3.2 그룹 규칙

모듈이 어느 그룹에 있는지가 type을 정하고, type이 들어갈 타깃과 의존 방향을 정한다. 규칙 자체는 [빌드 타깃](../BuildTargets/03-Design/03.03-ModuleTypes.ko.md) 3.1·3.3절이 정했고 구현돼 있다.

| 그룹 | type | 들어가는 타깃 | 의존할 수 있는 type |
|---|---|---|---|
| `Engine/Source/Runtime` | Runtime(·ClientOnly·ServerOnly) | 모든 타깃 | Runtime |
| `Engine/Source/Developer` | Developer | Editor, Program, Release가 아닌 Game·Client·Server | Runtime·Developer |
| `Engine/Source/Editor` | Editor | Editor, `CompileWithEditor` Program | 모든 type |

- 방향은 Runtime ← Developer ← Editor다. 거꾸로 참조하면 규칙 로드에서 오류다.
- 에디터 코드를 최상위 `Strata/` 같은 새 계층으로 빼지 않는다(STD1). 이유는 셋이다. 빌드 도구·정책·VS 프로젝트가 `Engine/Source/Editor`를 이미 전제하고, 플러그인·게임의 에디터 모듈은 어차피 각자 폴더 안에 있어 계층 하나로 모이지 않으며, UE와 같은 배치라 대조가 쉽다.
- `Core/Source/Editor`는 두지 않는다. Core는 기반 계층이고 편집 통지·속성 경로처럼 에디터가 쓰는 계약은 지금처럼 `ObjectRuntime`에 조건 없이 또는 `ROCKS_WITH_EDITOR_DATA` 블록으로 둔다.

### 3.3 모듈 안 구성

모듈 안은 기존 규칙과 같다([저장소 구성](../../Guides/RepositoryLayout.ko.md)).

```text
Engine/Source/Editor/<모듈>/
  <모듈>.Build.cs        EngineModuleRules, Group => "Editor"
  Public/<모듈>/<범주>/   공개 헤더(클래스 하나에 파일 하나, 범주 폴더)
  Private/<범주>/         구현, <모듈>Module.cpp(ROCKS_IMPLEMENT_MODULE)
  Private/<플랫폼>/       OS 전용 구현(Win64·Mac)
  Tests/                  모듈 시험(EditorTests 타깃이 모은다)
```

- 범주 폴더 예: `EditorFramework/Public/EditorFramework/{Shell, Panels, Menus, Style, AssetEditors, Settings}`, `EditorBackend/Public/EditorBackend/{Transactions, Selection, Commands, Documents, Tryout}`.
- include는 `#include <EditorBackend/Transactions/Transaction.h>`처럼 `Public/` 기준이다.

### 3.4 콘텐츠와 설정

- **에디터 전용 콘텐츠**는 `Engine/Content/Editor/`에 둔다(STD13). 게임 쿠킹 대상에서 통째로 뺀다. `/Engine` 마운트 규칙에 "Editor 하위는 Editor 타깃에서만 보인다"를 더하는 일은 ST3에서 에셋 세션과 정한다.
- `ToolElements`가 쓰는 자원(색 선택기 아이콘 7개 등)은 `Engine/Content/Ui/Tools/`로 옮긴다. Developer 모듈이 쓰므로 Release 쿠킹에서 뺀다. 아이콘 키 표(`CoreIcons`)가 `UiCore`에 있어 키까지 옮길 수 있는지는 ST2a에서 본다.
- 지금 `Engine/Content/Ui/Icons`의 공용 아이콘(Common 40개, CoreWidgets 13개)은 그대로 둔다.
- **설정**은 [설정 시스템](../ConfigSystem.ko.md)의 층을 쓴다. 에디터 기본값은 `Engine/Config`의 에디터 파일, 프로젝트별 에디터 설정은 프로젝트 `Config`, 사용자별 값(창 배치, 단축키 재지정, 최근 프로젝트)은 사용자 층에 둔다. 파일 이름과 키는 ST5에서 정한다.

### 3.5 게임 프로젝트와 플러그인

- 에디터에서만 쓰는 게임 코드는 `<프로젝트>/Source/<게임>Editor/`에 두고 기술자에 `{"name": "<게임>Editor", "type": "Editor"}`로 적는다(STD15). 기술자의 `Editor` type은 이미 읽는다.
- 플러그인은 `Source/<플러그인>Editor/`다. 런타임 모듈과 에디터 모듈을 한 플러그인에 둔다(UE와 같다).
- 게임의 Editor 타깃(`<게임>Editor.Target.cs`)은 게임·플러그인 모듈을 공유 라이브러리로 빌드하고, 설치된 `RocksStrata`가 그것을 적재한다([빌드 타깃](../BuildTargets/03-Design/03.08-LinkType.ko.md) 3.8절). 이것은 ST7이다.
