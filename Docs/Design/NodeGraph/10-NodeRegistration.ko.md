# 노드 그래프(NodeGraph) 설계

## 10. 노드 등록·버전

**등록.** `RegisterNodeType(DomainId, const NodeTypeDescriptor&, ModuleLease)`. 등록 때 다음을 검사한다.
- 핀 키 중복
- 타입 색인 범위
- 속성 struct ID가 리플렉션에 등록되어 있는지(도메인 쪽 등록 도우미가 확인)
- migration 함수가 현재 버전까지 이어지는지

**열 때 migration.**
- 노드의 `typeSchemaVersion`이 현재보다 낮으면 `migrate`를 버전마다 차례로 적용해 `MigrateNode` 명령 목록을 만든다.
- 이 목록은 문서 열기 단계에서 적용한다. undo 이력에 넣지 않으며, 열기 직후의 문서가 undo 이력의 시작점이다.
- 결과는 진단 정보 수준으로 보고한다(머티리얼 시스템 E13).
- migration이 핀 키를 바꾸면 간선·기본값을 새 키로 옮긴다. 옮길 곳이 없으면 고아 핀으로 보존한다.
- 저장하지 않고 닫으면 파일은 옛 버전 그대로다. 쿠커는 8.4절대로 같은 migration을 메모리에서 거친다.

**노드 교체.** migration은 다른 `NodeTypeId`를 돌려줄 수 있다(1:1). 여러 노드 → 하나(MetaSound `INodeUpdateTransform`)는 NG8에서 정한다.

**해제.** 문서와 patch는 속성을 바이트로 가지므로(GD23) 노드 종류 lease를 쥐지 않는다. `Unregister` 순서는 다음과 같다(10.1절).
1. 조회(메뉴·새 해석 요청)에서 그 종류를 뺀다. 해제는 등록표 소유 lane에서 부르므로 그 lane에 진행 중인 해석이 없다(다른 스레드는 서술을 쥐지 않는다).
2. `NodeTypesChanged`를 보낸다. 구독자는 콜백 안에서 그 종류의 서술에서 얻은 것(핀 목록의 표시 이름 등 모듈 데이터를 가리키는 값)을 버린다. 열린 문서의 그 종류 노드는 자리 노드로 표시된다. 문서 바이트와 revision은 그대로다.
3. lease를 놓는다.

다시 등록되면 같은 통지로 원래 표시로 돌아간다.

### 10.1 NG3 구현 기준

NG3은 세 묶음으로 나눈다. 각 묶음은 앞 묶음에 기대고, 묶음마다 리뷰어 1명 판정을 받는다.

| 묶음 | 내용 |
|---|---|
| NG3a | 핀 재정리 공통 루틴, `SetNodeProperties`의 고아 처리·재결합, `MigrateFn`·migration 적용(`GraphMutator::Migrate`·`MigrateGraphDocument`) |
| NG3b | 등록표 변경 통지(`NodeTypesChanged`), `GraphMutator::RefreshNodeTypes`·`Reload`(`DocumentReloaded`), 통지 원인 Migration·Reload·Registry |
| NG3c | 하위 그래프 경계 노드 `Graph.Input`·`Graph.Output`·`Graph.Collapsed`, 그래프 인터페이스(`Graph`의 `ownerNode`·`inputs`·`outputs`)와 `SetGraphBoundary`, 접기·펼치기 명령 목록 도우미, `RemoveGraph`·`RemoveNodes`의 하위 그래프 정리 |

**핀 재정리(NG3a).** 노드의 핀 목록이 바뀌는 곳(속성 변경, migration, 경계 변경 — NG3c)은 모두 같은 내부 루틴 하나를 쓴다. 입력은 옛 노드, 새 노드 데이터(종류·버전·속성), 키 재지정 목록(migration만), 옛 핀 목록(알 때만)이다. 결과는 새 노드의 입력 기본값·고아 핀과 그 노드에 닿은 간선의 새 키·순번이다. 규칙은 6.4절을 구체화한 것이다.
1. 키 재지정: 간선 끝·입력 기본값·고아 핀의 키를 재지정 목록으로 바꾼다. 재지정에 없는 키는 그대로 간다(항등). 노드에 쓰인 서로 다른 두 옛 키가 같은 새 키로 가거나(예: 이미 B가 있는데 A → B) 새 키가 None이면 실패다(`MigrationInvalid`).
2. 간선 끝: 키가 새 핀 목록에 같은 방향으로 있으면 그 핀의 간선이다. 키가 없으면 그 키의 고아 핀 간선이 된다(고아 핀 방향 = 간선 끝 방향). 키가 있는데 방향이 다르면 실패다(`PinDirection` — 같은 키를 현재 핀과 고아 핀에 함께 둘 수 없다, GI8). 간선은 키로 핀을 가리키므로 키 재지정이 없으면 간선 데이터는 바뀌지 않는다.
3. 입력 기본값: 새 입력 핀이 있고 값 정책이 Hidden이 아니면 남긴다. 키가 없으면 그 키 고아 핀의 값이 된다. 키가 출력 핀이면 `PinDirection`, Hidden 입력 핀이면 `ValueHidden`으로 실패한다(GI8).
4. 기존 고아 핀: 같은 키가 새 핀 목록에 같은 방향으로 생기면 재결합한다(간선·값이 현재 핀으로, 고아 핀 제거 — GI8). 방향이 다르면 실패다(`RetainedShadowed`).
5. 결과 검사: 현재 핀에 남거나 재결합한 간선·값이 새 핀 규칙을 지켜야 한다. `maxEdges` 초과는 `EdgeLimit`, Hidden 핀의 값은 `ValueHidden`이다. 순번은 새 핀이 `ordered`면 (옛 순번, 정규 간선 순서) 순으로 0부터 다시 매기고, 아니면 0이다. 고아 핀으로 간 간선은 순번을 그대로 둔다(9.4절 — 재결합 때 다시 매긴다).
6. 고아 핀의 `lastType`은 옛 핀 목록을 알면 그 핀 타입, 모르면(migration) `UnresolvedPinType`이다. 간선·값이 없는 고아 핀은 만들지 않고, 남은 고아 핀 중 간선·값이 없어진 것은 지운다(GI7).

UE는 이름과 방향이 함께 맞아야 핀을 잇고(`ED/BlueprintGraph/Private/K2Node.cpp:907`) 반대 방향 고아 핀이 같은 이름의 현재 핀과 함께 있을 수 있다. Rocks는 GI8(키 하나에 현재 핀·고아 핀 중 하나)을 지키므로 그 경우를 실패로 둔다(한계 — 키를 (키, 방향)으로 넓히는 것은 요구가 생길 때).

`SetNodeProperties`는 NG1의 `PinsDropped`·`RetainedShadowed` 거부 대신 이 루틴을 쓴다(사유 `PinsDropped`는 없앤다). op는 속성 바꾸기·고아 핀 추가·제거·재결합·순번 바꾸기이고 모두 같은 patch에 들어간다. 통지는 `NodePropertiesChanged`, `NodePinsChanged`, 바뀐 고아 핀마다 `RetainedPinChanged`, 순번이 바뀐 핀마다 `EdgeOrderChanged`다.

**migration 함수(NG3a).**

```cpp
struct NodeMigrationInput {
    const GraphDocument& document;
    const Graph& graph;
    const GraphNode& node;       // 지금까지의 단계를 거친 노드(키 재지정 반영)
    uint32 fromVersion;
    NamePool& names;
};

struct PinKeyRename { PinKey from; PinKey to; };

struct NodeMigrationResult {     // 호출 전에 노드의 종류·버전·속성 사본으로 채워 둔다
    NodeTypeId type;             // 바꾸면 1:1 교체(같은 도메인, `Graph.` 종류 아님)
    uint32 schemaVersion;
    PropertyRecord properties;
    Array<PinKeyRename> renames; // 이 단계의 키 재지정
};

using MigrateFn = Result<void> (*)(const NodeMigrationInput&, NodeMigrationResult&) noexcept;
```

- 한 단계는 버전을 반드시 올린다. 같은 종류면 `fromVersion` < 결과 버전 ≤ 서술 버전, 다른 종류면 1 ≤ 결과 버전 ≤ 그 종류의 서술 버전이다. 결과가 서술 버전에 닿을 때까지 그 종류의 `migrate`를 거듭 부르고, 단계 수 상한은 `MaxMigrationSteps`(64)다. 1:1 교체 뒤에는 새 종류의 `migrate`가 이어받는다.
- 등록 검사: `schemaVersion` > 1인 서술은 `migrate`가 있어야 한다(없으면 `InvalidArgument`). 사슬이 실제로 끝까지 가는지는 실행 때 본다.
- 결과 속성 Record의 schema는 결과 종류 서술의 `propertiesStruct`여야 하고 크기는 `MaxPropertyRecordBytes` 이하다. 1:1 교체 결과가 `SinglePerDocument`를 어기면 실패다.
- 단계마다의 재지정은 차례로 합성한다. 한 단계 안에서 같은 옛 키가 두 번 나오거나 키가 None이면 실패다. 최종 키 재지정과 최종 핀 목록으로 핀 재정리 루틴을 한 번 돈다.
- 함수는 상태 없이 결정적이어야 한다(같은 입력 → 같은 결과). 그래야 에디터와 쿠커의 결과가 같다.
- 그 밖의 실패: `Disabled` 노드인데 결과 종류에 비활성 허용이 없음(`EnableState`), 결과 노드의 동적 핀을 계산할 수 없음(`PropertiesSchema`).
- 입력 기본값의 값 변환(핀 타입이 바뀐 경우)은 NG3에서 하지 않는다. 값은 키만 따라가고, 타입이 맞지 않는 값은 도메인 검증이 보고한다(한계 — 요구 시 `NodeMigrationResult`에 기본값 목록을 더한다).

**migration 적용(NG3a).**
- `GraphMutator::Migrate(source, GraphMigrationReport& report)`: 서술 버전보다 낮은 노드를 그래프 순·노드 순으로 찾아 노드마다 계획하고 바로 적용한다. 다음 노드는 앞 노드를 적용한 상태에서 계획한다(양 끝이 모두 옮겨지는 간선, 여러 노드가 같은 `SinglePerDocument` 종류로 바뀌는 경우 — 먼저 온 노드가 이긴다 — 가 결정적이다). 계획·적용이 실패한 노드(함수 오류·버전 규칙·schema·핀 재정리 실패·단계 상한)는 그 노드의 op만 되돌려 옛 버전으로 두고 보고서에 사유를 적는다. revision을 하나 올리고 원인 Migration 통지 묶음을 보낸다. undo 이력에 넣지 않으므로 그 전에 받은 patch는 모두 낡은 것이 된다(`StaleHandle`). 옮길 노드가 없으면 아무것도 하지 않는다(revision 그대로). bracket이 열려 있으면 `Busy`다.
- `MigrateGraphDocument(document, layout, registry, report)`: 같은 일을 하는 자유 함수다. 내부에서 임시 `GraphMutator`(새 id를 발급하지 않으므로 늘 실패하는 내부 발급기)를 만들어 `Migrate`를 부르므로 구현은 하나다. 쿠커·headless 열기·commandlet이 쓴다. 그래서 에디터와 쿠커의 결과 바이트·hash가 같다(GT7).
- `MigratedGraphDocument(document, registry, out)`(개정 90): 저장된 문서를 바꾸지 않는 쪽이 쓴다. 옛 노드가 있으면 `out`에 옮긴 사본을, 없으면 원래 문서를 준다. 배치는 문서의 모양만 담은 것을 안에서 만든다. 쿠킹과 다른 에셋의 서명 읽기가 쓴다. 불변식을 어긴 문서는 그대로 돌려주어 컴파일이 진단하게 한다.
- 보고서 항목: (그래프, 노드, 옛 종류·버전, 새 종류·버전, 만든 고아 핀 수, 실패 사유 — 성공이면 `None`). 진단 변환은 `GraphDiagnostic`(GD19) 정보·오류 수준이다.
- **migration 전 노드.** 서술 버전보다 낮은 노드는 핀 목록을 모르는 노드다. GI13은 그 노드의 속성 schema·비활성 허용·동적 핀을 보지 않고, 나머지 불변식 검사는 알 수 없는 종류와 같게 한다(6.3절 GI13 개정). 등록표의 핀 목록 계산(`CollectPins`)도 버전이 서술과 다르면 `NotFound`다. 핀·서술이 필요한 명령(그 노드 쪽 끝의 `Connect`·변환 삽입, `SetNodeProperties`, `SetInputDefault`, `SetEnableState`, `ReorderEdges`)은 `TypeVersion`으로 거부한다. `RemoveNodes`·`Disconnect`·`ResetInputDefault`(핀 목록 없이 값만 지운다 — 알 수 없는 종류와 같다)·`SetLayout`·`MoveNodesToGraph`·`RemoveRetainedPin`과 `InsertEdge`(핀 모르는 끝은 방향만 본다 — 9.4절)는 된다.
- **붙여넣기.** 조각의 옛 버전 노드는 NG3에서도 진단과 함께 뺀다(`TypeVersion`). 붙여넣기 migration은 문서 밖 노드에 migration 함수를 부를 문맥(`NodeMigrationInput`의 문서·그래프)이 없어서다. 요구가 생기면 붙여넣을 그래프를 문맥으로 하는 계획 도우미를 더한다(9절 6단계·9.4절 개정).
- `MigrateNode`는 공개 명령이 아니다. `Migrate` 내부 op(노드 바꾸기 + 그 노드 간선 바꾸기)이고 RPC·붙여넣기 목록에 나오지 않는다(8.1절 표 개정).

**등록표 변경과 다시 읽기(NG3b).**
- 등록표는 NG0대로 소유 lane 하나가 쓴다. `AddListener`·`RemoveListener`로 `NodeTypeRegistryListener::OnNodeTypesChanged(Span<const NodeTypeKey>)`를 받는다(`NodeTypeKey` = 도메인·종류). 노드 종류 등록·해제 때 보낸다.
- 해제 순서(10절): 조회에서 빼기 → 통지 → lease 놓기. 다른 스레드는 서술을 쥐지 않는다(도메인 컴파일은 필요한 정보를 복사해 넘긴다). 여러 스레드 조회가 필요해지면 컴파일 조정자(머티리얼 MS1) 착수 때 정한다.
- `GraphMutator::RefreshNodeTypes(source, Span<const NodeTypeKey>)`: 문서 소유자가 등록표 통지를 받아 부른다(연결은 NG4 lane 몫). 등록표는 이미 바뀌었으므로 bracket이 열려 있거나 통지 콜백 안이면 키를 쌓아 두었다가 bracket이 끝날 때(확정·취소)·통지가 끝날 때 반영한다. 문서 도메인의 종류만 본다. 문서를 전체 검사한다(종류 하나의 변경이 여러 노드에 닿으므로). 해제돼 자리 노드가 되거나 서술 버전이 올라 migration 전 노드가 되면 늘 통과한다. 다시 등록된 종류의 버전이 문서 노드보다 낮거나, 같은 버전인데 핀이 달라 검사에 실패하면 `TypeMismatch`를 돌려주고, mutator는 `Reload` 전까지 명령·undo·redo·bracket·migration을 `DependencyFailed`로 거부한다. 검사·미루기 중 할당 실패도 같다(검사하지 못한 문서를 받지 않는다). 통과하면 종류마다 `NodeTypesChanged` 하나(종류 Name은 `GraphChange::pin` 칸)를 원인 Registry로 보낸다. revision·문서 바이트는 그대로다. 목록의 종류가 지금 등록돼 있으면(재등록) undo 이력을 낡게 한다 — patch 안에만 남은 그 종류 노드(지운 노드)가 바뀐 핀으로 되살아나 불변식을 깨지 않게 한다. 해제만 있으면 이력은 그대로다(자리 노드는 검사가 느슨하다).
- `GraphMutator::Reload(source, GraphDocument&&, GraphDocumentLayout&&)`: 새 내용의 도메인이 같아야 하고(`TypeMismatch`), 넘긴 문서의 할당자를 그대로 쓰며(mutator보다 오래 살아야 한다), 전체 검사와 id·간선 색인 구축을 새 내용에서 먼저 한 뒤 통과하면 바꿔 넣는다(원자적). revision을 하나 올리고 이력을 낡게 하며, `DependencyFailed` 상태를 푼다. 원인 Reload 묶음에 `DocumentReloaded` 하나를 보낸다. 검사·할당 실패면 옛 내용이 그대로다. bracket이 열려 있거나 통지 콜백 안이면 `Busy`다(`Migrate`도 같다). migration은 따로 부른다(`Reload` 뒤 `Migrate`).
- 통지 원인에 Migration·Reload·Registry, 통지 종류에 `NodeTypesChanged`·`DocumentReloaded`를 더한다(8.3절).

**하위 그래프 경계 노드(NG3c).** GD25의 세 공통 종류 `Graph.Input`·`Graph.Output`·`Graph.Collapsed`를 등록표가 모든 도메인에 등록한다. 경계 핀 목록은 노드 속성이 아니라 하위 그래프 자체의 필드(그래프 인터페이스)다. 세 종류 모두 속성이 없다.

```cpp
ROCKS_ENUM() enum class PinKind : uint8 { Data, Flow, Structural };   // NodeTypeDescriptor.h에서 옮긴다
ROCKS_STRUCT() struct GraphBoundaryPin {
    Name key;            // 경계 핀 키(Collapsed 노드와 경계 노드의 핀 키)
    PinKind kind;        // Data·Flow
    Name type;           // 핀 타입 저장 이름(schema PinTypeStoredName — 기본은 PinTypeInfo 이름).
                         // 풀 때 schema FindPinTypeByStoredName, 없으면 UnresolvedPinType
    uint16 maxEdges;     // 받는 쪽 입력 핀의 간선 상한(1 이상)
};
// Graph에 더하는 필드(6.1절):
//   Guid ownerNode;                       // Collapsed: 이 그래프를 가리키는 부모의 Graph.Collapsed 노드, 그 밖 0
//   Array<GraphBoundaryPin> inputs;       // Collapsed: 경계 입력(바깥 → 안), 그 밖 빈 목록
//   Array<GraphBoundaryPin> outputs;      // Collapsed: 경계 출력(안 → 바깥), 그 밖 빈 목록
```

- 타입 저장 이름(개정 32): 경계 핀 타입은 문서에 저장되므로 세션마다 같은 이름이어야 한다. schema hook `PinTypeStoredName(type, out)`·`FindPinTypeByStoredName(name)`이 id ↔ 저장 이름을 맡는다. 기본은 표 이름(`PinTypeInfo`)이고 비교는 ASCII 대소문자 무시(NamePool과 같다)다. 사용자 타입 번호가 등록 순서로 정해지는 도메인(Plume — 사용자 enum·struct)은 덮어써 타입 등록표 이름을 쓴다. 표 밖 id·이름 없는 타입은 빈 이름(경계 핀 타입 None → UnresolvedPinType)이다. 등록표의 이름 → id는 hook 한 번이라 표 크기만큼 훑지 않는다.
- 핀: `Graph.Input`은 자기 그래프 `inputs`마다 출력 핀(무제한), `Graph.Output`은 `outputs`마다 입력 핀(`maxEdges`)이다. `Graph.Collapsed`는 `ownerNode`가 자기인 그래프를 찾아 그 `inputs`를 입력 핀(`maxEdges`)으로, `outputs`를 출력 핀(무제한)으로 갖는다. 핀 서술의 표시 이름은 비워 두고 화면이 키 원문을 보인다(디코드한 임시 문자열이나 lease 없는 pool 문자열을 서술이 가리키지 않는다). 값 정책은 Editable이다(Collapsed 입력 기본값의 뜻은 도메인 컴파일이 정한다). 등록표 `CollectPins`가 세 종류를 직접 계산한다(타입 이름 → 색인은 문서 도메인 schema 표).
- 이렇게 둔 이유: 핀 목록을 셀 때 Record를 디코드하지 않으므로 ObjectRegistry·소유 스레드가 필요 없고(검증·쿠커·붙여넣기 어디서나 같다), 디코드한 임시 문자열 수명 문제도 없다. 하위 그래프의 인터페이스가 그래프에 있으므로 경계 노드를 지우고 다시 만들어도 인터페이스가 남는다(MetaSound graph interface와 같은 방향). 타입을 이름으로 두어 도메인 타입 표 순서가 바뀌어도 문서가 안정하다.
- 버린 대안: 경계 노드 속성 Record(+ ObjectRegistry 디코드 또는 전용 decoder) — 디코드 문맥·스레드 제약, 리플렉션 wire를 손으로 따라가는 decoder의 유지 비용. `Graph.Collapsed` 속성에 대상 GraphId — 같은 디코드 문제이고, 두 쪽 참조가 어긋날 수 있다(지금은 `ownerNode` 한쪽만 참조).
- 경계 노드 capability: `Graph.Input`·`Graph.Output`은 삭제·복제·비활성 불가다(UE도 tunnel 그래프 안 경계 노드를 지울 수 없다 — `ED/BlueprintGraph/Private/K2Node_Tunnel.cpp:132–149`). `Graph.Collapsed`는 삭제 가능·복제 가능(개정 43 — 그래프와 함께, 10.2절)·비활성 불가다.
- 불변식(6.3절 표에 더함):
  - GI15: Collapsed 역할 그래프에는 `Graph.Input`·`Graph.Output`이 각각 정확히 하나 있고, 그 밖의 그래프에는 없다. `inputs`·`outputs` 키는 None이 아니고 둘을 합쳐 겹치지 않으며(`Graph.Collapsed` 핀 목록이 되므로) 합계는 `MaxPinsPerNode` 이하, kind는 Data·Flow, `maxEdges`는 1 이상이다. Collapsed가 아닌 그래프의 경계 목록은 비어 있다. 주 그래프의 `ownerNode`는 0이다(도메인 그래프의 주인은 10.2절 GI17).
  - GI16: Collapsed 역할 그래프의 `ownerNode`는 다른 그래프에 있는 `Graph.Collapsed` 노드다. `Graph.Collapsed` 노드마다 그것을 `ownerNode`로 갖는 그래프가 정확히 하나 있다. 가리킴 관계에 순환이 없다(Collapsed가 아닌 그래프에서 내려가는 나무). `Graph.Collapsed`는 어느 역할의 그래프에나 둘 수 있다.
- 명령:
  - `AddGraph`는 Collapsed 역할일 때 `ownerNode`(0 아님)를 받는다. 경계 목록은 빈 채로 시작한다.
  - 새 공통 명령 `SetGraphBoundary(graph, inputs, outputs)`: Collapsed 그래프의 경계 목록을 바꾼다. 같은 명령 안에서 그 그래프의 `Graph.Input`·`Graph.Output`과 부모 `Graph.Collapsed`를 핀 재정리한다(사라진 경계 핀에 닿은 간선·값은 고아 핀으로). 경계 목록은 그래프 머리 op 하나로 바뀌고, 그 op를 적용할 때(undo·redo 포함) `GraphBoundaryChanged`와 세 노드의 `NodePinsChanged`를 기록한다.
  - `RemoveNodes`가 `Graph.Collapsed`를 지우면 그 노드를 `ownerNode`로 갖는 하위 그래프(와 그 안의 하위 그래프)를 같은 patch에서 먼저 지운다(UE `UK2Node_Composite::DestroyNode` — `ED/BlueprintGraph/Private/K2Node_Composite.cpp:73–84`). 연쇄로 지우는 그래프 안의 경계 노드는 삭제 불가 검사에서 빼고, 그 밖의 노드에 삭제 불가가 있으면 `CannotDelete`다.
  - `RemoveGraph`는 `ownerNode`가 문서에 있는 그래프를 거부한다(`GraphReferenced` — 노드를 지워야 한다). 지우는 그래프 안에 `Graph.Collapsed`가 있으면 그 하위 그래프도 연쇄로 지운다(같은 삭제 불가 규칙).
  - `AddNode`·`InsertNode`: `Graph.Input`·`Graph.Output`은 Collapsed 그래프에만 넣을 수 있다(`BoundaryNode`). `Graph.Collapsed`는 그 노드를 `ownerNode`로 갖는 그래프가 이미 있고(같은 목록의 앞 `AddGraph`), 넣는 그래프가 그 하위 그래프 나무 안이 아니어야 한다(`OwnerCycle`).
  - `MoveNodesToGraph`는 경계 노드를 옮기지 않는다(`BoundaryNode`). `Graph.Collapsed`를 옮길 때 대상이 자기 하위 그래프 나무 안이면 거부한다(`OwnerCycle`).
  - GI15·GI16의 "정확히 하나"는 명령 목록 끝에 검사한다(`AddGraph` → 경계 노드 `AddNode` → 부모 `Graph.Collapsed` `AddNode` 목록이 중간 상태를 거치므로 — `InsertNode`의 GI7 목록 끝 검사와 같은 방식). 그래프·경계 노드·`Graph.Collapsed`를 건드린 목록만 검사한다. 어기면 목록 전체가 실패한다(`BoundaryNode`).
- **접기·펼치기 도우미.** `GraphFold.h`의 두 함수가 공통 명령 목록을 만든다(8.1절 접기 행).
  - `BuildCollapseCommands(view, layout, graph, nodes, ids, out, options, result)`: 경계를 건너는 간선이 닿는 안쪽 핀마다 경계 핀 하나(키는 안쪽 핀의 이름, 차례는 `nodes`와 핀의 차례 — 11.4.27절, 안쪽 핀의 kind·타입 이름·`maxEdges`)를 만든다. 순서는 건너는 간선 `Disconnect` → `AddGraph`(Collapsed, `ownerNode` = 새 Collapsed 노드 id) → `SetGraphBoundary` → 경계 노드 `AddNode` → `MoveNodesToGraph` → `Graph.Collapsed` `AddNode`(옮긴 노드 배치의 중심) → 바깥·안쪽 `Connect`(`requireMake`)다. 경계 노드 배치는 옮긴 노드 경계 상자의 왼쪽·오른쪽이다.
  - `BuildExpandCommands(view, graph, collapsedNode, out, report, options)`: 반대 순서다. `Graph.Collapsed`·경계 노드에 닿은 간선 `Disconnect` → 경계 노드가 아닌 노드 `MoveNodesToGraph`(부모로) → `Graph.Collapsed` `RemoveNodes`(경계 노드만 남은 하위 그래프가 연쇄로 지워진다) → 경계 핀마다 바깥 끝 × 안쪽 끝 `Connect`(`requireMake`) → `Graph.Collapsed` 입력 기본값은 바깥 간선이 없던 경계 핀의 안쪽 끝 입력 핀에 `SetInputDefault`(Hidden이면 버리고 진단)다.
  - 다시 잇는 `Connect`는 `requireMake`다(schema의 Replace·Deny 판정이 접기 전에 있던 연결을 바꾸지 않게 — 거부되면 목록 전체 실패).
  - 거부: 접기는 건너는 간선이 고아 핀·구조(Structural) 핀·핀 모르는 노드에 닿으면 `Unsupported`, 펼치기는 `Graph.Collapsed`·경계 노드에 고아 핀이 있으면 `Unsupported`다(그 간선·값을 이을 곳이 없다 — 조용히 버리지 않는다). 펼칠 때 `Graph.Input`에서 `Graph.Output`으로 바로 가는 간선은 바깥 시작 × 그 출력의 바깥 끝으로 잇는다. 옮길 곳 없는 입력 기본값은 `GraphFoldReport::droppedDefaults`로 센다.
  - 한계: 순번 있는 출력 핀을 건너는 간선은 다시 이을 때 끝에 붙는다(왕복 시험에서 뺀다). 주석과 놓는 자리는 11.4.27절이 정한다. 접기 대상에 경계 노드가 있으면 거부한다.
  - 머티리얼 MS1 컴파일이 Collapsed 그래프를 받는지는 MS1 착수 때 정한다(받지 않으면 도메인 검증 오류 — 공통 펼침 도우미는 그때).
- **컴파일 공용 도우미(개정 11).** 도메인 컴파일러(머티리얼 번역·SoundGraph)가 함께 쓰는 문서 읽기 도우미다. 머티리얼 모듈이 먼저 만든 것을 두 번째 도메인(AudioSystem 3.57 AU10f3)이 생겨 NodeGraph로 옮겼다(동작 그대로).
  - `GraphFlatten.h` `FlattenCollapsedGraphs(document, main, names, out, owners, problems)`: 주 그래프의 `Graph.Collapsed`를 하위 그래프 내용으로 바꾼 평탄한 사본(중첩 포함)과 옮긴 노드의 원래 그래프(`FlattenedNodeOwner` — 진단 위치)를 만든다. 경계 핀의 연결 없는 기본값은 받는 쪽 입력 기본값이 된다. 펼치기 전에 문서를 훑어 문제를 찾고, 있으면 펼치지 않는다. 하위 그래프 없는 접힌 노드는 그대로 둔다. 문서는 바꾸지 않는다.
    - 문제(`FlattenProblem`)는 종류, 노드, 그 노드가 있는 그래프다. 종류는 비활성 접힌 노드(`Disabled`), 경계 입력 하나에 간선 여럿(`MultipleEdges`), 중첩이 그래프 수를 넘음(`TooDeep`), 지나가기만 하는 고리(`Loop`)다. 하나만 고르면 임의인 노드 id의 순서가 정하므로 찾은 것을 모두 돌려준다(개정 93). `TooDeep`이면 그래프가 서로를 품으므로 거기서 멈추고 고리는 보지 않는다. `MultipleEdges`는 펼치기 전의 그래프에서 센다. 그래서 두 간선 가운데 하나의 소스가 비어 있어도 문제다. 컴파일러는 저마다 진단 코드를 정하고 문구는 `FlattenProblemMessage`를 쓴다.
    - 여러 간선(개정 95): 인자 `FlattenSharedInputs`가 정한다. 기본인 `Reject`는 경계의 받는 핀(접힌 노드의 입력, `Graph.Output`의 입력)에 간선이 둘 이상이면 `MultipleEdges`다. `Link`는 그 경계 핀의 `maxEdges`까지 받아 간선마다 안쪽의 받는 핀에 잇고, 넘으면 `MultipleEdges`다. 두 길로 온 같은 간선은 하나만 남긴다. 이 함수는 노드 종류의 핀을 모르므로 안쪽 핀이 여럿을 받는지는 `Link`를 쓰는 도메인이 펼친 그래프에서 확인한다. 첫 사용처는 식물 그래프다(Foliage 16.7절).
    - 고리(개정 93): 접힌 노드의 출력이 자기 입력으로 돌아오면, 받는 안쪽 노드를 그 출력의 소스에 잇는다. 그래서 계산하는 노드가 있는 고리는 펼친 그래프에 고리로 남고 도메인의 순환 검사가 진단한다. 접힌 노드 둘 이상이 서로 이은 것과 중첩도 같다.
    - 접힌 노드와 재경유만 지나는 고리는 펼치면 노드가 남지 않거나 재경유의 순환(GI10이 막는 것)이 된다. 고리 위의 접힌 노드와 재경유 모두에 `Loop`를 낸다. 그 값을 쓰는 노드가 없어도 낸다. 도메인은 이것을 순환 오류로 보인다. 다른 에셋의 함수 안에 있으면 함수를 부르는 노드에 낸다. 그 진단은 부르는 노드에 모이므로 문제의 종류마다 하나다. 머티리얼은 첫 문제의 안쪽 위치도 함께 준다.
  - `NodePropertyReader.h`·`NodePropertyList.h`: 노드 속성·입력 기본값 Record를 객체 Registry 없이 필드 이름으로 읽는다(동적 핀 함수·컴파일러 — 소유 스레드 제약 없음). 처음 정한 곳은 MaterialSystem 19.13.3절이다.
- **기존 데이터.** 노드 없는 Collapsed 그래프를 쓰는 시험 표본·텍스트 문서는 NG3c에서 GI15·GI16에 맞게 고친다. 텍스트 codec(9.4절)과 의미 바이트(8.4절)는 `Graph`의 새 필드를 쓴다.
- **붙여넣기.** 접힌 노드는 자기 그래프와 함께 복제된다(개정 43 — 10.2절). 경계 노드를 따로 고르면 복사 대상에서 빠지고, 붙여넣기에서도 진단과 함께 빠진다(`CannotDuplicate`).
- 의미 바이트: 하위 그래프를 펼치지 않고 그대로 넣는다. 펼친 뜻은 도메인 컴파일이 정한다(공통 펼침 도우미는 도메인 요구 때).

**시험.**
- NG3a: 핀 재정리 규칙마다 양성·음성(간선 남김·고아 핀 생성·값 이동·재결합·방향 충돌·`maxEdges`·Hidden·순번 다시 매기기·GI7 정리), `SetNodeProperties` 왕복 undo·redo 바이트 동일, migration 사슬(여러 단계, 키 재지정 합성, 1:1 교체 후 이어받기, 단계 상한, 버전 규칙 위반, 속성 schema 틀림, `SinglePerDocument`), 실패 노드 보존과 보고, migration 전 노드 명령 거부, 에디터·자유 함수 결과 바이트·hash 동일(GT7), 이력 낡음, 할당 실패 주입.
- NG3b: 해제 → 자리 노드 표시·바이트·revision 불변·이력 유지, 재등록 복원·이력 낡음, 버전 올린 재등록 → migration 전 노드, 같은 버전 핀 바뀐·버전 낮춘 재등록 → `TypeMismatch`·`DependencyFailed`·`Reload`로 복구, `Reload` 성공·도메인 다름·검사 실패·`Busy`, bracket 중 등록 변경을 미뤘다가 끝날 때 반영, 통지 원인(GT8).
- NG3c: GI15·GI16 양성·음성, `SetGraphBoundary`의 세 노드 핀 재정리와 undo·redo 통지, 하위 그래프 연쇄 삭제와 undo, `GraphReferenced`, 접기·펼치기 왕복(펼친 뒤 의미 바이트가 접기 전과 같음), 무작위 명령열에 접기·펼치기 섞기, 붙여넣기 제외 진단.

### 10.2 도메인 하위 그래프의 주인(NG3d)

상태 기계의 상태처럼 도메인이 정한 노드가 하위 그래프를 가질 수 있게 한다. 처음 쓰는 곳은 [애니메이션 그래프](../AnimationGraph/03-AssetCompile.ko.md) 3.2절이다.

NG3c까지는 주인 노드(`ownerNode`)가 접힌 그래프에만 있었다. 그래서 상태 노드를 지워도 그 그래프가 남고, 복사하면 그래프가 따라오지 않는다. UE의 상태와 전이는 자기 그래프(`BoundGraph`, `CustomTransitionGraph`)를 노드가 갖고, 지울 때와 붙여넣을 때 함께 다룬다(`ED/AnimGraph/Private/AnimStateNode.cpp:114–170`, `AnimStateTransitionNode.cpp:190–259, 730–749`).

**규칙.**

- 역할이 `DomainDefined`인 그래프도 `ownerNode`를 가질 수 있다. 0이면 지금처럼 주인이 없는 그래프다. 경계 목록과 경계 노드는 여전히 접힌 그래프에만 있다.
- 한 노드가 그래프를 여럿 가질 수 있다. `domainRole`이 서로 달라야 한다. 전이는 조건 그래프와 전이 그래프를 함께 갖는다.
- 노드 종류가 가질 수 있는 역할을 서술에 적는다.

```cpp
// 노드 종류가 갖는 하위 그래프의 역할 하나다.
struct OwnedGraphRole {
    uint32 domainRole = 0;
    // 새 그래프의 제목이다(영어).
    StringView title;
    // 메뉴로 노드를 만들 때 그래프도 함께 만든다. 거짓이면 도메인 명령이 필요할 때 만든다.
    bool createWithNode = true;
};

struct NodeTypeDescriptor {
    // …
    // 이 종류의 노드가 가질 수 있는 하위 그래프다. 역할이 겹치면 등록을 거부한다. staticPins처럼 등록할
    // 때 복사한다.
    Span<const OwnedGraphRole> ownedGraphs;
};
```

- 역할의 그래프가 반드시 있어야 하는지는 공통 층이 정하지 않는다. 노드의 속성에 따라 달라지기 때문이다(전이 그래프는 `Custom`일 때만 있다). 도메인의 `Validate`와 컴파일러가 본다. 속성을 `Custom`으로 바꾸며 그래프를 더하는 일은 도메인 편집기의 속성 명령이 한 목록으로 묶는다(애니메이션 그래프는 AG9).
- 주인의 종류가 등록되어 있지 않으면 역할을 확인하지 않고 그래프를 그대로 둔다. 자리 노드를 지키는 규칙(GD14)과 같다. migration 전 노드도 마찬가지다.
- `Graph.`으로 시작하는 공통 종류는 도메인 그래프의 주인이 될 수 없다.

**불변식.** GI15와 GI16을 고치고 하나를 더한다. 표에 적지 않은 GI15와 GI16의 규칙은 그대로다.

| 번호 | 규칙 |
|---|---|
| GI15(고침) | "접힌 그래프가 아니면 `ownerNode`가 0이다"를 "주 그래프의 `ownerNode`가 0이다"로 바꾼다 |
| GI16(고침) | 접힌 그래프의 주인이 다른 그래프에 있는 `Graph.Collapsed`인지는 그대로 본다. 순환은 역할에 관계없이 주인을 따라 올라가며 본다 |
| GI17(새로) | `ownerNode`가 0이 아닌 도메인 그래프의 주인은 다른 그래프에 있는 노드이고, 그 종류가 `domainRole`을 가질 수 있다. 같은 주인과 역할의 그래프는 하나다. 주인을 따라 올라가면 주인이 없는 그래프에서 끝난다. 순환에 든 그래프마다 그 그래프의 규칙으로 알린다(접힌 그래프는 GI16, 도메인 그래프는 GI17) |

**명령.**

- `AddGraph(graph, role, domainRole, title, ownerNode)`: 도메인 역할도 `ownerNode`를 받는다. 주인은 같은 목록의 앞이나 뒤에서 더해도 된다. 목록 끝에 GI17을 확인한다. 이미 같은 역할의 그래프가 있으면 `OwnedGraphExists`로 거부한다.
- `RemoveNodes`: 노드가 가진 그래프를 모두 먼저 지운다. 그 안의 노드가 가진 그래프도 지운다. 한 patch이므로 되돌리기도 한 번이다.
- **지울 수 없는 노드.** `CanDelete`가 거짓인 노드는 사용자가 그 노드만 지우는 것을 막는다. 그래프를 통째로 지울 때는 아래처럼 한다.

| 지우는 그래프 | `CanDelete`가 거짓인 노드가 있으면 |
|---|---|
| 도메인 그래프. 주인과 함께 지우든 `RemoveGraph`로 지우든 같고, 주인이 없어도 같다(개정 92) | 함께 지운다. 상태 그래프의 출력 pose나 함수의 시작 노드처럼 늘 들어 있기 때문이다 |
| 그런 도메인 그래프를 거쳐 닿은 그래프 | 함께 지운다 |
| 그 밖의 접힌 그래프 | 지금처럼 `CannotDelete`로 거부한다 |

- `RemoveGraph`: 접힌 그래프는 지금처럼 `GraphReferenced`로 거부한다. 도메인 그래프는 주인이 있어도 지울 수 있다. 전이를 `Custom`에서 다른 방식으로 바꿀 때 전이 그래프만 지운다(UE `AnimStateTransitionNode.cpp:506–517`). 지우면 안 되는 역할은 도메인이 명령을 만들지 않고, 지워졌으면 컴파일러가 오류로 알린다.
- `AddNode`, `InsertNode`, `MoveNodesToGraph`: 노드를 자기가 가진 그래프 안이나 그 아래에 둘 수 없다(`CollapsedCycle`의 이름을 `OwnerCycle`로 바꾼다). 등록되지 않은 종류와 migration 전 노드도 같다. 목록 끝에도 주인을 따라 올라가 순환이 없는지 다시 본다.
- 접기와 펼치기는 주인 노드를 옮길 뿐이다. `ownerNode`가 노드 id이므로 그래프는 바뀌지 않는다. `FlattenCollapsedGraphs`도 노드 id를 지키므로 컴파일러가 평탄한 사본의 노드로 주인을 찾을 수 있다.

**양 끝이 있어야 하는 노드.** 상태 기계의 전이는 두 상태를 잇는 노드다. 한쪽을 잃으면 뜻이 없다. UE의 전이는 핀의 연결이 비면 스스로 지운다(`AnimStateTransitionNode.cpp:324–339`). capability `RequiresBothEnds`를 더한다. 입력과 출력에 간선이 하나씩은 있어야 하는 종류다.

- `RemoveNodes`는 지울 노드의 목록을 먼저 넓힌다. 지울 노드와 이어진 `RequiresBothEnds` 노드 가운데, 그 노드들을 지우면 한쪽 간선이 모두 없어지는 것을 더한다. 처음부터 비어 있던 쪽은 까닭으로 세지 않는다. 더할 것이 없을 때까지 되풀이한다. 처음부터 고른 노드와 겹쳐도 된다. 넓힌 목록의 노드에도 `CanDelete`를 본다.
- 붙여넣기는 조각 안에서 한쪽 끝이라도 없는 노드를 `MissingEnd` 진단과 함께 뺀다. 그 노드의 그래프도 빠진다. 상태를 빼서 전이의 끝이 없어진 경우도 같다. 바깥 간선으로 다시 이어질 끝은 있는 것으로 본다.
- `Disconnect`는 노드를 지우지 않는다. 연결을 옮길 때 먼저 끊고 잇기 때문이다. 대신 화면이 맡는다. 연결 끊기(Break) 명령은 끝을 잃는 노드를 `RemoveNodes`로 지운다. 이 목록은 NodeGraphTools의 `GraphBreakLinks.h`(`BuildBreakLinkCommands`, `CollectNodesLosingEnds`, `HasLinksAtBothEnds`)가 만든다. 연결 옮기기가 이을 곳 없이 끝나면 끊은 것을 되돌린다.
- 저장된 문서에 끝이 없는 노드가 있어도 공통 층은 거부하지 않는다. 도메인의 `Validate`가 알린다.

**끌어서 전이 만들기.** 상태에서 상태로 끌면 전이 노드가 그 사이에 생긴다. UE도 변환 노드 판정으로 한다(`ED/AnimGraph/Private/AnimationStateMachineSchema.cpp:206–208, 244–272`). 지금 변환 노드는 속성이 없는 종류만 된다. 다음과 같이 넓힌다.

- 속성이 있는 종류는 schema의 `WriteNewNodeProperties`로 새 속성을 만든다. 재정의하지 않은 도메인은 지금처럼 `ConversionInvalid`다.
- 변환 노드 넣기를 명령 목록으로 만든다. `AddNode`, `AppendOwnedGraphs`, `Connect` 둘이다. 그래서 놓기 판정과 하위 그래프 생성이 메뉴와 같다.
- 하위 그래프를 함께 만들 수 없는 종류(`AppendOwnedGraphs`가 `Unsupported`)는 `ConversionInvalid`다. id 발급과 할당의 오류는 그대로 돌려준다.
- 연결 미리 보기(`GraphConnectCheck`)도 같은 규칙을 쓴다. 이때 id 발급기는 주지 않는다.

**놓을 수 있는 그래프.** 상태는 상태 기계 그래프에만, pose 노드는 pose 그래프에만 놓는다. 도메인 schema에 판정 하나를 더한다.

```cpp
// context에 type 노드를 둘 수 있는지다. context는 노드를 놓는 그래프이고, 접힌 그래프면 주인을 따라
// 올라가 처음 만나는 접히지 않은 그래프다. 동기이고 빠르다. 기본은 참이다.
virtual bool CanPlaceNode(const Graph& context, const NodeTypeDescriptor& type) const noexcept;
```

- `AddNode`, `InsertNode`, `MoveNodesToGraph`로 놓은 노드를 **명령 목록 끝에** 판정한다. 접기는 접힌 노드를 더하기 전에 안의 노드를 옮기므로, 도중에는 context를 알 수 없다. 거짓이면 그 노드를 놓은 명령의 `NodeNotAllowed`로 목록 전체를 거부한다.
- 접힌 노드를 놓으면 그 안의 노드도 판정한다. 접힌 그래프만 따라 내려가고 도메인 그래프에서 멈춘다. 도메인 그래프의 context는 바뀌지 않기 때문이다.
- 공통 종류(재경유, 접힌 노드)도 묻는다. 상태 기계는 둘 다 받지 않는다. 경계 노드는 묻지 않는다. 접힌 노드를 받지 않는 그래프에서 `BuildCollapseCommands`는 `Unsupported`를 돌려준다.
- 노드 메뉴(`CollectGraphActions`)는 거짓인 종류를 빼고, 붙여넣기는 그 노드를 `NodeNotAllowed` 진단과 함께 뺀다.
- 등록되지 않은 종류는 묻지 않는다. 저장된 문서에 이미 들어 있는 노드는 거부하지 않는다. 도메인의 `Validate`가 알린다.

`CreateDefaultNodes`는 도메인 역할을 알아야 상태 그래프와 조건 그래프에 다른 노드를 만들 수 있다. `role` 뒤에 `uint32 domainRole`을 더한다. 지금 재정의한 도메인은 셋(머티리얼, SoundGraph, Plume)이고 값을 쓰지 않는다.

**도우미.** `GraphOwnership.h`에 둔다.

```cpp
// node가 가진 domainRole 그래프다. 없으면 nullptr이다.
const Graph* FindOwnedGraph(const GraphDocument& document, Guid node, uint32 domainRole) noexcept;

// graph의 주인 노드가 있는 그래프다. 주인이 없거나 문서에 없으면 nullptr이다.
const Graph* FindOwnerGraph(const GraphDocument& document, const Graph& graph) noexcept;

// graph의 노드가 놓인 자리를 정하는 그래프다(CanPlaceNode의 context).
const Graph* FindContextGraph(const GraphDocument& document, const Graph& graph) noexcept;

// node의 종류가 createWithNode로 적은 그래프마다 AddGraph와 기본 노드 명령을 out 끝에 더한다.
// 노드를 더하는 명령 뒤에 부른다. 기본 노드가 또 createWithNode 그래프를 요구하면 Unsupported다.
Result<void> AppendOwnedGraphs(const GraphReadView& view, NodeTypeId type, Guid node,
                               GraphIdSource& ids, GraphCommandList& out) noexcept;

// 검사와 붙여넣기가 함께 쓰는 판정이다: 종류가 역할을 받는지, 노드가 그래프의 주인이 될 수 있는지,
// 경계 핀 하나가 GI15를 지키는지.
bool HasOwnedGraphRole(const NodeTypeDescriptor& descriptor, uint32 domainRole) noexcept;
bool CanOwnGraph(const NodeTypeRegistry& registry, DomainId domain, const GraphNode& owner,
                 const Graph& graph) noexcept;
bool IsValidBoundaryPin(Span<const GraphBoundaryPin> inputs, Span<const GraphBoundaryPin> outputs,
                        usize position) noexcept;
```

- 부르는 곳은 셋이다. 메뉴와 놓기가 함께 쓰는 `AddNewNode`(`GraphActions.cpp`), 변환 노드 넣기, 새 문서의 기본 노드(`NewGraphDocument.cpp`)다.
- 문서 전체에서 주인을 찾는 검사(GI16, GI17)는 주인 id로 정렬한 표를 한 번 만든다. 그래프마다 모든 그래프를 훑지 않는다. 상태 기계는 그래프가 천 개를 넘을 수 있다.

**복사와 붙여넣기.** NG7로 미뤘던 하위 그래프 복제를 여기서 한다.

- 조각에 `graphs`를 더한다. 고른 노드가 가진 그래프와 그 아래 그래프 전부다. 항목은 문서 형식의 그래프와 같은 키를 쓰고, 노드는 조각의 노드(`GraphFragmentNode`)다. 읽지 못한 속성의 타입 이름을 잃지 않기 위해서다. 순서는 GraphId 순이다. 비어 있으면 키를 쓰지 않으므로 지금 조각의 byte는 그대로다.
- `Graph.Collapsed`도 복제할 수 있게 한다. 경계 노드는 여전히 따로 고를 수 없고, 그래프와 함께만 간다.
- 붙여넣기는 그래프, 노드, 주석의 id를 모두 새로 받고 간선과 `ownerNode`를 다시 잇는다. 명령 목록은 하나다.
- **명령 순서:** 모든 `AddGraph` → `SetGraphBoundary` → 모든 `InsertNode` → `InsertEdge` → 바깥 간선 `Connect` → 주석과 북마크. 접힌 노드를 넣을 때 그 그래프와 경계 목록이 이미 있어야 하기 때문이다.
- **핀 계산:** 붙이기 전 판정은 대상 문서에 조각의 그래프를 더한 임시 문서에서, 노드마다 자기 그래프로 핀을 센다. 대상 문서로 세면 조각의 접힌 노드는 핀이 없다. 임시 문서에 간선은 넣지 않는다. 하위 그래프가 없는 조각은 지금처럼 대상 문서로 센다. 새 id는 핀 판정 앞에서 받는다. 핀 판정에서 빠지는 노드의 id는 쓰지 않고 버린다.
- **조각 확인.** 사람이 고친 조각도 온다. 아래에 걸리면 주인 노드와 그 아래 그래프를 모두 빼고 진단 하나(`SubgraphInvalid`)를 남긴다. 목록 전체가 거부되지 않게 하기 위해서다.
  - 그래프가 없거나 둘 이상인 `Graph.Collapsed`
  - 경계 노드가 하나씩이 아니거나 경계 목록이 GI15에 어긋나는 접힌 그래프
  - 주인의 종류가 받지 않는 역할, 같은 주인과 역할의 그래프 둘
- 간선은 붙일 수 있는 것만 남긴다. 같은 간선의 둘째부터, 입력 핀의 상한을 넘는 것, 재경유끼리 도는 고리를 닫는 것은 `EdgeDropped`로 뺀다. 크기 상한을 넘는 속성이나 값을 가진 노드는 `NodeData`로 뺀다. 그래프 하나의 노드 수와 간선 수 상한은 미리 보지 않는다. 넘으면 목록 전체가 `GraphFull`로 거부된다.
- 겹치는 그래프, 노드, 주석 id와, 고른 노드에서 닿지 않는 그래프는 조각 읽기 오류다(`InvalidValue`).
- 노드가 판정에서 빠지면 그 노드가 가진 그래프도 빠진다. 고른 노드든 하위 그래프 안의 노드든 같다. 진단은 그 노드의 것 하나다. 경계 노드가 빠지면 접힌 그래프 전체가 빠진다.
- 하위 그래프 안의 노드는 `CanDuplicate`를 보지 않는다. 그 표시는 노드를 따로 복제하는 것을 막는 뜻이다. `CanPasteNode`도 고른 노드에만 묻는다. 나머지 판정(종류 버전, 속성, `SinglePerDocument`, `CanPlaceNode`)은 같다. `SinglePerDocument`는 조각의 모든 그래프를 합쳐 하나인지 본다. 빠진 노드와 그 하위 그래프의 노드는 세지 않는다.
- **도메인의 이름 고치기**는 지금처럼 붙이기 전 처리기(`GraphCanvas::SetOnPreparePaste`)가 한다. 처리기가 받는 조각에 `graphs`도 들어 있다. SoundGraph의 처리기는 고른 노드만 본다(`SoundGraphMemberEdits.cpp`). 접힌 그래프 안의 입력, 출력, 변수도 보게 같은 단계에서 고친다. 고치지 않으면 접힌 그래프를 복제할 때 이름이 겹친다.
- **속성 안의 노드 참조.** 상태 별칭은 속성에 상태의 NodeId를 담는다. 붙여넣은 뒤에도 옛 상태를 가리키지 않게 schema 함수 하나를 더한다. 기본은 아무것도 하지 않는다.

```cpp
// 붙여넣을 노드의 속성 안에 있는 노드 id를 새 id로 바꾼다. ids는 이번에 붙이는 모든 노드의 옛 id와 새 id다.
// 표에 없는 id를 남길지는 도메인이 view를 보고 정한다. 바꿀 것이 없으면 properties를 그대로 둔다.
virtual Result<void> RemapNodeReferences(const GraphReadView& view, const GraphNode& node,
                                         Span<const GraphIdMapping> ids,
                                         PropertyRecord& properties) const noexcept;
```

- 붙여넣은 결과의 옛 id와 새 id 표는 넷이다: 고른 노드(`nodes` — 붙인 뒤 화면이 고를 노드), 하위 그래프의 노드(`subgraphNodes`), 그래프(`graphs`), 주석(`comments`).
- 바깥 간선은 고른 노드의 것만 있다. 하위 그래프는 바깥과 이어지지 않는다.

**그 밖.**

- 의미 byte와 문서 텍스트는 이미 `ownerNode`를 쓴다. 형식 번호는 올리지 않는다. 주인이 있는 도메인 그래프를 담은 문서는 지금까지 없었다.
- migration이 끝난 노드의 종류가, 그 노드가 이미 가진 그래프의 역할을 받지 않으면 `MigrationInvalid`다. 다른 종류로 바뀔 때와 같은 종류의 새 버전이 역할을 없앴을 때를 모두 본다. 전체 불변식 검사를 켜지 않아도 늘 확인한다. 그러지 않으면 다음에 문서를 열 때 실패한다.
- diff는 그래프가 더해지고 빠진 것을 지금 항목으로 보인다.

**고칠 곳.** 지금 코드에서 주인이 접힌 그래프에만 있다고 보는 곳이다: `GraphMutatorCore::OwnedGraph`, `ParentGraph`, `RemoveGraphTree`, `CheckSubgraphsAtEnd`, `RemoveNodes`, `AddGraph`, `RemoveGraph`, `MoveNodesToGraph`, `GraphValidation`의 `CheckOwner`와 `OwnerGraph`. 이 문서에서는 10.1절의 "복제 불가"와 "붙여넣기", 9.4절의 조각 형식을 함께 고친다.

**버린 대안.**

- 노드 속성에 GraphId를 두기: 공통 층이 속성을 풀어야 지우기와 복사를 할 수 있고, 양쪽의 가리킴이 어긋날 수 있다(10.1절에서 버린 것과 같은 까닭).
- 별칭이 상태를 이름으로 가리키기: 상태의 이름을 바꿀 때마다 별칭의 속성을 함께 고쳐야 한다.
- 도메인이 지우기 명령을 직접 만들기: 공통 화면의 Delete, 잘라내기, RPC, 되돌리기가 모두 도메인을 알아야 한다.
- 필수 그래프를 공통 층이 강제하기: 속성에 따라 달라지는 것을 표현하지 못한다.

**시험.**

- GI15–GI17의 규칙마다 통과하는 문서와 어기는 문서. 주인이 등록되지 않은 종류, migration 전 노드.
- 주인을 지울 때 여러 층이 함께 지워지고 되돌리면 byte가 같은 것. 지울 수 없는 노드가 도메인 그래프, 접힌 그래프, 둘이 겹친 그래프에 있을 때.
- `AddGraph`를 노드의 앞과 뒤에 둔 목록, 역할이 겹치는 목록, 주인이 끝내 없는 목록. 실패하면 문서가 그대로다.
- 도메인 그래프만 지우기와 접힌 그래프 지우기의 거부.
- 자기 그래프 안으로 옮기기. 도메인 그래프와 접힌 그래프가 섞인 나무. migration 전 주인과 등록되지 않은 주인.
- `CanPlaceNode`를 명령 셋, 메뉴, 붙여넣기에서.
  조건 그래프 안에서 접기, 접힌 노드를 다른 그래프로 옮기기.
- `RequiresBothEnds`: 상태를 지울 때 전이와 그 그래프까지, 상태와 전이를 함께 고른 삭제, 간선이 여럿이라 끝이 남는 노드, 처음부터 한쪽이 빈 노드, 전이만 복사.
- 끌어서 전이 만들기: 속성, 조건 그래프, 되돌리기 한 번. 연결 옮기기의 끝을 이을 때, 취소할 때, 이을 곳이 없을 때.
- `AppendOwnedGraphs`: 역할 여럿, 기본 노드가 또 그래프를 요구할 때, 새 문서의 기본 노드.
- 붙여넣기: 여러 층, 입력 기본값과 간선이 있는 접힌 노드, 조각 확인의 항목마다, 속성 안의 노드 참조, 텍스트 왕복, 같은 seed의 같은 byte, 빠진 주인, 안쪽 노드가 빠질 때, 겹친 간선과 상한을 넘는 간선과 재경유의 고리, 안쪽의 `SinglePerDocument` 둘, 두 번 붙이기, 같은 문서와 다른 문서.
- SoundGraph의 접힌 그래프 복제: 안의 입력, 출력, 변수 이름.
- 역할을 없앤 새 버전과 종류가 바뀐 노드의 migration.
- 접기와 펼치기 왕복에 주인 노드를 넣기.
- 무작위 명령열에 주인이 있는 그래프를 섞고 전체 불변식 확인. 할당 실패 주입.
- 그래프 2,000개가 넘는 문서에 노드 하나를 더할 때 `CanPlaceNode`를 한 번만 묻는 것. 주인 검사는 정렬한 표를 한 번 만들어 쓴다.
