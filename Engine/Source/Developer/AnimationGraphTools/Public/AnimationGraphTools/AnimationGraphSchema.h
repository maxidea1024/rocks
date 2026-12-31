#pragma once

#include <Core/Memory/Allocator.h>
#include <NodeGraph/GraphPinValue.h>
#include <NodeGraph/GraphSchema.h>

namespace rocks {

class AnimationGraphCatalog;

// 애니메이션 그래프 문서의 schema다(Docs/Design/AnimationGraph 13.8절).
//
// - 핀 타입의 번호는 AnimationPinType의 값이다.
// - 같은 타입은 잇는다. 입력이 차 있으면 바꾼다. 자세의 출력은 한 곳에만 이으므로 출력도 바꾼다.
// - Bool과 Int는 변환 노드를 넣어 Int와 Float에 잇는다. 다른 타입은 거부한다(TypeMismatch).
// - 재경유 노드는 위와 아래로 따라가 나르는 타입을 구한다.
// - 순환이 되는 연결은 거부한다(Cycle).
// - 상태 기계의 구조 핀은 순환을 허용한다. 상태를 상태에 이으면 전이 노드를 사이에 넣는다(16.3절).
//
// AnimationGraphCatalog가 만들고 등록한다.
//
// 스레드: 판정은 여러 스레드에서 부를 수 있다. scratch가 여러 스레드에서 쓸 수 있는 것이어야 한다.
class ROCKS_ANIMATIONGRAPHTOOLS_API AnimationGraphSchema final : public nodegraph::GraphSchema {
public:
    AnimationGraphSchema(const AnimationGraphCatalog& catalog, Allocator& scratch) noexcept
        : catalog_(catalog), scratch_(scratch) {
    }

    Name Domain() const noexcept override;
    const nodegraph::PinTypeTable& PinTypes() const noexcept override;
    nodegraph::ConnectVerdict
    CanConnect(const nodegraph::GraphReadView& view,
               const nodegraph::ConnectQuery& query) const noexcept override;
    StringView ConnectReasonMessage(uint32 reasonCode) const noexcept override;
    Result<void> CreateDefaultNodes(nodegraph::GraphRole role, uint32 domainRole, Guid graph,
                                    nodegraph::GraphIdSource& ids,
                                    nodegraph::GraphCommandList& out) const noexcept override;
    bool CanPlaceNode(const nodegraph::Graph& context,
                      const nodegraph::NodeTypeDescriptor& type) const noexcept override;
    // 별칭이 가리키는 상태를 바꾼다. 함께 붙인 상태는 새 id로, view에 있는 상태는 그대로 두고
    // 나머지는 뺀다.
    Result<void> RemapNodeReferences(const nodegraph::GraphReadView& view,
                                     const nodegraph::GraphNode& node,
                                     Span<const nodegraph::GraphIdMapping> ids,
                                     nodegraph::PropertyRecord& properties) const noexcept override;
    // 붙인 노드의 이름이 겹치면 새 이름을 주고, 함께 붙인 노드가 그 이름을 읽으면 새 이름으로
    // 고친다(25.3절).
    Result<void> AdjustPastedNodes(const nodegraph::GraphReadView& view,
                                   const nodegraph::GraphPasteContext& context,
                                   nodegraph::GraphIdSource& source, Allocator& allocator,
                                   Span<nodegraph::GraphNode> nodes) const noexcept override;
    Result<void> WriteNewNodeProperties(const nodegraph::GraphReadView& view,
                                        const nodegraph::NodeTypeDescriptor& type,
                                        nodegraph::GraphIdSource* ids, Allocator& allocator,
                                        Array<uint8>& out) const noexcept override;
    // "Aim Offset"을 더한다: Apply Additive와, 그 가산 입력에 이은 블렌드 재생이다(27.2.4절).
    Result<void> CollectMenuActions(const nodegraph::GraphMenuQuery& query,
                                    nodegraph::GraphMenuSink& sink) const noexcept override;
    Result<void> BuildMenuActionCommands(const nodegraph::GraphMenuQuery& query, uint32 action,
                                         nodegraph::GraphIdSource& ids,
                                         nodegraph::GraphCommandList& out) const noexcept override;
    Result<void> DescribeNodeTitle(const nodegraph::GraphReadView& view,
                                   const nodegraph::GraphNode& node, Allocator& allocator,
                                   nodegraph::GraphNodeTitle& out) const noexcept override;
    // 상태 기계, 상태, 분기점, 별칭, 저장한 자세, 부르는 노드의 이름이다(16.3절).
    Result<bool> ReadNodeName(const nodegraph::GraphReadView& view,
                              const nodegraph::GraphNode& node, Allocator& allocator,
                              String& out) const noexcept override;
    // 이름을 고치면 저장한 자세를 읽는 노드와 상태를 읽는 값 노드도 새 이름을 가리킨다.
    Result<nodegraph::NodeNameCheck>
    BuildNodeRename(const nodegraph::GraphReadView& view, const nodegraph::Graph& graph,
                    const nodegraph::GraphNode& node, StringView name, Allocator& allocator,
                    nodegraph::GraphCommandList& out) const noexcept override;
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
    const AnimationGraphCatalog& catalog_;
    Allocator& scratch_;
};

} // namespace rocks
