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
| NG5b4 | 노드 디자인 다시 다듬기(사용자 요구 2026-12-13 "너무 안 이쁨" — 그라데이션 없는 평면색, 제목·본문·핀·표지·말풍선 모양과 여백을 새로 정함)와 연결선 모양 선택 `GraphWireShape{Curve, Line}`(기본 Curve, Line은 핀에서 짧은 수평 꺾임 → 직선 → 수평 꺾임 — 그리기·hover 적중·미리보기 선·화면 밖 판정이 같은 모양) — NG5d1 뒤 스펙 먼저 | 확대 캡처를 직접 보고 다듬기, 모양별 곡선·적중 시험 |
| NG5c | 선택 집합(클릭·Shift·Ctrl), marquee, 노드 drag(bracket 안 `SetLayout`·격자 맞춤·가장자리 자동 pan·Esc 취소·capture 상실 확정), 삭제·전체 선택, 선택 맞춤(Home) | 입력 시뮬레이션 시험(선택 규칙·drag 한 번이 undo 하나·취소 불변) |
| NG5d | 연결 drag(hover마다 `CanConnect` — drag 동안 cache, 판정별 명령), Ctrl drag 연결 옮기기, Alt 누름 연결 끊기, 빈 곳 drop은 핀 문맥 노드 메뉴 — 세부는 NG5d1(drag·판정·피드백·drop)과 NG5d2(수식키·연결선 누름)로 나눈다 | 판정별 명령·취소·옮기기 시험 |
| NG5e | 최소 노드 메뉴(등록표 종류 검색 — 분류·토큰·키보드), schema 메뉴 hook, 핀 기본값 편집기(값 종류별)·기본값 복원, 활성 전환 | 메뉴 검색·삽입 위치·기본값 명령 시험 |
| NG5f | 편집 명령 결합(복사·잘라내기·붙여넣기·복제·삭제·삭제 후 다시 잇기·undo·redo·전체 선택 — 조각 JSON 클립보드), 셸 문서 닫기의 `CancelDocumentInteractions`, 갤러리 자가 검사 | 명령 왕복·클립보드 왕복 시험, 스냅샷 |

NG6으로: palette·주석·재경유·정렬·북마크·찾기·상하류 선택·2D 격자 색인·자르기 선·LMB+RMB·Alt+RMB drag 확대·성능 측정(글리프 atlas 크기 포함 — 확대 단계마다 래스터가 쌓인다). NG7로: diff·overlay·하위 그래프 이동·접기 화면·읽기 전용 미리보기.

**모듈과 등록.** `Engine/Source/Editor/GraphView`, namespace `rocks::editor`. Inspector처럼 공개 헤더를 내놓는 라이브러리이면서 셸이 읽는 기능 모듈이다(`PostEngineInit` — 부품 갤러리 "Node Graph" 쪽을 등록). 등록 자리: `Programs/RocksStrata/Private/Main.cpp` `StrataFeatureModules`, `RocksStrata.Build.cs` `DynamicModules`, `FoundationTests.Build.cs` `EditorTestModules`(시험 추가 의존 AssetTestFixtures). 의존: 공개 Core·UiCore·UiFramework·NodeGraph·EditorBackend·Localization, 비공개 ModuleLoader(NG5a). 갤러리 쪽(NG5b3)의 EditorFramework·EditorShellApi, 클립보드(NG5f)의 NodeGraphTools·PlatformWindow, SpatialIndex(NG6)는 그 단계에서 더한다(쓰지 않는 의존을 미리 두지 않는다). 갤러리 쪽의 표본 도메인("Gallery" — Constant·Add·Multiply·Clamp·Output·흐름 Sequence 노드)은 모듈 비공개에 둔다(도메인 모듈에 의존하지 않는다 — GD17).

**결정(권장안으로 확정).**
- GD-V1 모델 경계: 화면은 `GraphEditSession`을 직접 쥐지 않고 추상 `GraphViewModel`을 쓴다. 에디터 문서는 `GraphSessionModel`(EditorBackend 세션 + `GraphCommands` + `EditCommands`), 갤러리·시험·문서 없는 도구는 `GraphMutatorModel`(독립 `GraphMutator`와 자체 patch LIFO)이다. 화면 시험이 에셋·기록부 없이 돌고, 같은 화면이 두 길을 지난다.
- GD-V2 좌표: 그래프 좌표는 `NodeLayout::position` 단위(1:1에서 패널 로컬 1단위 — DPI 배율은 그 위에 곱해진다)다. 패널 좌표 = (그래프 좌표 − `viewOffset`) × zoom이다(UE `SNodePanel::GraphCoordToPanelCoord` 548–556행). `viewOffset`은 패널 왼쪽 위의 그래프 좌표다.
- GD-V3 확대 단계: UE 20단계 표를 그대로 쓴다(0.100·0.125·0.150·0.175·0.200 LowestDetail, 0.225·0.250 LowDetail, 0.375·0.500·0.675 MediumDetail, 0.750·0.875·1.000·1.250·1.375 DefaultDetail, 1.500·1.675·1.750·1.875·2.000 FullyZoomedIn — UE 표기 그대로, 번호 12 = 1.000이 기본). 단계 변경은 UE `ChangeZoomLevel`(1930–1965행) 그대로다: 전 범위 허용 = (지금이 12이고 delta > 0이고 Ctrl) 또는 (지금 > 12). 허용이면 [0, 19]로, 아니면 [0, 12]로 자른다. 그래서 1:1 위에서는 Ctrl 없이도 더 오르고 내릴 때 1:1에서 멈추지 않으며(14에서 −3 → 11), 1:1 아래에서는 Ctrl이 있어도 한 번에 12를 넘지 못한다(11에서 +3 → 12). 커서 아래 그래프 점이 제자리다. 휠 delta는 0에서 먼 쪽으로 올림한 정수 단계다(UE 1208행 — 0.2도 1단계).
- GD-V4 pan: 오른쪽 버튼 drag(UE 기본 `PanningMouseButton` Right — 가운데 버튼은 pan하지 않는다). drag 동안 커서를 잠근다(UE `bUseHighPrecisionMouseMovement` 참 — Rocks `PointerReply::lockCursor`). 오른쪽 버튼을 drag 문턱 없이 떼면 문맥 메뉴다(NG5e).
- GD-V5 격자: 맞춤 크기 16, 규칙선 주기 8, 가장 작은 칸 8px(칸 × zoom ≤ 8이면 칸을 두 배로 — 0.5에서 이미 두 배, UE `PaintBackgroundAsLines` 1500행), 원점선은 1px 안이면 그린다(1541행). 색은 UE 기본값(UE `UEditorStyleSettings` RegularColor·RuleColor·CenterColor 사용자 설정 — 일반 0.024, 규칙 0.010, 원점 0.005 선형, `EditorStyleClasses.cpp` 49–53행)을 `GraphCanvasStyle`에 둔다. UE 배경은 타일 그림 `Graph.Panel.SolidBackground`(`StarshipStyle.cpp` 4026행)인데 그림 파일이 로컬 UE 클론에 없어 테마 `Panel` 색으로 단색 채움한다(그림 값을 확인하면 맞춘다). 사용자 설정 연결은 NG6이다.
- GD-V6 좌표계와 그리기: 격자·연결선·hover 판정·marquee는 확대 변환 없는 패널 geometry에서 계산하고 그린다(끝점은 `GraphToPanel`). 접선 clamp·허용 오차·선 두께는 패널 단위다(UE도 패널 좌표 — `ConnectionDrawingPolicy.cpp` 171–179·330·647–668행, `MakeDrawSpaceSpline` 두께는 화면 px). 노드 Element만 확대 컨테이너(변환 하나 — zoom 배율과 −viewOffset 이동, NG5b에서 노드와 함께 더한다) 안에 둔다. 노드 배치는 그래프 좌표로 계산하고 LOD와 무관하다(UE는 LowestDetail에서 제목이 색 막대로 바뀌며 노드 크기도 바뀐다 — Rocks는 크기를 고정해 확대 중 배치가 흔들리지 않게 한다. UE와 다른 개선이다). 글자는 `PaintList`가 배율에 맞춰 다시 래스터하므로 선명하다.
- GD-V7 LOD 동작(UE 대응): LowDetail 이하 — 핀 이름 생략·핀 적중 끔(핀 칸 자리는 남김 — UE `SGraphPin.cpp` 1503·1540–1546행)·핀 추가 버튼 숨김(1697행). LowestDetail — 제목 글자 대신 제목 색 막대(UE `SGraphNode.cpp` 942–950행), 그림자 끔(`SGraphPanel.cpp` 208행). 그 밖 등급은 모두 그린다.
- GD-V8 연결선 모양: UE `ComputeSplineTangent`(앞으로: 가로 차·세로 차를 1000까지, 접선 = 가로차 × (1,0) + 세로차 × (1,0); 뒤로: 200까지, 가로차 × (2,0) + 세로차 × (1.5,0)). Hermite(P0·T0, P1·T1)를 cubic Bezier로 바꿔(P1' = P0 + T/3, P2' = P3 − T/3 — Slate `DrawElementTypes.h` 596–604행과 같다) 길이에 맞춘 선분으로 나눠 `PaintList::TryAddLines`로 그린다. 두께 데이터 1.5·흐름 2.5(화면 px). hover는 NG5b 세부(UE 표본 16개·bbox 접선 기여 4/27·`SplineHoverTolerance` 2 + 두께/2·close tolerance 6·끝점은 핀 위젯 바깥 가장자리 세로 중앙).
- GD-V9 선택 규칙: UE `FGraphSelectionManager`(SNodePanel.cpp 179–211행 — 클릭: Shift 더하기·Ctrl 반전·없음 하나만, drag 시작: 선택되지 않은 노드면 Ctrl·Shift는 더하고 아니면 하나만). 클릭 선택은 문턱 안에서 버튼을 뗄 때 정한다(1118–1127행). 문턱 측정 방식은 NG5c GD-V21(이동 경로 길이 ≤ `PointerDragThreshold`).
- GD-V10 그리기 층: 배경·격자 < 주석 상자 < 연결선 < 노드 그림자 < 노드 < 끌고 있는 연결선·marquee·overlay(UE `SGraphPanel.cpp` 213–224행). 연결선은 노드를 배치한 뒤의 핀 geometry로 그린다.
- GD-V11 표시 문구: 노드·핀 이름은 서술(`NodeTypeDescriptor::menu.displayName`·`PinDescriptor::displayName`, 비면 종류 Name 원문)이다. 서술 문구의 현지화는 NodeGraph 서술 개정 때 따로 다룬다(지금은 원문 그대로 Text로 감싼다). 공개 헤더의 사람에게 보이는 문구(명령 제목 등)는 Text로 받는다(현지화 LP1 — GraphView는 UiCore·UiFramework에 공개 의존한다). `GraphCommands`의 `StringView` 제목에는 그 자리에서 원문 문맥(`TextContextSnapshot::Source`)으로 푼 문구를 넘긴다(다른 편집 명령 제목처럼 기록부 제목은 원문이다 — 풀지 못하면 원문 패턴과 Warning).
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

**전체 보기 `FitGraphBox(boxes, panelSize) → Optional<GraphViewTransform>`.** UE `ZoomToFit`(SNodePanel.cpp 1770–1857행): 상자 합에 그래프 단위 여백 25를 더하고, 단계 0부터 12까지 맞는 가장 큰 단계를 찾고(모두 맞으면 12 — 1:1), 어디서도 안 맞으면 0이다. UE는 11까지만 검사해 0.875에서 맞으면 1:1이 넘쳐도 1:1을 고른다(노드가 잘린다) — Rocks는 1:1도 검사한다(개정 19, NG5b3 갤러리 캡처에서 발견). 가운데 맞춤. 상자가 없거나 패널 크기가 양수가 아니면 비어 있다(부른 쪽은 보기를 바꾸지 않는다). 노드 상자는 공급자에서 받는다(NG5a: 위치와 0이 아닌 `NodeLayout::size`, 0이면 위치 점 — NG5b부터 측정 상자). Home은 선택이 있으면 선택, 없으면 전체다(UE BP — 선택은 NG5c).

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

#### NG5b 세부

NG5b는 세 묶음으로 나눠 구현하고 묶음마다 리뷰어 하나를 둔다: NG5b1 시각 등록표·노드 배치 계산·노드 Element·층 구조·노드와 핀 적중·LOD·인접 표·증분 갱신, NG5b2 연결선(`WirePainter`)·연결선 적중·강조, NG5b3 부품 갤러리 "Node Graph" 쪽과 셸 자가 검사.

**추가 결정(권장안으로 확정).**
- GD-V13 절차적 모양: UE 노드·핀 그림(`RegularNode_body`·`RegularNode_color_spill`·`RegularNode_shadow`·핀 그림 — `StarshipStyle.cpp` 4037–4048·4534–4549행)은 로컬 UE 클론에 없다(`Content/Editor/Slate/Graph`에 3개뿐). 그래서 본문·제목·그림자·핀은 그림 없이 그린다: 본문·제목은 `RoundedBox` brush, 그림자는 `TryAddBoxShadow`, 데이터 핀은 원(연결됨 채움·끊김 고리), 흐름 핀은 오각 화살표(`TryAddTriangles` — 연결됨 채움·끊김 외곽선). 크기는 UE 그림 크기 그대로(데이터 15×11 — UE 기본 `DataPinStyle` VariantA, `GraphEditorSettings.cpp` 37행·`SGraphPin.cpp` 158–160행, 흐름 12×16, 그림자 12), 반경·본문 색처럼 그림에서만 알 수 있는 값은 근사로 두고 `GraphNodeStyle`에 이름 있는 값으로 둔다(그림 값을 확인하면 맞춘다).
- GD-V14 노드 구성: 노드 하나는 Element 하나(`GraphNodeElement`)이고 제목·핀 이름은 자식 `TextLabel`이다(UE `SGraphNode`가 `STextBlock`을 쥐는 것과 같다 — 셰이핑·현지화 재풀이·글자 cache를 레이블이 맡는다). 배치는 레이블 크기를 받는 순수 함수(`ComputeGraphNodeLayout`)가 정하고 Element는 그 결과로 자식을 놓고 모양을 그린다(배치 시험이 글꼴 없이 돈다). 레이블은 확대 배율 없이 잰다(확대 층은 `RelativeLayoutScale`을 바꾸지 않고 자식 layout 변환으로만 확대한다 — 측정이 zoom마다 흔들리면 GD-V6과 어긋난다, 선명도는 `PaintList` 다시 래스터). 노드 Element는 `SelfHitTestInvisible`, 레이블은 `HitTestInvisible`이라 포인터는 캔버스가 받는다(기본값 편집기 — NG5e — 만 적중 대상이고 캔버스 `HitTest`는 편집기 상자를 핀 적중에서 뺀다).
- GD-V15 hover 강조는 UE 시간 곡선 그대로다(`ConnectionDrawingPolicy.cpp` 799–822행 `ApplyHoverDeemphasis` — hover 0.75초 뒤 0.6초 동안 SmoothStep). 시각은 그리기 프레임 시각(`PaintList` 프레임 시간)이고 fade 동안만 다시 그리기를 요청한다. 연결 drag의 override 핀(NG5d)은 UE처럼 즉시다. 시험은 수동 시계(`ManualClock`)로 시각을 정해 결정적으로 돈다.
- GD-V16 시각 등록표 소유: `GraphVisualRegistry`는 일반 객체이고 화면이 `SharedPtr<const GraphVisualRegistry>`로 받는다(없으면 공통 기본). 프로세스 공용 등록표(도메인 편집기 모듈이 Startup에서 등록)와 노드 종류별 Element factory(UE `FNodeFactory`)는 첫 도메인 편집기(머티리얼 M3)가 쓸 때 더한다.
- GD-V17 층 구조: 캔버스 자식 순서는 [주석 층(NG6), 연결선 층(`GraphWireLayer`), 노드 층(`GraphNodeLayer`)]이다(GD-V10 — 자식 layer는 앞 형제까지의 최고 layer 위, `Element.cpp` 616–645행). 배경·격자는 캔버스 `OnPaint`다. 선택되지 않은 노드의 그림자는 노드 층 `OnPaint`가 자식보다 먼저 보이는 노드 전부를 측정 상자로 그린다(UE `SGraphPanel.cpp` 223–225·320·404행 — 노드마다 그림자 → 본문으로 그리면 뒤 노드 그림자가 앞 노드 본문을 덮는다). 선택 노드 그림자는 노드 자신이 그린다(NG5c 자리, LowestDetail에서도 그린다).
- GD-V18 접힘(`NodeLayout::collapsed`): UE에서 접힘은 도메인 본문(머티리얼 미리보기)만 접고 핀은 그대로다(`MaterialExpression.h` 224–227행). 기본 시각에는 접을 본문이 없어 효과가 없다(도메인 시각이 쓴다). `NodeLayout::size`도 기본 시각은 쓰지 않는다(UE 일반 노드는 크기 조절이 없다 — 주석 상자·크기 조절 노드가 쓴다).
- GD-V19 도메인 진단 표지: 캔버스는 진단 목록(`SetDiagnostics(Span<const GraphDiagnostic>)` — 노드 id·심각도·문구를 복사)을 받아 노드 아래 오류 줄에 "ERROR!"·"WARNING!"(Loc, UE `SGraphNode.cpp` 755–789행 `ErrorMsg`)을 보이고 문구는 tooltip이다(오류가 경고보다 앞). 진단 계산은 도메인이다(overlay 강조는 NG7).

**`GraphVisualRegistry`(공개).** 도메인별 색 표다.
- `RegisterDomain(const GraphDomainVisuals&)`: `domain`(Name), `pinTypeColors`(PinTypeId 색인 — 복사해 쥔다, 표보다 큰 id는 기본색), `defaultPinColor`(UE `DefaultPinTypeColor` 0.75·0.6·0.4), `wildcardPinColor`(`UnresolvedPinType` — UE `WildcardPinTypeColor` 0.22·0.1958·0.1958, `GraphEditorSettings.cpp` 59행), `flowPinColor`(UE `ExecutionPinTypeColor` 흰색), `nodeTitleColor`(UE `UEdGraphNode::GetNodeTitleColor` 0.4·0.62·1.0), 연결선 색 방식(`GraphWireColorMode` — 출력 핀 색(K2) 또는 고정 색 `wireColor`(머티리얼 schema Active 색 — `MaterialGraphConnectionDrawingPolicy.cpp` 124–162행)), `hoverDeemphasisDarkFraction`(기본 0.8 — K2, 머티리얼 0.4 `MaterialGraphConnectionDrawingPolicy.cpp` 40행). 오류: 빈 domain InvalidArgument, 같은 domain AlreadyExists, 할당 실패.
- `SetNodeTitleColor(domain, type, color)`: 노드 종류별 제목색. 오류: 도메인 미등록 NotFound, 할당 실패.
- 조회 `PinColor(domain, kind, type)`·`NodeTitleColor(domain, type)`·`Domain(domain)`: 노드 종류 → 도메인 기본 → 공통 기본(위 UE 값). 자리 노드(GD14)·핀 목록을 읽지 못한 노드의 제목은 빨강이다(UE 사용 중단 노드 `FLinearColor::Red`, `SGraphNode.cpp` 640행). 고아 핀(서술에서 사라진 핀)은 빨강이다(UE orphaned pin).

**`GraphNodeStyle`(공개 값).** UE 값 그대로인 것:
- 글꼴: 제목 Bold 10(`Graph.Node.NodeTitle`)·핀 이름 Regular 9(`Graph.Node.PinName`).
- 글자색: 제목 흰색, 비활성이면 알파 ×0.3(UE `GetNodeTitleTextColor`, `SGraphNode.cpp` 833행·`EdGraphNode.cpp` 592–600행). 핀 이름 흰색, 비활성 (1, 1, 1, 0.5), 고아 핀 빨강(비활성이면 알파 0.25 — `SGraphPin.cpp` 1253–1288행). 핀 그림은 비활성이면 알파 ×0.5(1197–1199행).
- 여백: 제목 왼10·위5·오30·아래3(`SGraphNode` `TitleBorderMargin`), 입력 핀 slot 왼10·위4·오10·아래4와 출력 핀 slot 왼10·위4·오10·아래4(`GraphEditorSettings` 123–133행), 핀 위젯 안쪽 `PinWidgetInset` 4(UE `SGraphPin`의 SBorder 두 겹 기본 padding 2 + 2 — `SGraphPin.cpp` 370–388행·`SBorder.h` 40행), 핀 그림–이름 간격 5(`SideToSideMargin` — 이름 없는 핀도 그 칸은 남는다, `SGraphPin.cpp` 342·364행), 핀 영역 위아래 3(`SGraphNode.cpp` 1117행), 비활성 띠 좌우 2(993행), 고급 화살표 줄 왼3·위0·오3·아래3(1176행).
- 크기: 핀 그림 데이터 15×11·흐름 12×16, 그림자 12. 비활성 배율 제목 색 ×(0.5, 0.5, 0.5, 0.4)·본문 알파 ×0.5(644·658행).
- 근사(GD-V13): 본문 반경 6, 본문 색 (0.08, 0.08, 0.08, 0.92), 그림자 색 (0, 0, 0, 0.5), 끊김 고리 두께 1.5, 고급 화살표 높이 16, 비활성 띠는 UE 줄무늬 그림(`GraphPanel_StripesBackground`, 색 0.5·0.5·0.5·0.3) 대신 같은 색 단색. LowestDetail 제목 막대는 제목 상자를 채운다(UE의 막대 padding 75·22는 노드 크기를 바꾸므로 쓰지 않는다 — GD-V6).

**노드 배치 `ComputeGraphNodeLayout(style, input, out) → Result<void>`(공개 순수 함수).** 입력: 제목 글자 크기, 입력 쪽·출력 쪽 핀 줄 목록(이름 글자 크기·`PinKind`·이름 표시 여부·기본값 편집기 크기 — NG5b는 0, NG5e가 채운다: UE는 이름과 값을 선호 폭 150의 줄바꿈 상자로 감싼다, `SGraphPin.cpp` 251–331행), 고급 화살표 줄 여부, 비활성 띠·오류 줄 글자 크기(없으면 0). 출력(노드 로컬 = 그래프 단위): 노드 크기, 제목 상자, 핀 줄 상자(slot), 핀 위젯 상자(slot − 여백 — 적중 상자), 핀 그림 상자, 연결선 끝점, 띠·오류·화살표 줄 상자.
- 위에서 아래로: 제목(여백 + 글자), 핀 영역(위아래 3, 왼쪽 열 입력·오른쪽 열 출력을 각각 위에서부터 쌓는다), 비활성 띠(`Disabled` — UE 1087행 문구, Loc), 오류 줄, 고급 화살표 줄. 핀 줄 높이 = slot 위 4 + 안쪽 4 + max(그림 높이, 이름 높이, 편집기 높이) + 안쪽 4 + slot 아래 4. 열 폭 = slot 바깥 10 + 안쪽 4 + 그림 + 간격 5 + 이름 + 안쪽 4 + slot 안쪽 10. 노드 폭 = max(제목 폭, 입력 열 폭 + 출력 열 폭, 띠·오류·화살표 폭).
- 연결선 끝점은 핀 그림의 바깥 가장자리 세로 중앙이다(UE 핀 위젯 가장자리 ± fudge 4 — `ConnectionDrawingPolicy.cpp` 171–179행, Kismet·머티리얼 정책의 ArrowRadius 0: 입력 x = 14, 출력 x = 폭 − 14).
- 배치는 LOD와 무관하다(GD-V6). 이름을 그리지 않는 등급에서도 줄 크기는 같다.
- 오류: 음수·비유한 크기 InvalidArgument, 핀 줄이 `MaxPinsPerNode`를 넘으면 CapacityExceeded, 할당 실패.

**보일 핀.** 노드의 핀 목록(`GraphReadView::CollectPins`) 순서다.
- 고급 핀(`advanced`)은 `NodeLayout::showAdvanced`가 거짓이면 연결이 없는 것만 숨긴다(UE `SGraphPin.cpp` 974–989행).
- 캔버스 핀 표시 방식 `GraphPinVisibility`(UE `SGraphEditor::EPinVisibility`, `SGraphNode.cpp` 1198–1224행): 모두 · 연결 없는 핀 숨김 · 연결 없고 기본값도 없는 핀 숨김. 흐름 핀은 어느 방식에서도 숨기지 않는다(UE exec 핀). 셋째 방식의 "기본값 있음"은 입력 Data 핀이고 `valuePolicy`가 Hidden이 아님이다(`inputDefaults`는 바뀐 값만 담으므로 기준이 아니다) — 연결 없는 출력 핀은 숨는다. 고급 화살표 줄은 방식이 "모두"이고 고급 핀이 있을 때만 둔다(1168–1170행). NG5b는 화살표를 그리기만 하고 누르면 펼침을 바꾸는 것은 NG5c다.
- 서술에 없는 고아 핀(`retainedPins`·간선 끝)은 그 방향 열 끝에 키 순으로 빨강으로 붙인다.
- 자리 노드는 핀 목록이 없으므로 간선 끝과 `retainedPins`에서 핀 줄을 만들고(방향별 키 순, 데이터 종류·기본색), 오류 줄에 "Unknown node type"(Loc)과 종류 Name 원문을 둔다.
- 핀 목록을 읽지 못한 알려진 종류의 노드(`CollectPins` 실패 — 동적 핀 함수 오류·`MaxPinsPerNode`·할당)는 노드마다 처음 한 번 Error 로그를 남기고 자리 노드처럼 그리며 오류 줄에 "Pins could not be computed"(Loc)를 둔다.
- 핀 이름은 서술 `displayName`, 비면 데이터 핀은 키 Name 원문, 흐름 핀은 이름 없음(UE 기본 실행 핀처럼). 노드 제목은 `NodeTypeDescriptor::menu.displayName`, 비면 종류 Name 원문이다. `PinKind::Structural` 핀은 데이터 핀처럼 그린다(전이 전용 시각은 그 도메인 시각).

**`GraphNodeElement`(공개 Element, 노드 하나).** 캔버스가 만들고 문서가 바뀌면 그 노드만 다시 채운다(GD15). 채울 내용(`GraphNodeContent` — 제목 Text·제목색·핀 줄(키·방향·종류·색·이름 Text·연결됨·고아)·비활성·자리 노드·핀 오류·고급 펼침·말풍선 문구와 표시·진단 표지)은 읽기 잡기 동안 복사해 쥔다(서술 `displayName`은 읽기보다 오래 살지 않을 수 있다). 그리기 순서: 본문 → 제목 색 칸(위 모서리만 둥글게, LowestDetail이면 글자 대신 막대) → 핀 그림 → 띠·오류·화살표(그림자는 노드 층 — GD-V17). 말풍선(`NodeLayout::bubble`, `bubbleVisible`)은 노드 위에 붙는 상자이고 MediumDetail 이상에서만 그린다(UE `SCommentBubble.cpp` 385–396행 — 고정 핀 기능은 NG6). 적중 상자는 노드 상자다(말풍선 제외). 선택 상태 자리(NG5c — 선택 그림자·선택 노드를 위로 올리는 순서 바꾸기)를 둔다. 진단용 채움 횟수(`FillRevision`)를 낸다.

**노드 층 `GraphNodeLayer`(비공개).** 노드 Element를 쥐고 자식 geometry를 배율 zoom과 이동 (위치 − `viewOffset`) × zoom으로 놓는다(GD-V6). 측정(`ComputeGraphNodeLayout`)은 내용이 바뀔 때 모든 노드에서 하고 보관한다 — 패널 밖 노드도 측정 상자와 끝점이 있다(UE도 cull된 노드의 핀 geometry를 합성한다, `SGraphPanel.cpp` 569–599행). 패널 밖 노드는 그리기·적중에서만 뺀다(층의 자식 그리기·적중 순회 재정의 — 가시성을 Collapsed로 두지 않는다, 목록이 바뀌면 그리기 계획을 무효화). 노드 그리기 순서는 그래프의 노드 순서(정규 순서)다.

**인접 표와 증분 갱신(GD15).** `GraphReadView::CollectEdgesFrom`은 간선 전체를 훑으므로 캔버스가 지금 그래프의 인접 표를 쥔다: 노드 → 들어오는·나가는 간선, 연결선 표(양 끝 키·색·두께·비활성·고아·선분). 처음·그래프 전환·`DocumentReloaded`·`Registry`와 `SetVisuals`·`SetNodeStyle`·`SetPinVisibility`·`SetDiagnostics` 호출은 전부 다시 만든다(O(N + E)). 통지 콜백 안에서는 바뀐 집합만 모으고 다음 배치에서 `Read` 한 번으로 처리한다(NG5a `ResolveGraph`와 같다). 지금 그래프가 아닌 변경은 버린다.

| 통지 | 처리 |
|---|---|
| `NodeAdded`·`NodeRemoved` | Element 만들기·지우기, 인접 표 반영 |
| `NodePropertiesChanged`·`NodePinsChanged`·`InputDefaultChanged`·`RetainedPinChanged` | 그 노드 다시 채움(셋째 표시 방식은 기본값으로 보이는 핀이 바뀐다), 닿은 연결선 다시 만듦 |
| `NodeEnableStateChanged` | 그 노드 다시 채움, 닿은 연결선 다시 만듦 |
| `EdgeAdded`·`EdgeRemoved` | 양 끝 노드 다시 채움(연결됨 표시), 그 선 더하기·빼기 |
| `EdgeOrderChanged` | 무시 |
| `NodeLayoutChanged` | 위치만 바뀌면 다시 놓기와 닿은 선만, 고급 펼침·말풍선이 바뀌면 다시 채움 |
| `CommentChanged`·`BookmarkChanged`·`GraphAdded`·`GraphRenamed` | 무시(NG6·NG7) |
| `GraphBoundaryChanged` | 동반 `NodePinsChanged`로 처리 |

측정 크기가 바뀐 노드(언어 전환으로 레이블 크기가 바뀐 경우 포함)는 닿은 연결선을 다시 만든다. 모은 변경은 캔버스 배치(`Arrange`)에서 반영하고 새·다시 채운 노드는 그 자리에서 노드 층을 다시 잰다(`Prepass` — 이번 프레임 측정은 이미 끝났으므로, 끝점·상자·첫 전체 보기가 측정 상자를 쓴다). 한 배치에 모을 dirty 노드는 256개가 상한이고 넘으면 전부 다시 만든다. 반영이 중간에 실패하면 다음 배치에서 전부 다시 만든다(일부만 반영된 상태를 믿지 않는다). hover 핀·hover 선이 가리키는 노드·간선이 사라지면 지우고 캔버스 `OnMouseLeave`에서도 지운다.

**적중 `GraphCanvas::HitTestGraph(panelPoint) → GraphHit`(공개, `GraphHit.h`).** 이름은 기반 `Element::HitTest`(창 좌표 → Element)를 가리지 않게 다르게 둔다. 결과 종류 없음·노드·핀·연결선과 노드 id·핀 키·방향·간선. 순서: 위에 그린 노드부터(그리기 역순) 핀 위젯 상자(slot 여백 제외 — UE `SGraphPin` geometry, MediumDetail 이상 — GD-V7) → 노드 상자 → 연결선(NG5b2 — 노드 밖에서만, `SGraphPanel.cpp` 671–683행) → 없음. 캔버스는 capture 없는 Move로 hover 핀·hover 연결선을 기억한다(강조용, 몸짓은 NG5c–NG5d). `PinEndpoint(GraphPinRef{node, pin, direction}) → Optional<Vec2>`(같은 키가 입력·출력 양쪽에 있을 수 있어 방향을 함께 준다, 패널 좌표 — NG5d 미리보기 선 시작, UE `SGraphPanel.cpp` 632–641행), `NodeBounds(node) → Optional<Box2>`(측정 그래프 상자 — `FitAll`이 위치 점 대신 쓴다), `HoveredPin()`.

**`WirePainter`(NG5b2, 공개).** 연결선 층이 쥔다(캔버스 수명 동안 하나 — GD-V8).
- `ComputeWireTangent(start, end) → Vec2`와 `ComputeWireCurve(start, end, startDirection, endDirection) → 제어점 넷`(공개 순수 함수): GD-V8 식(앞으로 1000 clamp·(1,0)(1,0), 뒤로 200 clamp·(2,0)(1.5,0)). 방향은 UE `Params.StartDirection`·`EndDirection`이다(입력 핀에서 끄는 미리보기 선·재경유 뒤집기 — NG5d·NG6).
- 곡선 분할: cubic Bezier를 평탄도 0.25 px 안까지 반으로 나눈다(깊이 상한 8 — `WireFlatnessTolerance`·`MaxWireSubdivisionDepth`). 곡선 모양은 패널 좌표의 시작–끝 차와 두 방향에만 달려 있으므로(접선이 패널 단위) 선분은 선마다 시작점 기준 상대 좌표로 쥐고(`GraphWireSegments` — 차가 0.01 px 안이고 방향이 같으면 다시 쓴다), pan은 이동만 한다. 확대 단계·끝 노드 이동은 차가 바뀌어 그 선만 다시 나눈다(확대 단계별 표를 따로 두지 않는다 — 차가 확대를 담는다). 화면 밖 연결선은 4/27 곡선 bbox(강조 두께만큼 넓힘)로 거른다. 끝점을 찾지 못한 선은 그리지 않고 선마다 한 번 Warning을 남긴다(방어 경로 — 유효 문서에서는 연결된 핀이 늘 보이고 고아 핀도 줄을 만들어 생기지 않는다). 연결선 표는 전체 재구성에서 그래프 간선을 중복 찾기 없이 그대로 더하고(간선은 검증이 겹치지 않게 지킨다 — O(E)), 간선 통지는 줄 하나를 찾아 더하거나 뺀다(통지마다 O(E)). 캔버스는 간선의 `order`를 쓰지 않는다(그리기·적중·강조 모두 양 끝으로만 가린다 — `SameGraphEdgeEnds`).
- 색·두께: 도메인 연결선 색 방식(출력 핀 색 — 데이터는 핀 타입 색, 흐름은 흐름 색 — 또는 고정 색), 두께 데이터 1.5·흐름 2.5(UE `DefaultDataWireThickness`·`DefaultExecutionWireThickness`). 비활성 노드에 닿은 선은 색 전체(RGBA) ×0.5·두께 0.5다 — 그 노드의 통과 핀(`NodeTypeDescriptor::passThrough`)에 닿은 선은 제외(UE `BlueprintConnectionDrawingPolicy.cpp` 492–495·584–611행). 고아 핀에 닿은 선은 빨강이다. 통과 핀 여부는 노드 내용의 핀 줄(`GraphNodePinContent::passThrough`)이 쥐고, 자리 노드·핀 목록 실패 노드에서 나오는 선은 도메인 기본 핀 색이다. 모양은 끝 노드를 다시 채운 배치에서 연결선 표 전체로 다시 정한다(O(E) — 위치만 바뀐 배치는 다시 정하지 않는다).
- hover 판정(UE `ConnectionDrawingPolicy.cpp` 668–687·716–777·827–848행): trigger = (`SplineHoverTolerance` 2 + 두께/2)², close = 6. 곡선 bbox(끝점·4/27 접선 기여)를 √trigger + close만큼 넓혀 먼저 거르고, 17점·16선분에서 선분마다 가장 가까운 점을 구한다. 결과는 {거리², 두 끝까지 거리², hover(거리² < trigger), closeToSpline(거리 < √trigger + close — 연결선 근처에서 다른 동작을 막는 dead zone 표지)}이고 가까운 끝은 두 끝 거리 비교로 고른다(UE `ComputeBestPin` — 클릭 선택은 NG5c).
- 강조(GD-V15, UE `ApplyHoverDeemphasis`·191–227행): hover 집합 = hover 핀(연결이 있을 때만) + hover 핀이 정확히 하나면 그 핀에 연결된 핀들, 또는 hover 연결선의 두 핀. 양 끝이 모두 집합에 있는 선은 두께 × (두께 < 2.5면 3.5, 아니면 2.5)·색을 흰색 쪽으로 0.25 섞고, 나머지는 (0, 0, 0, 0.5) 쪽으로 `hoverDeemphasisDarkFraction` 섞는다 — 둘 다 시간 비율(SmoothStep)을 곱한다. 집합이 비면 원래 색이다. 강조 대상(hover 핀 또는 hover 연결선)이 바뀐 프레임 시각부터 비율을 다시 잰다. 연결선 hover는 0.75초 지연 없이 바로 fade를 시작한다(UE `SGraphPanel::OnSplineHoverStateChanged`가 시작 시각을 지연만큼 당긴다). fade가 끝날 때까지(핀은 0.75 + 0.6초, 연결선은 0.6초) 연결선 층이 프레임 타이머로 매 프레임 다시 그린 뒤 타이머를 놓는다. 연결선 적중의 두께는 강조 전 두께다(UE는 강조 뒤 두께로 판정한다 — 강조된 선이 더 넓게 잡히는 차이뿐이라 단순한 쪽을 택한다).
- 간선 수 비례 비용이고 후보 줄이기(2D 격자)는 NG6이다.

**캔버스 추가 API.** 생성 인자에 `SharedPtr<ui::TextShaper>`(레이블 셰이핑)를 더한다. `SetVisuals`·`SetNodeStyle`·`SetPinVisibility`·`SetDiagnostics`, `HitTestGraph`·`PinEndpoint`·`NodeBounds`·`HoveredPin`, 진단용 노드 Element 수·찾기·전부 다시 만든 횟수(`NodeRebuildCount`)와 연결선 재구성 횟수(NG5b2 — `WireSegmentBuildCount`, 선분을 다시 나눈 횟수), `HoveredWire`, `WireCount`, `PaintedWireLook(edge)`(마지막 그리기 모양 — 강조 적용 뒤, 한 번도 그리지 않은 선은 빈 값).

**갤러리 쪽(NG5b3).** id "NodeGraph", 이름 Loc("GraphView.Gallery.NodeGraph", "Node Graph").
- 모듈 객체(`GraphViewModule`)를 두고 Startup에서 `EditorShell::Extensions().RegisterGalleryPage`로 등록하고 Shutdown에서 토큰을 놓는다(Inspector 방식 — 의존 EditorFramework·EditorShellApi 비공개 추가). shaper는 `PanelContext::shaper`에서 받고 없으면 NotReady와 Error 로그다.
- 비공개 표본 도메인 "Gallery": 핀 타입 Float(UE `FloatPinTypeColor` 0.357667·1.0·0.06)·Vector(UE `VectorPinTypeColor` 1.0·0.591255·0.016512)·흐름, 노드 Constant·Add·Multiply(고급 핀 Scale)·Clamp(In·Max → Out, 통과 쌍 In→Out, 끌 수 있음)·Output(Value·Color 벡터)·Sequence(흐름 입력 하나·출력 둘). 등록표의 NamePool은 문서 Name과 같은 pool이고 `RegisterNodeType` lease는 모듈 Startup `context.Lease()` 사본이다.
- 표본 문서는 연결된 계산 줄, 흐름 줄, 비활성 노드(통과 핀 하나), 고급 핀이 있는 노드, 말풍선, 진단(오류·경고 하나씩), 자리 노드(등록되지 않은 종류)·고아 핀을 담고 `GraphMutatorModel`로 연다. 쪽이 문서·배치·등록표·NamePool·id 원천을 쥐므로 쪽 소멸자는 먼저 `canvas->SetModel(nullptr)`로 모델을 놓는다(자식 캔버스는 기반 `Element` 자식 목록이라 쪽 멤버보다 늦게 부서진다 — 모델이 참조를 쥔 등록표가 먼저 사라지지 않게).
- 진단은 모델을 붙인 뒤 넣는다(`SetModel`이 진단 표지를 비운다).
- 자가 검사: 캔버스가 있고 노드 Element 수가 표본 노드 수(9)와 같고 연결선 표가 표본 간선 수(10)와 같다. 갤러리는 쪽을 보인 직후(창 배치 전) 검사를 부르므로 캡처가 있으면 캡처(창 그리기)가 실제 크기로 배치하고 `GalleryNodeGraph.ppm`을 남긴다 — 첫 배치가 처음 전체 보기를 정하므로 다른 크기로 먼저 놓지 않는다. 캡처가 없으면(창 없는 시험) 배치 전일 때 캔버스 기본 크기로 한 번 놓는다. `--self-test` 캡처를 직접 보고 확인한다.

**시험(EditorTests `GraphView_*`).**
- 배치: 고정 글자 크기로 노드 크기·핀 줄·위젯 상자·끝점(입력 x = 14, 출력 x = 폭 − 14, 줄 세로 중앙), 이름 없는 흐름 핀(간격 칸 남음), 띠·오류·화살표 줄, 편집기 크기 반영, 음수 크기 거부.
- 보일 핀: 고급 핀(숨김·연결된 것은 보임·펼침), 표시 방식 셋(흐름 핀은 늘 보임·연결 없는 출력은 셋째에서 숨음·Hidden 정책 입력), 화살표 줄은 "모두"에서만, 고아 핀 빨강·끝에 키 순, 자리 노드 핀(간선 끝·retained 키 순), 핀 목록 실패 노드(Error 로그·오류 줄).
- 시각 등록표: 조회 순서 셋·와일드카드 색·자리 노드 빨강·중복 등록·미등록 도메인 거부.
- 캔버스: 주 그래프 노드 Element 수, 노드 하나 이동 → 어느 노드도 다시 채우지 않고(위치만) 닿은 연결선만 다시 만듦(연결선은 NG5b2), 간선 추가 → 양 끝만 다시 채움, 그래프 전환 → 다시 만듦, 화면 밖 노드의 끝점·상자 있음, 적중(핀 위젯·slot 여백은 노드·빈 곳, LowDetail에서 핀 적중 끔), 측정 상자로 전체 보기, 진단 표지.
- 연결선: 접선 식(앞·뒤·clamp·방향 인자), 분할 평탄도·끝점 일치, hover(가까움·먼 점·bbox 밖·close 표지 — trigger 밖·close 안), 가까운 끝, 강조 집합(출력 하나에 선 셋 — 선 하나 hover면 그 선만 강조)·약화 색과 두께·시간 비율(수동 시계 — 핀 0·0.75·1.35초, 연결선 0·0.3·0.6초)·fade 뒤 타이머 해제, 화면 밖 선(끝이 움직여도 다시 나누지 않음), 노드 지우기(선·hover 선 빠짐)·그래프 바꾸기·모델 떼기, 켜고 끄기 모양, 비활성(색 ×0.5·두께 0.5·통과 핀 제외)·고아 빨강.
- 갤러리 쪽: 만들기(셰이퍼 없으면 NotReady와 Error 로그 하나)·표본 모양·자가 검사·쪽 소멸(Inspector 갤러리 시험 방식). 셸 확장 등록은 셸 `--self-test`가 확인한다(갤러리가 등록된 쪽을 모두 열어 자가 검사를 부른다).

#### NG5c 세부

**추가 결정(권장안으로 확정).**
- GD-V20 선택 집합은 캔버스가 쥔다(UE `FGraphSelectionManager` — 패널 하나에 하나). 노드 id 목록이고 문서·undo에 들지 않는다(UE도 그래프 선택은 transaction 밖). 그래프를 바꾸면 비운다. 사라진 노드는 동기화에서 빠진다(`DocumentReloaded` 뒤에는 남은 id만). 바뀌면 `OnSelectionChanged`를 한 번 부른다(같은 집합이면 부르지 않는다).
- GD-V21 dead zone은 누른 뒤 포인터 이동 길이의 합(창 px — UE `TotalMouseDelta`, 변위가 아니라 경로 길이)이 `PointerDragThreshold`(5 — UE `GetDragTriggerDistance` 기본과 같다) 이하인지다. GD-V9의 문턱 측정 방식을 이것으로 정한다.
- GD-V22 노드 drag는 모델 bracket 하나다(UE는 끄는 동안 transaction 없이 옮기고 놓을 때 되돌려 다시 옮기며 transaction 하나를 연다 — `FinalizeNodeMovements`). dead zone을 벗어난 첫 이동에서 `BeginInteraction`(제목 노드 하나 Loc("GraphView.MoveNode", "Move Node"), 여럿 Loc("GraphView.MoveNodes", "Move Nodes")), 이동마다 `UpdateInteraction`(선택 노드마다 `SetLayout` — 지금 배치를 복사해 위치만 바꾼다), 놓으면 `CommitInteraction`(undo 하나), Esc는 `CancelInteraction`(UE에 없는 개선 — 원래 자리로), capture를 잃으면 commit(UE `OnMouseCaptureLost` → `FinalizeNodeMovements`).
- GD-V23 층 구조에 맨 위 덧층(`GraphOverlayLayer` — 비공개, 포인터 안 받음)을 더한다: [주석 층(NG6), 연결선 층, 노드 층, 덧층]. marquee 사각형을 그린다(NG5d 미리보기 선 자리).
- GD-V24 키는 캔버스 `OnKeyEvent`가 직접 받는다(Delete·Ctrl+A·Home·Esc·방향키). NG5f가 셸 명령 결합으로 옮긴다(같은 동작 함수를 부른다).

**누름 대상(왼쪽 버튼, UE `SNodePanel::OnMouseButtonDown` 815–860행·`SGraphPanel` 1034–1124행).** `HitTestGraph` 결과로 나눈다.
- 노드(핀 위젯 밖): capture하고 그 노드를 누른 노드로 둔다. 잡은 자리(그래프 점 − 노드 위치)를 기억한다.
- 핀: NG5d 자리(연결 drag). NG5c에서는 아무것도 하지 않는다(처리됨, capture 없음 — 노드 drag도 marquee도 아니다).
- 연결선·빈 곳: marquee를 시작하고 capture한다(연결선 누름의 다시 잇기는 NG5d — UE `IsConnectionRelinkingAllowed`). 종류는 누를 때 수식키로 정한다(UE `FMarqueeOperation::OperationTypeFromMouseEvent`): Ctrl 반전, 아니면 Shift 더하기, 아니면 Alt 빼기, 아니면 바꾸기.
- 몸짓은 누른 포인터(source·user·pointer id)의 이동·놓기만 본다. 다른 사용자·손가락의 사건은 몸짓에 들지 않는다(UE는 마우스 하나 — 개선).
- 왼쪽 몸짓 중의 다른 버튼은 무시한다(UE의 왼쪽+오른쪽 확대는 가져오지 않는다 — 11.2절).

**이동(capture 중).** 이동 길이를 더한다(GD-V21).
- 가장자리 자동 pan(UE `ComputeEdgePanAmount` 494–530행): 패널 로컬 커서가 가장자리에서 30 안(밖 포함)이면 축마다 2 × (30 − 거리)^0.6, 최대 200(패널 px)만큼 그 쪽으로 옮기고 배율로 나눠 `viewOffset`에 더한다. 이동 사건마다 한 번이고 dead zone 검사보다 먼저다(UE `OnMouseMove` 959행 `UpdateViewOffset` — dead zone 안에서도 옮기고, 멈춰 있으면 옮기지 않는다). 취소·실패한 몸짓(Ended)은 옮기지 않는다. 노드 drag와 marquee 둘 다다(UE는 읽기 전용이면 marquee 자동 pan도 없다 — Rocks는 marquee에서는 읽기 전용이어도 옮긴다).
- 노드 drag: dead zone 밖이고 모델이 읽기 전용이 아니면 시작한다. 누른 노드가 선택되지 않았으면 Ctrl·Shift는 더하고 아니면 그 노드만 선택한다(UE `StartDraggingNode` — 수식키는 dead zone을 벗어난 그 이동 사건의 것, 978행). 선택 변경 처리기가 몸짓을 취소하거나 모델·그래프를 바꾸면 drag를 열지 않는다. 기준 노드의 새 자리 = 그래프 커서 − 잡은 자리를 격자 16(`GraphSnapGridSize` — UE `GridSnapSize` 기본)에 반올림해 맞추고, 차(새 자리 − 기준 노드 지금 자리)가 0이 아니면 선택 노드 모두를 그만큼 옮긴다(UE 969–1018행 — 다른 노드는 격자에 맞추지 않고 같은 차만 더한다). `BeginInteraction`이 실패하면(Busy 등) 원인과 Warning 하나를 남기고 이 몸짓은 옮기지 않는다. `UpdateInteraction`이 실패하면 그 이동만 버린다(bracket은 열린 채 — 다음 이동이 다시 시도). 원인과 Warning은 몸짓마다 처음 한 번만 남긴다.
- marquee: 끝점을 그래프 커서로 바꾸고 영향 노드를 다시 구한다 = 측정 상자가 사각형과 겹치는 노드(UE `FindNodesAffectedByMarquee` — 포함이 아니라 겹침, 측정 전 노드는 뺀다). 선택 미리보기(지금 선택에 종류를 적용한 집합 — UE `SGraphPanel` 280–286행)로 그린다.

**놓기(왼쪽 버튼, UE 1105–1165행).**
- 노드 drag 중이면 commit한다. commit이 실패하면 원인과 Warning을 남기고, bracket이 아직 열려 있으면 `CancelInteraction`으로 되돌린다(열린 채 두면 모델이 계속 Busy다 — 원래 자리로). 놓을 때 bracket이 이미 닫혀 있으면(밖에서 취소) 끈 결과는 없다는 Warning을 남긴다.
- dead zone 안이면: 누른 노드가 있으면 클릭 규칙(Shift 더하기, 아니면 Ctrl 반전, 아니면 그 노드만 — UE `ClickedOnNode`, 수식키는 놓을 때의 것 1125행), 빈 곳·연결선이면 선택을 비운다.
- dead zone 밖 marquee면 종류대로 선택을 바꾼다(바꾸기 = 영향, 더하기 = 합, 빼기 = 차, 반전 = 대칭차 — UE `ApplyMarqueeSelection`).
- capture를 놓는다.

**Esc·capture 상실.** Esc는 노드 drag를 취소(원래 자리)하고 marquee를 버린다(선택 그대로). 몸짓이 없으면 Esc는 처리하지 않는다. capture를 잃으면 노드 drag는 commit하고(실패면 놓기와 같이 되돌린다) marquee는 버린다(선택 그대로). 캔버스가 drag 중에 부서지거나 `SetModel`·`SetGraph`로 바뀌면 bracket을 취소한다(모델은 캔버스보다 오래 살 수 있다). `CancelInteraction()`(공개)은 Esc와 같다(NG5f 셸 `CancelDocumentInteractions`가 부른다). 모델이 밖에서 bracket을 취소하면(`InteractionOpen` 거짓) 다음 이동에서 몸짓을 끝낸다(다시 열지 않는다). 취소·실패한 몸짓은 버튼을 뗄 때까지 아무것도 하지 않고 capture만 쥔다(뗄 때 놓는다).

**그리기.**
- 노드 층 그리기 순서: 선택되지 않은 노드(그래프 순서) → 선택 노드(그래프 순서). marquee 중에는 미리보기 집합으로 나눈다(UE 291–316행 — 끄는·선택한 노드가 늘 위). 적중은 그리기 역순이다.
- 선택 노드는 노드 층의 공통 그림자 대신 자기 그림자와 선택 테두리를 그린다(GD-V17): 본문 바깥 2(그래프 단위)에 두께 2(바깥 상자 = 본문 + 4, 외곽선은 안쪽으로 — 모서리 반지름은 본문 + 4), 외곽선 색이 곧 선택 색이고(브러시 tint는 외곽선에 곱하지 않는다), 색은 UE 선택 그림의 주황(sRGB 238·170·0 — `BlackGlass_ExitNode_ShadowSelected.png`, 일반 노드용 `RegularNode_shadow_selected.png`는 로컬 클론에 없다 — `GraphNodeStyle::selectionColor`). LowestDetail에서도 그린다.
- marquee는 덧층이 흰색 1 px 점선 사각형(선 3·틈 3, 패널 px)으로 그린다(UE `MarqueeSelection` = `Old/DashedBorder.png` 흰 점선, 채움 없음).

**키(캔버스가 키보드 초점을 받을 수 있다 — 왼쪽·오른쪽 누름에서 초점을 가져온다).**
- Delete: 선택 노드 가운데 지울 수 있는 것(등록 종류는 `CanDelete`, 자리 노드는 mutator가 정한다)을 `RemoveNodes` 하나로 `Execute`한다(제목 Loc("GraphView.DeleteNodes", "Delete Nodes"), 하나면 Loc("GraphView.DeleteNode", "Delete Node")). 지울 것이 없거나 읽기 전용이면 아무것도 하지 않는다. 실패는 원인과 Warning이다. 삭제 후 다시 잇기는 NG5f다.
- Ctrl+A: 지금 그래프 노드 전부를 선택한다. 몸짓 중에는 처리하지 않는다(놓을 때 marquee 미리보기가 덮는다).
- Home: 선택이 있으면 선택 노드 측정 상자, 없으면 전체로 `FitGraphBox`(UE `ZoomToFit(bOnlySelection)` — 빈 선택이면 전체, `GetBoundsForNodes` 1763–1815행).
- 방향키(수식키 없음): 선택 노드를 격자 16만큼 옮기는 `SetLayout` 묶음 하나를 `Execute`한다(제목 Loc("GraphView.NudgeNode", "Nudge Node") — UE `SGraphPanel::UpdateSelectedNodesPositions` 839–881행). 선택이 없거나 읽기 전용이거나 몸짓 중이면 처리하지 않는다(키는 초점 탐색으로 넘어간다 — UE와 같다). Delete도 몸짓 중에는 처리하지 않는다.
- Esc: 위 규칙.

**캔버스 추가 API.** `Selection() → const OrderedSet<Guid>&`(선택한 순서), `IsSelected(node)`, `SetSelection(Span<const Guid>)`(지금 그래프 문서에 없는 id는 버린다 — 첫 배치 전에도 된다), `ClearSelection()`, `SelectAll()`, `DeleteSelection() → GraphEditResult`, `FitSelection()`, `NudgeSelection(Vec2 graphDelta) → GraphEditResult`, `CancelInteraction()`, `SetOnSelectionChanged(handler)`(배치 안에서 사라진 노드를 뺄 때도 부른다 — 처리기는 캔버스를 다시 배치하지 않는다), 진단용 `MarqueeBox() → Optional<Box2>`(그래프 좌표 — dead zone을 벗어난 뒤만)·`NodeDragOpen()`·`PaintedNodeAt(index)`(노드 층 그리기 순서의 index번째 노드 id). 노드 Element는 `SetSelected(bool)`로 선택 그림을 켠다(노드 층이 그리기 순서를 나눈다).

**NG5f에 넘기는 것.** 모델 bracket은 모델에 하나라 지금은 캔버스가 `InteractionOpen`만 보고 자기 bracket으로 여긴다. 같은 모델을 보는 캔버스 둘(분할 보기)이 생기면 남의 bracket을 commit·취소할 수 있으므로, NG5f가 셸 명령 결합과 함께 bracket 소유 표지(`BeginInteraction`이 돌려주는 토큰 — Update·Commit·Cancel이 확인)를 더한다.

**소스 자리.** 규칙(클릭·drag 시작·marquee 적용·자동 pan·격자)은 순수 함수 `Private/GraphGestureRules`, 캔버스의 몸짓·선택·키 함수는 `Private/GraphCanvasGestures.cpp`(GraphCanvas.cpp가 1500줄이라 나눈다), 덧층은 `Private/GraphOverlayLayer`다.

**시험(EditorTests `GraphView_*` — 입력 시뮬레이션).**
- 클릭 규칙: 하나만·Shift 더하기·Ctrl 반전, 빈 곳 클릭은 비움, dead zone 안의 작은 흔들림은 클릭, 경로 길이로 잰다(왕복 이동은 변위 0이어도 drag).
- drag: 선택되지 않은 노드 drag는 그 노드만(Ctrl·Shift는 더함), 여럿 선택 drag는 같은 차, 기준 노드 격자 16 맞춤, 한 번의 drag가 undo 하나(Undo로 모두 원래 자리), Esc 취소는 문서 불변·undo 목록 불변, capture 상실은 commit, 읽기 전용 모델은 옮기지 않음(선택은 됨), 밖에서 취소된 bracket 뒤 이동은 몸짓을 끝냄.
- 자동 pan: 가장자리 안 이동은 식대로 `viewOffset`이 바뀜, 가운데는 그대로.
- marquee: 네 종류(바꾸기·Shift·Alt·Ctrl), 겹침 기준, 미리보기 순서(선택 노드가 위), Esc는 선택 불변(측정 전 노드 제외는 배치가 늘 먼저 재므로 시험하지 않는다).
- 갤러리: 표본이 Multiply를 처음부터 선택해 선택 그림(위에 그림·주황 테두리)을 캡처에 보인다(자가 검사가 확인).
- 시험 파일: 규칙 `GraphGestureRulesTests.cpp`(`GraphView_Gesture*`), 캔버스 `GraphCanvasGestureTests.cpp`(`GraphView_CanvasGesture*` — 1:1 보기에 격자 배수 자리로 노드를 놓고 시험 종류 `Test.Fixed`(CanDelete 없음)를 더한다, 읽기 전용은 핀 목록이 실패하는 종류를 늦게 등록한 고장 mutator).
- 키: Delete(지울 수 없는 종류는 남음·undo 하나), Ctrl+A, Home(선택·전체), 방향키 묶음 하나, 읽기 전용에서 Delete·방향키 무시.
- 동기화: 지운 노드는 선택에서 빠짐, 그래프 전환은 비움, 선택 변경 통지 횟수.
- 리뷰 보강: Shift drag는 더함, 노드 drag 중 자동 pan, marquee 중 capture 상실은 선택 불변, 몸짓 중 Delete·방향키·Ctrl+A 무시, 핀 누름은 몸짓·capture 없음, drag 중 `SetGraph`·`SetModel`은 bracket 취소(소멸 때 취소는 방어 코드다 — Application에 붙은 캔버스는 떼일 때 capture 상실이 먼저 와 commit된다), commit이 실패하는 모델(시험용 감싼 모델)에서 놓기·capture 상실은 bracket을 닫고 원래 자리, 다른 포인터의 이동·놓기는 무시, 놓을 때 수식키로 클릭 규칙.

#### NG5d 세부

**추가 결정(권장안으로 확정).**
- GD-V25 연결 판정은 NodeGraph 공개 함수 `CheckConnection(view, graph, output, input, scratch) → Result<ConnectCheck>`(`NodeGraph/GraphConnectCheck.h`) 하나가 한다. mutator `Connect`와 같은 규칙이다: 그래프·두 노드·두 핀(방향 포함) 존재, 이미 있는 간선, 재경유 순환, schema 판정(없으면 기본 판정), 변환 판정이면 변환 노드 종류 검사(종류가 등록되어 있고 속성 struct가 없으며 첫 입력·출력 핀이 있음, `SinglePerDocument`면 문서에 같은 종류가 없음), 그래프 한도(`MaxGraphNodes`·`MaxGraphEdges` — 바꾸기 판정은 빼는 간선을 뺀 수, 변환 판정은 노드 하나·간선 둘을 더한 수), 입력 핀의 기존 간선을 빼지 않는 판정(Make·MakeReplacingOutput·MakeWithConversion — 변환 노드 출력 → 입력 간선이 입력 핀 한도를 받는다)인데 입력 핀이 찬 경우(간선 한도). 결과 `ConnectCheck{verdict ConnectVerdict, block ConnectBlock}` — `block`이 None이 아니면 mutator가 거부하는 경우다(`MissingEnd`·`SameDirection`·`EdgeExists`·`RerouteCycle`·`ConversionInvalid`·`SinglePerDocument`·`GraphFull`·`EdgeLimit`), None이면 `verdict`가 schema 판정이다. 화면은 hover 피드백·흐림·drop 명령 고르기에 이 함수만 쓴다. 규칙이 갈라지지 않게 NodeGraph 시험이 표본 그래프의 핀 쌍 전부에 대해 `CheckConnection`의 허용 여부와 mutator `Connect` 결과가 같음을 확인한다. 두 끝의 방향이 같으면 `SameDirection`이다(입력 핀끼리 — 캔버스는 drag 시작 핀과 대상 핀의 방향으로 출력·입력을 정해 부른다).
- GD-V26 연결 drag는 놓을 때 `Execute` 하나다(제목 Loc("GraphView.CreatePinLink", "Create Pin Link") — UE `GraphEd_CreateConnection` transaction 하나). 끄는 동안 문서는 바뀌지 않는다. 연결 옮기기(NG5d2)만 bracket이다.
- GD-V27 미리보기 선은 연결선 층이 그린다(노드 아래 — UE `DrawPreviewConnector`도 연결선 층). 시작 핀마다 선 하나, 끝은 커서다(대상 핀에 붙이지 않는다 — UE `PreviewConnectorEndpoint`). 출력 핀에서 끌면 핀 → 커서, 입력 핀에서 끌면 커서 → 핀(방향 Output → Input — UE와 같다). 모양은 시작 핀의 연결선 모양(`ComputeWireLook(WireColor(도메인, 타입), 종류, false, false)`)이다.
- GD-V28 피드백 상자는 덧층의 `ui::ToolTip`(활성 테마 "ToolTip" — 툴팁 한 모양)이고 줄마다 아이콘 16과 문구다(UE `FDragConnection::HoverTargetChanged` + `SetFeedbackMessage`). 자리는 커서 + (16, 16)이고 입력 핀에서 끌면 커서 왼쪽에 둔다(UE `DecoratorAdjust` x 뒤집기). 줄은 시작 핀마다 낸 (아이콘, 문구) 가운데 겹치지 않는 것이다.
- GD-V29 끄는 동안 지금 그래프의 핀 가운데 시작 핀(어느 하나라도)과 이을 수 없는 핀(`CheckConnection` 막힘 또는 Deny)은 핀 색에 (0.25, 0.25, 0.25, 0.5)를 곱해 흐리게 그린다(UE `FKismetConnectionDrawingPolicy::SetIncompatiblePinDrawState` — UE 기본 policy는 하지 않고 Blueprint만 한다, Rocks는 모든 도메인 — 개선). 시작 핀 자신은 흐리지 않는다. drag를 시작할 때와 drag 중 노드 내용을 다시 채울 때 그 노드의 핀을 다시 판정한다.
- GD-V30 노드 몸통·빈 곳·연결선에 놓으면 `SetOnConnectionDrop(handler)`의 처리기를 부른다(인자: 그래프 점, 시작 핀 목록 — UE `DroppedOnNode`가 처리하지 않으면 `DroppedOnPanel` → `SummonContextMenu(pins)`). 메뉴는 NG5e다. 처리기가 없으면 drop은 아무것도 하지 않고 "새 노드" 피드백도 내지 않는다.

**핀 누름(왼쪽 버튼 — UE `SGraphPin::OnPinMouseDown` 425–575행).**
- 읽기 전용 모델: 처리만 하고 아무것도 하지 않는다(NG5c와 같다, UE `IsEditingEnabled`).
- 수식키 없음: 그 핀에서 바로 연결 drag를 시작하고 capture한다(UE `BeginDragDrop` — dead zone 없음). 미리보기 선이 누를 때부터 나온다.
- Alt·Ctrl·Shift는 NG5d2다(아래 NG5d2 세부 GD-V38). Shift 클릭 핀 표시(UE `MarkedPin` — Shift로 누른 두 핀을 잇기)는 NG6으로 미룬다.

**이동(연결 drag 중).** 가장자리 자동 pan은 NG5c와 같다(이동 사건마다 — UE `RequestDeferredPan`은 tick마다 옮기지만 Rocks는 멈춰 있으면 옮기지 않는다, NG5c 노드 drag와 맞춘다). 커서 자리를 `HitTestGraph`로 보아 핀이면 그 핀이 대상이다(LowDetail 이하는 핀 적중이 없어 대상이 없다 — UE도 핀 위젯이 없다). 대상이 바뀔 때만 시작 핀마다 `CheckConnection`을 다시 하고(대상별 cache), 피드백 줄을 다시 만든다:
- 대상 핀이 시작 핀이면 판정하지 않는다(UE가 건너뛴다).
- 판정별 아이콘·문구(Loc 키는 GraphView.ConnectFeedback.*): Make — Success, "Connect"(UE는 빈 문구 — 개선), MakeReplacingInput — Success, "Replace existing input connections"(UE K2 문구), MakeReplacingOutput — Success, "Replace existing output connections", MakeReplacingBoth — Success, "Replace existing connections", MakeWithConversion — Info, "Connect through a conversion node", Deny — Error, 두 핀이 같은 노드면 "Both pins are on the same node"(UE 문구 근사 — 개정 21), 기본 판정 조건(종류·타입)이 어긋나면 "Pin types are not compatible", 아니면 "Cannot connect these pins". 막힘: SameDirection — Error, "Directions are not compatible"(UE K2 문구), EdgeExists — Error, "Already connected", RerouteCycle — Error, "Would create a reroute loop", EdgeLimit — Error, "The pin accepts no more connections", ConversionInvalid — Error, "The conversion node type is not usable", SinglePerDocument — Error, "The conversion node already exists in this document", GraphFull — Error, "The graph is full", MissingEnd — 줄 없음. Deny 사유 문구는 sameNode·defaultCompatible로 고르는 근사다 — schema가 사유 문구를 주는 길(verdict.reasonCode → 문구)은 NG5e에서 정한다.
- 대상이 없고(노드 몸통·빈 곳·연결선) drop 처리기가 있으면 Plus, "Place a new node."(UE `PlaceNewNode`), 처리기가 없거나 줄이 하나도 없으면 상자를 감춘다.
- 도메인별 거부 사유 문구(`ConnectVerdict::reasonCode`)는 NG5e schema 메뉴 hook과 함께 더한다.

**놓기.**
- 대상 핀: 시작 핀마다 `CheckConnection`을 놓는 순간 다시 해서 막힘이 없고 Deny가 아닌 것만 `Connect` 명령으로 모아(간선 = 출력 → 입력) `Execute` 하나로 낸다. 하나도 없으면 아무것도 하지 않는다(피드백이 이미 알렸다). 실패는 원인과 Warning이다.
- 대상이 시작 핀 자신: 아무것도 하지 않는다(UE와 같다).
- 그 밖: drop 처리기(GD-V30)를 부른다.
- capture를 놓고 미리보기·흐림·피드백을 지운다.

**Esc·capture 상실·바깥 변경.** Esc·capture 상실·`CancelInteraction()`은 연결 drag를 버린다(문서 불변 — UE drag 취소). drag 중 모델이 바뀌면(남의 변경·undo) 다음 배치에서 시작 핀이 아직 있는지 보고 없는 핀은 뺀다. 남은 시작 핀이 없으면 몸짓을 끝낸다(Ended — 버튼을 뗄 때까지 capture만 쥔다). 판정 cache는 버리고 흐림은 다시 판정한다. `SetModel`·`SetGraph`는 NG5c와 같이 몸짓을 취소한다.

**캔버스 추가 API.** `SetOnConnectionDrop(ConnectionDropHandler)`(`Delegate<void(Vec2 graphPoint, Span<const GraphPinRef> pins)>` — 처리기 안에서 캔버스를 바꿔도 된다, 캔버스가 쥔다), 진단용 `ConnectDragOpen()`·`ConnectTarget() → Optional<GraphPinRef>`·`ConnectFeedbackCount()`(피드백 줄 수)·`ConnectFeedbackText(index) → const Text*`·`IsPinDimmed(GraphPinRef)`. 노드 Element는 `SetPinDimmed(direction, index, bool)`·`ClearPinDimming()`·`PinDimmed(direction, index)`로 흐림을 쥔다(내용을 다시 채우면 지워진다 — 캔버스가 다시 넣는다). 연결선 층은 `SetPreviewWires(Span<const GraphPreviewWire>)`(시작·끝 패널 점, 두 방향, 모양)를 받는다.

**NG5d2(개요 — 세부는 아래 NG5d2 세부).** 핀 누름 수식키(UE 438–545행): Alt는 그 핀의 연결을 모두 끊는다(`Execute` 제목 Loc("GraphView.BreakPinLinks", "Break Pin Links")), Ctrl·Shift는 연결이 있으면 건너편 핀들에서 연결 drag를 시작한다 — Ctrl은 이 핀의 연결을 끊어 옮기고(bracket: 누를 때 끊기 → 놓을 때 잇기 → commit, Esc·capture 상실은 되돌림 — UE는 누를 때 끊어 취소해도 끊긴 채다, 개선), Shift는 끊지 않고 복사한다. 연결선 누름(UE `SGraphPanel::OnMouseButtonDown` 1039–1093행): Alt는 그 연결선 하나를 끊는다(`BreakSinglePinLink` — 자르기 선이 생기는 NG6에서 UE처럼 놓을 때로 옮긴다), Ctrl은 커서에 가까운 끝을 끊고 다른 끝 핀에서 연결 drag를 시작한다(UE `OnMouseDownDisconnectClosestPinFromWire` — bracket, 위와 같은 되돌림), 수식키 없는 누름은 NG5c marquee 그대로다(UE `IsConnectionRelinkingAllowed` 기본 거짓).

**소스 자리.** 연결 판정 `Runtime/NodeGraph/Public/NodeGraph/GraphConnectCheck.h`·`Private/GraphConnectCheck.cpp`, 캔버스 연결 drag `Private/GraphCanvasConnect.cpp`, 피드백 문구·아이콘 고르기는 순수 함수 `Private/GraphConnectFeedback`(시험이 글꼴 없이 돈다), 미리보기 선은 연결선 층.

**시험.**
- NodeGraph `NodeGraph_ConnectCheck*`: 막힘 다섯 종류, schema 판정 전달(바꾸기·변환·Deny), 기본 판정, mutator `Connect`와의 행렬 일치(표본 그래프의 모든 출력 × 입력 핀 쌍).
- 피드백 규칙 `GraphView_ConnectFeedback*`: 판정·막힘마다 아이콘·문구, 겹친 줄 하나로, 대상 없음과 처리기 유무.
- 캔버스 `GraphView_CanvasConnect*`(NG5c 시험 무대): 출력 → 입력 drag가 간선 하나·undo 하나, 입력 → 출력 drag, 찬 입력 핀은 바꾸기(이전 간선이 빠짐), 종류가 다른 핀은 Deny(문서 불변·피드백 Error), 흐림(Flow 핀이 흐리고 같은 타입 입력 핀은 흐리지 않음, 시작 핀 제외, 끝나면 지움), 자기 핀에 놓기는 불변, 빈 곳·노드 몸통 drop은 처리기(그래프 점·핀)·처리기 없으면 불변, Esc·capture 상실은 불변, 읽기 전용은 drag 없음, 끄는 동안 시작 노드가 밖에서 지워지면 몸짓 끝, 끄는 동안 자동 pan, 미리보기 선 끝점(출력·입력 시작).
- 갤러리 자가 검사는 바꾸지 않는다(정지 캡처라 drag가 보이지 않는다 — 몸짓은 캔버스 시험이 맡는다).

**NG5d1 구현에서 정한 것(개정 21).**
- 흐림 판정: 시작 핀 가운데 하나라도 이을 수 있으면 흐리지 않는다(놓으면 허용된 것만 잇는다). UE는 시작 핀 하나라도 막으면 흐린다 — 여러 핀을 끄는 NG5d2에서 이을 수 있는 핀이 흐려지지 않게 개선. 판정 오류(동적 핀 함수 실패 등)인 핀은 흐리지 않고 Warning을 drag마다 한 번 남긴다(놓을 때 다시 판정한다).
- 피드백 아이콘(16 px SVG, 테마 tint): 허용 = Common/Success(AccentGreen), 변환 = 새 `Editor/Icons/GraphView/ConnectConversion.svg`(원 안 마름모와 양쪽 선, AccentBlue), 거부 = Common/Error(AccentRed), 새 노드 = 새 `Editor/Icons/GraphView/PlaceNode.svg`(노드 상자와 더하기, 전경색). 아이콘은 글자·특수문자로 대신하지 않는다(사용자 결정). 줄 안 아이콘–문구 간격 6, 줄 간격 4(패널 px), 글자 크기는 `ToolTipTextSize`.
- 피드백 상자는 덧층 자식이고 덧층 배치에서 잰다(포인터 사건·바깥 변경 뒤 다시 판정이 배치 안에서 상자를 바꿀 수 있다). 상자 만들기 실패(글꼴 없음 등)는 drag를 멈추지 않고 Warning을 drag마다 한 번 남긴다 — 문구 목록(진단 API)은 그대로다.
- 진단 API: `ConnectFeedbackText(index)`는 `Text` 값(범위 밖은 빈 Text)이고, `ConnectStartPins()`·`PreviewWireCount()`·`PreviewWireAt(index)`를 더했다. 미리보기 선 구조체는 공개 `GraphView/GraphPreviewWire.h`다.
- 놓기: 핀 밖 drop은 연결 drag 상태를 비운 뒤 처리기를 부르고(시작 핀은 복사본), 대상 핀 drop은 상태를 비운 뒤 `Execute`한다. 시작 핀이 모두 사라지면 Info 로그와 함께 몸짓을 끝낸다(Ended).
- 연결선은 늘 antialias 선이다(`WirePainter`가 `LineStyle::antialias`를 명시 — 사용자 요구 "깔끔하게").
- NG5c 시험 `GraphView_CanvasGesturePointerRules`의 핀 누름 단언을 연결 drag 시작으로 바꿨다.
- 기본 연결 판정이 같은 노드의 두 핀을 거부한다(08절 `CanConnect` — 그 시험이 같은 노드 입력 → 출력에 놓아 자기 간선이 생긴 것을 드러냈다). `ConnectCheck::sameNode`가 피드백 문구를 고른다.
- 리뷰 반영: `CheckConnection`이 변환 판정의 변환 노드 종류(`ConversionInvalid`·`SinglePerDocument`)와 그래프 한도(`GraphFull`)를 mutator처럼 보고, 변환 판정도 대상 입력 간선 한도를 받는다. mutator `InsertConversion`이 빠뜨린 노드 수 상한(08절 규칙)을 더했다. NodeGraph 일치 시험은 판정 모드 일곱(기본·Make·출력 바꾸기·양쪽 바꾸기·변환 둘·Deny)이다.
- 끄는 동안 모델이 닫히면(`OnModelClosed`) drag를 버린다(Info 로그, capture는 뗄 때 놓는다). `SetModel`·`SetGraph`는 이미 `CancelInteraction`으로 버린다.
- 바깥 변경 뒤 아직 배치하지 않은 채 핀 밖에 놓으면 시작 핀을 모델로 걸러 처리기에 준다(남은 것이 없으면 Info 로그·처리기 안 부름). 놓기 처리 중 모델은 지역 참조로 쥔다(처리기·Execute가 캔버스 모델을 바꿀 수 있다 — 처리기 자신을 바꾸는 것은 Delegate 계약상 Fatal).
- 피드백 상자를 재거나 놓지 못하면 덧층이 상자를 떼고 Warning 하나를 남긴 뒤 배치를 성공으로 끝낸다(보조 표시가 캔버스 배치를 실패시키지 않는다). 판정·모델 읽기 실패와 상자 만들기 실패의 Warning은 drag마다 따로 한 번이다.
- 판정 실패 핀의 흐리지 않음·Execute 실패 경로는 고장 주입 도구가 생기면(NG5e 노드 메뉴 시험과 함께) 시험한다.

#### NG5d2 세부

**결정(권장안으로 확정).**
- GD-V38 핀 누름 수식키는 UE `SGraphPin::OnPinMouseDown` 438–545행 순서로 고른다. 읽기 전용 모델은 모두 처리만 하고 아무것도 하지 않는다. 핀의 간선은 지금 그래프에서 그 핀(노드·키·방향)에 닿은 간선이다.
  - Alt(다른 수식키와 함께여도 Alt가 먼저 — UE와 같다): 핀의 간선을 모두 `Disconnect`로 모아 `Execute` 하나로 끊는다(제목 Loc("GraphView.BreakPinLinks", "Break Pin Links") — UE `GraphEd_BreakPinLinks`). 간선이 없으면 아무것도 하지 않는다. drag는 시작하지 않는다.
  - Ctrl(Shift와 함께여도)이고 간선이 있으면 연결 옮기기다. 시작 핀은 그 간선들의 건너편 핀(그래프 간선 순서, 중복 없음)이다. 누를 때 bracket을 열고(제목 Loc("GraphView.MovePinLinks", "Move Pin Links")) `UpdateInteraction`으로 간선을 모두 끊은 뒤 건너편 핀들에서 연결 drag를 시작한다.
  - Shift만이고 간선이 있으면 연결 복사다. 건너편 핀들에서 NG5d1 연결 drag를 시작한다(bracket 없음 — 놓을 때 `Execute` 하나 "Create Pin Link").
  - Ctrl만이고 간선이 없으면 수식키 없는 누름과 같다(그 핀에서 연결 drag — UE 119행). Shift가 있고 간선이 없으면 아무것도 하지 않는다(UE `MarkedPin` — NG6).
- GD-V39 연결선 누름(UE `SGraphPanel::OnMouseButtonDown` 1039–1093행, 자르기 끔): Alt는 그 간선 하나를 `Execute`로 끊는다(제목 Loc("GraphView.BreakPinLink", "Break Pin Link") — UE `GraphEd_BreakSinglePinLink`). Ctrl은 연결선 옮기기다: 커서에 가장 가까운 선 위 점이 출력(시작) 끝에 더 가까우면 출력 끝을 떼고 입력 핀에서, 아니면 입력 끝을 떼고 출력 핀에서 연결 drag를 시작한다(UE `GetBestPinFromHoveredSpline`·`OnMouseDownDisconnectClosestPinFromWire` — 커서에 가까운 끝을 다시 꽂는다). bracket 제목은 Loc("GraphView.MovePinLink", "Move Pin Link")이다. Alt·Ctrl이 함께면 Alt다. Shift·수식키 없는 연결선 누름은 NG5c marquee 그대로다. 읽기 전용 모델의 Alt·Ctrl 연결선 누름도 marquee다(UE도 편집 불가면 끊지 않고 넘긴다).
- GD-V40 `HitTestGraph`의 Wire 결과는 `edge`와 함께 커서에 가까운 끝의 방향을 `direction`에 담는다(선 위 가장 가까운 점에서 시작·끝까지 거리 — `TestWireHover`의 `startDistanceSquared`·`endDistanceSquared`, 같으면 Output). node·pin은 비운다.
- GD-V41 옮기기 놓기(bracket):
  - 대상 핀: 끊긴 상태에서 시작 핀마다 `CheckConnection`을 다시 해서 허용된 것의 `Connect`를 `UpdateInteraction` 하나로 더하고 `CommitInteraction`한다(undo 하나에 끊기·잇기). 허용된 것이 없으면 끊기만 commit한다(UE — 누를 때 끊은 것은 남는다). 잇기 갱신이 실패하면 Warning과 함께 bracket 전체를 되돌린다(끊기만 남기지 않는다 — 고른 것은 옮기기다).
  - 핀 밖: 끊기를 commit한 뒤 drop 처리기를 부른다(UE도 끊긴 뒤 메뉴 — NG5e 메뉴가 건너편 핀들에서 새 노드를 잇는다). 처리기가 없으면 끊기만 commit한다.
  - commit 실패는 NG5c 노드 drag와 같다(Warning, 열려 있으면 되돌림).
- GD-V42 옮기기 되돌림: Esc·capture 상실·`CancelInteraction()`·`SetModel`·`SetGraph`·시작 핀이 모두 사라짐은 bracket을 `CancelInteraction`으로 되돌린다(문서는 누르기 전 그대로 — UE는 누를 때 끊어서 취소해도 끊긴 채다, 개선). 밖에서(셸 `CancelDocumentInteractions`) bracket이 취소됐으면 다음 이동·놓기에서 Info 로그와 함께 몸짓을 끝낸다(Ended — 다시 열지 않는다, 놓기는 아무것도 하지 않는다). 끄는 동안 모델이 닫히면 NG5d1처럼 drag를 버린다(닫힌 모델의 bracket은 모델이 이미 버렸다).
- GD-V43 bracket을 열지 못하거나(다른 bracket이 열림 등) 끊기 갱신이 실패하면 Warning을 남기고 drag하지 않는다(연 bracket은 되돌린다). 간선 목록을 읽지 못한 Alt·Ctrl·Shift 누름도 Warning과 함께 아무것도 하지 않는다.

**캔버스 API.** 진단용 `ConnectMoveOpen()`(옮기기 bracket을 쥔 연결 drag인지)을 더한다. 시작 핀 여러 개는 NG5d1 상태(`ConnectStartPins()`·미리보기 선·흐림·피드백)를 그대로 쓴다.

**소스 자리.** 핀·연결선 누름 수식키 고르기는 순수 함수 `Private/GraphPinPressRules`(누름 종류 = 수식키 × 간선 유무 × 읽기 전용 — 시험이 캔버스 없이 돈다), 간선 모으기·옮기기 bracket은 `Private/GraphCanvasConnect.cpp`.

**시험.**
- 규칙 `GraphView_PinPressRules`: 수식키 조합(없음·Alt·Ctrl·Shift·Ctrl+Shift·Alt+Ctrl) × 간선 유무 × 읽기 전용의 누름 종류, 연결선 누름 종류.
- 캔버스 `GraphView_CanvasConnectBreak*`: Alt 핀은 간선 모두 끊김·undo 하나(undo하면 복원)·drag 없음, 간선 없는 핀·읽기 전용은 불변. Alt 연결선은 그 간선만 끊김·undo 하나.
- 캔버스 `GraphView_CanvasConnectMove*`: Ctrl 핀 누름이 문서에서 간선을 빼고(bracket 열림) 시작 핀은 건너편 핀들·미리보기 선 수가 같음, 같은 타입 다른 입력 핀에 놓으면 간선이 옮겨지고 undo 하나(undo하면 원래 간선), 빈 곳 drop은 끊기 commit·처리기 호출(건너편 핀), 이을 수 없는 핀에 놓으면 끊기만 commit, Esc·capture 상실은 원래 그대로·undo 없음, 밖에서 bracket 취소 뒤 이동은 Ended·놓아도 불변, 끄는 동안 `SetModel`은 되돌림, 간선 없는 Ctrl은 보통 drag. Ctrl 연결선: 입력 끝 가까이 누르면 출력 핀에서 drag(간선 빠짐), 출력 끝 가까이면 입력 핀에서, 놓으면 옮기기, Esc 되돌림.
- 캔버스 `GraphView_CanvasConnectCopy`: Shift 핀은 문서 불변으로 건너편 핀에서 drag, 놓으면 새 간선이 더해지고 원래 간선 유지, 간선 없는 Shift 핀은 drag 없음. Shift 연결선 누름은 marquee.
- NG5d1 `GraphView_CanvasConnectModifierPress`(수식키 무시)는 이 시험들로 바꾼다. `GraphView_CanvasWire*`에 Wire 적중의 가까운 끝 방향을 더한다.

**NG5d2 구현에서 정한 것(개정 23 — 리뷰 반영).**
- 몸짓 중 Esc는 쥔 수식키와 상관없이 취소한다(Ctrl 옮기기·Shift 복사 drag 중 수식키를 쥔 채 Esc — UE drag-drop Escape도 수식키를 보지 않는다). 몸짓이 없을 때의 Esc는 그대로 수식키 없는 것만 받는다.
- 옮기기 핀 밖 drop은 끊기 commit이 성공했을 때만 drop 처리기를 부른다(실패해 되돌렸으면 Info 로그 — 원래 간선 + 새 연결이 되지 않게).
- 움직이지 않고 누른 핀에 그대로 놓아 시작 핀이 모두 다시 이어지면 bracket을 되돌린다(순 변화 없는 undo를 남기지 않는다 — UE는 끊기·잇기 두 transaction). 연결선 옮기기는 누른 핀이 없어 해당하지 않는다.
- 놓을 때 판정 자체가 실패한 시작 핀이 있으면(거부와 다르다) 옮기기를 되돌린다(Info 로그).
- 누를 때의 끊기가 핀 목록을 바꿀 수 있어(값 없는 고아 핀은 마지막 간선이 끊기면 사라진다, 간선을 보는 동적 핀) 옮기기 시작 뒤 다음 배치에서 시작 핀을 다시 본다. 시작 핀을 모두 잃어 배치 안에서 bracket을 되돌리면 같은 배치에서 노드·간선 동기화를 한 번 더 돈다(되돌린 간선·고아 핀이 다음 무효화를 기다리지 않게).
- 끊기 통지 처리기가 캔버스 모델을 바꿨으면 옮기기를 되돌리고 drag하지 않는다(Warning).
- 남은 일: bracket 소유 확인은 `InteractionOpen()`뿐이다(밖에서 취소된 뒤 같은 모델에 다른 bracket이 열리면 구별하지 못한다 — NG5c 노드 drag와 같다, 모델에 bracket id가 생기면 함께 바꾼다).
- 시험(EditorTests): `GraphView_PinPressRules`, `GraphView_CanvasConnectBreak`·`_ModifierReadOnly`(핀·연결선)·`_Move`(수식키 쥔 Esc, 그대로 놓기, 시작 핀 둘, 다른 bracket이 열림)·`_MoveWire`·`_MoveEnds`(모델 닫힘·SetGraph)·`_MoveLosesPins`(고아 핀 하나 잃음·모두 잃음)·`_Copy`(Shift 쥔 Esc, 시작 핀 둘), `GraphView_CanvasWireShape`에 Wire 적중의 가까운 끝 방향(꺾은선·곡선).

#### NG5b4 세부

사용자 요구(2026-12-13): "노드 디자인에 신경써 지금은 너무 안 이쁨", "ui에 그라데이션 넣지 말고 깔끔하게", "선은 curve/line(유니티 노드 그래프 같은 직선 위주 끝부분 꺾어 주는 형태)을 선택할 수 있도록, 기본은 지금처럼 커브". UE 노드 모양(GD-V13 근사)을 기준선으로 두되 UI 개선 원칙(UE는 기준선)에 따라 평면 모양으로 바꾼다. 값은 시작값이고 확대 캡처를 직접 보며 다듬은 최종값을 구현 뒤 이 절에 적는다.

**결정(권장안으로 확정).**
- GD-V31 평면 노드: 노드 그림 어디에도 그라데이션을 쓰지 않는다(제목 색 칸 color spill 근사 `titleSpillEndAlpha` 삭제). 본문은 불투명 단색(시작값 선형 (0.024, 0.024, 0.024, 1) — sRGB #2B2B2B)과 1 그래프 단위 테두리(`bodyBorderColor` 선형 (0.006, 0.006, 0.006, 1), `bodyBorderWidth` 1)이고 반경은 4다. 제목 칸은 위 모서리만 둥근 단색이고 색은 도메인 제목색의 RGB에 `titleColorScale`(시작값 0.35)을 곱한 불투명 색이다(UE 밝은 파랑 제목은 흰 제목 글자와 대비가 낮다 — 개선). 비활성은 지금 배율(GD-V13 UE 값)을 그대로 곱한다.
- GD-V32 그림자 없음: 흐린 그림자(`TryAddBoxShadow`)는 그라데이션처럼 보이므로 기본 모양에서 뺀다(`shadowSize` 기본 0 — 0이면 노드 층·선택 노드 모두 그림자를 그리지 않는다). 노드 경계는 테두리가 맡는다. 선택은 주황 외곽선만이다(간격 2·두께 2 그대로).
- GD-V33 핀 그림: 데이터 핀은 원만이다(UE VariantA 원 옆 작은 화살표 근사 삭제 — `dataPinArrowSize` 0이면 그리지 않는다). 원 지름은 그림 상자 높이(11)에서 1을 뺀 10, 끊김 고리 두께 1.5 그대로. 흐름 핀 오각 화살표는 그대로다.
- GD-V34 아래 줄: 오류·경고·비활성 띠·고급 화살표 줄 가운데 노드 맨 아래 줄은 본문과 같은 반경으로 아래 모서리를 둥글게 한다(지금은 네모 줄이 둥근 본문 모서리 밖으로 나온다). 오류 줄 시작값 sRGB #B83A2E·글자 흰색, 경고 줄 sRGB #D9A400·글자 sRGB #1A1A1A(노랑 위 흰 글자는 대비가 낮다 — 개선), 비활성 띠는 지금 단색 그대로.
- GD-V35 말풍선: 어두운 단색 상자(sRGB #3A3A3A, 1 단위 테두리 sRGB #555555, 반경 4)와 밝은 글자(sRGB #E6E6E6)다(지금 밝은 회색 상자는 어두운 캔버스에서 튄다).
- GD-V36 연결선 모양 `GraphWireShape{Curve, Line}`(공개, `GraphWireCurve.h`): `GraphCanvas::SetWireShape(shape)`·`WireShape()`, 기본 Curve(UE 곡선 그대로). Line은 꺾은선 네 점이다: 시작, 시작에서 핀 방향(출력 +x·입력 −x — 곡선 접선 방향 규칙과 같다)으로 `GraphWireLineStub`(16 그래프 단위 × 확대 배율) 나간 점, 끝에서 같은 규칙으로 나간 점, 끝. 뒤로 가는 선(끝 x < 시작 x)도 꺾임은 핀 바깥쪽이고 가운데 선분이 거꾸로 건넌다(Unity Graph View 근사). 두 꺾임은 반경 `GraphWireLineCornerRadius`(6 그래프 단위 × 확대 배율, 이웃 선분 길이의 절반 이하) 원호로 둥글게 한다(선분 목록에 원호 점 — 뒤로 가는 선의 예각 꺾임에서 선 이음 miter가 튀지 않는다). 곡선 자료 `GraphWireCurve`에 모양을 함께 담아(`shape` 필드 — Line이면 `points`가 꺾은선 네 점) 그리기(선분 목록)·hover 적중(선분 거리)·화면 밖 판정(상자)·미리보기 선이 같은 모양을 쓴다. 모양을 바꾸면 연결선 선분을 모두 다시 만든다.
- GD-V37 갤러리 쪽 위 줄에 연결선 모양 고르기(`TextComboBox` — Curve·Line, Loc 문구)를 둔다. 편집기 사용자 설정 저장은 편집기 설정 체계(Config/CVar)가 화면 설정을 다룰 때 더한다.

**시험.** 배치·모양 함수 시험(EditorTests `GraphView_*`): Line 네 점(앞으로·뒤로·입력 시작 미리보기), 상자, 선분 목록(원호 점·짧은 선분의 반경 줄임), hover 거리(꺾임 근처·가운데 선분), 확대 배율에 따른 꺾임 길이, 모양 바꾸기 뒤 선분 재구성 횟수, 아래 줄 모서리 선택, 그림자 0이면 그림자 그리기 없음, 데이터 핀 화살표 없음. 화면은 갤러리 캡처를 확대해 직접 확인한다(두 모양 모두).

**NG5b4 구현에서 정한 것(개정 22).**
- 꺾임 길이는 32 그래프 단위다(스펙 시작값 16은 끝점이 노드 가장자리에서 14 안쪽 — 핀 slot 여백 10 + 위젯 안쪽 4 — 이라 노드 밖으로 2만 보였다. 32면 18이 보인다). 꺾임 반경 6, 꺾임 하나는 6 선분이다.
- 둥근 꺾임은 꺾임 점을 제어점으로 둔 2차 Bezier다(원호 대신 — 네 점 상자 안에 머물러 화면 밖 판정 상자가 그대로 맞다). hover는 둥근 꺾임까지 나눈 점(최대 16)의 선분 거리다.
- 데이터 핀 원은 연결선 끝점 쪽 가장자리에 붙는다(입력 왼쪽·출력 오른쪽 — 화살표를 빼면서 선이 원에 닿게).
- 비활성 노드 테두리는 본문처럼 테두리 알파 × `disabledBodyAlpha`(0.5)다. LowestDetail 제목 칸도 같은 단색 칸이다(글자만 숨긴다).
- 비활성 띠가 맨 아래 줄이면(오류 줄·고급 화살표 줄 없음) 아래 모서리를 max(본문 반경 − 띠 좌우 여백, 0)으로 둥글게 한다(띠가 여백만큼 안쪽이라). 고급 화살표 줄은 바탕을 칠하지 않는다(본문 위 화살표만 — 모서리 처리 불필요).
- `GraphNodeStyle`에서 `dataPinArrowSize`·`titleSpillEndAlpha`·`issueTextColor`를 지우고 `dataPinDiameter`(10)·`errorTextColor`·`warningTextColor`·`bodyBorderColor`·`bodyBorderWidth`·`titleColorScale`·`bubbleBorderColor`·`bubbleBorderWidth`를 더했다.
- 꺾은선 미리보기(연결 drag)에서 두 끝의 가로 차가 꺾임 길이 둘보다 짧으면 가운데 선분이 뒤로 접힌다. Unity Graph View도 같으므로 그대로 둔다.
- 갤러리 self-test는 곡선 캡처(`GalleryNodeGraph.ppm`) 뒤 고르기로 꺾은선으로 바꿔 `GalleryNodeGraphLine.ppm`을 남기고 곡선으로 되돌린다. 두 캡처를 확대해 직접 확인했다(평면 본문·테두리·제목 단색·원 핀·어두운 말풍선·경고 줄 어두운 글자·둥근 꺾임).
- 시험(EditorTests): `GraphView_WireLinePoints`·`GraphView_WireLineFlatten`·`GraphView_WireLineHover`(꺾은선 계산), `GraphView_CanvasWireShape`(모양 바꾸기·재분할·적중·확대), `GraphView_NodePaintFlat`(그라데이션·그림자 없음, 테두리, 제목 단색, 삼각형 없음, 아래 줄 모서리), `GraphView_NodePaintDisabled`(테두리 알파 0.8 × 0.5, 띠 아래 모서리), `GraphView_NodePaintPinCircles`(원 자리), `GraphView_NodePaintIssueRowsAndBubble`(경고·오류 줄 색·글자색, 말풍선 테두리), `GraphView_NodePaintLayerShadow`(노드 층 그림자 끔·켬), `GraphView_GalleryPageShowsSample`(고르기가 캔버스 모양을 바꿈).

