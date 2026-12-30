# 노드 그래프(NodeGraph) 설계

## 7. 그래프 schema

```cpp
class GraphSchema {   // 도메인이 구현. 상태 없음, 여러 스레드에서 읽기 가능
public:
    virtual DomainId Domain() const = 0;
    // 이미 준 번호의 뜻은 바뀌지 않는다. 노드 종류를 등록하는 스레드에서 끝에 더할 수 있다(개정 89).
    virtual const PinTypeTable& PinTypes() const = 0;

    // 연결 판정. 동기·빠름(화면 hover마다 호출). 문서는 읽기 전용 view로 받는다.
    virtual ConnectVerdict CanConnect(const GraphReadView&, PinRef from, PinRef to) const = 0;

    // 노드 메뉴. 빈 곳·핀에서 끌기·선택 문맥별
    virtual void CollectMenuEntries(const MenuContext&, NodeMenuSink&) const = 0;

    // 새 그래프의 기본 노드(머티리얼 출력 노드 등)
    // domainRole은 DomainDefined의 역할 번호다(10.2절).
    virtual void CreateDefaultNodes(GraphRole, uint32 domainRole, GraphCommandList&) const {}
    // context 그래프에 놓을 수 있는 종류인지(10.2절).
    virtual bool CanPlaceNode(const Graph& context, const NodeTypeDescriptor&) const { return true; }
    // 붙여넣는 노드의 속성 안에 있는 노드 id를 새 id로 바꾼다(10.2절).
    virtual void RemapNodeReferences(const GraphNode&, Span<const GraphIdMapping>, PropertyRecord&) const {}

    // 메뉴로 새로 만드는 노드의 속성 Record(UE 노드 생성·편집기 생성 초기화 — 개정 40). 기본: 속성
    // struct 없는 종류는 빈 바이트, 있는 종류는 Unsupported
    virtual Result<void> WriteNewNodeProperties(const GraphReadView&, const NodeTypeDescriptor&,
                                                GraphIdSource* ids, Allocator&,
                                                Array<uint8>& out) const;

    // 핀에서 끌어 만드는 노드의 속성을 끈 핀에 맞춘다(예: 함수 입력의 종류 — 11.4.7절 GD-V151).
    // WriteNewNodeProperties 다음에 부른다. 기본: 그대로
    virtual Result<void> FitNewNodeToPin(const NodeTypeDescriptor&, const PinDescriptor& from,
                                         Allocator&, Array<uint8>& properties) const;

    // 화면에서 고칠 수 있는 이름을 읽고(기본: 없음), 새 이름을 검사해 고치는 명령을 만든다
    // (기본: Unsupported — 11.4.21절 GD-V160)
    virtual Result<bool> ReadNodeName(const GraphReadView&, const GraphNode&, Allocator&,
                                      String& out) const;
    virtual Result<NodeNameCheck> BuildNodeRename(const GraphReadView&, const Graph&,
                                                  const GraphNode&, StringView name, Allocator&,
                                                  GraphCommandList& out) const;

    // 노드마다 따로 정하는 속성의 최상위 필드 도구 이름(파라미터 이름·id 등 — 개정 43). 세부 보기가
    // 이 필드에는 되돌리기 화살표를 내지 않는다. 기본: 없음
    virtual Span<const StringView> NodeIdentityFields(const NodeTypeDescriptor&) const;

    // 붙여넣기 허용·대체(문서당 하나인 노드 등), 바깥 간선 유지 허용
    virtual PasteDecision CanPasteNode(const GraphReadView&, const GraphNode&) const;
    virtual bool AllowExternalEdgeReconnect() const { return false; }
    // 붙인 노드의 속성을 문서에 넣기 전에 고친다(이름·식별자·서로 가리키는 필드 — 9.4절 GD-V147)
    virtual Result<void> AdjustPastedNodes(const GraphReadView&, Span<const GraphIdMapping>,
                                           GraphIdSource&, Allocator&, Span<GraphNode>) const;
    // 다른 에셋에서 복사한 노드를 그보다 먼저 고친다(에셋을 비워 둔 필드 — 9.4절 GD-V185)
    virtual Result<void> AdjustForeignNodes(Guid sourceAsset, Guid targetAsset, Allocator&,
                                            Span<GraphNode>) const;

    // 문서 검증(빠른 구조 검사). 컴파일 진단과 별개
    virtual void Validate(const GraphReadView&, DiagnosticSink&) const {}

    // 의미 정규화: 노드 하나의 의미 바이트에서 뺄 것(예: 파라미터 기본값)을 거른다(8.4절)
    virtual void NormalizeSemanticNode(const GraphNode&, SemanticWriter&) const;

    // 자산 drop → 노드 생성 명령
    virtual bool BuildDropCommands(const DropContext&, GraphCommandList&) const { return false; }

    // Delete and Reconnect의 통과 핀 한 쌍(재경유·Flow 한 쌍 — 11.4.8절 GD-V73). 기본은
    // DefaultPassThroughPins
    virtual Result<bool> FindPassThroughPins(const GraphReadView&, const Graph&, const GraphNode&,
                                             Allocator& scratch, PassThroughPair&) const;
};

// NG0은 Domain·PinTypes·NormalizeSemanticNode만 둔다. 나머지는 쓰는 단계에서 더한다
// (CanConnect·Validate — NG1, CanPasteNode·AllowExternalEdgeReconnect — NG2, CreateDefaultNodes — NG1,
// CollectMenuEntries·BuildDropCommands — NG5, FindPassThroughPins — NG5f2, WriteNewNodeProperties — 개정 40,
// NodeIdentityFields — 개정 43, AdjustPastedNodes — 개정 74,
// FitNewNodeToPin — 개정 76, ReadNodeName·BuildNodeRename — 개정 83, AdjustForeignNodes — 개정 92).

enum class ConnectAction : uint8 {
    Deny, Make, MakeReplacingInput, MakeReplacingOutput, MakeReplacingBoth,
    MakeWithConversion,   // conversionNodeType 사용
};

struct ConnectVerdict {
    ConnectAction action;
    NodeTypeId conversionNodeType;   // MakeWithConversion일 때
    DiagnosticCode reasonCode;       // 거부·경고 사유(영어 메시지 표의 키)
};
```

- 등록은 `NodeTypeRegistry::RegisterSchema(const GraphSchema&, ModuleLease)`로 한다. 한 `DomainId`에 schema는 하나다. 노드 종류 등록(`RegisterNodeType`)보다 먼저 한다(핀 타입 색인 검사에 타입 표가 필요하다).
- `CanConnect`는 순환 검사를 포함할 수 있다. 공통 층은 순환 검사 도우미를 제공한다. 입력 쪽에서 출력 쪽으로 도달 가능한지를 재경유를 포함해 파생 인접 색인으로 본다. 비용은 도달 범위에 비례한다. 화면은 drag 동안 결과를 cache한다.
- UE의 promotion(`MAKE_WITH_PROMOTION`, 연산자 노드 타입 승격)은 도메인이 wildcard 해석(GD10)으로 표현한다. 별도 판정 값을 두지 않는다. 파라미터 승격("Promote to Parameter")은 메뉴 항목의 명령 목록으로 만든다.
- 메뉴 항목은 데이터다: `GraphActionEntry{표시 이름, 분류 경로, 키워드, 도움말, grouping, 종류(노드 종류·도메인 항목), 노드 종류, 도메인 항목 번호}`. 실행 함수 포인터를 두지 않는다. 생성 명령 목록은 항목을 고를 때 만든다(노드 종류는 공통 `BuildGraphActionCommands`, 도메인 항목은 schema `BuildMenuActionCommands` — 열 때마다 항목마다 id를 받지 않게, 개정 24). 그 명령 목록을 `GraphMutator`에 보낸다. 그래서 메뉴 항목도 headless로 시험한다. 이름은 `CollectMenuEntries` 대신 `CollectMenuActions`다(11.4절 NG5e 세부 GD-V44–GD-V48).
- 새 노드 속성(개정 40, 사용자 지적 2026-12-20 — 머티리얼 Constant를 메뉴로 만들 수 없었다): 메뉴가 만드는 노드의 속성 Record는 schema `WriteNewNodeProperties(view, type, ids, allocator, out)`가 쓴다. UE는 노드 객체를 만들면 생성자 기본값이 들어가고 편집기 생성 경로가 몇 칸을 더 정한다(머티리얼 `UMaterialEditingLibrary::CreateMaterialExpressionEx` — 파라미터 GUID·이름 중복 피하기 등). Rocks 노드는 속성 바이트라 도메인이 그 일을 한다. 기본 구현은 속성 struct가 없으면 빈 바이트, 있으면 Unsupported다(조용히 빈 속성을 넣지 않는다 — mutator `AddNode`가 `PropertiesSchema`로 거부하던 길). `ids`는 노드 안 식별자(예: 파라미터 Guid)를 새로 받는다. 메뉴 거르기 시험 노드처럼 문서에 넣지 않는 노드는 null을 넘기고, 그때 schema는 식별자 칸을 쓰지 않는다. 쓴 Record의 schema는 서술 `propertiesStruct`와 같아야 한다(공통 층이 확인한다).
- 노드 제목(개정 41, AudioSystem AU10h3d1. 개정 72에서 고침): `DescribeNodeTitle(view, node, allocator, out)`은 노드마다 다른 제목을 정한다(예: 입력 노드의 이름). `out`은 이름 줄(`name`)과 그 아래의 설명 줄(`details`)이다. `view`는 다른 노드의 이름을 보이는 노드가 읽는다. 비우면 종류의 표시 이름이다. 공통 기본은 비운다. 읽을 수 없는 속성은 오류가 아니라 빈 제목이다.
- 겹치지 않는 이름(개정 41): 새 노드의 이름은 `NodeGraph/UniqueNodeName.h`의 `MakeUniqueNodeName`이 정한다. 머티리얼 파라미터와 사운드 멤버가 같은 규칙(`Param`, `Param_1`, …, ASCII 대소문자를 가리지 않음)을 쓴다.
- 노드 하나 놓기(개정 41): `NodeGraphTools`의 `BuildPlaceNodeCommands(query, type, properties, …)`는 부르는 쪽이 정한 속성으로 노드를 만들고 끈 핀에 잇는다. 노드 메뉴의 `BuildGraphActionCommands`도 이 함수를 쓴다. 노드의 배치는 `FindNodeLayout(layout, graph, node)`로 찾는다.
- 연결 거부 사유 문구는 schema `ConnectReasonMessage(reasonCode)`가 준다(영어, 기본 없음 — 11.4절 NG5e 세부 GD-V50).
- split pin(K2 전용)은 두지 않는다. 구조체 성분 분해가 필요한 도메인은 Break·Make 노드로 한다(머티리얼 Make/Break Attributes와 같다).
