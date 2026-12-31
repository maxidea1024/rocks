#pragma once

#include <Core/Memory/Allocator.h>
#include <NodeGraph/GraphPasteContext.h>
#include <NodeGraph/GraphPinValue.h>
#include <NodeGraph/GraphSchema.h>

namespace rocks {

class ControlRigCatalog;

// rig 문서의 연결 규칙과 새 노드의 값이다(Docs/Design/ControlRig 8.4절, 8.5절). ControlRigCatalog가
// 만들고 등록한다. 상태가 없어 여러 스레드에서 읽어도 된다. scratch는 여러 스레드에서 쓸 수 있는
// allocator여야 한다.
class ROCKS_CONTROLRIGTOOLS_API ControlRigGraphSchema final : public nodegraph::GraphSchema {
public:
    ControlRigGraphSchema(const ControlRigCatalog& catalog, Allocator& scratch) noexcept
        : catalog_(catalog), scratch_(scratch) {
    }

    Name Domain() const noexcept override;
    const nodegraph::PinTypeTable& PinTypes() const noexcept override;
    nodegraph::ConnectVerdict
    CanConnect(const nodegraph::GraphReadView& view,
               const nodegraph::ConnectQuery& query) const noexcept override;
    StringView ConnectReasonMessage(uint32 reasonCode) const noexcept override;
    // 새 문서에는 Forward 이벤트 하나가, 새 함수에는 시작과 끝의 노드가 있다.
    Result<void> CreateDefaultNodes(nodegraph::GraphRole role, uint32 domainRole, Guid graph,
                                    nodegraph::GraphIdSource& ids,
                                    nodegraph::GraphCommandList& out) const noexcept override;
    Result<void> WriteNewNodeProperties(const nodegraph::GraphReadView& view,
                                        const nodegraph::NodeTypeDescriptor& type,
                                        nodegraph::GraphIdSource* ids, Allocator& allocator,
                                        Array<uint8>& out) const noexcept override;
    // 변수 노드와 Switch는 끌어온 핀의 타입으로 만든다.
    Result<void> FitNewNodeToPin(const nodegraph::NodeTypeDescriptor& type,
                                 const nodegraph::PinDescriptor& from, Allocator& allocator,
                                 Array<uint8>& properties) const noexcept override;
    // 붙인 이벤트의 이름이 문서의 것과 겹치면 번호를 붙인다.
    Result<void> AdjustPastedNodes(const nodegraph::GraphReadView& view,
                                   const nodegraph::GraphPasteContext& context,
                                   nodegraph::GraphIdSource& source, Allocator& allocator,
                                   Span<nodegraph::GraphNode> nodes) const noexcept override;
    // 비워 두면 자기 rig를 뜻하는 부르는 노드에 원래 rig를 적고, 붙이는 rig의 함수면 비운다.
    Result<void> AdjustForeignNodes(Guid sourceAsset, Guid targetAsset, Allocator& allocator,
                                    Span<nodegraph::GraphNode> nodes) const noexcept override;
    // 함수에는 이벤트를 두지 않고, 시작과 끝의 노드는 함수 바로 안에 하나씩만 둔다(16.8절).
    bool CanPlaceNode(const nodegraph::Graph& context,
                      const nodegraph::NodeTypeDescriptor& type) const noexcept override;
    Span<const StringView>
    NodeIdentityFields(const nodegraph::NodeTypeDescriptor& type) const noexcept override;
    Result<void> DescribeNodeTitle(const nodegraph::GraphReadView& view,
                                   const nodegraph::GraphNode& node, Allocator& allocator,
                                   nodegraph::GraphNodeTitle& out) const noexcept override;
    Result<void> DescribePinValue(const nodegraph::GraphPinValueQuery& query,
                                  nodegraph::GraphPinValueInfo& out) const noexcept override;
    Result<void> DecodePinValue(const nodegraph::GraphPinValueQuery& query,
                                Span<const uint8> record,
                                nodegraph::GraphPinValue& out) const noexcept override;
    Result<void> EncodePinValue(const nodegraph::GraphPinValueQuery& query,
                                const nodegraph::GraphPinValue& value, Array<uint8>& out,
                                nodegraph::GraphPinValueReject& reject) const noexcept override;
    StringView PinValueRejectMessage(uint32 reasonCode) const noexcept override;

private:
    // 핀에 적는 값의 타입이다. Any 핀이면 이어진 것에서 구하고, 정할 수 없으면
    // UnresolvedPinType이다.
    Result<nodegraph::PinTypeId>
    ValueTypeOf(const nodegraph::GraphPinValueQuery& query) const noexcept;

    const ControlRigCatalog& catalog_;
    Allocator& scratch_;
};

} // namespace rocks
