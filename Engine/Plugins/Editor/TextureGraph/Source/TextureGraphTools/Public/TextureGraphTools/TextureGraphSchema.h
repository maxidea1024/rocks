#pragma once

#include <Base/Guid.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <NodeGraph/GraphNodeTitle.h>
#include <NodeGraph/GraphPinValue.h>
#include <NodeGraph/GraphSchema.h>

// 텍스처 그래프 문서 도메인 `Texture`의 schema다(Docs/Design/TextureGraph.ko.md 4장).
//
// - 핀 타입 표: 색인 = TexturePinType 값.
// - 연결 판정: 같은 형식끼리 잇고, Image 입력은 Float와 Color 출력도 받는다. 순환은 거부한다.
// - 기본 노드: 새 주 그래프에 Output 하나다.
// - 핀 값: 모든 입력을 핀에서 고친다. 저장은 TexturePinValue Record다.
// - 제목: Output은 Name 입력의 글이다.
//
// TextureGraphCatalog가 만들고 등록한다(직접 만들지 않는다).
//
// 스레드: 판정은 여러 스레드에서 부를 수 있다(GraphSchema 계약). scratch는 thread-safe여야 한다.
// 수명: catalog와 scratch는 schema보다 오래 산다.
namespace rocks::texturegraph {

class TextureGraphCatalog;

class ROCKS_TEXTUREGRAPHTOOLS_API TextureGraphSchema final : public nodegraph::GraphSchema {
public:
    TextureGraphSchema(const TextureGraphCatalog& catalog, Allocator& scratch) noexcept;

    Name Domain() const noexcept override;
    const nodegraph::PinTypeTable& PinTypes() const noexcept override;
    nodegraph::ConnectVerdict
    CanConnect(const nodegraph::GraphReadView& view,
               const nodegraph::ConnectQuery& query) const noexcept override;
    StringView ConnectReasonMessage(uint32 reasonCode) const noexcept override;
    Result<void> CreateDefaultNodes(nodegraph::GraphRole role, uint32 domainRole, Guid graph,
                                    nodegraph::GraphIdSource& ids,
                                    nodegraph::GraphCommandList& out) const noexcept override;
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

    Result<void> WriteNewNodeProperties(const nodegraph::GraphReadView& view,
                                        const nodegraph::NodeTypeDescriptor& type,
                                        nodegraph::GraphIdSource* ids, Allocator& allocator,
                                        Array<uint8>& out) const noexcept override;

private:
    // 다른 그래프를 부르는 노드의 핀 값이다. 그 그래프의 기본값을 보인다.
    Result<void> DescribeCallPin(const nodegraph::GraphPinValueQuery& query,
                                 nodegraph::GraphPinValueInfo& out) const noexcept;

    const TextureGraphCatalog& catalog_;
    Allocator& scratch_;
};

} // namespace rocks::texturegraph
