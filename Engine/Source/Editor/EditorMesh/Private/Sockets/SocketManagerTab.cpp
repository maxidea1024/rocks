#include "SocketManagerTab.h"

#include "MeshSocketEditing.h"
#include "SocketDetailsLayout.h"
#include "SocketManagerPanel.h"

#include <Core/Move.h>
#include <EditorFramework/Shell/ShellExtensions.h>
#include <Mesh/StaticMesh/StaticMesh.generated.h>
#include <Mesh/StaticMesh/StaticMesh.h>
#include <Object/NativeClass.h>
#include <PlatformWindow/Clipboard.h>
#include <UiFramework/Application/Commands.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::editor {

SocketManagerTab::SocketManagerTab(Allocator& allocator) noexcept : allocator_(allocator) {
}

SocketManagerTab::~SocketManagerTab() noexcept {
    Release();
}

Result<void> SocketManagerTab::Start(const StartArgs& args) noexcept {
    if (!args.editing || args.extensions == nullptr || args.details.document == nullptr ||
        args.details.commands == nullptr || args.details.object.IsNull() || !args.details.shaper) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (started_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    args_ = args;
    started_ = true;
    return Result<void>::Success();
}

void SocketManagerTab::Release() noexcept {
    if (!started_) {
        return;
    }

    started_ = false;
    ReleaseContent();
    args_ = {};
}

void SocketManagerTab::ReleaseContent() noexcept {
    if (panel_) {
        panel_->Disconnect();
    }

    if (details_.release.IsBound()) {
        Delegate<void()> release = Move(details_.release);
        release.Execute();
    }

    // 패널과 배치는 남은 요소가 가리킬 수 있어 창이 부서질 때까지 쥔다.
}

Result<SharedPtr<ui::Element>> SocketManagerTab::Content() noexcept {
    using ElementResult = Result<SharedPtr<ui::Element>>;
    if (!started_) {
        return ElementResult::Failure(ErrorCode::NotReady);
    }

    if (!panel_) {
        if (auto built = Build(); !built) {
            ReleaseContent();
            panel_ = {};
            details_ = {};
            layout_ = {};
            return ElementResult::Failure(built.Error());
        }
    }

    return ElementResult::Success(panel_);
}

Result<void> SocketManagerTab::Build() noexcept {
    auto layout = SharedPtr<SocketDetailsLayout>::TryMake(allocator_, allocator_, args_.editing);
    if (!layout) {
        return Result<void>::Failure(layout.Error());
    }

    layout_ = Move(layout.Value());
    instanceLayouts_[0] = {.type = ObjectTypeIdOf<StaticMesh>(),
                           .customize = Delegate<Result<void>(InspectorLayoutBuilder&)>::CreateRaw(
                               layout_.Get(), &SocketDetailsLayout::Customize)};
    AssetDetailsArgs detailsArgs = args_.details;
    detailsArgs.instanceLayouts = Span<const InspectorInstanceLayout>(instanceLayouts_, 1);
    auto details = args_.extensions->MakeAssetDetails(detailsArgs);
    if (!details) {
        return Result<void>::Failure(details.Error());
    }

    details_ = Move(details.Value());
    auto panel = SharedPtr<SocketManagerPanel>::TryMake(allocator_, allocator_);
    if (!panel) {
        return Result<void>::Failure(panel.Error());
    }

    panel_ = Move(panel.Value());
    return panel_->Initialize(
        {.editing = args_.editing,
         .shaper = args_.details.shaper,
         .platform = {.readClipboardText = &platform::ReadClipboardText,
                      .writeClipboardText = &platform::WriteClipboardText},
         .commands = args_.commands,
         .details = details_.element,
         .onSynced = Delegate<void()>::CreateRaw(layout_.Get(), &SocketDetailsLayout::Sync)});
}

SocketManagerPanel* SocketManagerTab::Panel() const noexcept {
    return panel_.Get();
}

ui::Element* SocketManagerTab::Details() const noexcept {
    return details_.element.Get();
}

SocketDetailsLayout* SocketManagerTab::DetailsLayout() const noexcept {
    return layout_.Get();
}

} // namespace rocks::editor
