#include "SkeletalMeshOverlay.h"

#include "../EditorMeshLog.h"

#include <Base/InitializerList.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Localization/Loc.h>
#include <Localization/Text.h>
#include <SkeletonView/ViewportDigits.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::editor {

namespace skeletal_mesh_overlay_file {

namespace {

constexpr TextLiteral ClothValueText = Loc("ClothPaint.Viewport.Value", "Cloth Value: {Value}");
constexpr TextLiteral NoClothValueText = Loc("ClothPaint.Viewport.NotApplicable", "N/A");

Text ClothValueTextOf(Allocator& allocator, const Optional<float>& value) noexcept {
    return ClothValueText.Format(
        {{"Value", value.HasValue() ? ViewportDigits(allocator, static_cast<double>(value.Value()))
                                    : Text(NoClothValueText)}});
}

} // namespace

} // namespace skeletal_mesh_overlay_file

using namespace skeletal_mesh_overlay_file;

SkeletalMeshOverlay::SkeletalMeshOverlay(Allocator& allocator,
                                         SharedPtr<ui::TextShaper> shaper) noexcept
    : Element(allocator), allocator_(allocator), shaper_(Move(shaper)) {
    SetVisibility(ui::Visibility::HitTestInvisible);
    SetClipToBounds(true);
}

Result<void> SkeletalMeshOverlay::Initialize() noexcept {
    if (skeleton_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    auto skeleton = SharedPtr<SkeletonViewOverlay>::TryMake(allocator_, allocator_, shaper_);
    if (!skeleton) {
        return Result<void>::Failure(skeleton.Error());
    }

    if (auto made = skeleton.Value()->Initialize(); !made) {
        return made;
    }

    if (auto added = TryAddChild(skeleton.Value()); !added) {
        return added;
    }

    skeleton_ = Move(skeleton.Value());
    return Result<void>::Success();
}

void SkeletalMeshOverlay::ShowClothValue(Optional<float> value) noexcept {
    if (clothValue_.HasValue() && clothValue_.Value() == value) {
        return;
    }

    // 글을 바꾸지 못했으면 옛 값을 보이지 않는다. 값이 바뀌면 다시 해 본다.
    clothValue_ = Optional<Optional<float>>(value);
    if (auto shown = skeleton_->SetCaption(ClothValueTextOf(allocator_, value)); !shown) {
        Log::Warning(LogEditorMesh, "The cloth value could not be shown ({Error})",
                     ErrorCodeName(shown.Error()));
    }
}

void SkeletalMeshOverlay::HideClothValue() noexcept {
    if (clothValue_.HasValue()) {
        clothValue_.Reset();
        (void)skeleton_->SetCaption(Text());
    }
}

Vec2 SkeletalMeshOverlay::ComputeDesiredSize(float) const noexcept {
    // 부모가 viewport와 같은 크기로 놓는다.
    return {};
}

Result<void> SkeletalMeshOverlay::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    return skeleton_ ? skeleton_->ArrangeIfNeeded(
                           geometry.MakeChild(geometry.size, {1, 0, 0, 1, 0, 0}, {}, {}))
                     : Result<void>::Success();
}

} // namespace rocks::editor
