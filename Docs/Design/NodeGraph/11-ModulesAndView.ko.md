# 노드 그래프(NodeGraph) 설계

## 11. 모듈과 화면

### 11.1 모듈

| 모듈 | 계층 | 책임 | 의존 | 금지 |
|---|---|---|---|---|
| **NodeGraph** | Engine Runtime(`Engine/Source/Runtime/NodeGraph`) | 문서·배치 타입, 서술·schema 등록표, `GraphMutator`·patch·통지·bracket, 파생 색인, 불변식 검사, 의미 바이트, migration 실행, 순환 검사 도우미, 진단 형식, Guid 발급기 | ObjectRuntime·CoreTypeBindings(Core·MetaSchema·Serialization 포함), ContentHashing(의미 해시·시드 id의 콘텐츠 해시 — ContentHash.ko.md CH6) | 객체·`ObjectHandle`·`TypeLease`·`InstancedStruct`·객체 Registry 사용, UI·장치·도메인 모듈 |
| **NodeGraphTools** | Engine Developer(`Engine/Source/Developer/NodeGraphTools`) | 조각 JSON codec(리플렉션 텍스트 변환), `graph-dump`·`graph-validate`·`graph-diff` commandlet, 문서 diff 계산 | NodeGraph(공개), ObjectSerialization·ReflectionText(비공개 — 9.4절) | 도메인 모듈, Release 링크 |
| **GraphView** | Engine Editor(`Engine/Source/Editor/GraphView`) | 11.2절 화면 | UiFramework·EditorFramework·EditorBackend(세션 모델 — 11.4절)·NodeGraph·NodeGraphTools·SpatialIndex(2D 격자, GD16 — NG6) | 도메인 모듈(GD17), Game·Client·Server 도달(BuildTargets BD20) |
| 도메인 schema | 각 도메인(예: MaterialSchema) | `GraphSchema` 구현·서술 등록 | NodeGraph | — |
| 도메인 편집기 | 각 도메인 Editor 모듈(예: EditorMaterial) | `GraphView` 배치·도메인 시각 등록·overlay·명령 결합 | GraphView·도메인 | 화면에서 의미·검증 재구현(계획 14.6절) |

NodeGraph는 Runtime 계층이다. 그러나 게임이 쓰지 않으면 Release 링크에 들어가지 않는다. 쿠킹된 게임은 도메인의 컴파일 결과만 읽는다. 런타임 그래프 생성(NG8)을 켜는 도메인만 링크한다.

### 11.2 GraphView 구성

| 구성 | 책임 | UE 대응 |
|---|---|---|
| `GraphView` | 공개 Element: 문서·그래프 지정, 명령 목록 결합, 이벤트(선택·더블클릭·메뉴 요청), 하위 그래프 열기·breadcrumb | `SGraphEditor`·`FGraphEditorEvents` |
| `GraphCanvas` | pan·zoom(UE와 같은 20단계 0.1–2.0, 기본 1:1, 20단계를 LOD 5등급에 대응)·격자·격자 맞춤·가장자리 자동 pan·전체 보기와 선택 맞춤 zoom·marquee(바꾸기·더하기·빼기·반전)·선택 집합(NodeId) | `SNodePanel` |
| 노드 시각 | 제목·핀 줄·기본값 편집기·접힘·고급 핀·연결 없는 핀 숨기기·오류 표지·말풍선. 기본 시각 하나 + 도메인 등록 시각 | `SGraphNode`·`SGraphNodeDefault`·`SCommentBubble` |
| 핀 시각·기본값 편집기 | `PinTypeTable`의 값 종류로 고르는 타입별 기본값 편집기(bool·정수·실수·벡터·색·enum·자산 선택·문자열), 기본값 복원 | `SGraphPin*`·`CreateK2PinWidget` |
| `GraphVisualRegistry` | 도메인이 노드 종류·핀 타입별 시각·색·연결선 모양을 등록. 조회 순서: 노드 종류 → 도메인 기본 → 공통 기본 | `FNodeFactory`·`FGraphPanel*Factory` |
| `WirePainter` | cubic 곡선(UE 접선 설정값 대조), hover(bbox 선검사 + 표본 거리, 2D 격자로 후보 축소), 자르기 선 교차, 흐름 핀 강조. 화면 수명 동안 하나(매 프레임 생성 안 함) | `FConnectionDrawingPolicy`·`FGraphSplineOverlapResult` |
| 연결 drag | hover마다 `CanConnect`(drag 동안 cache), drop 때 명령 목록, 빈 곳 drop은 노드 메뉴(핀 문맥), Ctrl drag로 연결 옮기기, 핀 연결 모두 끊기 | `FDragConnection` |
| 노드 drag | bracket 안 `SetLayout`, 주석 상자 소속은 drag 시작 때 계산(GD18) | `FDragNode` |
| 노드 메뉴·palette | 등록표·schema 메뉴 항목 검색(토큰·분류·가중치), 키보드 탐색, palette drag | `SGraphActionMenu`·`SGraphPalette` |
| 편집 명령 결합 | 복사·잘라내기·붙여넣기·복제·삭제·삭제 후 다시 잇기·undo·redo·전체 선택·상류/하류 선택·활성 전환 | host 편집기 결합 + `GraphEditorActions` |
| 주석·재경유 | 주석 상자 생성·크기·색·글자 크기, 연결선 더블클릭 재경유 삽입 | `SGraphNodeComment`·`SGraphNodeKnot` |
| 정렬 명령 | 왼쪽·오른쪽·위·아래·가운데 정렬, 가로·세로 분배, 쌓기, 연결 곧게 펴기 | `FGraphEditorCommands` 정렬 묶음 |
| 북마크 이동 | 번호 북마크 저장·이동(Ctrl+숫자) | QuickJump |
| 찾기 | 노드 제목·속성 문자열·핀 이름·주석 검색, 결과로 이동. 문서 revision 단위 색인 | `SFindInGraph` |
| diff | 두 문서 revision을 NodeId로 맞춰 추가·삭제·속성·간선·배치 차이 표시(계산은 NodeGraphTools) | `FGraphDiffControl` |
| overlay hook | 도메인이 노드 badge·핀 값 tooltip·연결선 강조(실행 중 값·미리보기 썸네일)를 제공 | `GetOverlayBrushes`·`GetNodeInfoPopups` |
| 읽기 전용 미리보기 | tooltip·찾기 결과용 작은 그래프 | `SGraphPreviewer` |

**UE에서 가져오지 않는 것.**
- Kismet 전용 위젯·breakpoint·pin watch. 값 관찰이 필요한 도메인은 overlay hook으로 구현한다.
- split pin(7절)
- 노드 맞붙이기(UE에서 꺼져 있음)
- `DEPRECATED_NodeWidget` 역참조

미니맵은 UE에도 없다. 요구가 생기면 이 문서 개정으로 추가한다.

### 11.3 성능 목표

수치는 NG6 측정 뒤 확정한다. 측정 항목과 판정 방식은 다음과 같다.

**화면.**
- 노드 1,000·5,000·20,000개 문서에서 다음을 잰다.
  - pan·zoom 프레임 시간
  - hover 판정 시간, marquee 시간
  - 노드 하나 속성 변경의 화면 갱신 시간
- 노드 하나를 바꿀 때의 갱신 비용이 문서 크기에 비례하지 않음을 확인한다(GD15).

**모델.**
- `GraphMutator` 명령의 검증·통지 비용과 undo·redo 비용은 파생 색인 덕에 바뀐 노드·간선 수에 비례한다. 문서 크기에 비례하지 않음을 시험으로 확인한다.
- 정렬 배열 삽입·삭제의 이동 비용(문서 크기에 선형)은 따로 잰다.
- 20,000개 문서에서 명령 하나의 이동 비용이 프레임 예산을 넘으면, 메모리 표현을 색인 기반 Map으로 바꾸고 정렬은 저장·hash 때만 한다. 이 변경은 저장 형식을 바꾸지 않는다.

### 11.4 NG5 구현 기준(그래프 화면 기본)

NG5는 `GraphView` 모듈의 첫 단계다. 도메인 편집기(머티리얼 M3 "최소 편집")가 쓸 수 있는 그래프 화면을 만든다. 범위는 14절 표의 NG5 행이다: 캔버스·기본 노드·핀 시각·기본값 편집기·연결선·선택·drag·연결 drag·최소 노드 메뉴·편집 명령 결합. UE 근거는 5.8 `Editor/GraphEditor`(`SNodePanel.cpp`·`SGraphPanel.cpp`·`SGraphNode.cpp`·`SGraphPin.cpp`·`ConnectionDrawingPolicy.cpp`·`GraphEditorSettings.cpp`)와 `UnrealEd/Private/Settings/EditorStyleClasses.cpp`·`EditorStyle/Private/StarshipStyle.cpp`다.

**하위 단계.** 각 단계 착수 전에 그 단계의 세부를 이 절에 덧붙이고(스펙 먼저), 단계마다 리뷰어 하나를 둔다.

| 단계 | 내용 | 확인 |
|---|---|---|
| NG5a | 모듈 골격·등록, 모델 경계 `GraphViewModel`과 두 구현(EditorBackend 세션·독립 mutator), 좌표 변환·확대 단계·격자 계산, 그래프별 보기 상태, `GraphCanvas`(배경 격자·pan·휠 확대·전체 보기) | EditorTests 창 없이(아래 시험) |
| NG5b | 기본 노드 시각(제목·핀 줄·접힘·비활성·자리 노드 표지·오류 표지·말풍선·고급 핀 펼침·연결 없는 핀 숨기기), 핀 시각, `GraphVisualRegistry`, 연결선(`WirePainter` — 흐름 핀 강조·hover 강조·비활성 연결선), 적중 판정(핀·노드·연결선), LOD 동작, 부품 갤러리 "Node Graph" 쪽 | 배치 계산·적중 판정 시험, 갤러리 스냅샷을 직접 확인 |
| NG5c | 선택 집합(클릭·Shift·Ctrl), marquee, 노드 drag(bracket 안 `SetLayout`·격자 맞춤·가장자리 자동 pan·Esc 취소·capture 상실 확정), 삭제·전체 선택, 선택 맞춤(Home) | 입력 시뮬레이션 시험(선택 규칙·drag 한 번이 undo 하나·취소 불변) |
| NG5d | 연결 drag(hover마다 `CanConnect` — drag 동안 cache, 판정별 명령), Ctrl drag 연결 옮기기, Alt 누름 연결 끊기, 빈 곳 drop은 핀 문맥 노드 메뉴 | 판정별 명령·취소·옮기기 시험 |
| NG5e | 최소 노드 메뉴(등록표 종류 검색 — 분류·토큰·키보드), schema 메뉴 hook, 핀 기본값 편집기(값 종류별)·기본값 복원, 활성 전환 | 메뉴 검색·삽입 위치·기본값 명령 시험 |
| NG5f | 편집 명령 결합(복사·잘라내기·붙여넣기·복제·삭제·삭제 후 다시 잇기·undo·redo·전체 선택 — 조각 JSON 클립보드), 셸 문서 닫기의 `CancelDocumentInteractions`, 갤러리 자가 검사 | 명령 왕복·클립보드 왕복 시험, 스냅샷 |

NG6으로: palette·주석·재경유·정렬·북마크·찾기·상하류 선택·2D 격자 색인·자르기 선·LMB+RMB·Alt+RMB drag 확대·성능 측정(글리프 atlas 크기 포함 — 확대 단계마다 래스터가 쌓인다). NG7로: diff·overlay·하위 그래프 이동·접기 화면·읽기 전용 미리보기.

**모듈과 등록.** `Engine/Source/Editor/GraphView`, namespace `rocks::editor`. Inspector처럼 공개 헤더를 내놓는 라이브러리이면서 셸이 읽는 기능 모듈이다(`PostEngineInit` — 부품 갤러리 "Node Graph" 쪽을 등록). 등록 자리: `Programs/RocksStrata/Private/Main.cpp` `StrataFeatureModules`, `RocksStrata.Build.cs` `DynamicModules`, `FoundationTests.Build.cs` `EditorTestModules`(시험 추가 의존 AssetTestFixtures). 의존: 공개 Core·UiCore·UiFramework·NodeGraph·EditorBackend·Localization, 비공개 ModuleLoader(NG5a). 갤러리 쪽(NG5b)의 EditorFramework·EditorShellApi·ToolElements, 클립보드(NG5f)의 NodeGraphTools·PlatformWindow, SpatialIndex(NG6)는 그 단계에서 더한다(쓰지 않는 의존을 미리 두지 않는다). 갤러리 쪽의 표본 도메인("Gallery" — Float·Add·Multiply·Output·흐름 Sequence 노드)은 모듈 비공개에 둔다(도메인 모듈에 의존하지 않는다 — GD17).

**결정(권장안으로 확정).**
- GD-V1 모델 경계: 화면은 `GraphEditSession`을 직접 쥐지 않고 추상 `GraphViewModel`을 쓴다. 에디터 문서는 `GraphSessionModel`(EditorBackend 세션 + `GraphCommands` + `EditCommands`), 갤러리·시험·문서 없는 도구는 `GraphMutatorModel`(독립 `GraphMutator`와 자체 patch LIFO)이다. 화면 시험이 에셋·기록부 없이 돌고, 같은 화면이 두 길을 지난다.
- GD-V2 좌표: 그래프 좌표는 `NodeLayout::position` 단위(1:1에서 패널 로컬 1단위 — DPI 배율은 그 위에 곱해진다)다. 패널 좌표 = (그래프 좌표 − `viewOffset`) × zoom이다(UE `SNodePanel::GraphCoordToPanelCoord` 548–556행). `viewOffset`은 패널 왼쪽 위의 그래프 좌표다.
- GD-V3 확대 단계: UE 20단계 표를 그대로 쓴다(0.100·0.125·0.150·0.175·0.200 LowestDetail, 0.225·0.250 LowDetail, 0.375·0.500·0.675 MediumDetail, 0.750·0.875·1.000·1.250·1.375 DefaultDetail, 1.500·1.675·1.750·1.875·2.000 FullyZoomedIn — UE 표기 그대로, 번호 12 = 1.000이 기본). 단계 변경은 UE `ChangeZoomLevel`(1930–1965행) 그대로다: 전 범위 허용 = (지금이 12이고 delta > 0이고 Ctrl) 또는 (지금 > 12). 허용이면 [0, 19]로, 아니면 [0, 12]로 자른다. 그래서 1:1 위에서는 Ctrl 없이도 더 오르고 내릴 때 1:1에서 멈추지 않으며(14에서 −3 → 11), 1:1 아래에서는 Ctrl이 있어도 한 번에 12를 넘지 못한다(11에서 +3 → 12). 커서 아래 그래프 점이 제자리다. 휠 delta는 0에서 먼 쪽으로 올림한 정수 단계다(UE 1208행 — 0.2도 1단계).
- GD-V4 pan: 오른쪽 버튼 drag(UE 기본 `PanningMouseButton` Right — 가운데 버튼은 pan하지 않는다). drag 동안 커서를 잠근다(UE `bUseHighPrecisionMouseMovement` 참 — Rocks `PointerReply::lockCursor`). 오른쪽 버튼을 drag 문턱 없이 떼면 문맥 메뉴다(NG5e).
- GD-V5 격자: 맞춤 크기 16, 규칙선 주기 8, 가장 작은 칸 8px(칸 × zoom ≤ 8이면 칸을 두 배로 — 0.5에서 이미 두 배, UE `PaintBackgroundAsLines` 1500행), 원점선은 1px 안이면 그린다(1541행). 색은 UE 기본값(UE `UEditorStyleSettings` RegularColor·RuleColor·CenterColor 사용자 설정 — 일반 0.024, 규칙 0.010, 원점 0.005 선형, `EditorStyleClasses.cpp` 49–53행)을 `GraphCanvasStyle`에 둔다. UE 배경은 타일 그림 `Graph.Panel.SolidBackground`(`StarshipStyle.cpp` 4026행)인데 그림 파일이 로컬 UE 클론에 없어 테마 `Panel` 색으로 단색 채움한다(그림 값을 확인하면 맞춘다). 사용자 설정 연결은 NG6이다.
- GD-V6 좌표계와 그리기: 격자·연결선·hover 판정·marquee는 확대 변환 없는 패널 geometry에서 계산하고 그린다(끝점은 `GraphToPanel`). 접선 clamp·허용 오차·선 두께는 패널 단위다(UE도 패널 좌표 — `ConnectionDrawingPolicy.cpp` 171–179·330·647–668행, `MakeDrawSpaceSpline` 두께는 화면 px). 노드 Element만 확대 컨테이너(변환 하나 — zoom 배율과 −viewOffset 이동, NG5b에서 노드와 함께 더한다) 안에 둔다. 노드 배치는 그래프 좌표로 계산하고 LOD와 무관하다(UE는 LowestDetail에서 제목이 색 막대로 바뀌며 노드 크기도 바뀐다 — Rocks는 크기를 고정해 확대 중 배치가 흔들리지 않게 한다. UE와 다른 개선이다). 글자는 `PaintList`가 배율에 맞춰 다시 래스터하므로 선명하다.
- GD-V7 LOD 동작(UE 대응): LowDetail 이하 — 핀 이름 생략·핀 적중 끔(핀 칸 자리는 남김 — UE `SGraphPin.cpp` 1503·1540–1546행)·핀 추가 버튼 숨김(1697행). LowestDetail — 제목 글자 대신 제목 색 막대(UE `SGraphNode.cpp` 942–950행), 그림자 끔(`SGraphPanel.cpp` 208행). 그 밖 등급은 모두 그린다.
- GD-V8 연결선 모양: UE `ComputeSplineTangent`(앞으로: 가로 차·세로 차를 1000까지, 접선 = 가로차 × (1,0) + 세로차 × (1,0); 뒤로: 200까지, 가로차 × (2,0) + 세로차 × (1.5,0)). Hermite(P0·T0, P1·T1)를 cubic Bezier로 바꿔(P1' = P0 + T/3, P2' = P3 − T/3 — Slate `DrawElementTypes.h` 596–604행과 같다) 길이에 맞춘 선분으로 나눠 `PaintList::TryAddLines`로 그린다. 두께 데이터 1.5·흐름 2.5(화면 px). hover는 NG5b 세부(UE 표본 16개·bbox 접선 기여 4/27·`SplineHoverTolerance` 2 + 두께/2·close tolerance 6·끝점은 핀 위젯 바깥 가장자리 세로 중앙).
- GD-V9 선택 규칙: UE `FGraphSelectionManager`(SNodePanel.cpp 179–211행 — 클릭: Shift 더하기·Ctrl 반전·없음 하나만, drag 시작: 선택되지 않은 노드면 Ctrl·Shift는 더하고 아니면 하나만). 클릭 선택은 문턱 안에서 버튼을 뗄 때 정한다(1118–1127행). 문턱 측정 방식은 NG5c에서 Rocks `PointerDragThreshold`와 대조해 정한다.
- GD-V10 그리기 층: 배경·격자 < 주석 상자 < 연결선 < 노드 그림자 < 노드 < 끌고 있는 연결선·marquee·overlay(UE `SGraphPanel.cpp` 213–224행). 연결선은 노드를 배치한 뒤의 핀 geometry로 그린다.
- GD-V11 표시 문구: 노드·핀 이름은 서술(`NodeTypeDescriptor::displayName`·`PinDescriptor::displayName`, 비면 종류 Name 원문)이다. 서술 문구의 현지화는 NodeGraph 서술 개정 때 따로 다룬다(지금은 원문 그대로 Text로 감싼다). 공개 헤더의 사람에게 보이는 문구(명령 제목 등)는 Text로 받는다(현지화 LP1 — GraphView는 UiCore·UiFramework에 공개 의존한다). `GraphCommands`의 `StringView` 제목에는 그 자리에서 원문 문맥(`TextContextSnapshot::Source`)으로 푼 문구를 넘긴다(다른 편집 명령 제목처럼 기록부 제목은 원문이다 — 풀지 못하면 원문 패턴과 Warning).
- GD-V12 몸짓 중 바뀜: 여러 프레임에 걸친 몸짓(노드 drag·연결 drag·메뉴·붙여넣기 위치 고르기) 동안 자기 bracket·자기 명령이 아닌 통지가 오면 몸짓과 cache를 취소한다(낡은 상태로 만든 명령이 조용히 적용되지 않게). 그래서 명령 머리는 `AnyRevision`으로 충분하다(같은 스레드에서 몸짓 사이 다른 쓰기는 통지로 드러난다).

#### NG5a 세부

**`GraphViewModel`(공개, 추상).** 화면이 문서를 읽고 바꾸는 유일한 길이다. 소유 스레드(UI 스레드) 전용이다. 화면(`GraphView`)이 `SharedPtr`로 쥔다.
- `Read() → Result<GraphViewRead>`: 읽기 잡기(문서·배치·`GraphReadView`·등록표). 값이 사는 동안만 유효하다. 세션 모델은 `GraphSessionRead`(객체 Borrow)를, mutator 모델은 직접 참조를 담는다. 닫힌 모델은 `NotFound`다.
- `Execute(commands, Text title) → GraphEditResult`: 상태(성공·거부·실패)·거부 사유(`CommandIssue`·`GraphCommandFailure`)·오류를 담는다. 빈 결과(바꾼 것 없음)도 성공이다.
- bracket: `BeginInteraction(Text title)`·`UpdateInteraction(commands)`·`CommitInteraction()`·`CancelInteraction()`·`InteractionOpen()`. 모델이 자기 bracket 하나를 쥔다. `InteractionOpen`은 저장한 상태만 믿지 않고 세션 상태와 대조한다(셸 `CancelDocumentInteractions`가 밖에서 취소할 수 있다 — 그 Cancel 통지를 받으면 자기 bracket을 닫힌 것으로 둔다). 갱신 없는 빈 bracket의 취소는 통지가 없으므로 세션 모델은 저장한 transaction id를 `GraphCommands::InteractionTransaction()`(열린 bracket의 id, 없으면 0)과 비교한다.
- `Undo()`·`Redo()`·`CanUndo()`·`CanRedo()`.
- `IsReadOnly()`: 문서 읽기 전용(`EditDocument::IsReadOnly`)·세션 고장(`IsBroken`)·mutator 고장·닫힌 모델이면 참이다. 변경 통지가 없으므로 화면은 몸짓을 시작할 때마다 묻는다.
- 재진입: 모델이 통지를 옮기는 동안(콜백 안) 모든 변경 호출(Execute·bracket 넷·Undo·Redo)은 `Busy`다(8.7절 세션 규칙과 같다 — 콜백 안 명령의 patch가 바깥 patch보다 먼저 쌓이면 LIFO가 깨진다).
- 통지: `GraphViewModelListener::OnModelChanged(const GraphChangeBatch&, bool own)`·`OnModelClosed()`. own은 이 모델의 호출(Execute·bracket·Undo·Redo)이 낸 묶음인지다(아니면 화면이 몸짓을 취소한다 — GD-V12). 호출 중에 나가도 미뤄 둔 등록표 반영(`Registry`)·다시 읽기(`Reload`)는 바깥 변경이라 own이 아니다. 모델은 SharedPtr로 만들고(`EnableSharedFromThis`) 변경 호출·통지 동안 자기 참조를 쥔다 — 콜백 안에서 마지막 참조를 놓아도 호출이 끝난 뒤 부서진다. 세션 모델은 own이 아닌 Cancel 묶음(셸 문서 취소)을 받으면 자기 bracket을 닫힌 것으로 둔다. 화면은 이 통지로 다시 그린다(revision 비교 없음).
- `GraphSessionModel::TryMake(GraphEditing&, GraphEditSession&, GraphCommands&, EditCommands&, DocumentId)`: 명령 머리는 `AnyRevision`(GD-V12). undo·redo는 `EditCommands::Undo`·`Redo`(문서 공용 기록부)다. **수명:** 세션은 패키지 닫기·다시 열기 때 사라진다. 이를 알리도록 EditorBackend에 `GraphEditingListener::OnSessionClosing(GraphEditSession&)`(세션을 부수기 직전, `GraphEditing::AddListener`)를 더한다. 모델은 그 통지에서 세션 구독을 떼고 닫힌 상태(읽기 전용·`Read` NotFound)가 되며 `OnModelClosed`를 보낸다. 모델 소멸은 닫히지 않았으면 자기 열린 bracket을 취소하고(own 통지) 세션 구독과 `GraphEditing` 구독을 뗀다. 새 변경(명령·bracket 시작·갱신·undo·redo)은 읽기 전용(고장 세션·읽기 전용 문서)이면 mutator 모델과 같이 `ReadOnly`·`DependencyFailed`로 거부하고, 확정·취소는 읽기 전용이어도 자기 bracket을 닫을 수 있다.
- `GraphMutatorModel::TryMake(GraphDocument&, GraphDocumentLayout&, NodeTypeRegistry&, GraphIdSource&)`: `Initialize`·`Migrate` 실패를 돌려준다. 자체 patch 배열(undo 목록·redo 위치)과 bracket을 쥐고, 새 명령이 redo를 지운다. 등록표에 `NodeTypeRegistryListener`를 걸어 `RefreshNodeTypes`를 부르고 patch 목록을 비운다(재등록은 이력을 낡게 한다 — Warning 로그). mutator가 고장이면 읽기 전용이다.

**`GraphViewTransform`(공개 값 타입).** `viewOffset`(Vec2)·`zoomLevel`(단계 번호). `Zoom()`, `GraphToPanel`·`PanelToGraph`, `ZoomAbout(panelPoint, delta, ctrl)`(GD-V3), `Detail()`(LOD), `SetZoomAmount(float)`(UE `GetNearestZoomLevel` — 값 이상인 첫 단계, 범위 밖이면 기본 단계, 87–97행), `Center(panelSize)`·`SetCenter(graphPoint, panelSize)`(북마크·저장은 중심과 배율로 — 06장 `Bookmark`). 확대 표는 `GraphZoomLevels.h`의 상수 배열(값·LOD·표기)이다.

**전체 보기 `FitGraphBox(boxes, panelSize) → Optional<GraphViewTransform>`.** UE `ZoomToFit`(SNodePanel.cpp 1770–1857행): 상자 합에 그래프 단위 여백 25를 더하고, 단계 0부터 11까지 맞는 가장 큰 단계를 찾고 모두 맞으면 12(1:1이 실제로 맞는지 보지 않는 UE 특성 그대로), 어디서도 안 맞으면 0이다. 가운데 맞춤. 상자가 없거나 패널 크기가 양수가 아니면 비어 있다(부른 쪽은 보기를 바꾸지 않는다). 노드 상자는 공급자에서 받는다(NG5a: 위치와 0이 아닌 `NodeLayout::size`, 0이면 위치 점 — NG5b부터 측정 상자). Home은 선택이 있으면 선택, 없으면 전체다(UE BP — 선택은 NG5c).

**격자 계산 `ComputeGraphGridLines(transform, panelSize, out)`(공개 순수 함수).** 가로·세로 선의 패널 좌표와 종류(일반·규칙·원점)를 낸다(GD-V5).

**보기 상태 `GraphViewStates`.** 그래프 id → 변환 표다. 그래프를 바꾸면 지금 변환을 저장하고 새 그래프의 것을 꺼낸다(처음이면 전체 보기 — 아직 맞추지 않은 보기는 저장하지 않는다). 지금 그래프가 사라지면(`GraphRemoved` — 접기 undo 등) 부모(경계 owner의 그래프) 또는 주 그래프로 돌아간다. 저장(디스크)은 NG6 북마크와 함께다.

**`GraphCanvas`(공개 Element).** 배경 채움·격자 그리기(패널 geometry), 오른쪽 drag pan(capture·커서 잠금), 휠 확대(GD-V3, Ctrl은 `Application::IsControlDown`), 지금 그래프(`SetGraph` — 보기 상태 표, 처음 보는 그래프는 크기가 정해진 뒤 전체 보기, `GraphRemoved`·`DocumentReloaded` 통지 뒤 다음 배치에서 남은 부모·주 그래프로), 전체 보기(`FitAll` — 노드·주석 상자). 변환이 바뀌면 `OnViewChanged` 대리자를 부른다(첫 전체 보기는 배치 안에서 보기만 바꾸고 알린다 — 다시 배치를 요청하지 않는다). 대기 중인 첫 전체 보기는 `SetView`·휠·pan이 취소한다(사용자가 정한 보기가 앞선다). 오른쪽 버튼을 움직임 합이 `PointerDragThreshold`(창 px) 이하로 떼면 pan이 아니라 문맥 메뉴 요청(`SetOnContextMenu` — 누른 그래프 점, UE SGraphPanel dead zone)이고, 끈 뒤 떼면 커서를 누른 그래프 점의 지금 자리(패널 안으로 자름)에 둔다(UE `SoftwareCursorPosition`). 확대 컨테이너는 노드 Element와 함께 NG5b에서 더한다.

**시험(EditorTests `GraphView_*`).**
- 확대 규칙: 양성 13에서 Ctrl 없이 +1 → 14, 14에서 −3 → 11, 12에서 Ctrl과 +1 → 13. 음성 12에서 Ctrl 없이 +1 → 12, 11에서 Ctrl과 +3 → 12. 끝 고정(0·19), 휠 0.2 → 1단계, 단계마다 커서 점 불변, `SetZoomAmount`(사이 값·범위 밖).
- 변환 왕복 오차, 중심 왕복, `FitGraphBox`(빈 목록 불변·한 점·넓은 상자 → 0·작은 상자 → 12).
- 격자: 1:1·0.5(두 배 경계)·작은 확대·음수 offset에서 선 위치·종류·원점선(1px 안).
- 모델 둘: Execute·거부 사유·bracket 확정 하나·취소 불변·undo·redo 바이트 왕복·통지 원인·콜백 안 변경 `Busy`·읽기 전용. 세션 모델: 패키지 닫기 → `OnModelClosed`·닫힌 뒤 `Read` NotFound·소멸 안전, 밖의 `CancelDocumentInteractions` 뒤 `InteractionOpen` 거짓. mutator 모델: 등록표 재등록 → 목록 비움, 자기 호출의 통지 콜백 안 재등록 → 호출이 끝난 뒤 비움(그 patch 미기록·undo 수 불변), 확정 안에서 나간 미룬 반영은 own 아님, 콜백 안 마지막 참조 해제. mutator 모델은 미룬 반영 실패로 고장 나면 처음 본 때 Error 로그를 남긴다.
- 보기 상태: 그래프 전환 왕복, 지금 그래프 제거 → 주 그래프.
- 캔버스: Application bench로 휠·오른쪽 drag를 보내 변환이 바뀌고(Ctrl은 `RouteKey`로 — XYChartTests 방식), 오른쪽 클릭(문턱 아래)이 pan이 아님을 본다.
