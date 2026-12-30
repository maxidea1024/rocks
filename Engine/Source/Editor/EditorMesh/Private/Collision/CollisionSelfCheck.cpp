#include "CollisionSelfCheck.h"

#include "../EditorMeshLog.h"
#include "ConvexDecompositionPanel.h"
#include "ConvexDecompositionTab.h"
#include "MeshCollisionTools.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Text/StringView.h>
#include <EditorFramework/Shell/PanelSelfCheckContext.h>
#include <EditorMesh/MeshEditorIds.h>
#include <ToolElements/Docking/DockManager.h>
#include <ToolElements/ToolBars/ToolBarComboButton.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::editor {

namespace collision_self_check_file {

namespace {

constexpr StringView CollisionMenuCaptureName = "StaticMeshCollisionMenu.ppm";
constexpr StringView ConvexDecompositionCaptureName = "StaticMeshConvexDecomposition.ppm";
constexpr StringView CollisionComboText = "Collision";

bool Expect(bool condition, StringView what, bool& passed) noexcept {
    if (!condition) {
        Log::Error(LogEditorMesh, "Collision self check failed: {Check}", what);
        passed = false;
    }

    return condition;
}

bool ShowsText(const ui::Element& root, StringView text) noexcept {
    const auto* label = ui::ElementCast<ui::TextLabel>(&root);
    if (label != nullptr && label->GetText() == text) {
        return true;
    }

    for (usize index = 0; index < root.ChildCount(); ++index) {
        if (const ui::Element* child = root.ChildAt(index);
            child != nullptr && ShowsText(*child, text)) {
            return true;
        }
    }

    return false;
}

// root 아래에서 충돌 메뉴를 여는 툴바 콤보다(없으면 null).
ui::ToolBarComboButton* FindCollisionCombo(ui::Element& root) noexcept {
    auto* combo = ui::ElementCast<ui::ToolBarComboButton>(&root);
    if (combo != nullptr && ShowsText(*combo, CollisionComboText)) {
        return combo;
    }

    for (usize index = 0; index < root.ChildCount(); ++index) {
        ui::Element* child = root.ChildAt(index);
        if (auto* found = child != nullptr ? FindCollisionCombo(*child) : nullptr;
            found != nullptr) {
            return found;
        }
    }

    return nullptr;
}

// 창의 뿌리에서 찾는다(툴바는 독 영역 밖에 있다).
ui::ToolBarComboButton* FindWindowCombo(ui::DockManager& docks) noexcept {
    ui::Element* root = &docks;
    while (root->Parent() != nullptr) {
        root = root->Parent();
    }

    return FindCollisionCombo(*root);
}

} // namespace

} // namespace collision_self_check_file

using namespace collision_self_check_file;

bool CheckMeshCollision(ui::DockManager& docks, MeshCollisionTools& tools,
                        const PanelSelfCheckContext& context) noexcept {
    if (!context.drawFrames.IsBound() || !context.capture.IsBound()) {
        return true;
    }

    bool passed = true;
    ui::ToolBarComboButton* combo = FindWindowCombo(docks);
    if (Expect(combo != nullptr && combo->Open().IsOk() && context.drawFrames.Execute() &&
                   combo->IsOpen(),
               "the Collision menu opens", passed)) {
        Expect(context.capture.Execute(CollisionMenuCaptureName),
               "the Collision menu capture is written", passed);
    }

    // 그리는 동안 툴바가 다시 지어질 수 있어 콤보를 다시 찾는다.
    combo = FindWindowCombo(docks);
    if (combo != nullptr) {
        combo->Close();
    }

    tools.OpenDecomposition();
    const ConvexDecompositionPanel* panel = tools.Decomposition()->Panel();
    Expect(docks.IsOpen(StaticMeshEditorConvexDecompositionTab) && context.drawFrames.Execute() &&
               panel != nullptr && !panel->IsRunning(),
           "the Convex Decomposition tab opens", passed);
    Expect(context.capture.Execute(ConvexDecompositionCaptureName),
           "the Convex Decomposition capture is written", passed);
    Expect(docks.CloseTab(StaticMeshEditorConvexDecompositionTab).IsOk() &&
               context.drawFrames.Execute() &&
               !docks.IsOpen(StaticMeshEditorConvexDecompositionTab),
           "the Convex Decomposition tab closes", passed);
    return passed;
}

} // namespace rocks::editor
