#pragma once

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Delegate.h>
#include <Core/Math/Color.h>
#include <Core/Math/Vector2.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <GraphView/GraphFindSource.h>
#include <GraphView/GraphFindTerms.h>
#include <Localization/Text.h>
#include <NodeGraph/GraphDocument.h>
#include <NodeGraph/GraphReadView.h>

// 그래프 찾기다(Docs/Design/NodeGraph 11.4.14절 GD-V113–GD-V119 — UE SFindInMaterial). 화면 없이
// 읽기 뷰에서 찾고, 결과는 문서를 가리키지 않는다.
namespace rocks::editor {

class GraphPinPresenter;
class GraphVisualRegistry;

// 찾은 핀이다(노드 줄 아래 줄).
struct GraphFindPin {
    // 이 노드에서 맞은 핀의 번호다(1부터 — 다른 핀을 빼도 그대로다).
    uint32 number = 0;
    Name key;
    nodegraph::PinDirection direction = nodegraph::PinDirection::Input;
    nodegraph::PinKind kind = nodegraph::PinKind::Data;
    LinearColor color;
    // 화면에 보일 이름이다(이름 없는 핀은 키 원문).
    Text name;
    // 값 상자의 값이다(없으면 비었다).
    Text value;
};

enum class GraphFindItemKind : uint8 {
    Node,
    Comment
};

// 찾은 노드나 주석이다.
struct GraphFindItem {
    explicit GraphFindItem(Allocator& allocator) noexcept : name(allocator), pins(allocator) {
    }

    // 결과의 번호다(1부터 목록 순서로 커진다 — 다른 것을 빼도 그대로다).
    uint32 number = 0;
    GraphFindItemKind kind = GraphFindItemKind::Node;
    Guid graph;
    // 노드나 주석의 id다.
    Guid id;
    // 노드 제목이나 주석 글이다(줄바꿈은 빈칸이다).
    Text title;
    // 이 노드만의 이름이다(GraphFindWords::name — 보통 비었다).
    String name;
    // 노드 말풍선 글이다(숨긴 말풍선도 — 줄바꿈은 빈칸이다).
    Text bubble;
    // 노드가 가리키는 다른 그래프 안에서 맞았다("Is found inside of …").
    bool inside = false;
    Vec2 position;
    // 맞은 핀이다(입력 먼저, 노드의 핀 순서).
    Array<GraphFindPin> pins;
};

// Text를 보이는 언어의 글로 바꾼다(ui::Element::ResolveDisplayText). 빈 Text(말풍선 없음, 이름 없는
// 핀)는 빈 글로 성공해야 한다.
using GraphFindTextResolver = Delegate<Result<void>(const Text& text, String& out)>;

// 찾을 문서와 노드 모양이다. 참조는 호출 동안만 쓴다.
struct GraphFindInput {
    const nodegraph::GraphReadView& view;
    const nodegraph::GraphDocumentLayout& layout;
    const GraphVisualRegistry& visuals;
    const GraphFindTextResolver& resolve;
    const GraphPinPresenter* presenter = nullptr;
    GraphFindSource* source = nullptr;
};

// 문서의 모든 그래프에서 terms와 맞는 노드·주석·핀을 out에 넣는다(비우고 채운다). 줄에
// 보이는 글(이름과 제목) 순이고 같으면 위쪽·왼쪽이 먼저다. 검색어가 없으면 빈 목록이다. 읽을 수
// 없는 노드 종류도 제목과 이어진 핀으로 찾는다. 오류: 글 만들기 실패, 할당 실패(out은 빈다).
//
// 사용 예:
//   GraphFindTerms terms(allocator);
//   (void)terms.Parse("roughness");
//   auto read = model->Read();
//   const nodegraph::GraphReadView view = read.Value().View();
//   Array<GraphFindItem> found(allocator);
//   auto done = FindInGraphs(allocator, {.view = view, .layout = read.Value().Layout(),
//                                        .visuals = visuals, .resolve = resolve}, terms, found);
ROCKS_GRAPHVIEW_API Result<void> FindInGraphs(Allocator& allocator, const GraphFindInput& input,
                                              const GraphFindTerms& terms,
                                              Array<GraphFindItem>& out) noexcept;

// nodes를 핀 없이 out에 넣는다(비우고 채운다, 순서는 FindInGraphs와 같다). 문서에 없는 id는
// 건너뛴다. 오류: FindInGraphs와 같다.
ROCKS_GRAPHVIEW_API Result<void> DescribeGraphNodes(Allocator& allocator,
                                                    const GraphFindInput& input,
                                                    Span<const Guid> nodes,
                                                    Array<GraphFindItem>& out) noexcept;

// 문서에서 사라진 노드·주석·핀을 items에서 뺀다. 핀만 맞은 노드의 핀이 모두 사라져도 노드 줄은
// 남긴다. pins가 거짓이면 핀은 보지 않는다(노드의 핀이 바뀌지 않았을 때 — 핀을 보려면 노드 내용을
// 다시 만들어야 한다). 돌려주는 값은 뺀 것이 있는지다. 오류: 할당 실패(items는 그대로거나 일부만
// 빠졌다).
ROCKS_GRAPHVIEW_API Result<bool> PruneGraphFindItems(Allocator& allocator,
                                                     const GraphFindInput& input, bool pins,
                                                     Array<GraphFindItem>& items) noexcept;

} // namespace rocks::editor
