#pragma once

#include <Core/Text/Name.h>
#include <NodeGraph/GraphSchema.h>

namespace rocks::editor {

// 갤러리 표본 도메인 이름과 핀 타입이다(Docs/Design/NodeGraph 11.4절 NG5b3).
inline constexpr StringView GraphGalleryDomainName = "Gallery";
inline constexpr nodegraph::PinTypeId GraphGalleryFloatType = 0;
inline constexpr nodegraph::PinTypeId GraphGalleryVectorType = 1;
inline constexpr nodegraph::PinTypeId GraphGalleryFlowType = 2;
inline constexpr uint32 GraphGalleryPinTypeCount = 3;
// 표본 노드 종류의 서술 버전이다(문서 노드의 typeSchemaVersion과 같아야 옮기기가 돌지 않는다).
inline constexpr uint32 GraphGalleryTypeSchemaVersion = 1;

// 갤러리 표본 도메인 schema다(핀 타입 표와 기본 의미 정규화 — 상태는 도메인 이름뿐). 표본
// (GraphGallerySample)이 쥐고 등록표에 등록한다.
class GraphGallerySchema final : public nodegraph::GraphSchema {
public:
    Name Domain() const noexcept override {
        return domain;
    }

    const nodegraph::PinTypeTable& PinTypes() const noexcept override;
    Result<void>
    NormalizeSemanticNode(const nodegraph::GraphNode& node,
                          nodegraph::SemanticNodeWriter& writer) const noexcept override;

    Name domain;
};

} // namespace rocks::editor
