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
    Result<void> WriteNewNodeProperties(const nodegraph::GraphReadView& view,
                                        const nodegraph::NodeTypeDescriptor& type,
                                        nodegraph::GraphIdSource* ids, Allocator& allocator,
                                        Array<uint8>& out) const noexcept override;
    Result<void> DescribeNodeTitle(const nodegraph::GraphNode& node, Allocator& allocator,
                                   String& out) const noexcept override;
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
