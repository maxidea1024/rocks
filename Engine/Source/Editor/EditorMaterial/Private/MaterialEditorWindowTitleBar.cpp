#include "EditorMaterialLog.h"
#include "MaterialEditorWindow.h"

#include <AssetDatabase/AssetIndex.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <GraphView/GraphCanvas.h>
#include <GraphView/GraphTitleBar.h>
#include <Localization/Loc.h>
#include <UiFramework/Layout/VerticalStack.h>
#include <UiFramework/Text/TextShaper.h>

// 그래프 위의 이동 줄이다(Docs/Design/MaterialEditor 16장 ME10a). 뒤로와 앞으로, 에셋의 이름과
// "Material Graph"다. 하위 그래프가 생기면 그 이름이 뒤에 붙는다.

namespace rocks::editor {

namespace {

constexpr TextLiteral MaterialGraphNameText =
    Loc("MaterialEditor.MainGraph", "Material Graph",
        {.note = "Path crumb above the graph, after the material's name"});

} // namespace

Result<void> MaterialEditorWindow::BuildTitleBar(const MaterialEditorWindowArgs& args) noexcept {
    auto bar = SharedPtr<GraphTitleBar>::TryMake(
        allocator_, allocator_, SharedPtr<ui::TextShaper>(args.editor->details.shaper));
    auto content = SharedPtr<ui::VerticalStack>::TryMake(allocator_, allocator_);
    if (!bar || !content) {
        return Result<void>::Failure(!bar ? bar.Error() : content.Error());
    }

    auto ready = bar.Value()->Initialize();
    if (ready) {
        ready = navigator_.Start(canvas_);
    }

    if (ready) {
        ready = content.Value()->TryAddSlot(SharedPtr<ui::Element>(bar.Value()), ui::Auto);
    }

    if (ready) {
        ready = content.Value()->TryAddSlot(SharedPtr<ui::Element>(canvas_), ui::Fill(1.0f));
    }

    if (!ready) {
        return ready;
    }

    titleBar_ = Move(bar.Value());
    titleBar_->SetMainGraphName(Text(MaterialGraphNameText));
    titleBar_->SetNavigator(&navigator_);
    graphContent_ = Move(content.Value());
    UpdateTitleBar();
    return Result<void>::Success();
}

void MaterialEditorWindow::UpdateTitleBar() noexcept {
    // 에셋의 이름은 색인이 바뀌었을 때만 다시 읽는다.
    const uint64 revision = assets_->Service().Index().Revision();
    if (!titleNamed_ || titleRevision_ != revision) {
        titleNamed_ = true;
        titleRevision_ = revision;
        String name(allocator_);
        if (auto read = ReadAssetName(name)) {
            titleBar_->SetDocumentName(Text::FromValue(name.View()));
        } else {
            Log::Warning(LogEditorMaterial,
                         "The material graph title bar could not read its asset name ({Error})",
                         ErrorCodeName(read.Error()));
        }
    }

    titleBar_->Update();
}

void MaterialEditorWindow::ReleaseTitleBar() noexcept {
    if (titleBar_) {
        titleBar_->SetNavigator(nullptr);
    }

    navigator_.Stop();
}

} // namespace rocks::editor
