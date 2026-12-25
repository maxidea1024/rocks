#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialEditorWindow.h"

#include "EditorMaterialLog.h"
#include "NodePreviews/MaterialNodePicture.h"
#include "NodePreviews/MaterialNodePreviews.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <EditorFramework/Shell/PanelSelfCheckContext.h>
#include <EditorMaterial/MaterialEditorIds.h>
#include <GraphView/GraphCanvas.h>
#include <GraphView/GraphContextMenuContext.h>
#include <GraphView/GraphNodeElement.h>
#include <GraphView/GraphSessionModel.h>
#include <Localization/Loc.h>
#include <Platform/Clock.h>
#include <UiFramework/Application/Commands.h>
#include <UiFramework/Menus/MenuBuilder.h>

// 머티리얼 편집기 창의 노드 그림이다(Docs/Design/MaterialEditor 12.5b절).
namespace rocks::editor {

namespace {

constexpr TextLiteral NodePreviewEnableText =
    Loc("MaterialEditor.NodeMenu.EnableRealtimePreview", "Enable Realtime Preview");
constexpr TextLiteral NodePreviewEnableToolTip =
    Loc("MaterialEditor.NodeMenu.EnableRealtimePreviewToolTip",
        "Enables realtime previewing of this expression node");
constexpr TextLiteral NodePreviewDisableText =
    Loc("MaterialEditor.NodeMenu.DisableRealtimePreview", "Disable Realtime Preview");
constexpr TextLiteral NodePreviewDisableToolTip =
    Loc("MaterialEditor.NodeMenu.DisableRealtimePreviewToolTip",
        "Disables realtime previewing of this expression node");

// self-check가 더하는 노드다: 값이 있는 노드, 입력이 빠져 그릴 수 없는 노드, 시간에 따라 달라지는
// 노드.
constexpr StringView NodePreviewCheckColor = "Constant3";
constexpr StringView NodePreviewCheckBroken = "Normalize";
constexpr StringView NodePreviewCheckTime = "Time";
constexpr Vec2 NodePreviewCheckColorPlace{-260, -160};
constexpr Vec2 NodePreviewCheckBrokenPlace{-60, -160};
constexpr Vec2 NodePreviewCheckTimePlace{140, -160};
constexpr usize NodePreviewCheckEdits = 3;
constexpr StringView NodePreviewCapture = "MaterialNodePreviews.ppm";
// 셰이더 컴파일을 기다리는 한도다(초). 캐시가 빈 첫 실행은 오래 걸린다.
constexpr double NodePreviewCheckSeconds = 300.0;

void AddRealtimePreviewEntry(const WeakPtr<GraphCanvas>& weak,
                             const GraphContextMenuContext& context,
                             ui::MenuBuilder& menu) noexcept {
    const SharedPtr<GraphCanvas> canvas = weak.Lock();
    if (!canvas || context.kind != GraphContextMenuKind::Node ||
        !(context.section == GraphContextMenuSections::NodeActionsStart)) {
        return;
    }

    const GraphNodeElement* element = canvas->FindNodeElement(context.node);
    if (element == nullptr || !element->Content().bodyArrow) {
        return;
    }

    const bool isLive = element->Content().bodyLive;
    const Guid node = context.node;
    // 여러 노드를 골랐으면 하지 않는다(UE OnToggleRealtimePreview).
    const bool isSingle = context.selection.Size() == 1;
    ui::MenuAction action{
        .execute = Delegate<void()>::CreateLambda([weak, node, isLive]() noexcept {
            if (const SharedPtr<GraphCanvas> target = weak.Lock()) {
                (void)target->SetNodeBodyLive(node, !isLive);
            }
        }),
        .canExecute = Delegate<bool()>::CreateLambda([weak, isSingle]() noexcept {
            const SharedPtr<GraphCanvas> target = weak.Lock();
            return isSingle && target && target->Model() && !target->Model()->IsReadOnly();
        }),
        .toolTip = Text(isLive ? NodePreviewDisableToolTip : NodePreviewEnableToolTip)};
    menu.AddEntry(Text(isLive ? NodePreviewDisableText : NodePreviewEnableText), Move(action));
}

} // namespace

Result<void>
MaterialEditorWindow::BuildNodePreviews(const MaterialEditorWindowArgs& args) noexcept {
    const AssetEditorPreviewArgs& preview = args.editor->preview;
    if (preview.renderer == nullptr || preview.textures == nullptr || args.catalog == nullptr ||
        !args.nodeTarget || args.previewBundles == nullptr || args.nodeFormatId.IsEmpty()) {
        Log::Info(LogEditorMaterial,
                  "The nodes of the material {Asset} show no previews: this run cannot compile or "
                  "draw them",
                  asset_);
        return Result<void>::Success();
    }

    auto textures = MakeShellNodeTextureAccess(allocator_, *preview.textures);
    if (!textures) {
        return Result<void>::Failure(textures.Error());
    }

    auto made = SharedPtr<MaterialNodePreviews>::TryMake(
        allocator_, allocator_,
        MaterialNodePreviews::Args{
            .packages = assets_->Packages(),
            .catalog = *args.catalog,
            .readRevision = Delegate<uint64()>::CreateLambda(
                [document = document_]() noexcept { return document->Revision(); }),
            .material = material_,
            .isInView = Delegate<bool(Guid)>::CreateLambda(
                [weak = WeakPtr<GraphCanvas>(canvas_)](Guid node) noexcept {
                    const SharedPtr<GraphCanvas> canvas = weak.Lock();
                    return canvas && canvas->IsNodeInView(node);
                }),
            .target = *args.nodeTarget,
            .formatId = args.nodeFormatId,
            .renderer = *preview.renderer,
            .shaper = args.editor->details.shaper,
            .bundles = *args.previewBundles,
            .textures = Move(textures.Value()),
            .preferences = *args.preferences});
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    if (auto ready = made.Value()->Initialize(); !ready) {
        return ready;
    }

    nodePreviews_ = Move(made.Value());
    canvas_->SetNodeBodySource(SharedPtr<GraphNodeBodySource>(nodePreviews_));
    canvas_->SetOnExtendContextMenu(GraphCanvas::ExtendContextMenuHandler::CreateLambda(
        [weak = WeakPtr<GraphCanvas>(canvas_)](const GraphContextMenuContext& context,
                                               ui::MenuBuilder& menu) noexcept {
            AddRealtimePreviewEntry(weak, context, menu);
        }));
    return Result<void>::Success();
}

void MaterialEditorWindow::ReleaseNodePreviews() noexcept {
    if (!nodePreviews_) {
        return;
    }

    canvas_->SetOnExtendContextMenu({});
    canvas_->SetNodeBodySource({});
    // 명령이 약하게 잡으므로 객체는 남긴다.
    nodePreviews_->Stop();
}

bool MaterialEditorWindow::SelfCheckNodePreviews(const PanelSelfCheckContext& context) noexcept {
    if (!nodePreviews_ || !context.drawFrames.IsBound()) {
        return true;
    }

    bool passed = true;
    const auto expect = [&passed](bool condition, StringView what) noexcept {
        if (!condition) {
            Log::Error(LogEditorMaterial, "Material node preview self check failed: {Check}", what);
            passed = false;
        }

        return condition;
    };
    const auto settle = [&]() noexcept {
        const double frequency = static_cast<double>(platform::MonotonicTickFrequency());
        const uint64 start = platform::MonotonicTicks();
        // 새 노드는 한 번 그린 뒤에 그림을 만든다.
        bool drawn = context.drawFrames.Execute();
        Update();
        while (drawn && !nodePreviews_->IsSettled()) {
            const double elapsed =
                static_cast<double>(platform::MonotonicTicks() - start) / frequency;
            if (elapsed > NodePreviewCheckSeconds) {
                return false;
            }

            drawn = context.drawFrames.Execute();
            Update();
            nodePreviews_->PublishShaders();
        }

        // 마지막 Update가 넣은 그림을 그린다.
        return drawn && context.drawFrames.Execute();
    };
    const auto add = [&](StringView name, Vec2 place) noexcept {
        canvas_->ClearSelection();
        return AddNodeFromMenu({}, name, place) && canvas_->Selection().Count() == 1
                   ? *canvas_->Selection().begin()
                   : Guid{};
    };

    const Guid color = add(NodePreviewCheckColor, NodePreviewCheckColorPlace);
    const Guid broken = add(NodePreviewCheckBroken, NodePreviewCheckBrokenPlace);
    const Guid time = add(NodePreviewCheckTime, NodePreviewCheckTimePlace);
    canvas_->ClearSelection();
    usize edits = 0;
    if (expect(!(color == Guid{}) && !(broken == Guid{}) && !(time == Guid{}),
               "three nodes can be added")) {
        edits = NodePreviewCheckEdits;
        const Guid added[] = {color, broken, time};
        for (const Guid& node : added) {
            const GraphNodeElement* element = canvas_->FindNodeElement(node);
            if (expect(element != nullptr && element->Content().bodyArrow,
                       "a node with an output has the preview arrow") &&
                !element->Content().bodyShown && canvas_->SetNodeBodyShown(node, true)) {
                ++edits;
            }
        }

        const auto pictureOf = [&](Guid node) noexcept { return nodePreviews_->FindPicture(node); };
        const auto hasBrush = [&](Guid node) noexcept {
            const SharedPtr<MaterialNodePicture> picture = pictureOf(node);
            return picture && picture->HasBrush();
        };
        expect(settle(), "the node previews are compiled and drawn");
        expect(hasBrush(color) && hasBrush(time), "nodes show their result");
        const SharedPtr<MaterialNodePicture> problem = pictureOf(broken);
        expect(problem && problem->HasProblem(), "a node with a missing input shows a warning");
        expect(!context.capture.IsBound() || context.capture.Execute(NodePreviewCapture),
               "the node previews can be captured");

        const bool wasRealtime = nodePreviews_->IsRealtime();
        const bool toggled = commands_->Execute(MaterialEditorRealtimeNodesCommand);
        expect(toggled && nodePreviews_->IsRealtime() == !wasRealtime && settle() && hasBrush(time),
               "Realtime Nodes redraws the pictures");
        expect(commands_->Execute(MaterialEditorRealtimeNodesCommand) &&
                   nodePreviews_->IsRealtime() == wasRealtime,
               "Realtime Nodes can be turned back");
        const uint64 before = nodePreviews_->TranslationCount();
        expect(commands_->Execute(MaterialEditorRefreshPreviewsCommand) && settle() &&
                   nodePreviews_->TranslationCount() > before,
               "Force Refresh Previews makes the pictures again");
    }

    canvas_->ClearSelection();
    for (usize index = 0; index < edits; ++index) {
        expect(canvas_->UndoEdit(), "the node preview changes can be undone");
    }

    Update();
    return passed;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
