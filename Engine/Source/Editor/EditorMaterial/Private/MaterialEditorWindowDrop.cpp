#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialEditorWindow.h"

#include "EditorMaterialLog.h"
#include "GraphTools/MaterialAssetDropTarget.h"
#include "MaterialNodeAssets.h"

#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/AssetService.h>
#include <AssetDatabase/LogicalPath.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorBackend/Commands/CommandTypes.h>
#include <EditorFramework/DragDrop/AssetDragOperation.h>
#include <EditorFramework/Shell/AssetEditorWindow.h>
#include <EditorFramework/Shell/PanelSelfCheckContext.h>
#include <Localization/Loc.h>
#include <GraphView/GraphCanvas.h>
#include <GraphView/GraphDropHandler.h>
#include <GraphView/GraphSessionModel.h>
#include <UiCore/DragEvent.h>
#include <UiFramework/Application/Application.h>

// Asset Browser의 에셋을 그래프에 놓기다(Docs/Design/MaterialEditor 15.9절).
namespace rocks::editor {

namespace {

constexpr StringView AssetDropTexturePath = "/Engine/Editor/Tests/T_MaterialEditorTest";
constexpr StringView AssetDropCapture = "MaterialAssetDrop.ppm";
constexpr float AssetDropInset = 6.0f;

} // namespace

Result<void> MaterialEditorWindow::BuildDrop(const MaterialEditorWindowArgs& args) noexcept {
    auto drop = UniquePtr<MaterialAssetDropTarget>::TryMake(allocator_, allocator_);
    if (!drop) {
        return Result<void>::Failure(drop.Error());
    }

    drop_ = Move(drop.Value());
    dropShaper_ = args.editor->details.shaper;
    MaterialAssetDropArgs parts;
    parts.model = SharedPtr<GraphViewModel>(model_);
    parts.assets = nodeAssets_.Get();
    parts.index = &assets_->Service().Index();
    parts.guard = callGuard_.Get();
    parts.placed = Delegate<void(Span<const Guid>, uint32)>::CreateLambda(
        [this](Span<const Guid> nodes, uint32 user) noexcept {
            canvas_->SetSelection(nodes);
            // 놓은 노드에 바로 키(Delete 등)를 쓸 수 있게 한다.
            ui::Application* app = ui::Application::Find(*canvas_);
            if (app != nullptr && !app->SetFocus(user, *canvas_)) {
                Log::Warning(LogEditorMaterial, "The graph could not take focus after a drop");
            }
        });
    parts.rejected = Delegate<void(ErrorCode)>::CreateLambda([this](ErrorCode error) noexcept {
        NotifyNodeEditRejected(hostWindow_, {.status = CommandStatus::Failed, .error = error});
    });
    if (auto started = drop_->Start(Move(parts)); !started) {
        return started;
    }

    canvas_->SetDropHandler(
        {.over =
             Delegate<ui::DragOverReply(const GraphDropSpot&, const ui::DragEvent&)>::CreateLambda(
                 [this](const GraphDropSpot& spot, const ui::DragEvent& event) noexcept {
                     return drop_->Judge(spot, event);
                 }),
         .drop = Delegate<bool(const GraphDropSpot&, const ui::DragEvent&)>::CreateLambda(
             [this](const GraphDropSpot& spot, const ui::DragEvent& event) noexcept {
                 return drop_->Drop(spot, event);
             }),
         .leave = Delegate<void(const ui::DragEvent&)>::CreateLambda(
             [this](const ui::DragEvent& event) noexcept { drop_->Leave(event); }),
         .takesNodes = true});
    return Result<void>::Success();
}

void MaterialEditorWindow::ReleaseDrop() noexcept {
    if (drop_) {
        canvas_->SetDropHandler({});
        drop_->Stop();
    }
}

bool MaterialEditorWindow::SelfCheckAssetDrop(const PanelSelfCheckContext& context) noexcept {
    if (!context.drawFrames.IsBound() || canvas_->Model()->IsReadOnly()) {
        return true;
    }

    bool passed = true;
    const auto expect = [&passed](bool condition, StringView what) noexcept {
        if (!condition) {
            Log::Error(LogEditorMaterial, "Material asset drop self check failed: {Check}", what);
            passed = false;
        }

        return condition;
    };
    auto path = ParseLogicalPath(allocator_, AssetDropTexturePath);
    const auto texture = path ? assets_->Service().Index().FindByPath(path.Value())
                              : Result<const AssetIndexEntry*>::Failure(path.Error());
    auto drag = SharedPtr<AssetDragOperation>::TryMake(allocator_, allocator_,
                                                       SharedPtr<ui::TextShaper>(dropShaper_));
    const AssetDragItem item{.path = AssetDropTexturePath,
                             .asset = texture ? texture.Value()->id : AssetId{},
                             .type = texture ? texture.Value()->type : TypeId{}};
    const Optional<Vec2> spot = EmptyGraphPoint();
    if (!expect(texture && drag && spot.HasValue() &&
                    drag.Value()->Initialize({&item, 1}, Text(Invariant("T_MaterialEditorTest"))),
                "a texture can be dragged")) {
        return false;
    }

    usize nodes = 0;
    usize results = 0;
    const bool counted = CountNodes(nodes, results);
    const usize before = nodes;
    ui::DragEvent event{
        .pointer = {ui::PointerEventType::Move, *spot}, .modifiers = {}, .operation = drag.Value()};
    const bool dropped =
        canvas_->OnDragOver(event) == ui::DragOverReply::Accept && canvas_->OnDrop(event);
    if (expect(counted && dropped && CountNodes(nodes, results) && nodes == before + 1 &&
                   canvas_->Selection().Count() == 1 && context.drawFrames.Execute(),
               "dropping a texture adds one selected node")) {
        expect(!context.capture.IsBound() || context.capture.Execute(AssetDropCapture),
               "the dropped texture node is captured");
        // 놓은 점은 새 노드의 왼쪽 위 모서리라 조금 안쪽을 가리킨다.
        event.pointer.position = *spot + Vec2{AssetDropInset, AssetDropInset};
        expect(canvas_->OnDragOver(event) == ui::DragOverReply::Accept && canvas_->OnDrop(event) &&
                   CountNodes(nodes, results) && nodes == before + 1,
               "dropping a texture on the node replaces its texture");
        // 같은 텍스처라 문서가 바뀌지 않으면 되돌릴 것은 새 노드 하나다.
        while (CountNodes(nodes, results) && nodes != before && canvas_->UndoEdit()) {
        }

        expect(nodes == before, "undo removes the dropped texture node");
    }

    canvas_->OnDragLeave(event);
    canvas_->ClearSelection();
    return passed;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
