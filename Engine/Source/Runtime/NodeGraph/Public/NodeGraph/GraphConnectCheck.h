#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <NodeGraph/GraphDocument.h>
#include <NodeGraph/GraphReadView.h>
#include <NodeGraph/GraphSchema.h>
#include <NodeGraph/NodeTypeDescriptor.h>

namespace rocks::nodegraph {

// mutator Connect가 schema 판정 전에 거부하는 경우다(Docs/Design/NodeGraph 11.4절 NG5d GD-V25).
enum class ConnectBlock : uint8 {
    None,
    // 그래프·노드가 없거나, 핀 목록을 모르는 노드(자리 노드·migration 전)이거나, 그 방향의 핀이
    // 없다.
    MissingEnd,
    // 두 끝의 방향이 같다(입력끼리·출력끼리).
    SameDirection,
    // 같은 간선이 이미 있다.
    EdgeExists,
    // 재경유 노드 사슬에 순환이 생긴다.
    RerouteCycle,
    // 변환 판정의 변환 노드 종류를 쓸 수 없다(등록 안 됨·새 속성을 만들 수 없음·이 그래프에 둘
    // 수 없음·첫 입력 또는 출력 핀 없음·핀 수집 실패).
    ConversionInvalid,
    // 변환 노드 종류가 SinglePerDocument인데 문서에 이미 있다.
    SinglePerDocument,
    // 이으면 그래프의 노드 수(MaxGraphNodes) 또는 간선 수(MaxGraphEdges)를 넘는다.
    GraphFull,
    // 판정이 입력 핀의 기존 간선을 빼지 않는데(Make·MakeReplacingOutput) 입력 핀이 이미
    // maxEdges만큼 차 있다.
    EdgeLimit
};

// 연결 하나의 끝이다(같은 키가 입력·출력 양쪽에 있을 수 있어 방향을 함께 준다).
struct ConnectEnd {
    PinRef pin;
    PinDirection direction = PinDirection::Output;
};

// CheckConnection 결과다.
struct ConnectCheck {
    ConnectBlock block = ConnectBlock::None;
    // block이 None이면 schema 판정이다. EdgeLimit이면 입력 핀이 비었을 때 할 판정을 그대로 둔다
    // (자리를 비우고 끼우는 쪽이 본다). 그 밖에는 Deny다.
    ConnectVerdict verdict;
    // 출력 → 입력으로 정렬한 간선이다(SameDirection이면 첫 끝이 from이다). order는 0이다.
    GraphEdge edge;
    // 두 핀이 기본 판정 조건(종류가 같고 타입이 같거나 한쪽이 UnresolvedPinType)을 채우는지다. 끝을
    // 못 찾았으면 거짓이다(화면이 Deny 사유 문구를 고를 때 쓴다).
    bool defaultCompatible = false;
    // 이으면 입력 핀의 기존 간선이 빠지는지다: 바꾸기 판정(간선이 있을 때)이거나, 변환 판정인데
    // 입력 핀이 maxEdges만큼 차 있다. 막혔거나 Deny면 거짓이다.
    bool replacesInput = false;
    // 두 끝이 같은 노드인지다(기본 판정은 Deny — 화면이 Deny 사유 문구를 고를 때 쓴다).
    bool sameNode = false;

    // mutator Connect가 받아들일 판정인지다(막힘이 없고 Deny가 아니다).
    bool Allowed() const noexcept {
        return block == ConnectBlock::None && verdict.action != ConnectAction::Deny;
    }
};

// graph에서 두 끝을 이으면 mutator Connect가 어떻게 할지 미리 본다(Docs/Design/NodeGraph 11.4절
// NG5d GD-V25 — 화면 hover 피드백·흐림·drop 명령 고르기). 규칙은 mutator Connect와 같다: 두 끝의
// 방향, 그래프·노드·핀 존재(방향 포함), 이미 있는 간선, 재경유 순환, schema 판정(schema가 없으면
// 기본 판정), 변환 노드 종류 검사, 그래프 노드·간선 한도, 입력 간선을 빼지 않는 판정의 입력 핀 간선
// 한도. 끝의 순서는 상관없다(출력 → 입력으로 정렬한다).
// 문서를 바꾸지 않는다. 비용은 두 노드의 핀 목록 수집(동적 핀 함수 포함)과 두 핀의 간선 수에
// 비례한다.
//
// 사용 예(drag 대상 핀 판정):
//   auto check = CheckConnection(view, graphId, {startPin, PinDirection::Output},
//                                {hoveredPin, PinDirection::Input}, scratch);
//   if (check && check.Value().Allowed()) { list.Connect(graphId, check.Value().edge); }
//
// 인자: view는 판정 동안만 읽는다. scratch는 핀 목록·간선 임시 할당에 쓴다. pendingNode는 아직
// 문서에 없는 노드다(노드 메뉴가 더하려는 새 노드 — 11.4절 NG5e 세부 GD-V45·GD-V48). 끝의 노드
// id가 문서에 없고 pendingNode의 id와 같으면 그 노드의 핀 목록으로 판정한다(간선은 없다고 본다).
// 오류: 할당 실패, 등록표 핀 수집의 NotFound 밖 오류(동적 핀 함수 실패 등). 끝을 못 찾는 것은
// 오류가 아니라 MissingEnd다.
ROCKS_NODEGRAPH_API Result<ConnectCheck>
CheckConnection(const GraphReadView& view, Guid graph, const ConnectEnd& first,
                const ConnectEnd& second, Allocator& scratch,
                const GraphNode* pendingNode = nullptr) noexcept;

// 기본 연결 판정 조건이다(종류가 같고 타입이 같거나 한쪽이 UnresolvedPinType).
ROCKS_NODEGRAPH_API bool DefaultPinsCompatible(const PinDescriptor& from,
                                               const PinDescriptor& to) noexcept;

} // namespace rocks::nodegraph
