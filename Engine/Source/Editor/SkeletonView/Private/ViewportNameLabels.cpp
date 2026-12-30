#include <SkeletonView/ViewportNameLabels.h>

#include "SkeletonViewLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringBuilder.h>
#include <UiCore/ColorRef.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::editor {

namespace viewport_name_labels_file {

namespace {

constexpr LinearColor Shadow{0.0f, 0.0f, 0.0f, 1.0f};
constexpr Vec2 ShadowOffset{1.0f, 1.0f};
constexpr StringView NoneName = "None";

// 이름은 옮기지 않는 글이다.
Result<Text> LabelText(Allocator& allocator, const ViewportNameLabel& label,
                       NamePool& names) noexcept {
    StringView name = NoneName;
    NameLease lease;
    if (!label.name.IsNone()) {
        auto acquired = names.Acquire(label.name);
        if (!acquired) {
            return Result<Text>::Failure(acquired.Error());
        }

        lease = Move(acquired.Value());
        name = lease.View();
    }

    if (!label.number.HasValue()) {
        return Result<Text>::Success(Text::FromValue(name));
    }

    StringBuilder<> text(allocator);
    auto written = text.TryAppendFormat("{}: {}", label.number.Value(), name);
    return written ? Result<Text>::Success(Text::FromValue(text.View()))
                   : Result<Text>::Failure(written.Error());
}

} // namespace

} // namespace viewport_name_labels_file

using namespace viewport_name_labels_file;

ViewportNameLabels::ViewportNameLabels(Allocator& allocator, SharedPtr<ui::TextShaper> shaper,
                                       const LinearColor& color) noexcept
    : Element(allocator), allocator_(allocator), shaper_(Move(shaper)), color_(color),
      labels_(allocator), elements_(allocator), bound_(allocator) {
    SetVisibility(ui::Visibility::HitTestInvisible);
}

void ViewportNameLabels::SetLabels(Span<const ViewportNameLabel> labels, NamePool& names,
                                   float dpiScale) noexcept {
    bool same = labels.Size() == labels_.Size() && dpiScale == dpiScale_;
    for (usize index = 0; same && index < labels.Size(); ++index) {
        same = labels[index] == labels_[index];
    }

    if (same) {
        return;
    }

    dpiScale_ = dpiScale;
    labels_.Clear();
    Result<void> bound = labels_.TryAppend(labels);
    if (bound) {
        bound = BindAll(names);
    }

    if (!bound) {
        Log::Warning(LogSkeletonView, "The names in the viewport could not be shown ({Error})",
                     ErrorCodeName(bound.Error()));
        labels_.Clear();
    }

    ShowBound();
}

void ViewportNameLabels::ClearLabels() noexcept {
    if (!labels_.IsEmpty()) {
        labels_.Clear();
        ShowBound();
    }
}

void ViewportNameLabels::ShowBound() noexcept {
    for (usize index = 0; index < elements_.Size(); ++index) {
        elements_[index]->SetVisibility(index < labels_.Size() ? ui::Visibility::HitTestInvisible
                                                               : ui::Visibility::Collapsed);
    }

    InvalidateArrangement();
}

Result<void> ViewportNameLabels::BindAll(NamePool& names) noexcept {
    for (usize index = 0; index < labels_.Size(); ++index) {
        const ViewportNameLabel& label = labels_[index];
        if (index < bound_.Size() && bound_[index].name == label.name &&
            bound_[index].number == label.number) {
            continue;
        }

        const auto text = LabelText(allocator_, label, names);
        if (!text) {
            return Result<void>::Failure(text.Error());
        }

        if (auto bound = BindText(index, text.Value()); !bound) {
            return bound;
        }

        bound_[index] = {.name = label.name, .number = label.number};
    }

    return Result<void>::Success();
}

Result<void> ViewportNameLabels::BindText(usize index, const Text& text) noexcept {
    if (index < elements_.Size()) {
        return ui::BindPlainLabel(*elements_[index], shaper_, text, ui::NormalFontSize);
    }

    auto made = ui::MakePlainLabel(allocator_, shaper_, text, ui::NormalFontSize);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    SharedPtr<ui::TextLabel> label = Move(made.Value());
    label->SetColor(ui::ColorRef::Specified(color_));
    Result<void> ready = label->SetParagraphStyle({}, ShadowOffset, Shadow);
    // 자식으로 넣은 뒤에는 실패하지 않게 자리를 먼저 잡는다.
    if (ready) {
        ready = elements_.TryEnsureCapacity(index + 1);
    }

    if (ready) {
        ready = bound_.TryEnsureCapacity(index + 1);
    }

    if (ready) {
        ready = TryAddChild(label);
    }

    if (ready) {
        ready = elements_.TryPushBack(Move(label));
    }

    return ready ? bound_.TryPushBack({}) : Move(ready);
}

Vec2 ViewportNameLabels::ComputeDesiredSize(float) const noexcept {
    // 부모가 viewport와 같은 크기로 놓는다.
    return {};
}

Result<void> ViewportNameLabels::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    const auto dpi = static_cast<double>(dpiScale_);
    for (usize index = 0; index < labels_.Size(); ++index) {
        ui::TextLabel& label = *elements_[index];
        const Vec2d pixel = labels_[index].pixel;
        const ui::AffineTransform2D place{1,
                                          0,
                                          0,
                                          1,
                                          static_cast<float>(math::Floor(pixel.x) / dpi),
                                          static_cast<float>(math::Floor(pixel.y) / dpi)};
        if (auto placed =
                label.ArrangeIfNeeded(geometry.MakeChild(label.GetDesiredSize(), place, {}, {}));
            !placed) {
            return placed;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::editor
