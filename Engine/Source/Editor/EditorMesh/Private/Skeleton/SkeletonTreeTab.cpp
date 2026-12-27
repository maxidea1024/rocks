#include "SkeletonTreeTab.h"

#include "SkeletonTreePanel.h"

#include <Core/Move.h>

namespace rocks::editor {

SkeletonTreeTab::SkeletonTreeTab(Allocator& allocator) noexcept : allocator_(allocator) {
}

SkeletonTreeTab::~SkeletonTreeTab() noexcept {
    Release();
}

Result<void> SkeletonTreeTab::Start(StartArgs&& args) noexcept {
    if (!args.state || !args.options || !args.editing || !args.commands || !args.shaper) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (started_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    args_ = Move(args);
    started_ = true;
    return Result<void>::Success();
}

void SkeletonTreeTab::Release() noexcept {
    if (!started_) {
        return;
    }

    started_ = false;
    // 패널은 남은 요소가 가리킬 수 있어 창이 부서질 때까지 쥔다.
    if (panel_) {
        panel_->Disconnect();
    }

    args_ = {};
}

Result<SharedPtr<ui::Element>> SkeletonTreeTab::Content() noexcept {
    using ElementResult = Result<SharedPtr<ui::Element>>;
    if (!started_) {
        return ElementResult::Failure(ErrorCode::NotReady);
    }

    if (!panel_) {
        auto panel = SharedPtr<SkeletonTreePanel>::TryMake(allocator_, allocator_);
        if (!panel) {
            return ElementResult::Failure(panel.Error());
        }

        if (auto ready = panel.Value()->Initialize({.state = args_.state,
                                                    .options = args_.options,
                                                    .editing = args_.editing,
                                                    .commands = args_.commands,
                                                    .reduction = args_.reduction,
                                                    .shaper = args_.shaper,
                                                    .platform = args_.platform});
            !ready) {
            return ElementResult::Failure(ready.Error());
        }

        panel_ = Move(panel.Value());
    }

    return ElementResult::Success(panel_);
}

SkeletonTreePanel* SkeletonTreeTab::Panel() const noexcept {
    return panel_.Get();
}

} // namespace rocks::editor
