#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "EditorAudioLog.h"
#include "Members/SoundGraphMembersView.h"
#include "SoundGraphEditing.h"
#include "SoundGraphEditorWindow.h"

#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Diagnostics/Log.h>
#include <GraphView/GraphCanvas.h>
#include <GraphView/GraphContextMenuContext.h>
#include <GraphView/GraphSessionModel.h>
#include <Localization/Loc.h>
#include <UiFramework/Menus/MenuBuilder.h>

// SoundGraph 창의 핀 올리기 메뉴다(Docs/Design/AudioSystem 3.60a.8절 — UE MetaSound 편집기의
// Promote To 항목들). 캔버스의 핀·노드 문맥 메뉴 끝에 붙는다.
namespace rocks::editor {

namespace {

using soundgraph::SoundGraphPromotion;

constexpr TextLiteral PromoteTitle = Loc("SoundGraphEditor.Promote.Edit", "Promote Pin");
constexpr TextLiteral PromoteAllTitle = Loc("SoundGraphEditor.Promote.EditAll", "Promote Inputs");
constexpr TextLiteral PromoteAllText =
    Loc("SoundGraphEditor.Promote.All", "Promote All To Graph Input");
constexpr TextLiteral PromoteAllToolTip =
    Loc("SoundGraphEditor.Promote.AllToolTip",
        "Makes a graph input for every unconnected input pin of the selected nodes.");
constexpr TextLiteral PromoteCommonText =
    Loc("SoundGraphEditor.Promote.Common", "Promote All To Common Graph Inputs");
constexpr TextLiteral PromoteCommonToolTip =
    Loc("SoundGraphEditor.Promote.CommonToolTip",
        "Makes graph inputs for the unconnected input pins of the selected nodes. Pins with the "
        "same name and type share one input.");

// 핀 메뉴 항목 하나다.
struct PromoteEntry {
    SoundGraphPromotion promotion;
    TextLiteral text;
    TextLiteral toolTip;
};

constexpr PromoteEntry PromoteEntries[] = {
    {SoundGraphPromotion::Input, Loc("SoundGraphEditor.Promote.Input", "Promote To Graph Input"),
     Loc("SoundGraphEditor.Promote.InputToolTip",
         "Makes a graph input with the value of this pin and connects it.")},
    {SoundGraphPromotion::Output, Loc("SoundGraphEditor.Promote.Output", "Promote To Graph Output"),
     Loc("SoundGraphEditor.Promote.OutputToolTip", "Makes a graph output and connects this pin to "
                                                   "it.")},
    {SoundGraphPromotion::Variable,
     Loc("SoundGraphEditor.Promote.Variable", "Promote To Graph Variable"),
     Loc("SoundGraphEditor.Promote.VariableToolTip",
         "Makes a graph variable and connects a node that reads or writes it.")},
    {SoundGraphPromotion::DeferredVariable,
     Loc("SoundGraphEditor.Promote.Deferred", "Promote To Deferred Graph Variable"),
     Loc("SoundGraphEditor.Promote.DeferredToolTip",
         "Makes a graph variable and connects a node that reads its value from the previous "
         "block.")}};

} // namespace

SoundGraphEditTarget SoundGraphEditorWindow::EditTarget() const noexcept {
    return {.packages = packages_,
            .nodes = nodes_,
            .model = model_,
            .patch = kind_ == SoundGraphEditorKind::Patch};
}

void SoundGraphEditorWindow::ExtendGraphMenu(const GraphContextMenuContext& context,
                                             ui::MenuBuilder& menu) noexcept {
    // 읽기 전용이면 같은 메뉴의 다른 편집 항목처럼 보이지 않는다.
    if (!model_ || model_->IsReadOnly()) {
        return;
    }

    promoteUser_ = context.user;
    if (context.section == GraphContextMenuSections::PinActions) {
        promotePin_ = {context.graph, context.pin.node, context.pin.pin, context.pin.direction};
        AddPinPromotions(menu);
    } else if (context.section == GraphContextMenuSections::NodeActions &&
               context.kind == GraphContextMenuKind::Node) {
        promoteNodes_.Clear();
        if (auto copied = promoteNodes_.TryAppend(context.selection); !copied) {
            Log::Warning(LogEditorAudio, "The promote items were not added to the menu ({Error})",
                         ErrorCodeName(copied.Error()));
            return;
        }

        AddNodePromotions(context.graph, menu);
    }
}

void SoundGraphEditorWindow::AddPinPromotions(ui::MenuBuilder& menu) noexcept {
    bool can[4] = {};
    static_assert(sizeof(PromoteEntries) / sizeof(PromoteEntries[0]) == 4);
    auto judged = ReadSoundGraph(
        EditTarget(), allocator_,
        SoundGraphReader::CreateLambda(
            [this, &can](const soundgraph::SoundGraphMemberEditContext& context) noexcept {
                for (usize at = 0; at < 4; ++at) {
                    auto allowed = soundgraph::CanPromoteSoundGraphPin(
                        context, promotePin_, PromoteEntries[at].promotion);
                    if (!allowed) {
                        return Result<void>::Failure(allowed.Error());
                    }

                    can[at] = allowed.Value();
                }

                return Result<void>::Success();
            }));
    if (!judged) {
        Log::Warning(LogEditorAudio, "The promote items were not added to the pin menu ({Error})",
                     ErrorCodeName(judged.Error()));
        return;
    }

    for (usize at = 0; at < 4; ++at) {
        if (!can[at]) {
            continue;
        }

        const SoundGraphPromotion promotion = PromoteEntries[at].promotion;
        menu.AddEntry(Text(PromoteEntries[at].text),
                      {.execute = Delegate<void()>::CreateLambda(
                           [this, promotion]() noexcept { PromotePin(promotion); }),
                       .toolTip = Text(PromoteEntries[at].toolTip)});
    }
}

void SoundGraphEditorWindow::AddNodePromotions(Guid graph, ui::MenuBuilder& menu) noexcept {
    uint32 count = 0;
    auto counted = ReadSoundGraph(
        EditTarget(), allocator_,
        SoundGraphReader::CreateLambda(
            [this, graph, &count](const soundgraph::SoundGraphMemberEditContext& context) noexcept {
                auto nodes = soundgraph::CountPromotableSoundGraphNodes(context, graph,
                                                                        promoteNodes_.View());
                count = nodes ? nodes.Value() : 0;
                return nodes ? Result<void>::Success() : Result<void>::Failure(nodes.Error());
            }));
    if (!counted) {
        Log::Warning(LogEditorAudio, "The promote items were not added to the node menu ({Error})",
                     ErrorCodeName(counted.Error()));
        return;
    }

    for (const bool shared : {false, true}) {
        if (count < (shared ? 2u : 1u)) {
            continue;
        }

        menu.AddEntry(Text(shared ? PromoteCommonText : PromoteAllText),
                      {.execute = Delegate<void()>::CreateLambda(
                           [this, graph, shared]() noexcept { PromoteNodeInputs(graph, shared); }),
                       .toolTip = Text(shared ? PromoteCommonToolTip : PromoteAllToolTip)});
    }
}

void SoundGraphEditorWindow::PromotePin(SoundGraphPromotion promotion) noexcept {
    if (!model_ || model_->IsReadOnly()) {
        return;
    }

    Guid created{};
    const bool promoted = EditSoundGraph(
        EditTarget(), allocator_, "promote a pin", Text(PromoteTitle),
        SoundGraphEditBuilder::CreateLambda(
            [this, promotion, &created](const SoundGraphEditing& edit) noexcept {
                auto made = soundgraph::PromoteSoundGraphPin(edit.context, promotePin_, promotion,
                                                             edit.layout, edit.ids, edit.commands);
                created = made ? made.Value() : Guid{};
                return made ? Result<void>::Success() : Result<void>::Failure(made.Error());
            }));
    if (promoted) {
        const Guid selected[] = {created};
        canvas_->SetSelection(selected);
        members_->RenameMemberOf(created, promoteUser_);
    }
}

void SoundGraphEditorWindow::PromoteNodeInputs(Guid graph, bool shared) noexcept {
    if (!model_ || model_->IsReadOnly()) {
        return;
    }

    Array<Guid> created(allocator_);
    const bool promoted =
        EditSoundGraph(EditTarget(), allocator_, "promote the inputs", Text(PromoteAllTitle),
                       SoundGraphEditBuilder::CreateLambda(
                           [this, graph, shared, &created](const SoundGraphEditing& edit) noexcept {
                               return soundgraph::PromoteSoundGraphInputs(
                                   edit.context, graph, promoteNodes_.View(), shared, edit.layout,
                                   edit.ids, edit.commands, created);
                           }));
    if (promoted) {
        canvas_->SetSelection(created.View());
    }
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
