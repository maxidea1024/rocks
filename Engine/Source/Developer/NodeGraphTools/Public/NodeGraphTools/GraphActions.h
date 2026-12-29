#pragma once

#include <Base/NumericLimits.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <NodeGraph/GraphCommand.h>
#include <NodeGraph/GraphDocument.h>
#include <NodeGraph/GraphIdSource.h>
#include <NodeGraph/GraphSchema.h>

// 노드 생성 메뉴의 항목 모으기·명령 만들기다(Docs/Design/NodeGraph 11.4절 NG5e 세부 GD-V44–GD-V48,
// UE GetGraphContextActions·FEdGraphSchemaAction_NewNode). 화면 없이 돈다: 화면은 모은 항목을
// 보이고(검색 점수는 GraphActionSearch.h), 고른 항목의 명령을 모델에 Execute 하나로 보낸다.
//
// 사용 예(빈 곳 오른쪽 클릭):
//   GraphMenuQuery query;
//   query.view = &view;
//   query.graph = graphId;
//   query.position = clickPoint;
//   Array<GraphActionEntry> actions(scratch);
//   if (auto collected = CollectGraphActions(query, scratch, actions); !collected) { ... }
//   GraphCommandList commands(scratch);
//   auto built = BuildGraphActionCommands(query, actions[chosen], ids, scratch, commands);
//
// 수명: 항목의 문자열은 등록 서술·schema 정적 data를 빌린다 — 등록표가 바뀌기 전까지만 쓴다.
namespace rocks::nodegraph {

// 메뉴 항목 종류다.
enum class GraphActionKind : uint8 {
    // 등록 노드 종류 하나를 더한다(공통 층이 명령을 만든다).
    NodeType,
    // 도메인 항목이다(schema BuildMenuActionCommands가 명령을 만든다).
    Domain,
    // 화면이 스스로 더하는 주석 만들기 항목이다. CollectGraphActions는 담지 않고
    // BuildGraphActionCommands는 InvalidArgument로 거부한다(상자 크기를 화면이 안다).
    Comment,
    // 화면이 스스로 더하는 여기에 붙이기 항목이다(Comment와 같은 규칙 — 클립보드를 화면이 안다).
    Paste
};

// 메뉴 항목 하나다(UE FEdGraphSchemaAction).
struct GraphActionEntry {
    GraphActionKind kind = GraphActionKind::NodeType;
    StringView displayName;
    // 분류 경로다("A|B").
    StringView category;
    StringView keywords;
    StringView tooltip;
    // 정렬 묶음이다(큰 값이 먼저). 노드 종류 항목은 0이다.
    int32 grouping = 0;
    // NodeType 항목의 종류다.
    Name nodeType;
    // Domain 항목의 schema 번호다.
    uint32 domainAction = 0;
    // 호스트가 더한 NodeType 항목의 값이다(예: 함수 에셋 id). 새 노드의 속성을 채울 때
    // GraphNodePrepare가 받는다. 등록 종류 항목은 0이다.
    Guid hostItem;
    // 모은 순서다(정렬의 마지막 기준 — 결정적 순서).
    uint32 order = 0;
};

// 메뉴 거르기 판정에 쓰는 시험 노드 id다(문서에 넣지 않는다 — 무작위 v4·seed 발급 id와 겹치지
// 않는 값).
inline constexpr Guid GraphActionProbeNodeId{NumericLimits<uint64>::Max(),
                                             NumericLimits<uint64>::Max()};

// 입력 핀에서 끈 메뉴의 새 노드를 그 노드 왼쪽으로 미는 거리다(UE FEdGraphSchemaAction_NewNode
// NodeDistance 60).
inline constexpr float GraphActionPushDistance = 60.0f;

// 새 노드 자리의 격자 맞춤 크기다(GD-V5 맞춤 크기 16 — UE SnapToGrid(GridSnapSize)).
inline constexpr float GraphActionSnap = 16.0f;

// query 문맥의 메뉴 항목을 정렬해 out에 담는다(out은 먼저 비운다 — GD-V45·GD-V46). 담는 것:
// 문서 도메인의 등록 종류와 공통 재경유 가운데 menu.displayName이 비지 않은 것(하위 그래프 경계·
// 접기 종류, 문서에 이미 있는 SinglePerDocument 종류는 뺀다 — fromPins가 있으면 첫 핀과 이을 수
// 있는 핀이 있는 종류만 — 기준은 자동 잇기가 받는 판정과 같고, 사이에 변환 노드를 넣어 잇는 것도
// 든다), 그리고 schema CollectMenuActions의 도메인 항목. 시험 노드는 schema
// WriteNewNodeProperties(ids null)로 속성을 채우고 끈 핀이 있으면 FitNewNodeToPin으로 그 핀에
// 맞춘다. 시험 노드 판정의 할당 밖 실패(속성 hook·동적 핀 함수 실패 등)는 그 종류를 빼고 Warning
// 하나로 모아 남긴다.
//
// 인자: query.view는 이 호출 동안만 읽는다. scratch는 핀 목록·판정 임시 할당과 out 저장에 쓴다.
// 오류: query.view가 null이거나 그래프가 없으면 InvalidArgument, 할당 실패, schema hook의 오류.
// 실패하면 out은 빈다.
ROCKS_NODEGRAPHTOOLS_API Result<void> CollectGraphActions(const GraphMenuQuery& query,
                                                          Allocator& scratch,
                                                          Array<GraphActionEntry>& out) noexcept;

// 문서 없이 domain의 노드 종류 항목을 정렬해 out에 담는다(out은 먼저 비운다 — 팔레트, 11.4.13절
// GD-V103). 메뉴에 보이는 종류의 기준은 CollectGraphActions와 같지만, 문서에 하나만 둘 수 있는
// 종류도 담는다(놓을 때 CheckGraphAction이 막는다). schema의 도메인 항목은 문서가 있어야 하므로
// 담지 않는다. 오류: 할당 실패(out은 빈다).
//
// 사용 예:
//   Array<GraphActionEntry> entries(allocator);
//   if (auto listed = CollectNodeTypeActions(registry, domain, allocator, entries); !listed) { ...
//   }
ROCKS_NODEGRAPHTOOLS_API Result<void> CollectNodeTypeActions(const NodeTypeRegistry& registry,
                                                             Name domain, Allocator& scratch,
                                                             Array<GraphActionEntry>& out) noexcept;

// 항목을 query의 자리에 놓을 수 없는 이유다.
enum class GraphActionBlock : uint8 {
    // 놓을 수 있다.
    None,
    // 문서에 하나만 둘 수 있는 종류가 이미 있다.
    AlreadyPlaced,
    // query의 첫 핀과 이을 수 있는 핀이 없다.
    NoConnection,
    // 호스트 항목이 이 문서를 다시 부른다(prepareNode가 DependencyFailed를 돌려줬다).
    CircularDependency
};

// entry를 query의 자리에 놓을 수 있는지 본다(끌어 놓기 — 11.4.13절 GD-V105). 끈 핀이 있으면
// BuildGraphActionCommands와 같은 첫 값(query.prepareNode 포함)을 넣은 시험 노드로 첫 핀과 이을 수
// 있는지 본다. 끈 핀이 없어도 호스트 항목(hostItem이 0이 아님)이면 첫 값을 채울 수 있는지 본다.
// 도메인·주석 항목은 늘 None이다. 아무것도 바꾸지 않는다.
//
// 오류: query.view null·그래프 없음 InvalidArgument, 종류가 등록되어 있지 않으면 NotFound, 첫 값
// 쓰기와 핀 목록·연결 판정의 오류, 할당 실패.
ROCKS_NODEGRAPHTOOLS_API Result<GraphActionBlock> CheckGraphAction(const GraphMenuQuery& query,
                                                                   const GraphActionEntry& entry,
                                                                   Allocator& scratch) noexcept;

// 항목을 메뉴 순서로 정렬한다(grouping 내림차순 → 분류 경로 → 이름, 문자열은 ASCII 대소문자 무시
// 뒤 byte 비교 → 모은 순서 — UE AlphabeticalNodeCompare).
ROCKS_NODEGRAPHTOOLS_API void SortGraphActions(Span<GraphActionEntry> entries) noexcept;

// 고른 항목의 명령을 out에 덧붙인다(GD-V48). NodeType: 새 id 하나로 AddNode(서술 버전·속성 — 속성
// struct가 있는 종류는 schema WriteNewNodeProperties가 쓴 Record(NodeGraph 7장 개정 40), 자리
// = query.position — 첫 끈 핀이 입력 핀이고 그 노드와 가로 거리가 GraphActionPushDistance 미만이면
// 그 노드 x − GraphActionPushDistance, 그다음 GraphActionSnap 맞춤)와 끈 핀마다 자동 잇기(새 노드
// 핀을 순서대로 보며 바로 이을 수 있는 첫 핀과 잇고, 없으면 변환 노드를 넣어 이을 수 있는 첫 핀과
// 잇는다(11.4.23절 GD-V175). 판정이 끈 핀 쪽 기존 간선을 바꾸는
// 것이면 사이에 끼운다 — 끈 입력 핀이면 기존 출처 → 새 노드 입력, 끈 출력 핀이면 새 노드 출력 →
// 기존 첫 대상을 먼저 잇는다. 이 옛 끝은 바로 이을 수 있을 때만 잇는다 — UE
// AutowireNewNode·InsertNewNode).
// 끈 핀이 {출력, 입력}이고 둘을 잇는 간선이 있으면(연결선에서 연 메뉴 — 11.4.15절 GD-V131) 그
// 간선 사이에 끼운다. 새 노드에 입력 핀과 맞는 출력이 없으면 출력 핀만 잇고 간선은 그대로 둔다.
// 잇지 못한 끈 핀은 Info, 핀 목록을 모르는 종류(노드만 더함)는 Warning으로 남긴다. Domain: schema
// BuildMenuActionCommands.
//
// 오류: query.view null·그래프 없음 InvalidArgument, 항목 종류가 등록되어 있지 않으면 NotFound,
// 속성 struct가 있는데 schema가 없으면 NotFound, 쓴 Record schema가 서술과 다르면 InvalidArgument,
// ids·out·할당 오류, schema hook의 오류. 실패하면 out에 이미 더한 명령이 남을 수 있다(호출자는
// 목록을 버린다).
ROCKS_NODEGRAPHTOOLS_API Result<void>
BuildGraphActionCommands(const GraphMenuQuery& query, const GraphActionEntry& entry,
                         GraphIdSource& ids, Allocator& scratch, GraphCommandList& out) noexcept;

// graph의 node 배치다(없으면 null). layout을 빌린다.
ROCKS_NODEGRAPHTOOLS_API const NodeLayout* FindNodeLayout(const GraphDocumentLayout& layout,
                                                          Guid graph, Guid node) noexcept;

// type 노드 하나를 properties(그 종류의 Record byte)로 만들어 out에 더한다. 자리와 끈 핀 잇기는
// BuildGraphActionCommands의 NodeType 항목과 같다. 속성을 부르는 쪽이 정할 때 쓴다(멤버를 그래프에
// 끌어 놓기 등). 돌려주는 값은 새 노드 id다.
//
// 오류: query.view null·그래프 없음 InvalidArgument, 종류가 등록되어 있지 않으면 NotFound, ids·out·
// 할당 오류. 실패하면 out에 이미 더한 명령이 남을 수 있다.
ROCKS_NODEGRAPHTOOLS_API Result<Guid> BuildPlaceNodeCommands(const GraphMenuQuery& query, Name type,
                                                             Span<const uint8> properties,
                                                             GraphIdSource& ids, Allocator& scratch,
                                                             GraphCommandList& out) noexcept;

// graph의 간선 edge(양 끝만 본다) 사이에 재경유를 넣는 명령을 out에 더한다(11.4.15절 GD-V127). 새
// 재경유의 왼쪽 위가 position에 온다(격자에 맞추지 않는다). 출력 핀이 간선 순서를 지키는 핀이면 새
// 간선이 원래 자리를 물려받는다. 돌려주는 값은 재경유의 노드 id다.
//
// 사용 예(연결선을 두 번 누름):
//   auto made = BuildInsertRerouteCommands(view, graph, edge, corner, ids, scratch, commands);
//   if (made && model->Execute(commands, title).IsSuccess()) { Select(made.Value()); }
//
// 오류: 그래프나 간선이 없으면 NotFound, 두 끝 가운데 재경유를 이을 수 없는 핀이 있으면(고아 핀
// 등) Unsupported, ids·out·할당 오류, 핀 목록·연결 판정의 오류. 실패하면 out에 이미 더한 명령이
// 남을 수 있다.
ROCKS_NODEGRAPHTOOLS_API Result<Guid> BuildInsertRerouteCommands(const GraphReadView& view,
                                                                 Guid graph, const GraphEdge& edge,
                                                                 Vec2 position, GraphIdSource& ids,
                                                                 Allocator& scratch,
                                                                 GraphCommandList& out) noexcept;

} // namespace rocks::nodegraph
