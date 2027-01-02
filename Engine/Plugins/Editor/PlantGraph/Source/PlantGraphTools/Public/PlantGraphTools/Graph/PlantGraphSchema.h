#pragma once

#include <Base/Guid.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <NodeGraph/GraphSchema.h>

// 식물 그래프 문서 도메인 `Plant`의 schema다(Docs/Design/Foliage 15.4절).
//
// - 핀 타입 표: 색인 = PlantPinType 값.
// - 연결 판정: 같은 형식끼리 잇는다. 순환은 거부한다.
// - 기본 노드: 새 주 그래프에 Point Scatter와 Seed Generator를 이어 둔다.
// - 새 노드의 설정: 모두 기본값이다.
//
// PlantGraphCatalog가 만들고 등록한다(직접 만들지 않는다).
//
// 스레드: 판정은 여러 스레드에서 부를 수 있다(GraphSchema 계약). scratch는 thread-safe여야 한다.
// 수명: catalog와 scratch는 schema보다 오래 산다.
namespace rocks::plant {

class PlantGraphCatalog;

class ROCKS_PLANTGRAPHTOOLS_API PlantGraphSchema final : public nodegraph::GraphSchema {
public:
    PlantGraphSchema(const PlantGraphCatalog& catalog, Allocator& scratch) noexcept;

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

private:
    const PlantGraphCatalog& catalog_;
    Allocator& scratch_;
};

} // namespace rocks::plant
