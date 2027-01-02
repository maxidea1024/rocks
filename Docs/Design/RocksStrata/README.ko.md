# Rocks Strata — 에디터 구조와 착수 계획

기준일: 2026-12-02 · 개정 2 · 상태: **설계 초안**(결정 STD1–STD16 권장안으로 확정. 교차 검증 반영 — 14.1절·15.10절). 구현은 없다.

Rocks Strata는 게임과 같은 UI 툴킷으로 지은 프로세스 안 네이티브 에디터다([전체 계획](../EngineImplementationPlan.ko.md) 22절). 이 문서는 에디터 코드를 **어디에 두고**(폴더·모듈), **무엇이 먼저 끝나야 하며**(선행 작업), **어떤 순서로 짓는지**(마일스톤)를 정한다. 에디터 기능 하나하나의 상세 설계(Transaction, Inspector, viewport 등)는 각 마일스톤 착수 때 이 폴더에 장을 더한다.

| 항목 | 내용 |
|---|---|
| 기준 문서 | [전체 계획](../EngineImplementationPlan.ko.md) 2.5·3.1·3.2·21·22절 · [UI 툴킷](../UiToolkit/README.ko.md) 2·6·9장 · [빌드 타깃](../BuildTargets/README.ko.md) 3.1·3.3·3.8절·BS5 · [모듈 로더](../ModuleLoader/README.ko.md) ML5b·ML6 · [저장소 구성](../../Guides/RepositoryLayout.ko.md) |
| UE 기준 | 로컬 클론 `C:\github\UnrealEngine` 5.8.4 `release`(commit `f45729c0b6f0`). UE 경로는 `Engine/Source/` 기준 |
| 코드 기준 | `origin/feature/engine-runtime` `ae626c695`(2026-12-02) |
| 이름 | 제품·실행 파일은 Rocks Strata(`RocksStrata`), 코드 층 이름은 Editor(폴더 `Source/Editor`, 모듈 type `Editor`, 매크로 `ROCKS_WITH_EDITOR`). UE 이름은 대응표에만 적는다 |
| 식별자 | 단계 ST0–ST12(Strata), 결정 STD1–STD31, 선행 항목 SP-*(8장), 열린 항목 SO*(13장) |

## 요약

1. **문제.** `Engine/Source/Editor/`는 문서에만 있고 모듈이 하나도 없다. 그래서 에디터·도구에서만 쓰는 UI 부품(독, 색 선택기, 차트, 메뉴 막대 등 약 2만 줄)이 런타임 모듈 `UiFramework`·`UiCore`에 쌓였고, Outliner·Content Browser 견본은 `Programs/UiDemo` 안에 있다(1장).
2. **폴더.** UE와 같은 세 그룹을 쓴다. 출시 게임에 들어가는 `Engine/Source/Runtime`, 도구용 `Engine/Source/Developer`, 에디터 전용 `Engine/Source/Editor`. 실행 파일은 `Programs/RocksStrata`, 타깃 규칙은 `Engine/Source/RocksStrata.Target.cs`다(3장).
3. **UI 경계.** 부품이 갈 곳은 질문 두 개로 정한다. 출시 게임 화면이 쓰는가(아니면 Runtime 밖), Object 모델(리플렉션·Transaction·에셋)에 닿는가(닿으면 Editor, 아니면 Developer의 새 모듈 `ToolElements`). 지금 `UiFramework`에 있는 도구 부품은 `ToolElements`로 옮긴다(5장).
4. **모듈.** UI 없는 편집 기반 `EditorBackend`와 셸 `EditorFramework`를 나누고, 기능은 모듈 하나씩(`Inspector`·`AssetBrowser`·`LevelEditor`·`EditorViewport`·`GraphView`)으로 둔다. 코드가 없는 모듈은 미리 만들지 않는다(4장). 제품 이름은 2026-12-02에 Rocks Studio에서 Rocks Strata로 바뀌었다(2장).
5. **빌드 준비 상태.** 빌드 도구는 Editor 그룹·type·타깃 종류·매크로·Modular 링크를 이미 구현했다. 남은 것은 정책 검사의 폴더 목록 세 곳, 에디터 시험 타깃, 그리고 첫 Editor 타깃 자체(BS5)다(1.3절).
6. **마일스톤.** 지금 착수할 수 있는 것은 ST0(스펙 확정), ST1(빌드·정책), ST2(도구 부품 분리 — UI 세션과 조율), ST3(Strata 뼈대 실행 파일), ST4a·ST4b(편집 기반 스펙과 값 변경 Transaction — 화면 없이 진행), ST5a·ST5b(배치 저장·로그 패널), ST8a·ST8c(Asset Browser 탐색·임포트)다. Inspector·프로젝트 열기·Level 편집·3D viewport·Tryout은 선행 작업이 남아 있다(8·9장).
7. **가장 큰 매듭.** 화면보다 World 쪽 기반이 먼저다. 레벨 패키지(World 저장), 객체의 영속 안정 ID, 컴포넌트 필드의 편집 경로가 아직 없어서 구조 변경 Transaction·Outliner·실제 컴포넌트 Inspector가 여기에 걸린다(8.5절 SP-AS2·SP-WD1·SP-WD2).

## 장 목록

- [1. 현재 상태](01-CurrentState.ko.md)
- [2. 이름과 용어](02-Terminology.ko.md)
- [3. 폴더 구조](03-FolderLayout.ko.md)
- [4. 모듈](04-Modules.ko.md)
- [5. UI 부품 경계와 이동](05-UiBoundary.ko.md)
- [6. 실행 파일·타깃·부트](06-HostAndBoot.ko.md)
- [7. 편집 기반 요약](07-EditingCore.ko.md)
- [8. 선행 작업](08-Prerequisites.ko.md)
- [9. 마일스톤](09-Milestones.ko.md)
- [10. 결정](10-Decisions.ko.md)
- [11. UE와 다른 점](11-DifferencesFromUnreal.ko.md)
- [12. 다른 문서 개정](12-OtherDocRevisions.ko.md)
- [13. 범위 밖과 열린 항목](13-OutOfScope.ko.md)
- [14. 개정 기록](14-Revisions.ko.md)
- [15. Transaction(ST4a 상세 설계)](15-Transactions.ko.md)
- [16. Strata 뼈대(ST3 상세 설계)](16-Shell.ko.md)
- [17. 구조 변경 Transaction(ST4c 상세 설계)](17-StructuralChanges.ko.md)
- [18. 선택 집합·편집 명령·검증기(ST4d 상세 설계)](18-SelectionAndCommands/README.ko.md)
- [19. 편집 문서: 수정 표시·저장·외부 변경·자동 저장(ST4e 상세 설계)](19-EditDocuments.ko.md)
- [20. 배치 저장·복원과 패널 메뉴(ST5a 상세 설계)](20-ShellLayout.ko.md)
- [21. 로그 패널(ST5b 상세 설계)](21-OutputLogPanel.ko.md)
- [22. Asset Browser(ST8a 상세 설계)](22-AssetBrowser.ko.md)
- [23. 임포트·재임포트(ST8c 상세 설계)](23-AssetImport.ko.md)
- [24. 레벨 열기·저장과 Outliner(ST9a 상세 설계)](24-LevelOutliner.ko.md)
- [25. 메뉴 등록 `MenuRegistry`와 툴바(ST5c 상세 설계)](25-MenuRegistry.ko.md)
- [26. 에디터 명령 집합과 단축키 재지정(ST5d 상세 설계)](26-EditorCommands.ko.md)
- [27. 셸 알림·modal·파일 대화상자(ST5e 상세 설계)](27-NotificationsDialogs.ko.md)
- [28. 셸 진행 표시·Element Tree(ST5f 상세 설계)](28-ProgressAndElementTree.ko.md)
- [29. Inspector(ST6 상세 설계)](29-Inspector/README.ko.md)
- [30. 프로젝트 열기(ST7 상세 설계)](30-ProjectOpen.ko.md)
- [31. 설정 화면(ST5g 상세 설계)](31-SettingsEditor.ko.md)
- [32. 자동 저장 셸 연결(ST5h 상세 설계)](32-AutosaveShell.ko.md)
- [33. 에셋 종류 등록·선택기·참조 찾기(ST8d 상세 설계)](33-AssetKinds.ko.md)
- [34. Sparks 리터럴 사전 내보내기(ST13a 상세 설계)](34-SparksDictionary.ko.md)
- [35. Tryout(ST10 상세 설계)](35-Tryout.ko.md)
- [36. 폴더 트리 메뉴·Actor 배치·Outliner 메뉴(PA 상세 설계)](36-PlacementAndMenus/README.ko.md)
- [37. 레벨 viewport(ST9b 상세 설계)](37-LevelViewport.ko.md)
- [38. 시작 레벨·새 레벨(SL 상세 설계)](38-StartupLevel.ko.md)
- [39. 에디터 에셋 원천 셸 연결(ES 상세 설계)](39-EditorAssetSourceHost.ko.md)
- [40. 다른 세션 요청(편집 World subsystem·native 부가 byte)](40-PeerRequests.ko.md)
- [41. World Settings 패널·아웃라이너 World 줄(WSP1 상세 설계)](41-WorldSettingsPanel.ko.md)
- [42. 레벨 viewport 편집(ST9c 상세 설계)](42-LevelViewportEditing.ko.md)
- [43. 홈 패널(ST7f 상세 설계)](43-HomePanel.ko.md)
- [44. 툴바·아웃라이너·상태바 마감(UD 상세 설계)](44-ToolBarOutlinerFinish.ko.md)
- [45. 뷰포트 액터 아이콘(ST9c1d 상세 설계)](45-EditorActorIcons.ko.md)
- [46. Actor 폴더(PA7c 상세 설계)](46-ActorFolders.ko.md)
- [47. Inspector 컴포넌트 트리(CT 상세 설계)](47-ComponentTree.ko.md)
- [48. 에셋 미리보기 바탕(AP 상세 설계)](48-AssetPreview.ko.md)
- [49. 고친 에셋을 화면에 다시 보이기(AP3a 상세 설계)](49-AssetRefresh.ko.md)
- [50. 저장하지 않은 변경을 화면에 보이기(AP3b 상세 설계)](50-UnsavedEdits.ko.md)
- [51. 편집 모드 틀(TNR11 상세 설계)](51-EditorModes.ko.md)
- [52. 에셋 썸네일(ST8b 상세 설계)](52-AssetThumbnails.ko.md)
- [53. Tryout 게임 화면(ST10e 상세 설계)](53-TryoutViewport.ko.md)
- [54. Tryout World 보기와 조종 놓기(ST10d 상세 설계)](54-TryoutWorldViews.ko.md)
- [55. 기능 모듈의 명령(SC1 상세 설계)](55-ShellCommandlets.ko.md)
- [56. 클래스 고르기 창(CP1 상세 설계)](56-ClassPicker.ko.md)
- [57. Tryout의 플레이어 여럿(ST10d5 상세 설계)](57-TryoutPlayers.ko.md)
- [58. 레벨 메시 묶기 메뉴(ST14 상세 설계)](58-MeshBatchMenus.ko.md)
- [59. Actor 복제(AD1 상세 설계)](59-ActorDuplicate.ko.md)
- [60. 끊긴 참조가 있는 에셋의 저장(상세 설계)](60-MissingReferenceSave.ko.md)
- [61. 레벨의 복제 명령(DC 상세 설계)](61-DuplicateCommand.ko.md)
- [62. 컴포넌트 복제(DC4 상세 설계)](62-ComponentDuplicate.ko.md)
- [63. 에셋 안 객체의 기록 생성과 삭제(AS1 상세 설계)](63-AssetSubobjects.ko.md)
- [64. 속성 안에서 객체를 만들고 편집하기(IO 상세 설계)](64-InlineObjects.ko.md)
