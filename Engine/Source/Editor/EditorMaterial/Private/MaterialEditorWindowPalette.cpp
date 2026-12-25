#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialEditorWindow.h"

#include "EditorMaterialLog.h"
#include "MaterialPalette.h"

#include <Core/Diagnostics/Log.h>
#include <EditorFramework/Shell/PanelSelfCheckContext.h>
#include <EditorMaterial/MaterialEditorIds.h>
#include <GraphView/GraphCanvas.h>
#include <GraphView/GraphPalette.h>
#include <GraphView/GraphSessionModel.h>
#include <NodeGraphTools/GraphActions.h>
#include <ToolElements/Docking/DockManager.h>
#include <UiCore/DragEvent.h>

// 머티리얼 편집기 창의 Palette self-check다(Docs/Design/MaterialEditor 9.4절).
namespace rocks::editor {

namespace {

constexpr StringView MaterialPaletteSelfCheckSearch = "multiply";
constexpr StringView MaterialPaletteSelfCheckNode = "Multiply";
constexpr StringView MaterialPaletteCapture = "MaterialPalette.ppm";
constexpr StringView MaterialPaletteSearchCapture = "MaterialPaletteSearch.ppm";
// self-check가 그래프의 빈 곳을 찾는 격자의 칸 수다.
constexpr int32 MaterialPaletteDropCells = 12;

bool MaterialPaletteExpect(bool condition, StringView what, bool& passed) noexcept {
    if (!condition) {
        Log::Error(LogEditorMaterial, "Material palette self check failed: {Check}", what);
        passed = false;
    }

    return condition;
}

} // namespace

bool MaterialEditorWindow::SelfCheckPalette(const PanelSelfCheckContext& context) noexcept {
    if (!context.drawFrames.IsBound()) {
        return true;
    }

    bool passed = true;
    const auto expect = [&passed](bool condition, StringView what) noexcept {
        return MaterialPaletteExpect(condition, what, passed);
    };
    const bool readOnly = canvas_->Model()->IsReadOnly();
    const bool opened = docks_->OpenTab(MaterialEditorPaletteTab).IsOk();
    docks_->FinishSidebarAnimations();
    if (!expect(opened && Palette() != nullptr && context.drawFrames.Execute() &&
                    docks_->IsActive(MaterialEditorPaletteTab),
                "the Palette tab opens")) {
        return false;
    }

    // 읽기 전용 창의 검사가 같은 이름의 그림을 덮지 않게 한다.
    const auto capture = [&](StringView name) noexcept {
        return readOnly || !context.capture.IsBound() || context.capture.Execute(name);
    };
    GraphPalette& actions = *Palette()->Actions();
    expect(actions.EntryCount() > 0 && actions.ShownEntryCount() == actions.EntryCount() &&
               capture(MaterialPaletteCapture),
           "the palette lists every node");
    const bool searched = actions.SetSearch(MaterialPaletteSelfCheckSearch).IsOk();
    const Optional<usize> chosen = actions.SelectedEntry();
    if (expect(searched && chosen.HasValue() && context.drawFrames.Execute() &&
                   capture(MaterialPaletteSearchCapture) &&
                   actions.EntryAt(*chosen).displayName == MaterialPaletteSelfCheckNode,
               "searching the palette selects the Multiply node")) {
        usize nodes = 0;
        usize results = 0;
        const bool counted = CountNodes(nodes, results);
        const usize before = nodes;
        auto drag = actions.MakeDrag(*chosen);
        const Optional<Vec2> spot = EmptyGraphPoint();
        if (expect(counted && drag && spot.HasValue(), "the Multiply node can be dragged")) {
            const ui::DragEvent event{.pointer = {ui::PointerEventType::Move, *spot},
                                      .modifiers = {},
                                      .operation = drag.Value()};
            const ui::DragOverReply reply = canvas_->OnDragOver(event);
            if (readOnly) {
                expect(reply == ui::DragOverReply::Reject,
                       "the read-only material graph rejects a dragged node");
            } else {
                const bool dropped = reply == ui::DragOverReply::Accept && canvas_->OnDrop(event);
                expect(dropped && CountNodes(nodes, results) && nodes == before + 1 &&
                           canvas_->Selection().Count() == 1,
                       "dropping the Multiply node adds one selected node");
                if (dropped) {
                    expect(canvas_->UndoEdit() && CountNodes(nodes, results) && nodes == before,
                           "one undo removes the dropped node");
                }
            }

            canvas_->OnDragLeave(event);
        }
    }

    canvas_->ClearSelection();
    expect(actions.SetSearch({}).IsOk() && docks_->DismissSidebarTab(MaterialEditorPaletteTab),
           "the Palette drawer closes");
    docks_->FinishSidebarAnimations();
    return passed;
}

Optional<Vec2> MaterialEditorWindow::EmptyGraphPoint() const noexcept {
    const ui::Geometry& geometry = canvas_->GetGeometry();
    for (int32 row = 1; row < MaterialPaletteDropCells; ++row) {
        for (int32 column = 1; column < MaterialPaletteDropCells; ++column) {
            const Vec2 local{geometry.size.x * static_cast<float>(column) /
                                 static_cast<float>(MaterialPaletteDropCells),
                             geometry.size.y * static_cast<float>(row) /
                                 static_cast<float>(MaterialPaletteDropCells)};
            if (canvas_->HitTestGraph(local).kind == GraphHitKind::None) {
                return geometry.render.Apply(local);
            }
        }
    }

    return {};
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
