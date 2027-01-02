#include "NameFindTab.h"

#include "NameFindPanel.h"
#include "NameReplacer.h"

#include <Core/Move.h>

namespace rocks::editor {

NameFindTab::NameFindTab(Allocator& allocator) noexcept : allocator_(allocator) {
}

NameFindTab::~NameFindTab() noexcept {
    Release();
}

Result<void> NameFindTab::Start(StartArgs&& args) noexcept {
    if (args.packages == nullptr || args.history == nullptr || !args.ui.shaper) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (started_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    auto state = SharedPtr<NameFindState>::TryMake(allocator_, allocator_, *args.packages);
    auto replacer =
        SharedPtr<NameReplacer>::TryMake(allocator_, allocator_,
                                         NameReplacer::Args{.history = args.history,
                                                            .packages = args.packages,
                                                            .parameters = args.parameters,
                                                            .extensions = args.extensions});
    if (!state || !replacer) {
        return Result<void>::Failure(!state ? state.Error() : replacer.Error());
    }

    state_ = Move(state.Value());
    replacer_ = Move(replacer.Value());
    ui_ = Move(args.ui);
    window_ = args.window;
    started_ = true;
    return Result<void>::Success();
}

void NameFindTab::Release() noexcept {
    if (!started_) {
        return;
    }

    started_ = false;
    // 패널은 남은 요소가 가리킬 수 있어 창이 부서질 때까지 쥔다.
    if (panel_) {
        panel_->Disconnect();
    }

    replacer_->Release();
    state_->Release();
    ui_ = {};
    window_ = nullptr;
}

Result<SharedPtr<ui::Element>> NameFindTab::Content() noexcept {
    using ElementResult = Result<SharedPtr<ui::Element>>;
    if (!started_) {
        return ElementResult::Failure(ErrorCode::NotReady);
    }

    if (!panel_) {
        auto panel = SharedPtr<NameFindPanel>::TryMake(allocator_, allocator_);
        if (!panel) {
            return ElementResult::Failure(panel.Error());
        }

        if (auto ready = panel.Value()->Initialize(
                {.state = state_, .ui = ui_, .replacer = replacer_, .window = window_});
            !ready) {
            return ElementResult::Failure(ready.Error());
        }

        panel_ = Move(panel.Value());
    }

    return ElementResult::Success(panel_);
}

Result<void> NameFindTab::FindUses(const NameUse& use) noexcept {
    if (auto content = Content(); !content) {
        return Result<void>::Failure(content.Error());
    }

    if (use.name.IsEmpty()) {
        panel_->ShowKind(use.kind);
        return Result<void>::Success();
    }

    return panel_->FindUses(use);
}

NameFindState* NameFindTab::State() const noexcept {
    return state_.Get();
}

NameFindPanel* NameFindTab::Panel() const noexcept {
    return panel_.Get();
}

} // namespace rocks::editor
