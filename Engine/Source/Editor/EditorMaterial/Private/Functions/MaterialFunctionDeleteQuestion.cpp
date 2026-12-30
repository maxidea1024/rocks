#include "MaterialFunctionDeleteQuestion.h"

#include "../EditorMaterialLog.h"
#include "MaterialFunctionOutputs.h"

#include <Core/Containers/Array.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <GraphView/GraphCanvas.h>
#include <GraphView/GraphViewModel.h>
#include <Localization/Loc.h>
#include <MaterialSchema/MaterialFunctionPinName.h>
#include <MaterialSchema/MaterialNodeCatalog.h>
#include <NodeGraph/GraphDocument.h>
#include <NodeGraph/GraphReadView.h>
#include <NodeGraph/NodePropertyReader.h>
#include <NodeGraph/NodeTypeRegistry.h>
#include <PlatformWindow/Clipboard.h>
#include <ToolElements/Dialogs/MessageDialog.h>

namespace rocks::editor {

namespace {

// UE Prompt_MaterialEditorDeleteFunctionInputs와 같은 글이다.
constexpr TextLiteral DeleteFunctionPinsQuestion =
    Loc("MaterialEditor.Function.DeletePinsQuestion",
        "Delete function inputs or outputs \"{Names}\"?\nAny materials which use this function "
        "will lose their connections to these function inputs or outputs once deleted.");

// 노드와 그 노드가 든 그래프다.
const nodegraph::GraphNode* FindAnywhere(const nodegraph::GraphReadView& view, Guid id) noexcept {
    for (const nodegraph::Graph& graph : view.Document().graphs) {
        if (const nodegraph::GraphNode* node = view.FindNode(graph, id)) {
            return node;
        }
    }

    return nullptr;
}

Result<void> AppendPinName(const nodegraph::GraphNode& node,
                           const material::MaterialNodeCatalog& catalog, Allocator& allocator,
                           StringBuilder<>& out) noexcept {
    const material::MaterialNodeDefinition* definition = catalog.Find(node.type);
    if (definition == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    auto reader = nodegraph::NodePropertyReader::Open(allocator, node.properties.bytes.View(),
                                                      definition->propertiesSchema());
    const auto name =
        reader ? reader.Value().ReadText(material::MaterialFunctionPinNameField(definition->type))
               : Result<StringView>::Failure(reader.Error());
    if (!name) {
        return Result<void>::Failure(name.Error());
    }

    if (!out.View().IsEmpty()) {
        if (auto added = out.TryAppend(", "); !added) {
            return added;
        }
    }

    return out.TryAppend(name.Value());
}

} // namespace

Result<void> ListDoomedFunctionPins(const nodegraph::GraphReadView& view,
                                    const material::MaterialNodeCatalog& catalog,
                                    Span<const Guid> doomed, bool asksOutputs, Allocator& allocator,
                                    StringBuilder<>& out) noexcept {
    out.Clear();
    Array<Guid> pending(allocator);
    for (const Guid id : doomed) {
        if (auto added = pending.TryPushBack(id); !added) {
            return added;
        }
    }

    const NamePool& names = view.Registry().Names();
    // 안의 노드는 뒤에 더하므로 앞에서부터 본다. 접은 그래프는 한 노드의 것이라 끝난다.
    for (usize at = 0; at < pending.Size(); ++at) {
        const nodegraph::GraphNode* node = FindAnywhere(view, pending[at]);
        if (node == nullptr) {
            continue;
        }

        if (IsMaterialFunctionInput(names, node->type) ||
            (asksOutputs && IsMaterialFunctionOutput(names, node->type))) {
            if (auto added = AppendPinName(*node, catalog, allocator, out); !added) {
                return added;
            }

            continue;
        }

        for (const nodegraph::Graph& graph : view.Document().graphs) {
            if (!(graph.ownerNode == node->id)) {
                continue;
            }

            for (const nodegraph::GraphNode& inner : graph.nodes) {
                if (auto added = pending.TryPushBack(Guid(inner.id)); !added) {
                    return added;
                }
            }
        }
    }

    return Result<void>::Success();
}

MaterialFunctionDeleteQuestion::MaterialFunctionDeleteQuestion(Allocator& allocator) noexcept
    : allocator_(allocator) {
}

MaterialFunctionDeleteQuestion::~MaterialFunctionDeleteQuestion() noexcept {
    Stop();
}

Result<void> MaterialFunctionDeleteQuestion::Start(Args&& args) noexcept {
    if (catalog_ != nullptr) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (!args.canvas || args.catalog == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    canvas_ = WeakPtr<GraphCanvas>(args.canvas);
    catalog_ = args.catalog;
    asksOutputs_ = args.asksOutputs;
    shaper_ = Move(args.shaper);
    args.canvas->SetOnConfirmDelete(GraphCanvas::ConfirmDeleteHandler::CreateLambda(
        [this](Span<const Guid> doomed, Delegate<void()>&& proceed) noexcept {
            return Ask(doomed, Move(proceed));
        }));
    return Result<void>::Success();
}

void MaterialFunctionDeleteQuestion::Stop() noexcept {
    if (catalog_ == nullptr) {
        return;
    }

    if (const SharedPtr<GraphCanvas> canvas = canvas_.Lock()) {
        canvas->SetOnConfirmDelete({});
    }

    // 닫는 동안 오는 답은 버린다.
    catalog_ = nullptr;
    canvas_ = {};
    proceed_ = {};
    if (const SharedPtr<ui::MessageDialog> dialog = Move(dialog_)) {
        // 닫지 못한 까닭은 대화상자가 남긴다.
        (void)dialog->Close();
    }

    dialog_.Reset();
}

void MaterialFunctionDeleteQuestion::SetAnswerHook(AnswerHook&& hook) noexcept {
    hook_ = Move(hook);
}

bool MaterialFunctionDeleteQuestion::Ask(Span<const Guid> doomed,
                                         Delegate<void()>&& proceed) noexcept {
    const SharedPtr<GraphCanvas> canvas = canvas_.Lock();
    if (dialog_ || !canvas || !canvas->Model()) {
        // 앞의 물음이 떠 있으면 새로 지우지 않는다.
        return true;
    }

    StringBuilder<> names(allocator_);
    {
        auto read = canvas->Model()->Read();
        const Result<void> listed =
            read ? ListDoomedFunctionPins(read.Value().View(), *catalog_, doomed, asksOutputs_,
                                          allocator_, names)
                 : Result<void>::Failure(read.Error());
        if (!listed) {
            Log::Error(LogEditorMaterial,
                       "The nodes were not deleted; the function inputs and outputs among them "
                       "could not be read ({Error})",
                       ErrorCodeName(listed.Error()));
            return true;
        }
    }

    if (names.View().IsEmpty()) {
        return false;
    }

    if (hook_.IsBound()) {
        // 지우라면 캔버스가 바로 지운다.
        return !hook_.Execute(names.View());
    }

    proceed_ = Move(proceed);
    if (auto opened = OpenDialog(*canvas, names.View()); !opened) {
        proceed_ = {};
        Log::Error(LogEditorMaterial,
                   "The nodes were not deleted; the question about function inputs and outputs "
                   "could not be shown ({Error})",
                   ErrorCodeName(opened.Error()));
    }

    return true;
}

Result<void> MaterialFunctionDeleteQuestion::OpenDialog(GraphCanvas& canvas,
                                                        StringView names) noexcept {
    auto dialog = SharedPtr<ui::MessageDialog>::TryMake(
        allocator_, allocator_, shaper_,
        ui::Platform{.readClipboardText = &platform::ReadClipboardText,
                     .writeClipboardText = &platform::WriteClipboardText});
    if (!dialog) {
        return Result<void>::Failure(dialog.Error());
    }

    if (auto initialized = dialog.Value()->Initialize(
            {.type = ui::AppMessageType::YesNo,
             .message = Text::Format(Text(DeleteFunctionPinsQuestion),
                                     {{"Names", Text::FromValue(names)}})});
        !initialized) {
        return initialized;
    }

    if (auto shown = dialog.Value()->Show(
            canvas, ui::MessageDialog::ResultCallback::CreateLambda(
                        [this](ui::AppReturnType answer) noexcept { Answer(answer); }));
        !shown) {
        return shown;
    }

    dialog_ = Move(dialog.Value());
    return Result<void>::Success();
}

void MaterialFunctionDeleteQuestion::Answer(ui::AppReturnType answer) noexcept {
    if (catalog_ == nullptr) {
        return;
    }

    dialog_.Reset();
    // 지우는 동안 다시 물을 수 있으므로 먼저 옮긴다.
    const Delegate<void()> proceed = Move(proceed_);
    proceed_ = {};
    if (answer == ui::AppReturnType::Yes && proceed.IsBound()) {
        proceed.Execute();
    }
}

} // namespace rocks::editor
