#pragma once

#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Core/Text/String.h>
#include <NodeGraph/GraphDocument.h>
#include <NodeGraph/GraphIdMapping.h>
#include <NodeGraph/GraphMenu.h>
#include <NodeGraph/GraphMenuSink.h>
#include <NodeGraph/GraphPasteContext.h>
#include <NodeGraph/GraphPinValue.h>
#include <NodeGraph/GraphReadView.h>
#include <NodeGraph/NodeNameCheck.h>
#include <NodeGraph/NodeTypeDescriptor.h>

// 도메인 그래프 schema다(Docs/Design/NodeGraph 7·8.6절). schema는 정책만 맡는다(GD9). 지금
// 있는 것: 도메인 식별·핀 타입 표·의미 정규화(NG0), 연결 판정·기본 노드·검증(NG1), 붙여넣기
// 허용(NG2), 노드 메뉴 항목·거부 사유 문구(NG5e1 — 11.4절 NG5e 세부), 입력 핀 값 서술·읽기·쓰기
// (NG5e2). 자산 drop은 쓰는 단계에서 더한다(14절).
namespace rocks::nodegraph {

class SemanticNodeWriter;
struct GraphIdMapping;
class GraphCommandList;
class GraphIdSource;
struct GraphDiagnosticList;
struct GraphNodeTitle;

// 붙여넣기 판정이다(9.4절).
enum class PasteDecision : uint8 {
    Allow,
    Deny
};

// 연결 판정의 처리다(7절, UE ECanCreateConnectionResponse 대응).
enum class ConnectAction : uint8 {
    Deny,
    Make,
    // 입력 핀의 기존 간선을 빼고 잇는다.
    MakeReplacingInput,
    // 출력 핀의 기존 간선을 빼고 잇는다.
    MakeReplacingOutput,
    MakeReplacingBoth,
    // conversionNodeType 노드를 사이에 넣어 잇는다(첫 입력 핀·첫 출력 핀). 입력 핀이 maxEdges만큼
    // 차 있으면 그 핀의 기존 간선을 빼고 잇는다.
    MakeWithConversion
};

// 연결 판정 결과다.
struct ConnectVerdict {
    ConnectAction action = ConnectAction::Deny;
    // MakeWithConversion일 때의 변환 노드 종류다.
    Name conversionNodeType;
    // 거부·경고 사유(도메인 코드)다.
    uint32 reasonCode = 0;
};

// 연결 판정의 입력이다. 핀 서술은 판정 동안만 유효하다.
struct ConnectQuery {
    const Graph* graph = nullptr;
    PinRef from;
    PinRef to;
    const PinDescriptor* fromPin = nullptr;
    const PinDescriptor* toPin = nullptr;
    // 입력 핀·출력 핀에 지금 있는 간선 수다.
    uint32 toEdgeCount = 0;
    uint32 fromEdgeCount = 0;
};

// 핀 타입 하나의 정보다. PinTypeId는 표의 색인이다.
struct PinTypeInfo {
    // 영어 이름이다(진단·dump용).
    StringView name;
};

// 도메인의 핀 타입 표다.
struct PinTypeTable {
    Span<const PinTypeInfo> types;

    uint32 Count() const noexcept {
        return static_cast<uint32>(types.Size());
    }
};

// 도메인이 구현한다. 상태가 없어야 하고 여러 스레드에서 읽을 수 있어야 한다. 등록은
// NodeTypeRegistry::RegisterSchema다(한 도메인에 하나).
//
// 사용 예:
//   class MaterialSchema final : public GraphSchema {
//   public:
//       Name Domain() const noexcept override { return domain_; }
//       const PinTypeTable& PinTypes() const noexcept override { return types_; }
//       Result<void> NormalizeSemanticNode(const GraphNode& node,
//                                          SemanticNodeWriter& writer) const noexcept override {
//           // 파라미터 노드면 기본값을 뺀 속성 바이트로 쓴다(머티리얼 시스템 5.5절)
//           return writer.WriteNode(node);
//       }
//   };
class ROCKS_NODEGRAPH_API GraphSchema {
public:
    virtual ~GraphSchema() noexcept = default;

    // 도메인 식별이다. 등록 동안 바뀌지 않는다.
    virtual Name Domain() const noexcept = 0;

    // 핀 타입 표다. 등록 동안 이미 있는 번호의 뜻과 이름은 바뀌지 않는다. 사용자 타입이 있는
    // 도메인은 노드 종류를 등록하는 스레드에서, 그 종류를 등록하기 전에 끝에 더할 수 있다. 그때
    // 앞서 받은 Span은 무효가 된다.
    virtual const PinTypeTable& PinTypes() const noexcept = 0;

    // 노드 하나의 의미 바이트를 writer에 쓴다(8.4절). writer.WriteNode를 정확히 한 번 부른다.
    // 기본은 노드 전체다. 도메인은 의미에서 빼야 할 필드(예: 머티리얼 파라미터 기본값)를 거른 속성
    // 바이트를 넘긴다. 결정적이어야 한다(같은 노드에 같은 바이트).
    virtual Result<void> NormalizeSemanticNode(const GraphNode& node,
                                               SemanticNodeWriter& writer) const noexcept;

    // 연결 판정이다. 동기·빠름(화면 hover마다 부른다). 기본: 핀 종류가 같고 타입이 같거나 한쪽이
    // UnresolvedPinType이면 연결하고, 입력 핀이 maxEdges만큼 차 있으면 MakeReplacingInput(UE 단일
    // 입력 핀 기본), 그 밖은 Deny다. 두 끝이 같은 노드면 Deny다(UE 스키마 공통 — query.from·to를
    // 채우지 않으면 둘 다 0 Guid라 같은 노드로 본다). 순환 금지가 필요한 도메인은
    // WouldCreateCycle(GraphReadView.h)로 본다.
    virtual ConnectVerdict CanConnect(const GraphReadView& view,
                                      const ConnectQuery& query) const noexcept;

    // 새 그래프의 기본 노드 명령을 out에 덧붙인다(예: 머티리얼 출력 노드). domainRole은 role이
    // DomainDefined일 때의 역할 번호이고 그 밖에는 0이다. id는 ids에서 받는다. 기본은 아무것도
    // 더하지 않는다.
    virtual Result<void> CreateDefaultNodes(GraphRole role, uint32 domainRole, Guid graph,
                                            GraphIdSource& ids,
                                            GraphCommandList& out) const noexcept;

    // 도메인 구조 검사다(컴파일 진단과 별개, 빠름). 진단을 out에 더한다. 기본은 없음이다.
    virtual Result<void> Validate(const GraphReadView& view,
                                  GraphDiagnosticList& out) const noexcept;

    // 붙여넣기에서 노드 하나를 받을지다(9.4절 — 도메인 규칙, 예: 붙일 수 없는 출력 노드). 공통 규칙
    // (종류 버전·속성 schema·문서당 하나)은 붙여넣기가 먼저 본다. 기본은 Allow다.
    virtual PasteDecision CanPasteNode(const GraphReadView& view,
                                       const GraphNode& node) const noexcept;

    // 붙인 노드가 문서에 들어가기 전에 속성을 고친다(9.4절 GD-V147 — 겹치지 않아야 하는
    // 이름·식별자, 함께 붙인 노드를 가리키는 필드. UE PostCopyNode). view는 붙이기 전 문서이고
    // nodes[i]는 context.ids[i]의 새 노드다(조각 순서, id는 이미 새 것). 고칠 수 있는 것은
    // properties뿐이다. 새 식별자는 source에서 받는다. 속성을 읽지 못한 노드는 그대로 둔다. 기본은
    // 아무것도 고치지 않는다. 오류: 할당 실패·새 id 실패(붙여넣기 전체가 실패한다).
    virtual Result<void> AdjustPastedNodes(const GraphReadView& view,
                                           const GraphPasteContext& context, GraphIdSource& source,
                                           Allocator& allocator,
                                           Span<GraphNode> nodes) const noexcept;

    // context에 type 노드를 둘 수 있는지다(10.2절). context는 노드를 놓는 그래프이고, 접힌 그래프면
    // 주인을 따라 올라가 처음 만나는 접히지 않은 그래프다(FindContextGraph). 명령 목록 끝의 판정,
    // 노드 메뉴, 붙여넣기가 묻는다. 경계 노드와 등록되지 않은 종류는 묻지 않는다. 동기·빠름. 기본은
    // 참이다.
    //
    // 사용 예(상태 기계 그래프에는 상태와 전이만):
    //   bool CanPlaceNode(const Graph& context,
    //                     const NodeTypeDescriptor& type) const noexcept override {
    //       return context.domainRole != StateMachineRole || type.type == stateType_ ||
    //              type.type == transitionType_;
    //   }
    virtual bool CanPlaceNode(const Graph& context, const NodeTypeDescriptor& type) const noexcept;

    // type 노드를 접은 그래프 안으로 옮길 수 있는지다(UE CanEncapuslateNode). 경계 노드와 지울 수
    // 없는 노드는 묻지 않는다. 동기·빠름. 기본은 참이다.
    //
    // 사용 예(함수의 출력은 함수의 맨 바깥에만 둔다):
    //   bool CanCollapseNode(const NodeTypeDescriptor& type) const noexcept override {
    //       return type.type != functionOutputType_;
    //   }
    virtual bool CanCollapseNode(const NodeTypeDescriptor& type) const noexcept;

    // 붙여넣을 노드(node)의 속성 안에 있는 노드 id를 새 id로 바꾼다(10.2절 — 예: 상태 별칭이
    // 가리키는 상태). ids는 이번에 붙이는 모든 노드의 옛 id와 새 id이고 옛 id 순이다. 표에 없는
    // id를 남길지는 도메인이 view(대상 문서)를 보고 정한다. properties는 node의 속성으로 채워
    // 들어온다. 기본은 그대로 둔다.
    //
    // 오류: Record 읽기·쓰기·할당 오류(붙여넣기 전체가 실패한다).
    virtual Result<void> RemapNodeReferences(const GraphReadView& view, const GraphNode& node,
                                             Span<const GraphIdMapping> ids,
                                             PropertyRecord& properties) const noexcept;

    // 같은 문서 붙여넣기에서 바깥 간선(조각 노드와 밖 노드 사이)을 다시 이을지다. 기본은 거짓(끊기
    // — UE와 같다)이다.
    virtual bool AllowExternalEdgeReconnect() const noexcept;

    // 노드 메뉴에 도메인 항목을 더한다(11.4절 NG5e 세부 GD-V45 — 예: 머티리얼 "Promote to
    // Parameter"). 등록 노드 종류 항목은 공통 층(NodeGraphTools CollectGraphActions)이 모으므로
    // 여기서 더하지 않는다. 기본은 아무것도 더하지 않는다.
    //
    // 사용 예:
    //   Result<void> CollectMenuActions(const GraphMenuQuery& query,
    //                                   GraphMenuSink& sink) const noexcept override {
    //       if (query.fromPins.Size() != 1) { return Result<void>::Success(); }
    //       return sink.Add({.displayName = "Promote to Parameter", .grouping = 1,
    //                        .action = PromoteAction});
    //   }
    //
    // 오류: sink의 오류를 그대로 돌려준다(메뉴는 열지 않는다).
    virtual Result<void> CollectMenuActions(const GraphMenuQuery& query,
                                            GraphMenuSink& sink) const noexcept;

    // 고른 도메인 항목(action — CollectMenuActions가 준 번호)의 명령을 out에 덧붙인다. 새 노드 id는
    // ids에서 받는다. 명령은 화면이 Execute 하나로 보낸다(undo 하나). 기본은 NotFound다(항목을
    // 더하지 않는 schema).
    //
    // 오류: 모르는 action NotFound, ids·out의 오류.
    virtual Result<void> BuildMenuActionCommands(const GraphMenuQuery& query, uint32 action,
                                                 GraphIdSource& ids,
                                                 GraphCommandList& out) const noexcept;

    // 메뉴로 새로 만드는 type 노드의 속성 Record 바이트를 out에 쓴다(Docs/Design/NodeGraph 7장
    // 개정 40 — UE 노드 생성자 기본값과 편집기 생성 초기화, 예: 머티리얼 파라미터 Guid·이름 겹침
    // 피하기). view는 노드를 넣을 문서다(이름 겹침 판정용). ids는 노드 안 식별자를 새로 받는다.
    // 문서에 넣지 않는 시험 노드(메뉴 거르기)는 null이고, 그때는 식별자 칸과 문서 판정을 쓰지
    // 않는다. 쓴 Record의 schema는 type.propertiesStruct와 같아야 한다(부르는 쪽이 확인한다).
    // 기본: 속성 struct가 없는 종류는 빈 바이트, 있는 종류는 Unsupported(조용히 빈 속성을 넣지
    // 않는다).
    //
    // 사용 예(도메인 재정의):
    //   NodePropertyWriter writer(allocator, GeneratedType<MyProperties>::Schema());
    //   if (auto named = writer.WriteText("label", "Value"); !named) { return named; }
    //   auto bytes = writer.Finish();
    //   if (!bytes) { return Result<void>::Failure(bytes.Error()); }
    //   out = Move(bytes.Value());
    //
    // 오류: 속성 struct가 있는데 재정의가 없으면 Unsupported, 도메인이 모르는 종류 NotFound,
    // Record 쓰기·할당 오류. 실패하면 out 내용은 정해지지 않는다(부르는 쪽이 버린다).
    virtual Result<void> WriteNewNodeProperties(const GraphReadView& view,
                                                const NodeTypeDescriptor& type, GraphIdSource* ids,
                                                Allocator& allocator,
                                                Array<uint8>& out) const noexcept;

    // 핀에서 끌어 만드는 새 노드의 속성을 그 핀 from에 맞춘다(Docs/Design/NodeGraph 11.4.7절
    // GD-V151). properties는 WriteNewNodeProperties가 쓴 Record이고, 고쳐도 같은 schema의
    // Record여야 한다. 받는 형을 속성으로 정하는 노드(머티리얼의 함수 입력)가 재정의한다. 메뉴를
    // 거르는 시험 노드에도 부르므로, 맞춘 뒤에 이을 수 있는 종류가 메뉴에 나온다. 기본은 그대로
    // 둔다.
    //
    // 사용 예(도메인 재정의):
    //   if (type.type != inputType_) { return Result<void>::Success(); }
    //   ... from.type에 맞는 값을 properties에 쓴다 ...
    //
    // 오류: Record 읽기·쓰기, 할당 실패. 실패하면 properties 내용은 정해지지 않는다.
    virtual Result<void> FitNewNodeToPin(const NodeTypeDescriptor& type, const PinDescriptor& from,
                                         Allocator& allocator,
                                         Array<uint8>& properties) const noexcept;

    // type 노드의 속성 가운데 노드마다 따로 정하는 최상위 필드 이름이다(저장 식별자, 겹치지 않는
    // 이름). 새 노드의 값이라는 기준이 없으므로 속성 편집 화면이 되돌리기에서 뺀다(Docs/Design/
    // MaterialEditor MED23). 돌려준 배열과 글은 schema 등록 동안 산다. 기본은 없음이다.
    //
    // 사용 예(도메인 재정의):
    //   static constexpr StringView Fields[] = {"parameterName", "parameterId"};
    //   return Fields;
    virtual Span<const StringView>
    NodeIdentityFields(const NodeTypeDescriptor& type) const noexcept;

    // CanConnect가 준 거부·경고 사유(reasonCode)의 영어 문구다(11.4절 NG5e 세부 GD-V50 — 연결 drag
    // 피드백). 모르는 코드면 빈 문구다(화면은 공통 근사 문구를 쓴다). 문구 data는 schema 등록
    // 동안 산다. 기본은 늘 빈 문구다.
    virtual StringView ConnectReasonMessage(uint32 reasonCode) const noexcept;

    // node의 제목을 out에 쓴다(먼저 비운다). 이름을 비운 채면 화면은 종류의 메뉴 이름을 쓴다(기본).
    // 이름이나 값이 있는 노드(입력·변수·상수 등)가 그것을 보일 때 재정의한다(UE
    // UEdGraphNode::GetNodeTitle). view는 node가 든 문서다(다른 노드의 이름을 보이는 노드가
    // 읽는다). 동기·빠름(노드를 채울 때마다 부른다). allocator는 임시 할당이다.
    //
    // 사용 예(도메인 재정의):
    //   auto reader = NodePropertyReader::Open(allocator, node.properties.bytes.View(), schema);
    //   auto name = reader.Value().ReadText("name");
    //   return out.name.TryAssign(name.Value());
    //
    // 오류: 할당 실패. 읽을 수 없는 속성은 오류가 아니라 빈 제목이다.
    virtual Result<void> DescribeNodeTitle(const GraphReadView& view, const GraphNode& node,
                                           Allocator& allocator,
                                           GraphNodeTitle& out) const noexcept;

    // 사람이 화면에서 고칠 수 있는 node의 이름을 out에 쓴다(비어 들어온다). 고칠 이름이 없는 노드면
    // 거짓이다. 속성을 읽을 수 없는 노드도 거짓이다(고쳐 쓸 수 없다). 이름이 있는 종류인데 아직
    // 비어 있으면 참과 빈 이름이다. 메뉴와 F2의
    // 켜짐이 이 함수로 정해지므로 빨라야 한다. allocator는 임시 할당이다. 쓰는 쪽은
    // ReadGraphNodeName(GraphNodeName.h)을 부른다. 기본은 거짓이다(11.4.21절 GD-V160). 재정의하면
    // BuildNodeRename도 재정의한다.
    //
    // 사용 예(도메인 재정의):
    //   if (node.type != stateType_) { return Result<bool>::Success(false); }
    //   auto copied = out.TryAssign(StateName(node));
    //   return copied ? Result<bool>::Success(true) : Result<bool>::Failure(copied.Error());
    //
    // 오류: 할당 실패.
    virtual Result<bool> ReadNodeName(const GraphReadView& view, const GraphNode& node,
                                      Allocator& allocator, String& out) const noexcept;

    // graph의 node에 name을 붙일 수 있는지 검사하고, 바르면 고치는 명령을 out 끝에 더한다. 그
    // 이름을 가리키는 다른 노드도 여기서 고친다(실행 취소 하나). 문제가 있으면 out을 바꾸지 않는다.
    // name은 비지 않았고 앞뒤 빈칸이 없으며 지금 이름과 다르다. 글을 치는 동안에도 부른다. 쓰는
    // 쪽은 BuildGraphNodeRename을 부른다. 기본은 Unsupported다.
    //
    // 사용 예(도메인 재정의):
    //   if (IsStateNameUsed(graph, node.id, name)) {
    //       return Result<NodeNameCheck>::Success({.issue = NodeNameIssue::Taken});
    //   }
    //   ... name을 쓴 속성 Record를 만들어 out.SetNodeProperties(graph.id, node.id, bytes) ...
    //
    // 오류: 속성 Record의 오류, 할당 실패. 실패하면 out에 쓰다 만 명령이 남을 수 있다.
    virtual Result<NodeNameCheck> BuildNodeRename(const GraphReadView& view, const Graph& graph,
                                                  const GraphNode& node, StringView name,
                                                  Allocator& allocator,
                                                  GraphCommandList& out) const noexcept;

    // 핀 타입 id의 저장 이름을 out에 쓴다(10장 — 접은 그래프 경계 핀 GraphBoundaryPin.type). 저장
    // 이름은 세션마다 같아야 한다. 기본은 표 이름(PinTypes)이고, 표 밖 id(UnresolvedPinType 포함)면
    // out을 비운다(경계 핀 타입 None). 사용자 타입 번호가 등록 순서로 정해지는 도메인은 덮어써 타입
    // 등록표 이름을 쓴다.
    //
    // 사용 예:
    //   String name(allocator);
    //   if (auto named = schema.PinTypeStoredName(pin.type, name); !named) { return named; }
    //
    // 오류: out 할당 실패. 이름 없는 타입은 오류가 아니라 빈 이름이다.
    virtual Result<void> PinTypeStoredName(PinTypeId type, String& out) const noexcept;

    // 저장 이름(PinTypeStoredName이 쓴 이름)의 핀 타입 id다. 기본은 표 이름 비교(ASCII 대소문자
    // 무시 — NamePool과 같다)이고, 없거나 빈 이름이면 UnresolvedPinType이다.
    virtual PinTypeId FindPinTypeByStoredName(StringView name) const noexcept;

    // 입력 핀 값 편집기 서술이다(11.4.7절 NG5e2 GD-V51 — UE 핀 factory·ShouldHidePinDefaultValue
    // 대응). out은 기본 생성 값으로 들어온다. kind None은 편집기 없음이다. 동기·빠름(노드를 채울
    // 때마다 부른다). 기본은 None이다.
    //
    // 사용 예:
    //   Result<void> DescribePinValue(const GraphPinValueQuery& query,
    //                                 GraphPinValueInfo& out) const noexcept override {
    //       if (query.type != FloatType) { return Result<void>::Success(); }
    //       out.kind = GraphPinValueKind::Float;
    //       out.defaultValue.kind = GraphPinValueKind::Float;
    //       return Result<void>::Success();
    //   }
    //
    // 오류: 도메인 data 조회 실패(화면은 편집기를 두지 않고 Warning을 낸다).
    virtual Result<void> DescribePinValue(const GraphPinValueQuery& query,
                                          GraphPinValueInfo& out) const noexcept;

    // 저장 값 Record(record — PinValueEntry.value.bytes)를 중립 값으로 읽는다. out.kind는
    // DescribePinValue의 kind로 채운다. 임시 할당은 query.allocator다. 기본은
    // Unsupported다(편집기를 두지 않는 schema).
    //
    // 오류: 형식·성분 수가 맞지 않으면 CorruptData(화면은 미정 값을 보인다), 할당 실패.
    virtual Result<void> DecodePinValue(const GraphPinValueQuery& query, Span<const uint8> record,
                                        GraphPinValue& out) const noexcept;

    // 중립 값을 저장 값 Record로 쓴다(out은 비어 들어온다 — NodePropertyWriter를 쓴다). 같은 값은
    // 같은 byte여야 한다(같음 비교가 byte로 본다). 성분은 이미 유한하다(공용 검사). 기본은
    // Unsupported다.
    //
    // 오류: 도메인 검사 실패는 InvalidArgument(reject.reasonCode에 사유 — UE IsPinDefaultValid),
    // 할당 실패.
    virtual Result<void> EncodePinValue(const GraphPinValueQuery& query, const GraphPinValue& value,
                                        Array<uint8>& out,
                                        GraphPinValueReject& reject) const noexcept;

    // EncodePinValue가 준 사유(reasonCode)의 영어 문구다. 모르는 코드면 빈 문구다(화면은
    // GraphPinValueRejectedMessage를 쓴다). 기본은 늘 빈 문구다.
    virtual StringView PinValueRejectMessage(uint32 reasonCode) const noexcept;

    // Delete and Reconnect가 node를 지울 때 들어오는 연결과 나가는 연결을 이을 통과 핀 한 쌍이다
    // (11.4.8절 GD-V73 — UE ReconnectExecPins). 기본은 DefaultPassThroughPins(재경유·Flow 한 쌍)다.
    // 도메인이 다른 쌍을 쓰려면 덮어쓴다.
    //
    // 사용 예:
    //   Result<bool> FindPassThroughPins(const GraphReadView& view, const Graph& graph,
    //                                    const GraphNode& node, Allocator& scratch,
    //                                    PassThroughPair& out) const noexcept override {
    //       if (node.type == passType_) { out = {inKey_, outKey_}; return
    //       Result<bool>::Success(true); } return DefaultPassThroughPins(view, graph, node,
    //       scratch, out);
    //   }
    //
    // 인자: scratch는 핀 목록 임시 할당이다. 반환: 있으면 true와 out, 없으면 false. 오류: 핀 수집
    // 실패(할당·동적 핀 함수 — 등록되지 않은 종류는 오류가 아니라 없음).
    virtual Result<bool> FindPassThroughPins(const GraphReadView& view, const Graph& graph,
                                             const GraphNode& node, Allocator& scratch,
                                             PassThroughPair& out) const noexcept;

    // 다른 에셋에서 복사한 노드를 붙이기 전에 고친다(9.4절 GD-V185 — 예: 비워 두면 자기 에셋을
    // 뜻하는 필드에 원래 에셋을 적는다). 두 에셋을 모두 알고 서로 다를 때만 AdjustPastedNodes의
    // 바로 앞에 부른다. nodes는 AdjustPastedNodes의 것과 같고, 고칠 수 있는 것은 properties뿐이다.
    // 속성을 읽지 못한 노드는 그대로 둔다. 기본은 아무것도 고치지 않는다.
    //
    // 인자: sourceAsset은 노드를 복사한 에셋, targetAsset은 붙이는 에셋이다. 오류: 할당
    // 실패(붙여넣기 전체가 실패한다).
    virtual Result<void> AdjustForeignNodes(Guid sourceAsset, Guid targetAsset,
                                            Allocator& allocator,
                                            Span<GraphNode> nodes) const noexcept;
};

} // namespace rocks::nodegraph
