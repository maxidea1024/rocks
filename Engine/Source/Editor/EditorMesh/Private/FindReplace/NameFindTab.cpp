#include "NameFindTab.h"

#include "NameFindPanel.h"

#include <Core/Move.h>

namespace rocks::editor {

NameFindTab::NameFindTab(Allocator& allocator) noexcept : allocator_(allocator) {
}

NameFindTab::~NameFindTab() noexcept {
    Release();
}

Result<void> NameFindTab::Start(StartArgs&& args) noexcept {
    if (args.packages == nullptr || !args.ui.shaper) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (started_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    auto state = SharedPtr<NameFindState>::TryMake(allocator_, allocator_, *args.packages);
    if (!state) {
        return Result<void>::Failure(state.Error());
    }

    state_ = Move(state.Value());
    ui_ = Move(args.ui);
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

    state_->Release();
    ui_ = {};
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

        if (auto ready = panel.Value()->Initialize({.state = state_, .ui = ui_}); !ready) {
            return ElementResult::Failure(ready.Error());
        }

        panel_ = Move(panel.Value());
    }

    return ElementResult::Success(panel_);
}

NameFindState* NameFindTab::State() const noexcept {
    return state_.Get();
}

NameFindPanel* NameFindTab::Panel() const noexcept {
    return panel_.Get();
}

} // namespace rocks::editor
