#include "SkeletalMeshOverlay.h"

#include "../EditorMeshLog.h"
#include "../Viewport/ViewportDigits.h"

#include <Core/Diagnostics/Log.h>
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

constexpr TextLiteral ClothValueText = Loc("ClothPaint.Viewport.Value", "Cloth Value: {Value}");
constexpr TextLiteral NoClothValueText = Loc("ClothPaint.Viewport.NotApplicable", "N/A");

Text ClothValueTextOf(Allocator& allocator, const Optional<float>& value) noexcept {
    return ClothValueText.Format(
        {{"Value", value.HasValue() ? ViewportDigits(allocator, static_cast<double>(value.Value()))
                                    : Text(NoClothValueText)}});
}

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

    if (auto added = TryAddChild(names.Value()); !added) {
        return added;
    }

    auto cloth = AddLine(ClothValueTextOf(allocator_, clothValue_), ui::ColorRef::Specified(White));
    if (!cloth) {
        return Result<void>::Failure(cloth.Error());
    }

    clothLabel_ = Move(cloth.Value());
    for (uint32 layer = 0; layer < SkeletalMeshLayerCount; ++layer) {
        auto warning =
            AddLine(Text(SkippedTexts[layer]), ui::ColorRef::FromTheme(ui::ThemeSlot::Warning));
        if (!warning) {
            return Result<void>::Failure(warning.Error());
        }

        warnings_[layer] = Move(warning.Value());
    }

    names_ = Move(names.Value());
    return Result<void>::Success();
}

Result<SharedPtr<ui::TextLabel>> SkeletalMeshOverlay::AddLine(const Text& text,
                                                              const ui::ColorRef& color) noexcept {
    using LabelResult = Result<SharedPtr<ui::TextLabel>>;
    auto made = ui::MakePlainLabel(allocator_, shaper_, text, ui::NormalFontSize);
    if (!made) {
        return LabelResult::Failure(made.Error());
    }

    SharedPtr<ui::TextLabel> label = Move(made.Value());
    label->SetColor(color);
    label->SetVisibility(ui::Visibility::Collapsed);
    auto ready = label->SetParagraphStyle({}, ShadowOffset, Shadow);
    if (ready) {
        ready = TryAddChild(label);
    }

    return ready ? LabelResult::Success(Move(label)) : LabelResult::Failure(ready.Error());
}

void SkeletalMeshOverlay::ShowClothValue(Optional<float> value) noexcept {
    const bool same = value.HasValue() == clothValue_.HasValue() &&
                      (!value.HasValue() || value.Value() == clothValue_.Value());
    if (!same) {
        clothValue_ = value;
        auto bound = ui::BindPlainLabel(*clothLabel_, shaper_, ClothValueTextOf(allocator_, value),
                                        ui::NormalFontSize);
        clothBound_ = bound.IsOk();
        if (!clothBound_) {
            Log::Warning(LogEditorMesh, "The cloth value could not be shown ({Error})",
                         ErrorCodeName(bound.Error()));
        }
    }

    // 글을 바꾸지 못했으면 옛 값을 보이지 않는다. 값이 바뀌면 다시 해 본다.
    if (!clothBound_) {
        HideClothValue();
        return;
    }

    if (!showsCloth_) {
        showsCloth_ = true;
        clothLabel_->SetVisibility(ui::Visibility::HitTestInvisible);
        InvalidateLayout();
    }
}

void SkeletalMeshOverlay::HideClothValue() noexcept {
    if (showsCloth_) {
        showsCloth_ = false;
        clothLabel_->SetVisibility(ui::Visibility::Collapsed);
        InvalidateLayout();
    }
}

StringView SkeletalMeshOverlay::ClothValueLine() const noexcept {
    return showsCloth_ ? clothLabel_->GetText() : StringView();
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
    const auto place = [&geometry, &top](ui::TextLabel& label) noexcept {
        const Vec2 size = label.GetDesiredSize();
        const float at = top;
        top += size.y + LineGap;
        return label.ArrangeIfNeeded(geometry.MakeChild(size, {1, 0, 0, 1, Margin, at}, {}, {}));
    };
    if (showsCloth_) {
        if (auto placed = place(*clothLabel_); !placed) {
            return placed;
        }
    }

    for (uint32 layer = 0; layer < SkeletalMeshLayerCount; ++layer) {
        if ((skipped_ & (1u << layer)) == 0) {
            continue;
        }

        if (auto placed = place(*warnings_[layer]); !placed) {
            return placed;
        }
    }

    return names_ ? names_->ArrangeIfNeeded(
                        geometry.MakeChild(geometry.size, {1, 0, 0, 1, 0, 0}, {}, {}))
                  : Result<void>::Success();
}

} // namespace rocks::editor
