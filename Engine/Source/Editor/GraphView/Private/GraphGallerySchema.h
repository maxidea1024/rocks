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
// 흐름 핀과 값 핀을 이으려 한 거부 사유다(11.4.7절 GD-V50 — ConnectReasonMessage가 문구를 준다).
inline constexpr uint32 GraphGalleryFlowMismatchReason = 1;
// 도메인 메뉴 항목 "Constant Clamp"의 번호다(11.4.7절 GD-V45 — 두 노드를 이어 만든다).
inline constexpr uint32 GraphGalleryConstantClampAction = 1;
// "Constant Clamp"의 Clamp 노드를 Constant 오른쪽으로 띄우는 거리다(그래프 단위 — 격자 16 배수).
inline constexpr float GraphGalleryMacroNodeGap = 224.0f;
// 핀 값 성분이 float 범위를 넘은 거부 사유다(11.4.7절 GD-V51 — PinValueRejectMessage가 문구를
// 준다).
inline constexpr uint32 GraphGalleryValueRangeReason = 1;
// Clamp Max 핀의 기본값이다.
inline constexpr double GraphGalleryClampMaxDefault = 1.0;

// 갤러리 표본 도메인 schema다(핀 타입 표, 기본 의미 정규화, 흐름·값 핀 거부 사유, 도메인 메뉴 항목
// "Constant Clamp" — 11.4.7절 NG5e1). 표본(GraphGallerySample)이 쥐고 이름을 채운 뒤 등록표에
// 등록한다. 상태는 표본이 intern한 이름뿐이다.
class GraphGallerySchema final : public nodegraph::GraphSchema {
public:
    Name Domain() const noexcept override {
        return domain;
    }

    const nodegraph::PinTypeTable& PinTypes() const noexcept override;
    Result<void>
    NormalizeSemanticNode(const nodegraph::GraphNode& node,
                          nodegraph::SemanticNodeWriter& writer) const noexcept override;
    // 기본 판정이 거부이고 한쪽만 흐름 핀이면 GraphGalleryFlowMismatchReason을 붙인다.
    nodegraph::ConnectVerdict
    CanConnect(const nodegraph::GraphReadView& view,
               const nodegraph::ConnectQuery& query) const noexcept override;
    // 빈 곳 메뉴(끈 핀 없음)에만 "Constant Clamp"(분류 "Macros")를 더한다 — 끈 핀과의 자동 잇기는
    // 노드 종류 항목이 맡는다.
    Result<void> CollectMenuActions(const nodegraph::GraphMenuQuery& query,
                                    nodegraph::GraphMenuSink& sink) const noexcept override;
    // "Constant Clamp": 메뉴 점(격자 맞춤)에 Constant, 오른쪽 GraphGalleryMacroNodeGap에 Clamp를
    // 두고 Constant.Value → Clamp.In을 잇는다. 오류: 모르는 번호 NotFound, id 발급·할당 실패.
    Result<void> BuildMenuActionCommands(const nodegraph::GraphMenuQuery& query, uint32 action,
                                         nodegraph::GraphIdSource& ids,
                                         nodegraph::GraphCommandList& out) const noexcept override;
    StringView ConnectReasonMessage(uint32 reasonCode) const noexcept override;
    // 입력 핀 값(11.4.7절 GD-V57): Float 핀 → Float, Vector 핀 → Vector3, 흐름 핀 → None. 기본값은
    // Clamp Max가 1, 그 밖은 0이다. 저장 값은 CoreTypeBindings Vec4 Record(Float은 x만, Vector는
    // x·y·z — 나머지 0)다.
    Result<void> DescribePinValue(const nodegraph::GraphPinValueQuery& query,
                                  nodegraph::GraphPinValueInfo& out) const noexcept override;
    // 오류: Record 손상·비유한 성분 CorruptData, 할당 실패.
    Result<void> DecodePinValue(const nodegraph::GraphPinValueQuery& query,
                                Span<const uint8> record,
                                nodegraph::GraphPinValue& out) const noexcept override;
    // 오류: float 범위 밖 성분은 InvalidArgument(사유 GraphGalleryValueRangeReason), kind가 핀과
    // 다르면 InvalidArgument, 할당 실패.
    Result<void> EncodePinValue(const nodegraph::GraphPinValueQuery& query,
                                const nodegraph::GraphPinValue& value, Array<uint8>& out,
                                nodegraph::GraphPinValueReject& reject) const noexcept override;
    StringView PinValueRejectMessage(uint32 reasonCode) const noexcept override;

    Name domain;
    // "Constant Clamp"가 만드는 종류와 잇는 핀이다(표본 Keys와 같은 이름).
    Name constantType;
    Name clampType;
    Name valuePin;
    Name inPin;
    // 기본값 1인 Clamp Max 핀 이름이다.
    Name maxPin;
};

} // namespace rocks::editor
