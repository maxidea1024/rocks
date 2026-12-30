#include <EditorViewport/PreviewSceneTab.h>

#include "EditorViewportLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EditorFramework/Panels/PanelIcons.h>
#include <EditorViewport/EditorPreviewScene.h>
#include <EditorViewport/EditorPreviewViewport.h>
#include <EditorViewport/EditorViewportModuleApi.h>
#include <EditorViewport/PreviewSceneSettings.h>
#include <Localization/Loc.h>
#include <ToolElements/Docking/DockManager.h>
#include <ToolElements/Docking/DockTabSpawners.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::editor {

namespace {

constexpr TextLiteral PreviewSceneTabText =
    Loc("EditorViewport.PreviewScene.Tab", "Preview Scene Settings");

} // namespace

PreviewSceneTab::PreviewSceneTab() noexcept = default;

PreviewSceneTab::~PreviewSceneTab() noexcept {
    Release();
}

Result<void> PreviewSceneTab::Start(StartArgs&& args) noexcept {
    if (args.viewports == nullptr || !args.shaper) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (started_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    args_ = Move(args);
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

    if (content_) {
        return ElementResult::Success(content_);
    }

    auto made = MakeSettings();
    if (!made) {
        return ElementResult::Failure(made.Error());
    }

    SharedPtr<ui::Element> content = made.Value();
    if (args_.wrap.IsBound()) {
        auto wrapped = args_.wrap.Execute(content);
        if (!wrapped) {
            made.Value()->Release();
            return wrapped;
        }

        content = Move(wrapped.Value());
    }

    settings_ = Move(made.Value());
    content_ = Move(content);
    return ElementResult::Success(content_);
}

Result<SharedPtr<PreviewSceneSettings>> PreviewSceneTab::MakeSettings() noexcept {
    // 만들기에 실패하면 다음에 열 때 다시 하므로 장면 함수를 넘겨주지 않는다. 내용의 Release가 이
    // 객체의 Release보다 먼저다.
    const PreviewSceneTab* self = this;
    return args_.viewports->MakePreviewSceneSettings(
        {.settings = args_.settings,
         .commands = args_.commands,
         .shaper = args_.shaper,
         .scene = Delegate<EditorPreviewScene*()>::CreateLambda([self]() noexcept {
             return self->args_.scene.IsBound() ? self->args_.scene.Execute() : nullptr;
         })});
}

PreviewSceneSettings* PreviewSceneTab::Settings() const noexcept {
    return settings_.Get();
}

Result<void> RegisterPreviewSceneTab(Allocator& allocator, ui::DockManager& area, StringView id,
                                     const SharedPtr<PreviewSceneTab>& tab) noexcept {
    auto spawner = ui::DockTabSpawner::TryCreateLambda(
        allocator,
        [tab, shaper = tab->Shaper()](Allocator& memory) noexcept -> Result<ui::DockTabViews> {
            auto header = ui::MakeDockTabLabel(memory, shaper, Text(PreviewSceneTabText));
            auto content = tab->Content();
            if (!header || !content) {
                return Result<ui::DockTabViews>::Failure(!header ? header.Error()
                                                                 : content.Error());
            }

            return Result<ui::DockTabViews>::Success(
                {.header = SharedPtr<ui::Element>(header.Value()), .content = content.Value()});
        });
    if (!spawner) {
        return Result<void>::Failure(spawner.Error());
    }

    if (auto added = area.RegisterSpawner(id, Text(PreviewSceneTabText), {}, ui::DockRole::Panel,
                                          true, true, Move(spawner.Value()));
        !added) {
        return added;
    }

    return area.SetTabIcon(id, panel_icons::PreviewScene);
}

void ConnectPreviewSceneTab(EditorPreviewViewport& viewport,
                            const SharedPtr<ui::DockManager>& docks, StringView id) noexcept {
    viewport.SetOpenSettings(
        Delegate<void()>::CreateLambda([weak = WeakPtr<ui::DockManager>(docks), id]() noexcept {
            const SharedPtr<ui::DockManager> area = weak.Lock();
            if (!area) {
                return;
            }

            if (auto opened = area->InvokeTab(id); !opened) {
                Log::Warning(LogEditorViewport,
                             "The preview scene settings tab could not be opened ({Error})",
                             ErrorCodeName(opened.Error()));
            }
        }));
}

} // namespace rocks::editor
