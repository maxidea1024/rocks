#include "ClothingTab.h"

#include "ClothDetailsLayout.h"
#include "ClothingPanel.h"
#include "ClothingState.h"
#include "Paint/ClothPaintPanel.h"
#include "Paint/ClothPaintPanelSetup.h"

#include <Core/Move.h>
#include <EditorFramework/Shell/ShellExtensions.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.generated.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.h>
#include <Object/NativeClass.h>
#include <PlatformWindow/Clipboard.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::editor {

namespace {

ui::Platform ClothingPlatform() noexcept {
    return ui::Platform{.readClipboardText = &platform::ReadClipboardText,
                        .writeClipboardText = &platform::WriteClipboardText};
}

} // namespace

ClothingTab::ClothingTab(Allocator& allocator) noexcept : allocator_(allocator) {
}

ClothingTab::~ClothingTab() noexcept {
    Release();
}

Result<void> ClothingTab::Start(const StartArgs& args) noexcept {
    if (args.extensions == nullptr || args.details.document == nullptr ||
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

void ClothingTab::Release() noexcept {
    if (!started_) {
        return;
    }

    started_ = false;
    paint_.SetActive(false);
    ReleaseContent();
    args_ = {};
}

void ClothingTab::ReleaseContent() noexcept {
    if (panel_) {
        panel_->Disconnect();
    }

    if (details_.release.IsBound()) {
        Delegate<void()> release = Move(details_.release);
        release.Execute();
    }

    if (state_) {
        state_->Release();
    }

    // 패널과 배치는 남은 요소가 가리킬 수 있어 창이 부서질 때까지 쥔다.
}

Result<SharedPtr<ui::Element>> ClothingTab::Content() noexcept {
    using ElementResult = Result<SharedPtr<ui::Element>>;
    if (!started_) {
        return ElementResult::Failure(ErrorCode::NotReady);
    }

    paint_.SetActive(false);
    if (!panel_) {
        if (auto built = Build(); !built) {
            ReleaseContent();
            panel_ = {};
            details_ = {};
            layout_ = {};
            state_ = {};
            return ElementResult::Failure(built.Error());
        }
    }

    return ElementResult::Success(panel_);
}

Result<void> ClothingTab::Build() noexcept {
    auto state = SharedPtr<ClothingState>::TryMake(allocator_, allocator_);
    if (!state) {
        return Result<void>::Failure(state.Error());
    }

    state_ = state.Value();
    if (auto started = state_->Start({.document = args_.details.document,
                                      .commands = args_.details.commands,
                                      .mesh = args_.details.object,
                                      .window = args_.window});
        !started) {
        return started;
    }

    auto layout = SharedPtr<ClothDetailsLayout>::TryMake(allocator_, allocator_, state_);
    if (!layout) {
        return Result<void>::Failure(layout.Error());
    }

    layout_ = layout.Value();
    instanceLayouts_[0] = {.type = ObjectTypeIdOf<SkeletalMesh>(),
                           .customize = Delegate<Result<void>(InspectorLayoutBuilder&)>::CreateRaw(
                               layout_.Get(), &ClothDetailsLayout::Customize)};
    AssetDetailsArgs detailsArgs = args_.details;
    detailsArgs.instanceLayouts = Span<const InspectorInstanceLayout>(instanceLayouts_, 1);
    auto details = args_.extensions->MakeAssetDetails(detailsArgs);
    if (!details) {
        return Result<void>::Failure(details.Error());
    }

    details_ = Move(details.Value());
    auto panel = SharedPtr<ClothingPanel>::TryMake(allocator_, allocator_);
    if (!panel) {
        return Result<void>::Failure(panel.Error());
    }

    panel_ = panel.Value();
    return panel_->Initialize(
        {.state = state_,
         .shaper = args_.details.shaper,
         .platform = ClothingPlatform(),
         .commands = args_.commands,
         .details = details_.element,
         .onSynced = Delegate<void()>::CreateRaw(layout_.Get(), &ClothDetailsLayout::Sync),
         .paint = &paint_,
         .makePaint = Delegate<Result<SharedPtr<ClothPaintPanel>>()>::CreateRaw(
             this, &ClothingTab::MakePaintPanel),
         .assets = args_.details.assets,
         .browsing = args_.details.browsing});
}

Result<SharedPtr<ClothPaintPanel>> ClothingTab::MakePaintPanel() noexcept {
    using PanelResult = Result<SharedPtr<ClothPaintPanel>>;
    auto panel = SharedPtr<ClothPaintPanel>::TryMake(allocator_, allocator_, args_.details.shaper,
                                                     ClothingPlatform());
    if (!panel) {
        return PanelResult::Failure(panel.Error());
    }

    ClothPaintPanelSetup setup;
    setup.commands = args_.commands;
    setup.state = state_;
    setup.mode = &paint_;
    FindClothPaintSettings(args_.paint, args_.settings, setup);
    auto ready = panel.Value()->Initialize(Move(setup));
    return ready ? PanelResult::Success(Move(panel.Value())) : PanelResult::Failure(ready.Error());
}

ClothingPanel* ClothingTab::Panel() const noexcept {
    return panel_.Get();
}

ClothingState* ClothingTab::State() const noexcept {
    return state_.Get();
}

ui::Element* ClothingTab::Details() const noexcept {
    return details_.element.Get();
}

} // namespace rocks::editor
