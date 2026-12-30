#pragma once

#include <Core/Guid.h>
#include <Core/Text/Name.h>
#include <GraphView/GraphAssetField.h>
#include <Localization/Text.h>
#include <NodeGraph/GraphPinValue.h>

namespace rocks::editor {

// 핀 값 반영 결과다(Docs/Design/NodeGraph 11.4.7절 GD-V55). 거부면 편집기가 칸을 모델 값으로
// 되돌리고, reason이 있으면(Encode 거부 사유) 다음 반영까지 보인다.
struct GraphPinValueCommit {
    bool accepted = true;
    Text reason;
};

// 핀 값 편집기가 바꾼 값을 보내는 곳이다(캔버스가 비공개로 구현 — GraphCanvasPinValues.cpp).
// 편집기는 노드 Element가 쥐고, 노드 Element는 캔버스보다 먼저 사라진다(캔버스가 노드를 쥔다).
class GraphPinValueSink {
public:
    // 값 하나를 Execute 하나로 반영한다(같은 값이면 명령 없음 — 성공).
    virtual GraphPinValueCommit CommitPinValue(Guid node, Name pin,
                                               const nodegraph::GraphPinValue& value) noexcept = 0;
    // 실시간 색 bracket이다(GD-V55 색): 첫 변경에 Begin, 변경마다 Update, 닫힘은 End(true —
    // undo 하나), 취소는 End(false — 원래 값). Begin 실패는 거짓(Warning — 그 변경은 버린다).
    virtual bool BeginPinValueInteraction(Guid node, Name pin,
                                          nodegraph::GraphPinValueKind kind) noexcept = 0;
    virtual GraphPinValueCommit
    UpdatePinValueInteraction(Guid node, Name pin,
                              const nodegraph::GraphPinValue& value) noexcept = 0;
    virtual void EndPinValueInteraction(bool commit) noexcept = 0;
    // 키 초점을 캔버스로 돌려준다(편집기 Esc — GD-V56). 돌려주지 못하면(Application 밖·초점
    // 거부) Warning을 남기고 false다.
    virtual bool ReturnPinValueFocus(uint32 user) noexcept = 0;
    // 에셋을 고르는 칸을 만든다. 호스트가 공장을 주지 않았으면 element가 비어 있다. 오류: 공장의
    // 오류.
    virtual Result<GraphAssetField> MakeAssetField(GraphAssetFieldArgs&& args) noexcept = 0;

protected:
    ~GraphPinValueSink() noexcept = default;
};

} // namespace rocks::editor
