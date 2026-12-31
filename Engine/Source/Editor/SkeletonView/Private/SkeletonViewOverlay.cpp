#include <SkeletonView/SkeletonViewOverlay.h>

#include <Core/Math/Color.h>
#include <Core/Math/Vector2.h>
#include <Core/Move.h>
#include <Localization/Loc.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::editor {

namespace skeleton_view_overlay_file {

namespace {

// SkeletonViewLayer의 차례다.
constexpr TextLiteral SkippedTexts[] = {
    Loc("SkeletonView.Viewport.TooManySockets", "Too many elements to draw: Sockets"),
    Loc("SkeletonView.Viewport.TooManyBones", "Too many elements to draw: Bones"),
    Loc("SkeletonView.Viewport.TooManyBoneNames", "Too many elements to draw: Bone Names")};

constexpr LinearColor White{1.0f, 1.0f, 1.0f, 1.0f};
constexpr LinearColor Shadow{0.0f, 0.0f, 0.0f, 1.0f};
constexpr Vec2 ShadowOffset{1.0f, 1.0f};

// 글과 viewport 가장자리 사이, 줄 사이의 틈이다.
constexpr float Margin = 6.0f;
constexpr float LineGap = 2.0f;

} // namespace

} // namespace skeleton_view_overlay_file

using namespace skeleton_view_overlay_file;

SkeletonViewOverlay::SkeletonViewOverlay(Allocator& allocator,
                                         SharedPtr<ui::TextShaper> shaper) noexcept
    : Element(allocator), allocator_(allocator), shaper_(Move(shaper)) {
    SetVisibility(ui::Visibility::HitTestInvisible);
    SetClipToBounds(true);
}

Result<void> SkeletonViewOverlay::Initialize() noexcept {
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

    auto caption = AddLine(ui::BlankIfEmpty(Text()), ui::ColorRef::Specified(White));
    if (!caption) {
        return Result<void>::Failure(caption.Error());
    }

    caption_ = Move(caption.Value());
    for (uint32 layer = 0; layer < SkeletonViewLayerCount; ++layer) {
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

Result<SharedPtr<ui::TextLabel>> SkeletonViewOverlay::AddLine(const Text& text,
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

Result<void> SkeletonViewOverlay::SetCaption(const Text& caption) noexcept {
    if (caption.IsEmpty()) {
        ShowCaption(false);
        return Result<void>::Success();
    }

    auto bound = ui::BindPlainLabel(*caption_, shaper_, caption, ui::NormalFontSize);
    ShowCaption(bound.IsOk());
    return bound;
}

void SkeletonViewOverlay::ShowCaption(bool shown) noexcept {
    if (shown != isCaptionShown_) {
        isCaptionShown_ = shown;
        caption_->SetVisibility(shown ? ui::Visibility::HitTestInvisible
                                      : ui::Visibility::Collapsed);
        InvalidateLayout();
    }
}

StringView SkeletonViewOverlay::Caption() const noexcept {
    return isCaptionShown_ ? caption_->GetText() : StringView();
}

void SkeletonViewOverlay::SetNames(Span<const ViewportNameLabel> names, NamePool& pool,
                                   float dpiScale) noexcept {
    names_->SetLabels(names, pool, dpiScale);
}

Span<const ViewportNameLabel> SkeletonViewOverlay::Names() const noexcept {
    return names_->Labels();
}

void SkeletonViewOverlay::SetSkipped(uint32 layers) noexcept {
    if (layers == skipped_) {
        return;
    }

    skipped_ = layers;
    for (uint32 layer = 0; layer < SkeletonViewLayerCount; ++layer) {
        warnings_[layer]->SetVisibility((layers & (1u << layer)) != 0
                                            ? ui::Visibility::HitTestInvisible
                                            : ui::Visibility::Collapsed);
    }

    InvalidateLayout();
}

void SkeletonViewOverlay::ClearAll() noexcept {
    names_->ClearLabels();
    SetSkipped(0);
}

Vec2 SkeletonViewOverlay::ComputeDesiredSize(float) const noexcept {
    // 부모가 viewport와 같은 크기로 놓는다.
    return {};
}

Result<void> SkeletonViewOverlay::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    float top = Margin;
    const auto place = [&geometry, &top](ui::TextLabel& label) noexcept {
        const Vec2 size = label.GetDesiredSize();
        const float at = top;
        top += size.y + LineGap;
        return label.ArrangeIfNeeded(geometry.MakeChild(size, {1, 0, 0, 1, Margin, at}, {}, {}));
    };
    if (isCaptionShown_) {
        if (auto placed = place(*caption_); !placed) {
            return placed;
        }
    }

    for (uint32 layer = 0; layer < SkeletonViewLayerCount; ++layer) {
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
