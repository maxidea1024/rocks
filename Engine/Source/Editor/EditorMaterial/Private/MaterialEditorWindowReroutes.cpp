#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialEditorWindow.h"

#include "EditorMaterialLog.h"
#include "GraphTools/MaterialNodeActions.h"
#include "Reroutes/MaterialRerouteTab.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <EditorBackend/GraphEditing/GraphNodeEditing.h>
#include <EditorFramework/Panels/PanelIcons.h>
#include <EditorFramework/Shell/PanelSelfCheckContext.h>
#include <EditorMaterial/MaterialEditorIds.h>
#include <GraphView/GraphCanvas.h>
#include <GraphView/GraphNodeElement.h>
#include <GraphView/GraphPalette.h>
#include <GraphView/GraphSessionModel.h>
#include <Localization/Loc.h>
#include <MaterialSchema/MaterialGraphTypes.h>
#include <NodeGraphTools/GraphActions.h>
#include <ToolElements/Docking/DockManager.h>
#include <ToolElements/Docking/DockTabSpawners.h>
#include <UiCore/DragEvent.h>
#include <UiFramework/Popups/MenuAnchor.h>

// 머티리얼 편집기 창의 Named Reroutes 탭이다(Docs/Design/MaterialEditor 13.6절 MED81).
namespace rocks::editor {

namespace {

constexpr TextLiteral MaterialEditorNamedReroutesText =
    Loc("MaterialEditor.Tab.NamedReroutes", "Named Reroutes");

constexpr StringView RerouteCheckNode = "Named Reroute Declaration";
constexpr StringView RerouteCheckCapture = "MaterialNamedReroutes.ppm";
constexpr StringView RerouteCheckMenuCapture = "MaterialNamedReroutesMenu.ppm";
constexpr Vec2 RerouteCheckPlace{-360.0f, 320.0f};
constexpr Vec2 RerouteCheckNextPlace{-360.0f, 420.0f};
constexpr usize RerouteCheckCount = 2;

} // namespace

Result<void> MaterialEditorWindow::BuildReroutes(const MaterialEditorWindowArgs& args) noexcept {
    auto tab = UniquePtr<MaterialRerouteTab>::TryMake(allocator_, allocator_);
    if (!tab) {
        return Result<void>::Failure(tab.Error());
    }

    MaterialRerouteTabArgs parts{.document = args.editor->details.document,
                                 .model = model_,
                                 .shaper = args.editor->details.shaper};
    parts.showDeclaration = Delegate<void(const MaterialNodePlace&)>::CreateLambda(
        [this](const MaterialNodePlace& place) noexcept {
            if (actions_) {
                (void)actions_->ShowNode(place);
            }
        });
    parts.showUsages = Delegate<void(Guid)>::CreateLambda([this](Guid declaration) noexcept {
        if (actions_) {
            actions_->ShowRerouteUsages(declaration);
        }
    });
    if (auto started = tab.Value()->Start(Move(parts)); !started) {
        return started;
    }

    reroutes_ = Move(tab.Value());
    return Result<void>::Success();
}

Result<void> MaterialEditorWindow::RegisterReroutes(const SharedPtr<ui::TextShaper>& shaper,
                                                    ui::DockManager& area) noexcept {
    auto spawner = ui::MakeDockTabSpawner(allocator_, shaper, MaterialEditorNamedReroutesText,
                                          SharedPtr<ui::Element>(reroutes_->List()));
    if (!spawner) {
        return Result<void>::Failure(spawner.Error());
    }

    Result<void> ready =
        area.RegisterSpawner(MaterialEditorNamedReroutesTab, Text(MaterialEditorNamedReroutesText),
                             {}, ui::DockRole::Panel, true, true, Move(spawner.Value()));
    return ready ? area.SetTabIcon(MaterialEditorNamedReroutesTab, panel_icons::NamedReroutes)
                 : Move(ready);
}

void MaterialEditorWindow::ReleaseReroutes() noexcept {
    if (reroutes_) {
        reroutes_->Stop();
    }
}

bool MaterialEditorWindow::IsShowingReroutes() const noexcept {
    return reroutes_ && docks_ && docks_->IsActiveInGroup(MaterialEditorNamedReroutesTab);
}

bool MaterialEditorWindow::SelfCheckReroutes(const PanelSelfCheckContext& context) noexcept {
    if (!context.drawFrames.IsBound() || !context.capture.IsBound() || !HasModel() ||
        canvas_->Model()->IsReadOnly()) {
        return true;
    }

    bool passed = true;
    const auto expect = [&passed](bool condition, StringView what) noexcept {
        if (!condition) {
            Log::Error(LogEditorMaterial, "Material named reroutes self check failed: {Check}",
                       what);
            passed = false;
        }

        return condition;
    };
    const auto draw = [&]() noexcept {
        // self-test의 프레임은 확장의 갱신을 부르지 않을 수 있다.
        Update();
        return context.drawFrames.Execute();
    };
    canvas_->ClearSelection();
    usize edits = 0;
    bool isAdded = AddNodeFromMenu({}, RerouteCheckNode, RerouteCheckPlace);
    edits += isAdded ? 1 : 0;
    if (isAdded && AddNodeFromMenu({}, RerouteCheckNode, RerouteCheckNextPlace)) {
        ++edits;
    } else {
        isAdded = false;
    }

    const bool isOpened = docks_->OpenTab(MaterialEditorNamedReroutesTab).IsOk();
    docks_->FinishSidebarAnimations();
    GraphPalette& list = *reroutes_->List();
    if (expect(isAdded && isOpened && draw() && docks_->IsActive(MaterialEditorNamedReroutesTab) &&
                   list.EntryCount() == RerouteCheckCount,
               "the Named Reroutes tab lists every declaration")) {
        expect(list.EntryAt(0).displayName != list.EntryAt(1).displayName,
               "new declarations have their own names");
        const Guid declaration = list.EntryAt(0).hostItem;
        expect(draw() && context.capture.Execute(RerouteCheckCapture),
               "the Named Reroutes tab can be captured");
        const ui::Geometry& shown = list.GetGeometry();
        expect(list.OpenEntryMenu(
                   0, shown.render.Apply({shown.size.x * 0.25f, shown.size.y * 0.5f})) &&
                   draw() && context.capture.Execute(RerouteCheckMenuCapture),
               "the menu of a declaration opens");
        list.EntryMenu()->Close();

        auto drag = list.MakeDrag(0);
        const Optional<Vec2> spot = EmptyGraphPoint();
        if (expect(drag && spot.HasValue(), "a declaration can be dragged")) {
            const ui::DragEvent event{.pointer = {ui::PointerEventType::Move, *spot},
                                      .modifiers = {},
                                      .operation = drag.Value()};
            const bool isDropped =
                canvas_->OnDragOver(event) == ui::DragOverReply::Accept && canvas_->OnDrop(event);
            edits += isDropped ? 1 : 0;
            canvas_->OnDragLeave(event);
            Guid usage{};
            for (const Guid& node : canvas_->Selection()) {
                usage = node;
            }

            const bool isDrawn = draw();
            const GraphNodeElement* from = canvas_->FindNodeElement(declaration);
            const GraphNodeElement* to = canvas_->FindNodeElement(usage);
            expect(isDropped && isDrawn && from != nullptr && to != nullptr && from != to &&
                       from->Content().titleColor == to->Content().titleColor,
                   "dropping a declaration adds a usage with its color");
        }
    }

    bool isUndone = true;
    for (; edits > 0; --edits) {
        isUndone = canvas_->UndoEdit() && isUndone;
    }

    canvas_->ClearSelection();
    expect(isUndone && draw() && list.EntryCount() == 0, "the tab follows the undo");
    expect(docks_->DismissSidebarTab(MaterialEditorNamedReroutesTab),
           "the Named Reroutes drawer closes");
    docks_->FinishSidebarAnimations();
    return passed;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
