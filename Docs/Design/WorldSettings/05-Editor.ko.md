# WorldSettings — 5. 편집기

[목차](README.ko.md)

Strata 몫이다. 셸·패널은 Strata 세션이 구현하므로 이 장은 요청 WTR1(6.5절)의 내용이다. 배치·문구·조작 흐름은 UE 5.8 그대로다(1.2절의 행 번호).

## 5.1 World Settings 패널

- 탭 이름 "World Settings", 툴팁 "Open the World Settings tab, in which global properties of the level can be viewed and edited."(`SLevelEditor.cpp:1663–1664`), 아이콘 `LevelEditor.WorldProperties.Tab` 대응 SVG(Engine/Content/Editor/Icons). 기본 배치 자리는 Strata 20장이 이미 둔 것(오른쪽 기둥 아래 Details 묶음, 닫힘)이다.
- 내용은 Inspector(29장)의 객체 보기 하나다. 이름 칸을 숨기고(UE `HideNameArea`) 열 너비 0.5다. 선택과 무관하게 **유효 WorldSettings**(2.4절)를 보인다.
- 대상 바꾸기: 레벨을 열거나 닫거나 새로 만들면(UE `HandleEditorMapChange` — `SLevelEditor.cpp:2148–2153`), 그리고 WorldSettings listener(2.7절 `AddWorldSettingsListener` — 주 편입이 수리된 것을 알린다)가 불리면 새 handle로 바꾼다. 레벨이 없으면 빈 보기다.
- 범주 순서와 숨김은 2.2절·3장의 범주를 따른다. Actor 일반 범주는 보이지 않는다.
- 편집 조건(`EnableIf`)·고급(Advanced) 접기·단위 표시는 Inspector 기존 규칙이다.
- 레벨이 읽기 전용으로 열렸으면(4.3절) 보기도 읽기 전용이다.

## 5.2 여는 길

| 길 | UE | Rocks |
| --- | --- | --- |
| Window 메뉴 패널 목록 | 탭 등록 그룹 Level Editor(`SLevelEditor.cpp:1665`) | 패널 목록에 "World Settings"(STD37 규칙 — 열고 앞으로) |
| Settings 툴바 메뉴 | "Game Specific Settings" 첫 항목 "World Settings"(`LevelEditorToolBar.cpp:1744–1746`) | 같은 자리(Strata 20장 `LevelToolbarQuickSettings`) |
| 아웃라이너 World 줄 | 두 번 누르기, 문맥 메뉴 "World Settings"(`WorldTreeItem.cpp:170–179, 255`) | 아웃라이너 맨 위에 World 줄(열린 레벨 이름)을 **새로 만든다**(지금 Strata 24장 아웃라이너에는 World 줄이 없다 — Actor 줄의 부모 줄, 접기 가능). 두 번 누르기·문맥 메뉴 "World Settings"가 탭을 연다. 레벨은 하나만 열므로(STD60) 줄도 하나다 |

모두 탭 열기다(닫힌 자리가 있으면 그 자리 — UE `TryInvokeTab`).

## 5.3 아웃라이너·선택·삭제

- 아웃라이너는 WorldSettings 형(파생 포함) Actor를 보이지 않는다(`ActorEditorUtils.cpp:163`). 검색 결과에도 없다.
- 뷰포트 hit·사각형 선택·Select All이 고르지 않는다(UE `IsSelectable` 거짓). 경로·스크립트 선택 API가 받으면 거부하고 Warning이다(선택 집합에 넣지 않는다).
- 삭제·교체(Replace Selected Actors) 명령은 대상에 WorldSettings가 있으면 그 항목을 빼고 이유 "Can't delete or replace a level's world settings."를 알림으로 보인다(UE `CanDeleteSelectedActor` 문구). 런타임 거부는 2.5절이다.
- 복사·붙여넣기·복제(Duplicate)는 선택에 들지 않으므로 대상이 아니다.
- 단계: 아웃라이너 숨김과 레벨 선택 명령(Select All·Invert·같은 클래스·자식·자손)·아웃라이너 붙이기 후보·참조 에셋 모으기의 제외는 WT1이다(편집 Level 0번에 WorldSettings가 생기는 단계이므로 함께 — LevelEditor `OutlinerActions::IsLevelActor`·`OutlinerModel::Rebuild`가 WorldSettings 형을 거른다). 경로·스크립트 선택 API 거부 Warning, 삭제·교체 알림, Inspector 객체 후보 제외는 WT4다.

## 5.4 World Override 메뉴

- UE Blueprints 툴바 메뉴의 "World Override" 절(`LevelEditorToolBar.cpp:1998–1999`)은 이 레벨 WorldSettings의 GameMode override를 고르고(트랜잭션 "Set Override Game Mode Class" — `:964–972`), "Project Settings" 절은 프로젝트 기본을 고른다.
- Rocks: Strata 20장 `AssetsToolBar`의 Blueprints 콤보에 해당하는 메뉴에 "World Override" 절을 두고 Director 고르기(`GameDirector` 파생 목록, 없음 포함)로 `directorOverride`를 쓴다. 트랜잭션 이름 "Set Override Director Class". 그 콤보가 아직 비어 있으면 그 콤보를 채우는 단계에서 함께 한다.

## 5.5 편집 동작

- 패널 편집은 Inspector 편집과 같은 트랜잭션·undo·redo·레벨 dirty다. undo·redo도 필드 알림을 낸다(2.7절 — UE `PostTransacted`).
- 값 자르기는 2.7절이다. 소비자가 편집 결과를 시스템에 다시 거는 일(오디오 기본값, 내비게이션 설정)은 각 소비자가 필드 알림으로 한다.
- `forceNoPrecomputedLighting`을 켜면 UE는 "build lighting once to propagate the change" 대화상자를 띄운다(`WorldSettings.cpp:963`). Rocks는 같은 뜻의 알림(Ignis 12장 굽기 흐름)을 게시 흐름 IG7이 낸다(Ignis 14.8.1절).

## 5.6 맵 검사·책갈피

- UE 맵 검사 "Duplicate level info"는 Rocks 편집 World에서 생길 수 없다(편집 수리가 열 때 하나로 만들고 저장 검사가 지킨다 — 2.5·4.2절). "Maps need lighting rebuilt"는 Ignis의 미구움 표시(Ignis 12장)가 맡는다.
- 뷰포트 책갈피(UE Ctrl+0–9, WorldSettings에 저장 — 3.2절 책갈피 행)는 Strata 뷰포트 책갈피 단계가 필드와 함께 더한다(요청 WTR1의 뒤쪽 항목).
