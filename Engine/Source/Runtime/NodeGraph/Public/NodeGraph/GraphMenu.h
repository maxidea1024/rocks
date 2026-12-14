#pragma once

#include <Core/Containers/Span.h>
#include <Core/Text/StringView.h>
#include <NodeGraph/GraphDocument.h>
#include <NodeGraph/GraphReadView.h>

// 노드 메뉴의 질의와 도메인 항목이다(Docs/Design/NodeGraph 11.4.7절 NG5e 세부 GD-V45 — schema
// CollectMenuActions·BuildMenuActionCommands와 NodeGraphTools CollectGraphActions가 쓴다).
namespace rocks::nodegraph {

// 노드 메뉴를 연 문맥의 끈 핀 하나다(연결 drag를 핀 밖에 놓았을 때 — 같은 키가 입력·출력 양쪽에
// 있을 수 있어 방향을 함께 준다).
struct GraphMenuPin {
    PinRef pin;
    PinDirection direction = PinDirection::Output;
};

// 노드 메뉴 질의다(11.4절 NG5e 세부 GD-V45). view와 fromPins는 질의 동안만 유효하다.
struct GraphMenuQuery {
    const GraphReadView* view = nullptr;
    // 문서 배치다(새 노드 자리 — 끈 핀 노드 위치를 본다). null이면 배치를 보지 않는다.
    const GraphDocumentLayout* layout = nullptr;
    // 메뉴를 연 그래프다.
    Guid graph;
    // 메뉴를 연 그래프 점이다(새 노드 자리 — NodeLayout::position 단위).
    Vec2 position;
    // 끈 핀들이다(빈 곳 오른쪽 클릭이면 비어 있다). 첫 핀이 메뉴 거르기 기준이다(UE FromPin).
    Span<const GraphMenuPin> fromPins;
};

// 도메인 메뉴 항목이다(영어). 문자열은 schema 정적 data라 schema 등록 동안 산다.
struct GraphMenuAction {
    StringView displayName;
    // 분류 경로다(예: "Math|Arithmetic").
    StringView category;
    // 검색 키워드다(공백으로 나눈 단어들).
    StringView keywords;
    StringView tooltip;
    // 정렬 묶음이다(큰 값이 먼저 — UE FEdGraphSchemaAction::Grouping).
    int32 grouping = 0;
    // schema가 정한 항목 번호다. 고르면 BuildMenuActionCommands에 그대로 돌려준다.
    uint32 action = 0;
};

} // namespace rocks::nodegraph
