#include "SkeletonDetailsTab.h"

#include "../Curves/CurveDetailsPanel.h"
#include "SkeletonBoneDetailsPanel.h"
#include "SkeletonDetailsPanel.h"

#include <Core/Move.h>
#include <SkeletonView/SkeletonSelection.h>
#include <UiFramework/Layout/Overlay.h>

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
    if (auto listening = Listen(); !listening) {
        StopListening();
        args_ = {};
        return listening;
    }

    started_ = true;
    return Result<void>::Success();
}

void SkeletonDetailsTab::Release() noexcept {
    if (!started_) {
        return;
    }

    started_ = false;
    StopListening();
    // 패널은 남은 요소가 가리킬 수 있어 창이 부서질 때까지 쥔다.
    if (panel_) {
        panel_->Disconnect();
    }

    if (bonePanel_) {
        bonePanel_->Disconnect();
    }

    if (curvePanel_) {
        curvePanel_->Disconnect();
    }

    args_ = {};
}

// ---- 마지막에 고른 것 ----

Result<void> SkeletonDetailsTab::Listen() noexcept {
    if (HasBones()) {
        const auto picked =
            args_.state->Selection().OnChanged().TryAddRaw(this, &SkeletonDetailsTab::ShowActive);
        // 고른 것이 에셋에서 사라지면 모델만 알린다.
        const auto model =
            args_.state->OnModelChanged().TryAddRaw(this, &SkeletonDetailsTab::ShowActive);
        if (!picked || !model) {
            return Result<void>::Failure(!picked ? picked.Error() : model.Error());
        }
    }

    if (!HasCurves()) {
        return Result<void>::Success();
    }

    const auto skeleton = args_.state->Selection().OnPicked().TryAddRaw(
        this, &SkeletonDetailsTab::HandleSkeletonPicked);
    if (!skeleton) {
        return Result<void>::Failure(skeleton.Error());
    }

    const auto curves =
        args_.curves->OnPicked().TryAddRaw(this, &SkeletonDetailsTab::HandleCurvesPicked);
    return curves ? Result<void>::Success() : Result<void>::Failure(curves.Error());
}

void SkeletonDetailsTab::StopListening() noexcept {
    if (HasBones()) {
        (void)args_.state->Selection().OnChanged().RemoveAll(this);
        (void)args_.state->OnModelChanged().RemoveAll(this);
    }

    if (HasCurves()) {
        (void)args_.state->Selection().OnPicked().RemoveAll(this);
        (void)args_.curves->OnPicked().RemoveAll(this);
    }
}

// 고른 것을 모두 놓은 쪽은 앞으로 오지 않는다.
void SkeletonDetailsTab::HandleSkeletonPicked() noexcept {
    if (showsCurves_ && !args_.state->Selection().Items().IsEmpty()) {
        showsCurves_ = false;
        ShowActive();
    }
}

void SkeletonDetailsTab::HandleCurvesPicked() noexcept {
    if (!showsCurves_ && !args_.curves->Selected().IsEmpty()) {
        showsCurves_ = true;
        ShowActive();
    }
}

void SkeletonDetailsTab::ShowActive() noexcept {
    if (!panel_) {
        return;
    }

    const auto show = [](ui::Element& panel, bool shown) noexcept {
        panel.SetVisibility(shown ? ui::Visibility::Visible : ui::Visibility::Collapsed);
    };
    const SkeletonSelection& selection = args_.state->Selection();
    const bool showsBones =
        !showsCurves_ && bonePanel_ && !selection.Items().IsEmpty() && !selection.HasSocket();
    show(*panel_, !showsCurves_ && !showsBones);
    if (bonePanel_) {
        show(*bonePanel_, showsBones);
    }

    if (curvePanel_) {
        show(*curvePanel_, showsCurves_);
    }
}

// ---- 내용 ----

Result<SharedPtr<ui::Element>> SkeletonDetailsTab::Content() noexcept {
    using ElementResult = Result<SharedPtr<ui::Element>>;
    if (!started_) {
        return ElementResult::Failure(ErrorCode::NotReady);
    }

    if (!root_) {
        if (auto built = Build(); !built) {
            return ElementResult::Failure(built.Error());
        }
    }

    return ElementResult::Success(root_);
}

Result<void> SkeletonDetailsTab::Build() noexcept {
    auto root = SharedPtr<ui::Overlay>::TryMake(allocator_, allocator_);
    auto panel = SharedPtr<SkeletonDetailsPanel>::TryMake(allocator_, allocator_);
    if (!root || !panel) {
        return Result<void>::Failure(!root ? root.Error() : panel.Error());
    }

    auto ready = panel.Value()->Initialize({.state = args_.state,
                                            .editing = args_.editing,
                                            .shaper = args_.shaper,
                                            .platform = args_.platform});
    if (ready) {
        ready = root.Value()->TryAddChild(panel.Value());
    }

    SharedPtr<SkeletonBoneDetailsPanel> bonePanel;
    if (ready && HasBones()) {
        auto made = SharedPtr<SkeletonBoneDetailsPanel>::TryMake(allocator_, allocator_);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        bonePanel = Move(made.Value());
        ready = bonePanel->Initialize({.state = args_.state,
                                       .pose = args_.bones,
                                       .source = args_.poseSource,
                                       .shaper = args_.shaper,
                                       .platform = args_.platform});
        if (ready) {
            ready = root.Value()->TryAddChild(bonePanel);
        }
    }

    SharedPtr<CurveDetailsPanel> curvePanel;
    if (ready && HasCurves()) {
        auto made = SharedPtr<CurveDetailsPanel>::TryMake(allocator_, allocator_);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        curvePanel = Move(made.Value());
        ready = curvePanel->Initialize({.state = args_.curves,
                                        .edits = args_.curveEdits,
                                        .skeleton = args_.state,
                                        .shaper = args_.shaper,
                                        .platform = args_.platform});
        if (ready) {
            ready = root.Value()->TryAddChild(curvePanel);
        }
    }

    if (!ready) {
        return ready;
    }

    root_ = Move(root.Value());
    panel_ = Move(panel.Value());
    bonePanel_ = Move(bonePanel);
    curvePanel_ = Move(curvePanel);
    ShowActive();
    return Result<void>::Success();
}

SkeletonDetailsPanel* SkeletonDetailsTab::Panel() const noexcept {
    return panel_.Get();
}

SkeletonBoneDetailsPanel* SkeletonDetailsTab::BonePanel() const noexcept {
    return bonePanel_.Get();
}

void SkeletonDetailsTab::ShowPose() noexcept {
    if (bonePanel_) {
        bonePanel_->ShowPose();
    }
}

CurveDetailsPanel* SkeletonDetailsTab::CurvePanel() const noexcept {
    return curvePanel_.Get();
}

} // namespace rocks::editor
