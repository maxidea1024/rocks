#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Text/Name.h>
#include <Core/Text/NamePool.h>
#include <MaterialSchema/MaterialGraphTypes.h>
#include <MaterialSchema/MaterialNodeDefinition.h>
#include <NodeGraph/GraphSchema.h>

// 머티리얼 그래프 도메인 schema다(Docs/Design/MaterialSystem 5절, 단계 MS1a). 그래프 종류마다
// 하나를 만든다: 머티리얼(도메인 "Material") 또는 머티리얼 함수(도메인 "MaterialFunction").
//
// - 핀 타입 표: MaterialPinTypes(5.3절).
// - 연결 판정: 수 군끼리, 같은 자원 타입끼리, TextureAny ← 텍스처 타입, wildcard(재경유 등)는 모두.
//   순환을 만들면 거부한다(V2). 폭·변환 오류는 번역의 V1이 낸다.
// - 기본 노드: 머티리얼 주 그래프에 출력 노드(Material.Output) 하나.
// - 의미 정규화: 정의의 nonSemanticFields(파라미터 기본값)를 속성 Record에서 뺀다(5.5절).
// - 입력 핀 값 편집: MaterialPinValue Record의 서술·읽기·쓰기(NodeGraph 11.4.7절 GD-V57).
//
// 사용 예:
//   MaterialGraphSchema schema(MaterialGraphKind::Material, catalog, names, SystemAllocator());
//   if (!schema.Ready()) { ... }
//   registry.RegisterSchema(schema, lease);
//
// 스레드: 상태가 없어 여러 스레드에서 읽을 수 있다(GraphSchema 계약). 판정이 쓰는 임시 할당은 모두
// scratch로 한다. catalog 조회는 소유 lane에서 바뀌므로, 등록·해제와 판정을 같은 lane에서 한다.
// 수명: catalog·names·scratch는 schema보다 오래 살아야 한다. scratch는 의미 정규화가 잠깐 쓰는
// Record 사본과 기본 노드 값에 쓰며, 여러 스레드에서 판정하면 thread-safe allocator여야 한다.
namespace rocks::material {

class MaterialNodeCatalog;

class ROCKS_MATERIALSCHEMA_API MaterialGraphSchema final : public nodegraph::GraphSchema {
public:
    MaterialGraphSchema(MaterialGraphKind kind, const MaterialNodeCatalog& catalog, NamePool& names,
                        Allocator& scratch) noexcept;

    // 도메인·출력 노드 이름 intern에 성공했는가.
    bool Ready() const noexcept {
        return ready_;
    }

    MaterialGraphKind Kind() const noexcept {
        return kind_;
    }

    Name Domain() const noexcept override {
        return domain_;
    }

    const nodegraph::PinTypeTable& PinTypes() const noexcept override;

    Result<void>
    NormalizeSemanticNode(const nodegraph::GraphNode& node,
                          nodegraph::SemanticNodeWriter& writer) const noexcept override;

    nodegraph::ConnectVerdict
    CanConnect(const nodegraph::GraphReadView& view,
               const nodegraph::ConnectQuery& query) const noexcept override;

    Result<void> CreateDefaultNodes(nodegraph::GraphRole role, uint32 domainRole, Guid graph,
                                    nodegraph::GraphIdSource& ids,
                                    nodegraph::GraphCommandList& out) const noexcept override;

    // 함수의 출력은 접은 그래프로 옮기지 않는다(UE UMaterialGraphSchema::CanEncapuslateNode).
    bool CanCollapseNode(const nodegraph::NodeTypeDescriptor& type) const noexcept override;

    // 메뉴로 만드는 새 노드의 속성 Record다(Docs/Design/MaterialEditor 5.8절 ME1e 세부 2 — UE
    // UMaterialEditingLibrary::CreateMaterialExpressionEx). 쓰지 않은 필드는 struct 기본값(UE
    // 생성자 값)이다. 쓰는 것: 정의 textDefaults, 파라미터 노드의 parameterId(ids 새 Guid)와 같은
    // 종류 노드끼리 겹치지 않는 parameterName(기본 이름, 겹치면 "_1"·"_2"…), 함수 입출력 노드
    // id(ids 새 Guid), 정의의 newProperties hook(ids가 있을 때), 재경유 선언의 겹치지 않는 name과
    // 무작위 nodeColor(ids 새 Guid가 정한다), UE가 새 노드에서 덮는 값(ComponentMask r·g,
    // StaticComponentMaskParameter defaultR). ids가 null(메뉴 거르기 시험 노드)이면 Guid
    // 칸·색·이름 겹침 피하기를 하지 않는다. 오류: 모르는 종류 NotFound, Record 쓰기·읽기·할당 오류.
    Result<void> WriteNewNodeProperties(const nodegraph::GraphReadView& view,
                                        const nodegraph::NodeTypeDescriptor& type,
                                        nodegraph::GraphIdSource* ids, Allocator& allocator,
                                        Array<uint8>& out) const noexcept override;

    // 함수 입력의 종류를 끈 핀에 맞춘다(UE SetFunctionInputType). 다른 노드는 그대로다.
    Result<void> FitNewNodeToPin(const nodegraph::NodeTypeDescriptor& type,
                                 const nodegraph::PinDescriptor& from, Allocator& allocator,
                                 Array<uint8>& properties) const noexcept override;

    // 파라미터 노드는 parameterName·parameterId, 함수 입출력 노드는 id, 재경유 선언은
    // name·nodeColor다(WriteNewNodeProperties가 ids로 정하는 필드).
    Span<const StringView>
    NodeIdentityFields(const nodegraph::NodeTypeDescriptor& type) const noexcept override;

    // 붙인 노드의 속성이다(Docs/Design/MaterialEditor 13.6절 MED80). 재경유 선언과 함께 붙인 사용
    // 노드는 붙인 선언을 가리키고, 선언·함수 입력·함수 출력은 문서와 겹치지 않는 이름을 받으며,
    // 함수 입출력은 새 id도 받는다. 파라미터는 원본과 같은 파라미터로 남는다(MED71).
    Result<void> AdjustPastedNodes(const nodegraph::GraphReadView& view,
                                   const nodegraph::GraphPasteContext& context,
                                   nodegraph::GraphIdSource& source, Allocator& allocator,
                                   Span<nodegraph::GraphNode> nodes) const noexcept override;

    // 정의의 title hook이 정한 제목이다(Docs/Design/MaterialEditor 13.6절 MED76·MED77). hook이 없는
    // 파라미터 노드는 작은따옴표로 싼 파라미터 이름과 메뉴 이름이고, 그 밖은 메뉴 이름이다. 속성을
    // 읽지 못하는 노드도 메뉴 이름이다. 오류: 할당 실패.
    Result<void> DescribeNodeTitle(const nodegraph::GraphReadView& view,
                                   const nodegraph::GraphNode& node, Allocator& allocator,
                                   nodegraph::GraphNodeTitle& out) const noexcept override;

    // 입력 핀 값 편집기 서술이다(NodeGraph 11.4.7절 GD-V57): Numeric·Float1·Double1 → Float,
    // Float2–4·Double2–4 → Vector2–4, Int1·UInt1 → Integer(범위 ±MaterialPinIntegerLimit), Bool →
    // Bool, 그 밖 None. 정의의 정적 핀이면 기본값은 정의의 MaterialPinDefault이고(Numeric 핀은 그
    // 성분 수가 kind를 정한다 — 2–4면 Vector2–4), 기본값이 없거나 HideValue면 None이다. 동적
    // 핀·고아 핀은 타입 기준(기본값 0)이다.
    Result<void> DescribePinValue(const nodegraph::GraphPinValueQuery& query,
                                  nodegraph::GraphPinValueInfo& out) const noexcept override;
    // MaterialPinValue Record를 읽는다. 성분 수가 kind와 같아야 한다(넓은 핀에 성분 1개면 x를
    // 펼친다). 오류: 그 밖의 성분 수·비유한 성분·정수 핀의 정수 아닌 값·Record 손상은 CorruptData,
    // 할당 실패.
    Result<void> DecodePinValue(const nodegraph::GraphPinValueQuery& query,
                                Span<const uint8> record,
                                nodegraph::GraphPinValue& out) const noexcept override;
    // MaterialPinValue Record를 쓴다(모든 필드 — componentCount는 kind의 성분 수). 오류: float 범위
    // 밖 성분·정수 범위 밖은 InvalidArgument(사유 MaterialPinValueReject), kind가 핀 타입과 다르면
    // InvalidArgument, 할당 실패.
    Result<void> EncodePinValue(const nodegraph::GraphPinValueQuery& query,
                                const nodegraph::GraphPinValue& value, Array<uint8>& out,
                                nodegraph::GraphPinValueReject& reject) const noexcept override;
    StringView PinValueRejectMessage(uint32 reasonCode) const noexcept override;

private:
    // node 종류 정의에서 입력 핀 pin의 정적 정의를 찾는다(없으면 null — 동적 핀). 오류: 이름 조회.
    Result<const MaterialPinDefinition*> FindInputDefinition(const nodegraph::GraphNode& node,
                                                             Name pin) const noexcept;
    // 질의 핀의 편집기 종류와 기본값(defaults)이다(None이면 defaults는 그대로). 오류: 이름 조회.
    Result<nodegraph::GraphPinValueKind>
    ResolvePinValue(const nodegraph::GraphPinValueQuery& query,
                    MaterialPinDefault& defaults) const noexcept;

    MaterialGraphKind kind_;
    const MaterialNodeCatalog& catalog_;
    NamePool& names_;
    Allocator& scratch_;
    Name domain_;
    Name outputType_;
    Name functionOutputType_;
    bool ready_ = false;
};

} // namespace rocks::material
