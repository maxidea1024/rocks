#include "GraphViewLog.h"

#include <Core/Diagnostics/Log.h>
#include <GraphView/GraphCanvas.h>
#include <GraphView/GraphNodeContent.h>
#include <UiFramework/Application/Application.h>

// 캔버스의 핀 값 반영이다(Docs/Design/NodeGraph 11.4.7절 NG5e2 GD-V55 — UE SGraphPinNum
// OnValueCommitted의 "Change … Pin Value" transaction): 노드 안 값 편집기가 보낸 값을 지금 그래프의
// 자리로 GraphPinValueWriter에 넘긴다.
namespace rocks::editor {

GraphPinValueCommit GraphCanvas::CommitPinValue(Guid node, Name pin,
                                                const nodegraph::GraphPinValue& value) noexcept {
    return pinValues_.Commit(model_, {graph_, node, pin}, value);
}

bool GraphCanvas::BeginPinValueInteraction(Guid node, Name,
                                           nodegraph::GraphPinValueKind kind) noexcept {
    return pinValues_.Begin(model_, node, kind);
}

GraphPinValueCommit
GraphCanvas::UpdatePinValueInteraction(Guid node, Name pin,
                                       const nodegraph::GraphPinValue& value) noexcept {
    return pinValues_.Update(model_, {graph_, node, pin}, value);
}

void GraphCanvas::EndPinValueInteraction(bool commit) noexcept {
    pinValues_.End(commit);
}

bool GraphCanvas::ReturnPinValueFocus(uint32 user) noexcept {
    ui::Application* app = ui::Application::Find(*this);
    if (app == nullptr) {
        Log::Warning(LogGraphView,
                     "A graph canvas outside an application cannot take the key focus");
        return false;
    }

    if (auto focused = app->SetFocus(user, *this); !focused) {
        Log::Warning(LogGraphView, "A graph canvas could not take back the key focus ({Error})",
                     ErrorCodeName(focused.Error()));
        return false;
    }

    return true;
}

void GraphCanvas::SetAssetFieldFactory(GraphAssetFieldFactory&& factory) noexcept {
    assetFieldFactory_ = Move(factory);
}

void GraphCanvas::SetPinValueFollowUp(GraphPinValueFollowUp&& followUp) noexcept {
    pinValues_.SetFollowUp(Move(followUp));
}

Result<GraphAssetField> GraphCanvas::MakeAssetField(GraphAssetFieldArgs&& args) noexcept {
    return assetFieldFactory_.IsBound() ? assetFieldFactory_.Execute(Move(args))
                                        : Result<GraphAssetField>::Success({});
}

void GraphCanvas::LogPinValueIssues(const GraphNodeContent& content) noexcept {
    for (const GraphNodePinContent& pin : content.inputs) {
        if (pin.value.error == ErrorCode::None) {
            continue;
        }

        Array<Name>* pins = loggedPinValues_.Find(content.node);
        if (pins == nullptr) {
            if (auto inserted =
                    loggedPinValues_.Insert(Guid(content.node), Array<Name>(allocator_));
                inserted) {
                pins = loggedPinValues_.Find(content.node);
            }
        }

        if (pins != nullptr) {
            bool logged = false;
            for (const Name& seen : *pins) {
                logged = logged || seen == pin.key;
            }

            if (logged) {
                continue;
            }

            (void)pins->TryPushBack(pin.key);
        }

        // 서술 실패(편집기 없음)와 저장 값 해석 실패(망가진 값 "---")는 문구가 다르다.
        if (pin.value.corrupt) {
            Log::Warning(LogGraphView, "Graph node {Node} pin value could not be read ({Error})",
                         content.node, ErrorCodeName(pin.value.error));
        } else {
            Log::Warning(LogGraphView,
                         "Graph node {Node} pin value could not be described ({Error})",
                         content.node, ErrorCodeName(pin.value.error));
        }
    }
}

} // namespace rocks::editor
