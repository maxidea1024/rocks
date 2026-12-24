#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MeshPreview.h"
#include "PreviewSceneTab.h"

#include <Core/Delegate.h>
#include <Core/Move.h>
#include <EditorViewport/EditorPreviewScene.h>
#include <EditorViewport/EditorViewportModuleApi.h>
#include <EditorViewport/PreviewSceneSettings.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::editor {

PreviewSceneTab::PreviewSceneTab() noexcept = default;

PreviewSceneTab::~PreviewSceneTab() noexcept {
    Release();
}

Result<void> PreviewSceneTab::Start(const StartArgs& args) noexcept {
    if (args.viewports == nullptr || !args.shaper) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (started_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    args_ = args;
    started_ = true;
    return Result<void>::Success();
}

void PreviewSceneTab::Release() noexcept {
    started_ = false;
    if (settings_) {
        settings_->Release();
    }

    args_ = {};
}

Result<SharedPtr<ui::Element>> PreviewSceneTab::Content() noexcept {
    using ElementResult = Result<SharedPtr<ui::Element>>;
    if (!started_) {
        return ElementResult::Failure(ErrorCode::NotReady);
    }

    if (!settings_) {
        const MeshPreview* preview = args_.preview;
        auto made = args_.viewports->MakePreviewSceneSettings(
            {.settings = args_.settings,
             .commands = args_.commands,
             .shaper = args_.shaper,
             .scene = Delegate<EditorPreviewScene*()>::CreateLambda([preview]() noexcept {
                 return preview != nullptr ? preview->Scene() : nullptr;
             })});
        if (!made) {
            return ElementResult::Failure(made.Error());
        }

        settings_ = Move(made.Value());
    }

    return ElementResult::Success(settings_);
}

PreviewSceneSettings* PreviewSceneTab::Settings() const noexcept {
    return settings_.Get();
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
