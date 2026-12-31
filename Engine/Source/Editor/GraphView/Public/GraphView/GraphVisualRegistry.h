#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Hash/TypeHash.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <GraphView/GraphDomainVisuals.h>
#include <GraphView/GraphNodeShape.h>
#include <GraphView/GraphPinColorState.h>
#include <NodeGraph/GraphDocument.h>

namespace rocks::editor {

// 도메인별 그래프 색 테이블이다(Docs/Design/NodeGraph 11.4절 NG5b·GD-V16 — UE
// FGraphPanelPinFactory·연결선 정책의 색 부분). 도메인 편집기가 핀 타입 색·노드 제목색·연결선 색
// 방식을 등록하고 그래프 화면(GraphCanvas::SetVisuals)이 조회한다. 조회 순서는 노드 종류 → 도메인
// 기본 → 공통 기본(UE 값 — GraphDomainVisuals.h 상수)이다. 소유 스레드 전용이다.
//
// 사용 예:
//   GraphVisualRegistry visuals(allocator);
//   (void)visuals.RegisterDomain(materialVisuals);
//   (void)visuals.SetNodeTitleColor(materialDomain, multiplyType, {0.2f, 0.6f, 0.2f, 1});
//   canvas->SetVisuals(sharedVisuals);
class ROCKS_GRAPHVIEW_API GraphVisualRegistry {
public:
    explicit GraphVisualRegistry(Allocator& allocator) noexcept;

    GraphVisualRegistry(const GraphVisualRegistry&) = delete;
    GraphVisualRegistry& operator=(const GraphVisualRegistry&) = delete;

    // 도메인 색 테이블을 복사해 등록한다. 오류: 빈 domain·범위 밖 섞기 비율 InvalidArgument, 같은
    // domain AlreadyExists, wireTypeColors·unconnectedPinTypeColors에 같은 타입 두 번이나
    // UnresolvedPinType InvalidArgument, 할당 실패 OutOfMemory(테이블은 그대로).
    Result<void> RegisterDomain(const GraphDomainVisuals& visuals) noexcept;

    // 노드 종류별 제목색이다(다시 주면 바꾼다). 오류: 도메인 미등록 NotFound, 빈 type
    // InvalidArgument, 할당 실패.
    Result<void> SetNodeTitleColor(Name domain, Name type, LinearColor color) noexcept;

    // 노드 종류의 꼴과 모서리와 처음 아이콘이다(11.4.23절 GD-V167). 다시 주면 바꾼다. 핀의 수가
    // 꼴에 맞지 않는 노드는 상자로 보인다. 오류: 도메인 미등록 NotFound, 빈 type이나 음수이거나
    // 유한하지 않은 모서리 InvalidArgument, 할당 실패.
    //
    // 사용 예: (void)visuals.SetNodeShape(domain, stateType, {.form = GraphNodeForm::Border});
    Result<void> SetNodeShape(Name domain, Name type, const GraphNodeShape& shape) noexcept;

    // 노드 종류·핀 열쇠·연결 상태별 핀 색이다(개정 37·38 — UE 머티리얼 마스크 핀 PC_Mask처럼 같은
    // 타입이라도 핀마다 다른 색, Substrate 연산 입력처럼 연결됐을 때만 다른 색). 다시 주면 바꾼다.
    // 동적 핀 열쇠도 된다. 오류: 도메인 미등록 NotFound, 빈 type·pinKey InvalidArgument, 할당 실패.
    //
    // 사용 예: (void)visuals.SetPinColor(materialDomain, constant3Type, redKey, {1, 0, 0, 1});
    Result<void> SetPinColor(Name domain, Name type, nodegraph::PinKey pinKey, LinearColor color,
                             GraphPinColorState state = GraphPinColorState::Always) noexcept;

    // 노드 종류 하나의 핀 타입 색이다(개정 38 — UE 머티리얼 함수 호출·입력·출력의 Substrate 핀).
    // 동적 핀을 포함한 그 종류의 모든 pinType 핀에 연결 상태와 상관없이 쓴다(핀별 색이 앞선다).
    // 다시 주면 바꾼다. 오류: 도메인 미등록 NotFound, 빈 type InvalidArgument, 할당 실패.
    //
    // 사용 예: (void)visuals.SetNodePinTypeColor(materialDomain, callType, surfaceType, purple);
    Result<void> SetNodePinTypeColor(Name domain, Name type, nodegraph::PinTypeId pinType,
                                     LinearColor color) noexcept;

    // 핀 색이다: 흐름은 흐름 색, UnresolvedPinType은 wildcard 색, 테이블 안의 타입은 그 색, 그 밖은
    // 기본색(도메인 미등록이면 공통 기본). 노드를 모르는 자리(자리 노드·미리보기 선)가 쓴다.
    LinearColor PinColor(Name domain, nodegraph::PinKind kind,
                         nodegraph::PinTypeId type) const noexcept;
    // 노드 종류의 핀 색이다. 조회 순서: (type, pinKey, 현재 연결 상태) 색 → (type, pinKey, Always)
    // 색 → (type, pinType) 색 → 연결되지 않은 데이터 핀이면 unconnectedPinTypeColors → 위 (kind,
    // type) 규칙이다. 핀별·노드별 색은 흐름 핀에도 쓴다. 노드 내용 builder가 쓴다.
    LinearColor PinColor(Name domain, Name type, nodegraph::PinKey pinKey, nodegraph::PinKind kind,
                         nodegraph::PinTypeId pinType, bool connected) const noexcept;
    // 도메인 기본 핀 색이다(자리 노드 핀 — 타입을 모른다).
    LinearColor DefaultPinColor(Name domain) const noexcept;
    // 노드 제목색이다(종류 → 도메인 기본 → 공통 기본).
    LinearColor NodeTitleColor(Name domain, Name type) const noexcept;
    // 노드 종류의 모양이다. 등록하지 않았으면 보통 상자다.
    GraphNodeShape NodeShape(Name domain, Name type) const noexcept;
    // 출력 핀(kind·outputType)에서 입력 핀(inputType)으로 가는 연결선 색이다(도메인 연결선 색 방식
    // — Fixed면 wireTypeColors에 outputType이 있으면 그 색, 없고 inputType이 있으면 그 색, 둘 다
    // 없으면 wireColor). 끌기 미리보기는 시작 핀 타입과 UnresolvedPinType을 넘긴다. OutputPin
    // 방식은 (kind, outputType) 핀 색이다 — inputType과 SetPinColor의 핀별 색은 보지 않는다(핀별
    // 색을 쓰는 도메인은 Fixed를 쓴다 — 11.4.2절).
    LinearColor WireColor(Name domain, nodegraph::PinKind kind, nodegraph::PinTypeId outputType,
                          nodegraph::PinTypeId inputType) const noexcept;
    // hover 약화 섞기 비율이다.
    float HoverDeemphasisDarkFraction(Name domain) const noexcept;

    usize DomainCount() const noexcept {
        return domains_.Size();
    }

private:
    // (노드 종류, 핀 열쇠, 연결 상태) 열쇠다. 방향은 넣지 않는다 — 핀 열쇠는 방향과 상관없이 노드
    // 안에서 하나다(NodeTypeRegistry가 같은 열쇠 두 번을 거부한다). 기본 멤버 초기화를 두지
    // 않는다(바깥 클래스 안 nothrow 판정).
    struct PinColorKey {
        Name type;
        nodegraph::PinKey pinKey;
        GraphPinColorState state;

        bool operator==(const PinColorKey& other) const noexcept {
            return type == other.type && pinKey == other.pinKey && state == other.state;
        }
    };

    struct PinColorKeyHash {
        uint64 operator()(const PinColorKey& key) const noexcept {
            return HashCombine(HashCombine(Hash<Name>{}(key.type), Hash<Name>{}(key.pinKey)),
                               static_cast<uint64>(key.state));
        }
    };

    // (노드 종류, 핀 타입) 열쇠다.
    struct NodePinTypeKey {
        Name type;
        nodegraph::PinTypeId pinType;

        bool operator==(const NodePinTypeKey& other) const noexcept {
            return type == other.type && pinType == other.pinType;
        }
    };

    struct NodePinTypeKeyHash {
        uint64 operator()(const NodePinTypeKey& key) const noexcept {
            return HashCombine(Hash<Name>{}(key.type), static_cast<uint64>(key.pinType));
        }
    };

    struct DomainEntry {
        explicit DomainEntry(Allocator& allocator) noexcept
            : pinColors(allocator), wireColors(allocator), unconnectedColors(allocator),
              titleColors(allocator), shapes(allocator), pinKeyColors(allocator),
              nodePinTypeColors(allocator) {
        }

        GraphDomainVisuals visuals;
        Array<LinearColor> pinColors;
        Array<GraphPinTypeColor> wireColors;
        Array<GraphPinTypeColor> unconnectedColors;
        HashMap<Name, LinearColor> titleColors;
        HashMap<Name, GraphNodeShape> shapes;
        HashMap<PinColorKey, LinearColor, PinColorKeyHash> pinKeyColors;
        HashMap<NodePinTypeKey, LinearColor, NodePinTypeKeyHash> nodePinTypeColors;
    };

    DomainEntry* FindMutable(Name domain) noexcept;

    const DomainEntry* Find(Name domain) const noexcept;

    Allocator& allocator_;
    Array<DomainEntry> domains_;
};

} // namespace rocks::editor
