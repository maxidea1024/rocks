#include "SkeletonDetailsTab.h"

#include "SkeletonDetailsPanel.h"

#include <Core/Move.h>

namespace rocks::editor {

SkeletonDetailsTab::SkeletonDetailsTab(Allocator& allocator) noexcept : allocator_(allocator) {
}

SkeletonDetailsTab::~SkeletonDetailsTab() noexcept {
    Release();
}

Result<void> SkeletonDetailsTab::Start(StartArgs&& args) noexcept {
    if (!args.state || !args.editing || !args.shaper) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (started_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    args_ = Move(args);
    started_ = true;
    return Result<void>::Success();
}

void SkeletonDetailsTab::Release() noexcept {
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

Result<SharedPtr<ui::Element>> SkeletonDetailsTab::Content() noexcept {
    using ElementResult = Result<SharedPtr<ui::Element>>;
    if (!started_) {
        return ElementResult::Failure(ErrorCode::NotReady);
    }

    if (!panel_) {
        auto panel = SharedPtr<SkeletonDetailsPanel>::TryMake(allocator_, allocator_);
        if (!panel) {
            return ElementResult::Failure(panel.Error());
        }

        if (auto ready = panel.Value()->Initialize({.state = args_.state,
                                                    .editing = args_.editing,
                                                    .shaper = args_.shaper,
                                                    .platform = args_.platform});
            !ready) {
            return ElementResult::Failure(ready.Error());
        }

        panel_ = Move(panel.Value());
    }

    return ElementResult::Success(panel_);
}

SkeletonDetailsPanel* SkeletonDetailsTab::Panel() const noexcept {
    return panel_.Get();
}

} // namespace rocks::editor
