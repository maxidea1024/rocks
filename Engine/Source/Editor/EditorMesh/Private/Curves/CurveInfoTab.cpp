#include "CurveInfoTab.h"

#include "CurveInfoPanel.h"

#include <Core/Move.h>

namespace rocks::editor {

CurveInfoTab::CurveInfoTab(Allocator& allocator) noexcept : allocator_(allocator) {
}

CurveInfoTab::~CurveInfoTab() noexcept {
    Release();
}

Result<void> CurveInfoTab::Start(StartArgs&& args) noexcept {
    if (!args.state || !args.edits || !args.shaper) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (started_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    args_ = Move(args);
    started_ = true;
    return Result<void>::Success();
}

void CurveInfoTab::Release() noexcept {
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

Result<SharedPtr<ui::Element>> CurveInfoTab::Content() noexcept {
    using ElementResult = Result<SharedPtr<ui::Element>>;
    if (!started_) {
        return ElementResult::Failure(ErrorCode::NotReady);
    }

    if (!panel_) {
        auto panel = SharedPtr<CurveInfoPanel>::TryMake(allocator_, allocator_);
        if (!panel) {
            return ElementResult::Failure(panel.Error());
        }

        // 짓기가 실패하면 다시 지으므로 준 것을 넘기지 않고 전한다.
        Delegate<void(Name)> findUses;
        if (args_.findUses.IsBound()) {
            findUses = Delegate<void(Name)>::CreateLambda([this](Name curve) noexcept {
                if (args_.findUses.IsBound()) {
                    args_.findUses.Execute(curve);
                }
            });
        }

        if (auto ready = panel.Value()->Initialize({.state = args_.state,
                                                    .edits = args_.edits,
                                                    .commands = args_.commands,
                                                    .shaper = args_.shaper,
                                                    .platform = args_.platform,
                                                    .findUses = Move(findUses)});
            !ready) {
            return ElementResult::Failure(ready.Error());
        }

        panel_ = Move(panel.Value());
    }

    return ElementResult::Success(panel_);
}

CurveInfoPanel* CurveInfoTab::Panel() const noexcept {
    return panel_.Get();
}

} // namespace rocks::editor
