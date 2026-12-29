#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AnimationSkeletonTreePanel.h"

#include "../EditorAnimationLog.h"
#include "AnimationPreviewSkeleton.h"
#include "AnimationSkeletonStatus.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Localization/Loc.h>
#include <Localization/Text.h>
#include <SkeletonView/SkeletonTreeBar.h>
#include <SkeletonView/SkeletonTreeView.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Layout/StackPanel.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::editor {

namespace animation_skeleton_tree_panel {

constexpr TextLiteral NoMeshText = Loc("AnimationPreview.SkeletonTree.NoMesh", "No preview mesh.");
constexpr TextLiteral UnreadableText =
    Loc("AnimationPreview.SkeletonTree.Unreadable", "The preview mesh could not be read.");

constexpr float PartGap = 4.0f;
constexpr float HintInset = 8.0f;

} // namespace animation_skeleton_tree_panel

AnimationSkeletonTreePanel::AnimationSkeletonTreePanel(Allocator& allocator) noexcept
    : ui::Element(allocator), allocator_(allocator) {
}

AnimationSkeletonTreePanel::~AnimationSkeletonTreePanel() noexcept {
    Release();
}

void AnimationSkeletonTreePanel::Release() noexcept {
    if (tree_) {
        (void)tree_->Source().OnModelChanged().Remove(modelChanged_);
        modelChanged_ = {};
        tree_->Disconnect();
    }
}

// --- 짓기 ---

Result<void> AnimationSkeletonTreePanel::Initialize(Args&& args) noexcept {
    if (tree_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (!args.preview || args.preview->Skeleton() == nullptr || !args.shaper) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    args_ = Move(args);
    Result<void> ready = BuildTree();
    ready = ready ? BuildBar() : Move(ready);
    ready = ready ? BuildColumn() : Move(ready);
    ready = ready ? BuildHint() : Move(ready);
    if (!ready) {
        return ready;
    }

    auto heard =
        tree_->Source().OnModelChanged().TryAddRaw(this, &AnimationSkeletonTreePanel::ShowHint);
    if (!heard) {
        return Result<void>::Failure(heard.Error());
    }

    modelChanged_ = heard.Value();
    ShowHint();
    return Result<void>::Success();
}

Result<void> AnimationSkeletonTreePanel::BuildTree() noexcept {
    auto tree = SharedPtr<SkeletonTreeView>::TryMake(allocator_, allocator_);
    if (!tree) {
        return Result<void>::Failure(tree.Error());
    }

    // 창을 닫은 뒤에도 요소가 뼈대에 물을 수 있어 미리 보기와 소유를 나눈다.
    if (auto ready = tree.Value()->Initialize(
            {.source = SharedPtr<SkeletonTreeSource>(args_.preview, args_.preview->Skeleton()),
             .shaper = args_.shaper,
             .platform = args_.platform,
             .onFrame = Delegate<void()>::CreateLambda([this]() noexcept {
                 if (AnimationPreviewSkeleton* const skeleton = args_.preview->Skeleton()) {
                     skeleton->FrameSelected();
                 }
             })});
        !ready) {
        return ready;
    }

    tree_ = Move(tree.Value());
    return Result<void>::Success();
}

Result<void> AnimationSkeletonTreePanel::BuildBar() noexcept {
    auto bar = SharedPtr<SkeletonTreeBar>::TryMake(allocator_, allocator_);
    if (!bar) {
        return Result<void>::Failure(bar.Error());
    }

    bar_ = Move(bar.Value());
    return bar_->Initialize({.tree = tree_, .shaper = args_.shaper, .platform = args_.platform});
}

Result<void> AnimationSkeletonTreePanel::BuildColumn() noexcept {
    using namespace animation_skeleton_tree_panel;
    auto column =
        SharedPtr<ui::StackPanel>::TryMake(allocator_, allocator_, ui::StackDirection::Vertical);
    if (!column) {
        return Result<void>::Failure(column.Error());
    }

    Result<void> ready = column.Value()->TryAddSlot(bar_, {.before = PartGap, .after = PartGap});
    ready =
        ready ? column.Value()->TryAddSlot(tree_, {.rule = ui::StackSizeRule::Fill}) : Move(ready);
    ready = ready ? TryAddChild(column.Value()) : Move(ready);
    if (ready) {
        column_ = Move(column.Value());
    }

    return ready;
}

Result<void> AnimationSkeletonTreePanel::BuildHint() noexcept {
    auto label =
        ui::MakePlainLabel(allocator_, args_.shaper,
                           Text(animation_skeleton_tree_panel::NoMeshText), ui::NormalFontSize);
    if (!label) {
        return Result<void>::Failure(label.Error());
    }

    Result<void> ready =
        ui::EnableEllipsis(*label.Value(), allocator_, args_.shaper, ui::NormalFontSize);
    ready = ready ? TryAddChild(label.Value()) : Move(ready);
    if (ready) {
        hint_ = Move(label.Value());
    }

    return ready;
}

void AnimationSkeletonTreePanel::ShowHint() noexcept {
    using namespace animation_skeleton_tree_panel;
    const AnimationPreviewSkeleton* const skeleton = args_.preview->Skeleton();
    const AnimationSkeletonStatus status =
        skeleton != nullptr ? skeleton->Status() : AnimationSkeletonStatus::NoMesh;
    if (status == AnimationSkeletonStatus::Ready) {
        hint_->SetVisibility(ui::Visibility::Collapsed);
        return;
    }

    const Result<void> shown = ui::BindPlainLabel(
        *hint_, args_.shaper,
        Text(status == AnimationSkeletonStatus::NoMesh ? NoMeshText : UnreadableText),
        ui::NormalFontSize);
    if (!shown) {
        Log::Warning(LogEditorAnimation, "The skeleton tree could not show its hint ({Error})",
                     ErrorCodeName(shown.Error()));
    }

    hint_->SetVisibility(ui::Visibility::HitTestInvisible);
}

// --- 부품과 배치 ---

SkeletonTreeView* AnimationSkeletonTreePanel::Tree() const noexcept {
    return tree_.Get();
}

SkeletonTreeBar* AnimationSkeletonTreePanel::Bar() const noexcept {
    return bar_.Get();
}

ui::TextLabel* AnimationSkeletonTreePanel::Hint() const noexcept {
    return hint_.Get();
}

Vec2 AnimationSkeletonTreePanel::ComputeDesiredSize(float) const noexcept {
    return column_ ? column_->GetDesiredSize() : Vec2{};
}

Result<void> AnimationSkeletonTreePanel::Arrange(const ui::Geometry& geometry) noexcept {
    using namespace animation_skeleton_tree_panel;
    SetGeometry(geometry);
    if (!column_) {
        return Result<void>::Success();
    }

    Result<void> placed =
        column_->ArrangeIfNeeded(geometry.MakeChild(geometry.size, {1, 0, 0, 1, 0, 0}, {}, {}));
    if (!placed || !hint_ || hint_->GetVisibility() == ui::Visibility::Collapsed) {
        return placed;
    }

    const Vec2 wanted = hint_->GetDesiredSize();
    const float width = math::Max(0.0f, geometry.size.x - HintInset * 2.0f);
    const Vec2 size{math::Min(wanted.x, width), math::Min(wanted.y, geometry.size.y)};
    return hint_->ArrangeIfNeeded(geometry.MakeChild(
        size, {1, 0, 0, 1, (geometry.size.x - size.x) * 0.5f, (geometry.size.y - size.y) * 0.5f},
        {}, {}));
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
