## 7. 편집 기반 요약

이 장은 [전체 계획](../EngineImplementationPlan.ko.md) 22.1·22.2·22.6절과 [UI 툴킷](../UiToolkit/06-EditorFramework.ko.md) 6장이 이미 정한 계약을 모듈에 배정한다. 새 계약을 정하지 않는다. 상세 설계는 ST4 착수 때 이 폴더에 장으로 더하고 교차 검증한다.

### 7.1 구조

```text
패널(Inspector, Outliner, viewport ...)      화면. 객체 상태를 직접 바꾸지 않는다
        |  typed 명령
EditorBackend                                검증 → Transaction 기록 → 적용 → 통지
        |
World / 에셋 / 노드 그래프                    편집 대상
```

- 화면은 backend 명령을 부르고 객체를 직접 고치지 않는다. 명령은 문서 ID, 기대 revision, 객체 안정 ID, 속성 경로를 담는다(전체 계획 22.1절).
- 같은 명령 schema를 외부 자동화·원격 도구가 쓸 수 있게 한다. 그 전달 계층(RPC)은 이 문서 범위 밖이다(13장).

### 7.2 `EditorBackend`에 두는 것

| 영역 | 내용 | 이미 있는 기반 | 상세 설계 |
|---|---|---|---|
| Transaction | 안정 ID·FieldId·이전 값·새 값·revision 기록, undo/redo, 묶음(drag·다중 편집을 하나로), 메모리 예산 | `ObjectRuntime`의 `EditChange`·`EditObjects`(편집 통지 CU5), 속성 경로(CU4) | ST4a |
| 구조 변경 | 생성·삭제·부모 바꾸기·프리팹 구조 override를 patch로 기록. 삭제 객체를 undo용 root로 무한정 잡지 않는다 | [프리팹](../Prefab/README.ko.md) PF0·PF1, World의 Spawn·Destroy·AddComponent·AttachTo. 객체 영속 안정 ID는 없다(SP-WD1) | ST4c |
| 노드 그래프 | 그래프 편집 patch(`GraphPatch`)를 같은 Transaction에 넣는다 | [노드 그래프](../NodeGraph/08-ChangesUndo.ko.md) 8절, NG0–NG3 | ST4f = NG4(8.7절 — 구조 단계 `GraphPatchStep`) |
| 선택 | 문서별 선택 집합(객체·컴포넌트·에셋·그래프 노드), 선택 변경 통지, 선택도 undo 대상인지의 규칙 | 없음 | ST4d([18장](18-SelectionAndCommands/README.ko.md) — 에셋·그래프 노드 선택은 화면 상태로 ST8a·ST4f) |
| 편집 문서 | 열린 World·에셋의 ID, revision, 수정 여부, 저장(임시 파일 → 원자 교체), 외부 변경 감지, 자동 저장과 journal 복구(전체 계획 22.2절) | 에셋은 `AssetDatabase`의 `EditorPackageSet`(만들기·저장)이 있다([에셋 시스템](../AssetSystem/README.ko.md)). World 문서는 레벨 패키지를 추적·저장·자동 저장한다(ST4e5 — `WorldDocument::TrackLevels`·`SaveLevel`) | ST4a·ST4e |
| 명령과 검증기 | `SetProperty` 같은 typed 명령, 스레드·형식·범위·대상 세대·revision 검증, 충돌 응답 | 리플렉션 스키마 | ST4d([18장](18-SelectionAndCommands/README.ko.md)) |
| Tryout 제어 | 편집 World 복제, session 수명, Play·Pause·Step·Stop, 변경 반영 | 복제 표지(`NonTryoutDuplicateTransient`) | ST10 |

### 7.3 `EditorFramework`에 두는 것

| 영역 | 내용 | UE 5.8 대응 |
|---|---|---|
| 셸 | 주 창, 메뉴 막대, 주 독 영역, 상태 표시줄, 알림 | `MainFrame`·`StatusBar` |
| 패널 등록 | 이름 있는 패널 생성기(표시 이름·그룹·메뉴 표시·탭 역할), 기본 배치, 배치 이름과 버전 | `FGlobalTabmanager` 탭 생성기 등록, `WorkspaceMenuStructure` |
| 메뉴 등록 `MenuRegistry` | 점으로 구분한 계층 이름, 확장 지점, 동적 section, 소유자 단위 해제 | `UToolMenus` |
| 명령 연결 | 에디터 명령 집합, 단축키 사용자 재지정 저장, 처리되지 않은 키의 전역 명령 | `FInputBindingManager`, `MainFrameActions` |
| 에셋 편집기 host | 에셋 종류 → 편집기 생성기 등록, 편집기별 패널·배치·도구 모음, 열린 편집기 목록 | `FAssetEditorToolkit`·`UAssetEditorSubsystem` |
| 에디터 스타일 | 에디터 `StyleSet`, 테마, 앱 배율 | `FStarshipEditorStyle`·`USlateThemeManager` |
| 설정 | 에디터 설정 화면, 사용자 층 저장 | Editor Preferences |
| 공용 패널 | 로그, 부품 갤러리, UI 트리 검사기(개발 빌드) | `OutputLog`·`SlateReflector` |

### 7.4 기능 패널이 따로 정할 것

- `Inspector`: UI 툴킷 6장 Inspector 행과 7장 CU1·CU6. drag 중 값은 대화형 변경으로 보내고 끝에 Transaction 하나로 닫는다.
- `EditorViewport`: 렌더 결과를 UI 트리 안 viewport Element로 합성한다(UI 툴킷 18장 `ViewportSource`). 편집용 그리기(격자, 선택 외곽선, gizmo)와 picking 방식은 렌더 세션과 함께 정한다(8장 SP-RN2).
- `AssetBrowser`: 에셋 색인을 읽기 전용으로 쓰고 변경은 backend 명령으로 한다.
