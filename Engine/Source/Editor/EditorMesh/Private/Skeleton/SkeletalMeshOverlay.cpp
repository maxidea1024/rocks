#include "SkeletalMeshOverlay.h"

#include <Core/Move.h>
#include <Localization/Loc.h>
#include <UiCore/ColorRef.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::editor {

namespace skeletal_mesh_overlay_file {

namespace {

// SkeletalMeshLayer의 차례다.
constexpr TextLiteral SkippedTexts[] = {
    Loc("SkeletalMeshEditor.Viewport.TooManySockets", "Too many elements to draw: Sockets"),
    Loc("SkeletalMeshEditor.Viewport.TooManyBones", "Too many elements to draw: Bones"),
    Loc("SkeletalMeshEditor.Viewport.TooManyBoneNames", "Too many elements to draw: Bone Names")};

constexpr LinearColor White{1.0f, 1.0f, 1.0f, 1.0f};
constexpr LinearColor Shadow{0.0f, 0.0f, 0.0f, 1.0f};
constexpr Vec2 ShadowOffset{1.0f, 1.0f};

// 글과 viewport 가장자리 사이, 줄 사이의 틈이다.
constexpr float Margin = 6.0f;
constexpr float LineGap = 2.0f;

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
    if (names_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    auto names = SharedPtr<ViewportNameLabels>::TryMake(allocator_, allocator_, shaper_, White);
    if (!names) {
        return Result<void>::Failure(names.Error());
    }

    Result<void> ready = TryAddChild(names.Value());
    for (uint32 layer = 0; ready && layer < SkeletalMeshLayerCount; ++layer) {
        auto made =
            ui::MakePlainLabel(allocator_, shaper_, Text(SkippedTexts[layer]), ui::NormalFontSize);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        SharedPtr<ui::TextLabel> label = Move(made.Value());
        label->SetColor(ui::ColorRef::FromTheme(ui::ThemeSlot::Warning));
        label->SetVisibility(ui::Visibility::Collapsed);
        ready = label->SetParagraphStyle({}, ShadowOffset, Shadow);
        if (ready) {
            ready = TryAddChild(label);
        }

        warnings_[layer] = Move(label);
    }

    if (ready) {
        names_ = Move(names.Value());
    }

    return ready;
}

void SkeletalMeshOverlay::SetNames(Span<const ViewportNameLabel> names, NamePool& pool,
                                   float dpiScale) noexcept {
    names_->SetLabels(names, pool, dpiScale);
}

Span<const ViewportNameLabel> SkeletalMeshOverlay::Names() const noexcept {
    return names_->Labels();
}

void SkeletalMeshOverlay::SetSkipped(uint32 layers) noexcept {
    if (layers == skipped_) {
        return;
    }

    skipped_ = layers;
    for (uint32 layer = 0; layer < SkeletalMeshLayerCount; ++layer) {
        warnings_[layer]->SetVisibility((layers & (1u << layer)) != 0
                                            ? ui::Visibility::HitTestInvisible
                                            : ui::Visibility::Collapsed);
    }

    InvalidateLayout();
}

void SkeletalMeshOverlay::ClearAll() noexcept {
    names_->ClearLabels();
    SetSkipped(0);
}

Vec2 SkeletalMeshOverlay::ComputeDesiredSize(float) const noexcept {
    // 부모가 viewport와 같은 크기로 놓는다.
    return {};
}

Result<void> SkeletalMeshOverlay::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    float top = Margin;
    for (uint32 layer = 0; layer < SkeletalMeshLayerCount; ++layer) {
        if ((skipped_ & (1u << layer)) == 0) {
            continue;
        }

        ui::TextLabel& label = *warnings_[layer];
        const Vec2 size = label.GetDesiredSize();
        if (auto placed =
                label.ArrangeIfNeeded(geometry.MakeChild(size, {1, 0, 0, 1, Margin, top}, {}, {}));
            !placed) {
            return placed;
        }

        top += size.y + LineGap;
    }

    return names_ ? names_->ArrangeIfNeeded(
                        geometry.MakeChild(geometry.size, {1, 0, 0, 1, 0, 0}, {}, {}))
                  : Result<void>::Success();
}

} // namespace rocks::editor
