#include "MorphTargetTab.h"

#include "MorphTargetEdits.h"
#include "MorphTargetImport.h"
#include "MorphTargetPanel.h"

#include <Core/Move.h>

namespace rocks::editor {

MorphTargetTab::MorphTargetTab(Allocator& allocator) noexcept : allocator_(allocator) {
}

MorphTargetTab::~MorphTargetTab() noexcept {
    Release();
}

Result<void> MorphTargetTab::Start(StartArgs&& args) noexcept {
    if (!args.state || !args.edits || !args.import || !args.shaper) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (started_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    args_ = Move(args);
    started_ = true;
    return Result<void>::Success();
}

void MorphTargetTab::Release() noexcept {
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

Result<SharedPtr<ui::Element>> MorphTargetTab::Content() noexcept {
    using ElementResult = Result<SharedPtr<ui::Element>>;
    if (!started_) {
        return ElementResult::Failure(ErrorCode::NotReady);
    }

    if (!panel_) {
        auto panel = SharedPtr<MorphTargetPanel>::TryMake(allocator_, allocator_);
        if (!panel) {
            return ElementResult::Failure(panel.Error());
        }

        if (auto ready = panel.Value()->Initialize({.state = args_.state,
                                                    .edits = args_.edits,
                                                    .import = args_.import,
                                                    .commands = args_.commands,
                                                    .meshName = args_.meshName.Clone(),
                                                    .shaper = args_.shaper,
                                                    .platform = args_.platform});
            !ready) {
            return ElementResult::Failure(ready.Error());
        }

        panel_ = Move(panel.Value());
    }

    return ElementResult::Success(panel_);
}

MorphTargetPanel* MorphTargetTab::Panel() const noexcept {
    return panel_.Get();
}

} // namespace rocks::editor
